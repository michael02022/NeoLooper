#include "pitch_method.hpp"

#include <algorithm>
#include <cmath>

#include "imgui.h"

#include "bpm_ui.hpp"

void PitchMethod::open(AudioDataPtr src, int64_t s0, int64_t s1) {
    src_ = std::move(src);
    s0_ = s0;
    s1_ = s1;
    open_ = true;
    prevDirty_ = true; // the first draw() publishes the initial preview
    lastEditT_ = 0.0;
    previewDoc_.reset();
}

void PitchMethod::close(Engine& eng) {
    clearPreview(eng);
    open_ = false;
    src_.reset();
}

void PitchMethod::clearPreview(Engine& eng) {
    previewDoc_.reset();
    eng.publishDocPreview(nullptr);
}

void PitchMethod::rebuildPreview(Engine& eng) {
    prevDirty_ = false;
    if (!src_) return;
    auto piece = render(*src_, s0_, s1_);
    if (piece.empty()) {
        clearPreview(eng);
        return;
    }
    // Splices [s0_,s1_) with 'piece' (a DIFFERENT length except exactly at
    // 1x) -- same scheme as StretchMethod::rebuildPreview / the old
    // PitchTool::rebuildPreview.
    auto pd = std::make_shared<AudioData>();
    pd->sampleRate = src_->sampleRate;
    pd->format = src_->format;
    const int nch = src_->channels();
    pd->ch.resize(nch);
    for (int c = 0; c < nch; ++c) {
        const auto& s = src_->ch[(size_t)c];
        const auto& p = piece[std::min((size_t)c, piece.size() - 1)];
        auto& v = pd->ch[(size_t)c];
        v.reserve(s.size() - (size_t)(s1_ - s0_) + p.size());
        v.insert(v.end(), s.begin(), s.begin() + s0_);
        v.insert(v.end(), p.begin(), p.end());
        v.insert(v.end(), s.begin() + s1_, s.end());
    }
    pd->buildPeaks();
    previewDoc_ = pd;
    eng.publishDocPreview(std::move(pd));
}

