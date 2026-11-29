#include "wav_io.hpp"

#include <sndfile.h>

#define DR_MP3_IMPLEMENTATION
#include "dr_libs/dr_mp3.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "foreign_metadata.hpp"
#include "ogg_io.hpp"
#include "riff_chunks.hpp"

namespace {

// case-insensitive suffix match (POSIX strcasecmp/Windows _stricmp both
// need an #ifdef; this doesn't -- ext is always lowercase ASCII, e.g. ".mp3")
bool hasExtension(const std::string& path, const char* ext) {
    size_t n = strlen(ext);
    if (path.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower((unsigned char)path[path.size() - n + i]) != ext[i])
            return false;
    return true;
}

// MP3 isn't handled by libsndfile (no MPEG support, see CMakeLists.txt/
// third_party/dr_libs/VENDORED_FROM.txt for why); dr_mp3 decodes it
// instead. No loop/root-note metadata to extract -- MP3 doesn't carry the
// kind of instrument chunks WAV/AIFF do, so unlike the libsndfile path
// there's nothing for foreign_metadata.hpp to supplement either.
LoadResult loadMp3(const std::string& path) {
    LoadResult r;
    drmp3 mp3;
    if (!drmp3_init_file(&mp3, path.c_str(), nullptr)) {
        r.error = "Could not open MP3 file";
        return r;
    }
    drmp3_uint64 total = drmp3_get_pcm_frame_count(&mp3);
    if (mp3.channels < 1 || total == 0) {
        r.error = "File has no audio";
        drmp3_uninit(&mp3);
        return r;
    }

    auto d = std::make_shared<AudioData>();
    d->sampleRate = (double)mp3.sampleRate;
    d->format = SampleFormat::Float32; // lossy source, same as OGG (see below)

    int nch = mp3.channels > 2 ? 2 : (int)mp3.channels;
    std::vector<float> inter((size_t)total * mp3.channels);
    drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3, total, inter.data());
    drmp3_uninit(&mp3);

    d->ch.resize(nch);
    for (int c = 0; c < nch; ++c) d->ch[c].resize((size_t)got);
    for (drmp3_uint64 i = 0; i < got; ++i)
        for (int c = 0; c < nch; ++c)
            d->ch[c][(size_t)i] = inter[(size_t)i * mp3.channels + c];

    d->buildPeaks();
    r.data = std::move(d);
    return r;
}

// What the file really is, from its first bytes -- the extension can lie
// (e.g. a WAV saved as ".mp3" by a web download): picking the decoder by
// extension alone fed RIFF data to dr_mp3 and loaded garbage/nothing.
enum class Sniffed { Unknown, Container, Ogg, Mp3 };

Sniffed sniffFile(const std::string& path) {
    unsigned char h[12] = {};
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return Sniffed::Unknown;
    size_t n = fread(h, 1, sizeof(h), f);
    fclose(f);
    auto is = [&](const char* m) { return n >= 4 && memcmp(h, m, 4) == 0; };
    if (is("OggS")) return Sniffed::Ogg;
    // RIFF/RIFX/RF64 (WAV), FORM (AIFF), fLaC, CAF, WavPack, Sun .au, W64
    if (is("RIFF") || is("RIFX") || is("RF64") || is("FORM") || is("fLaC") ||
        is("caff") || is("wvpk") || is(".snd") || is("riff"))
        return Sniffed::Container;
    // ID3v2 tag, or a bare MPEG audio frame sync (11 set bits) with layer != 0
    if (n >= 3 && memcmp(h, "ID3", 3) == 0) return Sniffed::Mp3;
    if (n >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && (h[1] & 0x06) != 0)
        return Sniffed::Mp3;
    return Sniffed::Unknown;
}

} // namespace

