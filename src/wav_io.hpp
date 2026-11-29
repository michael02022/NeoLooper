#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "audio_data.hpp"

// Result of loading a file (WAV/AIFF/FLAC/OGG via libsndfile, MP3 via
// dr_mp3 -- see loadAudioFile's dispatch in wav_io.cpp).
struct LoadResult {
    std::shared_ptr<AudioData> data; // null on failure
    std::string error;
    // instrument metadata if the file carried it (smpl / inst chunk)
    bool hasInstrument = false;
    int rootNote = 60;
    float tuneCents = 0.f;
    int64_t loopStart = -1, loopEnd = -1;
};

LoadResult loadAudioFile(const std::string& path);

// Exports WAV writing the smpl chunk with loop, unity note and pitch
// fraction. bitDepth chooses the FILE's format (independent of the
// document's internal format): 8, 16 or 24 = integer PCM, 32 = IEEE float,
// or A-law / u-law (see WavEncoding below).
// Heads up: not all sampler software supports 32-bit float WAV (e.g.
// Polyphone silently fails to import it) -- that's why depth is chosen by
// the user on save instead of being inherited from the document.
// If the document's peak amplitude exceeds what bitDepth can represent
// (e.g. exporting a hot 32-bit float document to 16-bit PCM), the WHOLE
// file is scaled down so the peak lands exactly on that format's ceiling
// instead of clipping every sample above it (same principle as
// Document::toggleBits). scaledDown, if non-null, reports whether that
// happened.
// loopStart/loopEnd in frames (end exclusive); loopStart<0 = no loop.
// tuneCents in [-99, 99]. includeCue: also embed the 'cue '/'LIST'/'labl'
// loop markers (broader compatibility, e.g. Unreal Engine's Sound Wave cue
// points) alongside 'smpl' -- on by default, user-toggleable in the export
// dialog since some sampler software gets confused by unexpected cue points.
// loopType: smpl's own loop-type field, forwarded to riffchunks::buildSmpl
// (0 = forward, 1 = alternating/ping-pong) -- lets a sampler that supports
// native ping-pong playback loop the file that way without NeoLooper having
// baked the alternation into the audio itself.
// Sample encoding of an exported WAV. Pcm8 is the WAV-standard unsigned
// 8-bit PCM; ALaw / MuLaw are G.711 companded 8-bit (WAVE_FORMAT_ALAW = 6,
// WAVE_FORMAT_MULAW = 7): 8 bits per sample with roughly 13/14-bit dynamic
// range -- telephony, older samplers and game engines.
enum class WavEncoding { Pcm8, Pcm16, Pcm24, Float32, ALaw, MuLaw };

bool exportWavSmpl(const std::string& path, const AudioData& d, WavEncoding enc,
                   int64_t loopStart, int64_t loopEnd, int rootNote,
                   float tuneCents, std::string& errorOut, bool* scaledDown = nullptr,
                   bool includeCue = true, int loopType = 0);

// G.711 codecs (exposed for tests): x is a 16-bit sample value.
uint8_t encodeALaw(int x);
uint8_t encodeMuLaw(int x);
int decodeALaw(uint8_t a);
int decodeMuLaw(uint8_t u);

// bitDepth 8/16/24 = integer PCM, 32 = IEEE float (shorthand for the above).
bool exportWavSmpl(const std::string& path, const AudioData& d, int bitDepth,
                   int64_t loopStart, int64_t loopEnd, int rootNote,
                   float tuneCents, std::string& errorOut, bool* scaledDown = nullptr,
                   bool includeCue = true, int loopType = 0);