void PitchMethod::draw(Document& doc, Engine& eng) {
    if (!open_) return;
    if (!src_ || s1_ <= s0_) {
        close(eng);
        return;
    }
    // Any widget that touches spec_ or a method's own params sets this; at
    // the end of the frame it's decided (with a debounce) whether to
    // recompute the preview -- same pattern as StretchMethod::draw.
    bool specChanged = false;

    bool keep = true;
    // When the contents change height (BPM mode, per-method options adding
    // or removing lines) the height re-fits them once, keeping the width;
    // otherwise the window stays freely resizable.
    if (refit_) ImGui::SetNextWindowSize(ImVec2(winW_, 0.f));
    else ImGui::SetNextWindowSize(ImVec2(540, 0), ImGuiCond_FirstUseEver);
    refit_ = false;
    if (ImGui::Begin(name(), &keep, ImGuiWindowFlags_NoCollapse)) {
        winW_ = ImGui::GetWindowWidth();
        const int64_t L = s1_ - s0_;
        ImGui::Text("Region: %lld samples (%.1f ms)%s", (long long)L,
                    1000.0 * (double)L / src_->sampleRate,
                    (s0_ == 0 && s1_ == src_->frames()) ? " -- whole sample" : " -- selection");
        ImGui::TextWrapped(
            "Bakes a real pitch change into the audio (Tune only changes playback).");

        {
            int mode = bpmMode_ ? 1 : 0;
            bool modeChanged = ImGui::RadioButton("Semitones##mode", &mode, 0);
            ImGui::SetItemTooltip("Shift by semitones and cents.");
            ImGui::SameLine();
            modeChanged |= ImGui::RadioButton("BPM##mode", &mode, 1);
            ImGui::SetItemTooltip(
                "Shift from the sample's tempo to a target tempo: the pitch moves by the "
                "same ratio.");
            if (modeChanged && (mode == 1) != bpmMode_) {
                bpmMode_ = mode == 1;
                if (bpmMode_) manual_ = spec_;
                else spec_ = manual_;
                specChanged = true;
            }
        }

        if (bpmMode_) {
            specChanged |= drawBpm();
        } else {
            {
                // Whole semitones only: fine (fractional-semitone) adjustment
                // is what the Cents slider below is for, no need to duplicate
                // it here.
                int semitones = (int)std::lround(spec_.semitones);
                if (ImGui::SliderInt("Semitones", &semitones, -24, 24, "%d",
                                     ImGuiSliderFlags_AlwaysClamp)) {
                    spec_.semitones = (float)semitones;
                    specChanged = true;
                }
                ImGui::SetItemTooltip(
                    "+-24 = +-2 octaves; fine-tune with Cents. Middle-click to type the "
                    "exact value.");
            }
            {
                // Whole cents only, same reasoning as Semitones above -- and
                // consistent with the document's own Tune slider (editor_ui.cpp),
                // which is likewise integer-stepped.
                int cents = (int)std::lround(spec_.cents);
                if (ImGui::SliderInt("Cents", &cents, -99, 99, "%d", ImGuiSliderFlags_AlwaysClamp)) {
                    spec_.cents = (float)cents;
                    specChanged = true;
                }
                ImGui::SetItemTooltip("Middle-click to type the exact value.");
            }

            const float tuneNow = doc.tuneCents();
            if (tuneNow != 0.f) {
                if (ImGui::Button("Take current Tune")) {
                    spec_.cents = std::clamp(tuneNow, -99.f, 99.f);
                    specChanged = true;
                }
                ImGui::SetItemTooltip(
                    "Copies the live Tune (%.0f cents) into Cents.",
                    tuneNow);
            }
        }

        ImGui::Separator();
        specChanged |= drawParams(doc);

        if (ImGui::Checkbox("Preview", &previewOn_)) {
            if (previewOn_) {
                prevDirty_ = true;
                lastEditT_ = 0.0; // recompute right away, skip the debounce
            } else {
                clearPreview(eng);
            }
        }
        ImGui::SetItemTooltip(
            "Hear and see the result without applying it. Updates when a control is "
            "released.");

        const double r = pitchdsp::ratio(spec_);
        const int64_t newLen = (int64_t)std::llround((double)L * lengthFactor());
        ImGui::TextDisabled("Ratio: x%.4f -- region becomes %lld samples (%.1f ms)", r,
                            (long long)newLen, 1000.0 * (double)newLen / src_->sampleRate);

        ImGui::Separator();
        auto renderFn = [this](const AudioData& s, int64_t a, int64_t b) { return render(s, a, b); };
        if (ImGui::Button("Apply", ImVec2(140, 0))) {
            doc.applyPitch(renderFn, name(), false);
            keep = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Apply and reset tune value", ImVec2(230, 0))) {
            doc.applyPitch(renderFn, name(), true);
            keep = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) keep = false;

        // Same debounce as StretchMethod/FilterTool: recomputing on every
        // pixel of a drag would be too expensive on long selections.
        if (specChanged) {
            prevDirty_ = true;
            lastEditT_ = ImGui::GetTime();
        }
        if (previewOn_ && prevDirty_ &&
            (ImGui::GetTime() - lastEditT_ > 0.12 || !ImGui::IsAnyItemActive()))
            rebuildPreview(eng);

        const float contentH = ImGui::GetCursorPosY();
        if (contentH_ > 0.f && std::fabs(contentH - contentH_) > 0.5f) refit_ = true;
        contentH_ = contentH;
    }
    ImGui::End();
    if (!keep) close(eng);
}

bool PitchMethod::drawBpm() {
    const bool changed = bpmui::drawInputs(&srcBpm_, &dstBpm_);

    spec_ = pitchdsp::specForBpm(srcBpm_, dstBpm_);
    const double semis = pitchdsp::bpmSemitones(srcBpm_, dstBpm_);
    ImGui::TextDisabled("Shift: %+.2f semitones", (double)spec_.semitones);
    if (std::fabs(semis) > 24.0 + 1e-9)
        ImGui::TextColored(ImVec4(0.94f, 0.71f, 0.24f, 1.f),
                           "Limited to +-24 semitones (x0.25 .. x4): it would be %+.2f.", semis);
    const double reached = (double)srcBpm_ * pitchdsp::ratio(spec_);
    if (keepsDuration()) {
        // Duration-preserving: only the pitch moves, the tempo doesn't.
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.94f, 0.71f, 0.24f, 1.f));
        ImGui::TextWrapped(
            "Keeps the duration: the tempo stays at %.2f BPM, only the pitch changes "
            "(as at %.2f BPM). For tempo, use Pitch (built-in) without Preserve "
            "duration.",
            (double)srcBpm_, reached);
        ImGui::PopStyleColor();
    } else {
        ImGui::TextDisabled("The region will play at %.2f BPM.", reached);
    }
    return changed;
}