LoadResult loadAudioFile(const std::string& path) {
    // Content first; the extension only decides when the header is unknown.
    const Sniffed kind = sniffFile(path);
    if (kind == Sniffed::Mp3 || (kind == Sniffed::Unknown && hasExtension(path, ".mp3")))
        return loadMp3(path);

    LoadResult r;
    SF_INFO info{};
    SNDFILE* f = sf_open(path.c_str(), SFM_READ, &info);
    if (!f) {
        r.error = sf_strerror(nullptr);
        return r;
    }
    if (info.channels < 1 || info.frames <= 0) {
        r.error = "File has no audio";
        sf_close(f);
        return r;
    }

    auto d = std::make_shared<AudioData>();
    d->sampleRate = (double)info.samplerate;
    // Edison policy: the editor works in 16 or 32 bit. Files with 16 bits or
    // less come in as 16-bit; everything else (24-bit, float, ogg...) as
    // 32-bit.
    int sub = info.format & SF_FORMAT_SUBMASK;
    // (A-law / u-law decode to 16-bit values, so they count as 16-bit.)
    bool is16 = (sub == SF_FORMAT_PCM_16 || sub == SF_FORMAT_PCM_S8 ||
                 sub == SF_FORMAT_PCM_U8 || sub == SF_FORMAT_ALAW ||
                 sub == SF_FORMAT_ULAW);
    d->format = is16 ? SampleFormat::Int16 : SampleFormat::Float32;

    int nch = info.channels > 2 ? 2 : info.channels; // mono or stereo only
    std::vector<float> inter((size_t)info.frames * info.channels);
    sf_count_t got = sf_readf_float(f, inter.data(), info.frames);

    d->ch.resize(nch);
    for (int c = 0; c < nch; ++c) d->ch[c].resize((size_t)got);
    for (sf_count_t i = 0; i < got; ++i)
        for (int c = 0; c < nch; ++c)
            d->ch[c][(size_t)i] = inter[(size_t)i * info.channels + c];

    // instrument metadata (loop from the smpl chunk, root note)
    SF_INSTRUMENT inst{};
    if (sf_command(f, SFC_GET_INSTRUMENT, &inst, sizeof(inst)) == SF_TRUE) {
        r.hasInstrument = true;
        r.rootNote = inst.basenote;
        // libsndfile exposes the pitch fraction as detune in cents [0,100);
        // >50 cents is equivalent to the next note minus the complement.
        r.tuneCents = (float)inst.detune;
        if (r.tuneCents > 50.f) {
            r.rootNote += 1;
            r.tuneCents -= 100.f;
        }
        if (inst.loop_count > 0) {
            // libsndfile already reports end as exclusive
            r.loopStart = inst.loops[0].start;
            r.loopEnd = (int64_t)inst.loops[0].end;
        }
    }
    sf_close(f);

    // Fallback/supplement: libsndfile doesn't know about FLAC's
    // `--keep-foreign-metadata` embedding at all (so it always comes up
    // empty there), and some real-world AIFF files name their loop
    // markers by convention ("beg loop"/"LpBeg "/...) without correctly
    // wiring INST's marker-ID cross-reference that libsndfile requires --
    // only fills in what libsndfile didn't already find (see
    // foreign_metadata.hpp).
    if (!r.hasInstrument || r.loopStart < 0) {
        foreignmeta::InstrumentInfo fi;
        if (foreignmeta::scan(path, fi)) {
            if (!r.hasInstrument && fi.hasNote) {
                r.hasInstrument = true;
                r.rootNote = fi.rootNote;
                r.tuneCents = fi.tuneCents;
            }
            if (r.loopStart < 0 && fi.hasLoop) {
                r.hasInstrument = true;
                r.loopStart = fi.loopStart;
                r.loopEnd = fi.loopEnd;
            }
        }
    }

    // Ogg Vorbis loop points: not a chunk libsndfile or foreign_metadata.cpp
    // would ever find (Vorbis comments are plain tags, not RIFF/AIFF-style
    // binary chunks) -- see ogg_io.hpp's exportOgg/readOggLoopTags.
    if (r.loopStart < 0 && kind == Sniffed::Ogg) {
        int64_t ls, le;
        if (readOggLoopTags(path, ls, le)) {
            r.hasInstrument = true;
            r.loopStart = ls;
            r.loopEnd = le;
        }
    }

    if (d->format == SampleFormat::Int16)
        for (auto& v : d->ch)
            for (auto& s : v) s = quantize16(s);

    d->buildPeaks();
    r.data = std::move(d);
    return r;
}

// ------------------------------------------------------------------ export

namespace {
void put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(x & 0xff);
    v.push_back((x >> 8) & 0xff);
    v.push_back((x >> 16) & 0xff);
    v.push_back((x >> 24) & 0xff);
}
void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(x & 0xff);
    v.push_back((x >> 8) & 0xff);
}
void putTag(std::vector<uint8_t>& v, const char* t) {
    v.insert(v.end(), t, t + 4);
}
} // namespace

// ---- G.711 (ITU-T) ----------------------------------------------------------
// Decoders are the standard reference ones (same values libsndfile reads
// back). The encoders pick the code whose decoded value is NEAREST to the
// input (a 64K table built once), i.e. rounding instead of the reference
// encoder's truncation.
int decodeALaw(uint8_t a) {
    a ^= 0x55;
    int t = (a & 0x0f) << 4;
    const int seg = (a & 0x70) >> 4;
    if (seg == 0) t += 8;
    else {
        t += 0x108;
        t <<= seg - 1;
    }
    return (a & 0x80) ? t : -t;
}

int decodeMuLaw(uint8_t u) {
    u = (uint8_t)~u;
    int t = ((u & 0x0f) << 3) + 0x84;
    t <<= (u & 0x70) >> 4;
    return (u & 0x80) ? (0x84 - t) : (t - 0x84);
}

namespace {
struct G711Table {
    std::vector<uint8_t> code; // index x + 32768
    explicit G711Table(int (*decode)(uint8_t)) : code(65536) {
        std::vector<std::pair<int, uint8_t>> lv;
        for (int c = 0; c < 256; ++c) lv.push_back({decode((uint8_t)c), (uint8_t)c});
        std::sort(lv.begin(), lv.end());
        size_t j = 0;
        for (int x = -32768; x <= 32767; ++x) {
            while (j + 1 < lv.size() && std::abs(lv[j + 1].first - x) <= std::abs(lv[j].first - x)) ++j;
            code[(size_t)(x + 32768)] = lv[j].second;
        }
    }
};
int clamp16(int x) { return std::min(32767, std::max(-32768, x)); }
} // namespace

uint8_t encodeALaw(int x) {
    static const G711Table t(decodeALaw);
    return t.code[(size_t)(clamp16(x) + 32768)];
}

uint8_t encodeMuLaw(int x) {
    static const G711Table t(decodeMuLaw);
    return t.code[(size_t)(clamp16(x) + 32768)];
}

bool exportWavSmpl(const std::string& path, const AudioData& d, int bitDepth,
                   int64_t loopStart, int64_t loopEnd, int rootNote,
                   float tuneCents, std::string& errorOut, bool* scaledDown,
                   bool includeCue, int loopType) {
    WavEncoding enc;
    switch (bitDepth) {
    case 8: enc = WavEncoding::Pcm8; break;
    case 16: enc = WavEncoding::Pcm16; break;
    case 24: enc = WavEncoding::Pcm24; break;
    case 32: enc = WavEncoding::Float32; break;
    default: errorOut = "Unsupported bit depth (8/16/24/32)"; return false;
    }
    return exportWavSmpl(path, d, enc, loopStart, loopEnd, rootNote, tuneCents, errorOut, scaledDown,
                         includeCue, loopType);
}

bool exportWavSmpl(const std::string& path, const AudioData& d, WavEncoding enc,
                   int64_t loopStart, int64_t loopEnd, int rootNote,
                   float tuneCents, std::string& errorOut, bool* scaledDown,
                   bool includeCue, int loopType) {
    if (d.frames() <= 0) {
        errorOut = "No audio to export";
        return false;
    }
    const int nch = d.channels();
    const int64_t n = d.frames();
    const bool f32 = enc == WavEncoding::Float32;
    const bool g711 = enc == WavEncoding::ALaw || enc == WavEncoding::MuLaw;
    const uint16_t bits = enc == WavEncoding::Pcm16 ? 16 : enc == WavEncoding::Pcm24 ? 24 : f32 ? 32 : 8;

    // If the document's peak exceeds what the target integer format can
    // hold, scale the WHOLE file down so the peak lands exactly on that
    // format's ceiling -- clipping would distort every sample above it,
    // scaling only makes the file quieter. 32-bit float has no practical
    // ceiling here, so it's exempt. A-law / u-law encode 16-bit input, so
    // their ceiling is the 16-bit one.
    float scale = 1.0f;
    if (!f32) {
        const float ceiling = enc == WavEncoding::Pcm24 ? kInt24Max
                              : enc == WavEncoding::Pcm8 ? 127.0f / 128.0f
                                                         : kInt16Max;
        float peak = d.peakAbs();
        if (peak > ceiling) scale = ceiling / peak;
    }
    if (scaledDown) *scaledDown = (scale != 1.0f);
    const uint16_t fmt = f32                         ? 3 /*IEEE float*/
                         : enc == WavEncoding::ALaw  ? 6 /*A-law*/
                         : enc == WavEncoding::MuLaw ? 7 /*u-law*/
                                                     : 1 /*PCM*/;
    const uint32_t sr = (uint32_t)std::lround(d.sampleRate);
    const uint32_t blockAlign = nch * bits / 8;
    const uint64_t dataBytes64 = (uint64_t)n * blockAlign;
    if (dataBytes64 > 0xFFFFFFFFull - 1024) {
        errorOut = "Audio too long for the WAV 32-bit size field";
        return false;
    }
    const uint32_t dataBytes = (uint32_t)dataBytes64;

    std::vector<uint8_t> out;
    out.reserve(dataBytes + 256);

    putTag(out, "RIFF");
    put32(out, 0); // filled in at the end
    putTag(out, "WAVE");

    putTag(out, "fmt ");
    put32(out, g711 ? 18 : 16);
    put16(out, fmt);
    put16(out, (uint16_t)nch);
    put32(out, sr);
    put32(out, sr * blockAlign);
    put16(out, (uint16_t)blockAlign);
    put16(out, bits);
    if (g711) {
        // Non-PCM formats: WAVEFORMATEX with cbSize = 0, plus the 'fact'
        // chunk (frame count) the spec requires for them.
        put16(out, 0);
        putTag(out, "fact");
        put32(out, 4);
        put32(out, (uint32_t)n);
    }

    // ---- smpl chunk: loop points + unity note + pitch fraction ----
    // The sample's own tuning is the opposite of the correction applied: if
    // the user raises tune by +20 cents to tune it up, the sample was 20
    // cents flat; the chunk describes the sample as exported, already
    // played at the unity note, so we store the tune value as-is.
    {
        std::vector<uint8_t> smpl =
            riffchunks::buildSmpl(d.sampleRate, loopStart, loopEnd, rootNote, tuneCents, loopType);
        out.insert(out.end(), smpl.begin(), smpl.end());
    }

    // ---- cue + LIST/adtl/labl: loop points as named cue markers, for
    // software that reads those instead of/in addition to smpl (e.g.
    // Unreal Engine's Sound Wave cue points) -- optional, see includeCue ----
    if (includeCue) {
        riffchunks::CueLoopChunks cue = riffchunks::buildCueLoop(loopStart, loopEnd);
        out.insert(out.end(), cue.cue.begin(), cue.cue.end());
        out.insert(out.end(), cue.list.begin(), cue.list.end());
    }

    putTag(out, "data");
    put32(out, dataBytes);
    size_t dataPos = out.size();
    out.resize(out.size() + dataBytes);
    uint8_t* p = out.data() + dataPos;
    if (f32) {
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < nch; ++c) {
                float s = d.ch[c][(size_t)i];
                memcpy(p, &s, 4);
                p += 4;
            }
    } else if (bits == 24) {
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < nch; ++c) {
                float s = d.ch[c][(size_t)i] * scale;
                long v = std::lround((double)s * 8388608.0);
                v = std::min(8388607l, std::max(-8388608l, v));
                *p++ = (uint8_t)(v & 0xff);
                *p++ = (uint8_t)((v >> 8) & 0xff);
                *p++ = (uint8_t)((v >> 16) & 0xff);
            }
    } else if (enc == WavEncoding::Pcm8) {
        // WAV's 8-bit PCM is unsigned, 128 = silence.
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < nch; ++c) {
                float s = d.ch[c][(size_t)i] * scale;
                int v = (int)std::lround(s * 128.f);
                v = std::min(127, std::max(-128, v));
                *p++ = (uint8_t)(v + 128);
            }
    } else if (g711) {
        const bool alaw = enc == WavEncoding::ALaw;
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < nch; ++c) {
                const int v = (int)std::lround(d.ch[c][(size_t)i] * scale * 32768.f);
                *p++ = alaw ? encodeALaw(v) : encodeMuLaw(v);
            }
    } else {
        for (int64_t i = 0; i < n; ++i)
            for (int c = 0; c < nch; ++c) {
                float s = d.ch[c][(size_t)i] * scale;
                int v = (int)std::lround(s * 32768.f);
                v = std::min(32767, std::max(-32768, v));
                *p++ = (uint8_t)(v & 0xff);
                *p++ = (uint8_t)((v >> 8) & 0xff);
            }
    }
    if (dataBytes & 1) out.push_back(0); // RIFF padding

    // RIFF size
    uint32_t riffSize = (uint32_t)(out.size() - 8);
    out[4] = riffSize & 0xff;
    out[5] = (riffSize >> 8) & 0xff;
    out[6] = (riffSize >> 16) & 0xff;
    out[7] = (riffSize >> 24) & 0xff;

    FILE* f = fopen(path.c_str(), "wb");
    if (!f) {
        errorOut = "Could not open for writing: " + path;
        return false;
    }
    size_t wrote = fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    if (wrote != out.size()) {
        errorOut = "Disk write error";
        return false;
    }
    return true;
}
