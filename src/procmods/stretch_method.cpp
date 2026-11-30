#include "stretch_method.hpp"

#include <algorithm>
#include <cmath>

#include "imgui.h"

#include "bpm.hpp"
#include "bpm_ui.hpp"

void StretchMethod::open(AudioDataPtr src, int64_t s0, int64_t s1) {
    src_ = std::move(src);
    s0_ = s0;
    s1_ = s1;
    open_ = true;
    prevDirty_ = true; // the first draw() publishes the initial preview
    lastEditT_ = 0.0;
    previewDoc_.reset();
}

void StretchMethod::close(Engine& eng) {
    clearPreview(eng);
    open_ = false;
    src_.reset();
}

void StretchMethod::clearPreview(Engine& eng) {
    previewDoc_.reset();
    eng.publishDocPreview(nullptr);
}

void StretchMethod::rebuildPreview(Engine& eng) {
    prevDirty_ = false;
    if (!src_) return;
    auto piece = render(*src_, s0_, s1_);
    if (piece.empty()) {
        clearPreview(eng);
        return;
    }
    // Splices [s0_,s1_) with 'piece' (a DIFFERENT length except exactly at
    // 1x) -- same scheme as the old StretchTool/PitchTool::rebuildPreview.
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

void StretchMethod::draw(Document& doc, Engine& eng) {
    if (!open_) return;
    if (!src_ || s1_ <= s0_) {
        close(eng);
        return;
    }
    // Any widget that touches the method's own params sets this; at the
    // end of the frame it's decided (with a debounce) whether to
    // recompute the preview -- same pattern as FilterTool/PitchTool/the
    // old StretchTool::draw.
    bool specChanged = false;

    bool keep = true;
    // When the contents change height (BPM mode adds lines) the height
    // re-fits them once, keeping the width; otherwise freely resizable.
    if (refit_) ImGui::SetNextWindowSize(ImVec2(winW_, 0.f));
    else ImGui::SetNextWindowSize(ImVec2(480, 0), ImGuiCond_FirstUseEver);
    refit_ = false;
    if (ImGui::Begin(name(), &keep, ImGuiWindowFlags_NoCollapse)) {
        winW_ = ImGui::GetWindowWidth();
        const int64_t L = s1_ - s0_;
        ImGui::Text("Region: %lld samples (%.1f ms)%s", (long long)L,
                    1000.0 * (double)L / src_->sampleRate,
                    (s0_ == 0 && s1_ == src_->frames()) ? " -- whole sample" : " -- selection");

        ImGui::TextWrapped("%s", description());

        {
            int mode = bpmMode_ ? 1 : 0;
            bool modeChanged = ImGui::RadioButton("Percent##mode", &mode, 0);
            ImGui::SetItemTooltip("Stretch by a percentage of the duration.");
            ImGui::SameLine();
            modeChanged |= ImGui::RadioButton("BPM##mode", &mode, 1);
            ImGui::SetItemTooltip(
                "Stretch from the sample's tempo to a target tempo, keeping the pitch.");
            if (modeChanged && (mode == 1) != bpmMode_) {
                bpmMode_ = mode == 1;
                if (bpmMode_) manualPercent_ = percent_;
                else percent_ = manualPercent_;
                specChanged = true;
            }
        }
        if (bpmMode_) {
            specChanged |= drawBpm();
        } else {
            int pct = (int)std::lround(percent_);
            if (ImGui::SliderInt("Stretch", &pct, 5, 2000, "%d%%",
                                 ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic)) {
                percent_ = (float)pct;
                specChanged = true;
            }
            ImGui::SetItemTooltip(
                "100%% = unchanged, lower = shorter, higher = longer. Middle-click to "
                "type the exact value.");
        }

        ImGui::Separator();
        specChanged |= drawParams();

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

        const int64_t newLen = (int64_t)std::llround((double)L * lengthFactor());
        ImGui::TextDisabled("Region becomes %lld samples (%.1f ms)", (long long)newLen,
                            1000.0 * (double)newLen / src_->sampleRate);

        ImGui::Separator();
        if (ImGui::Button("Apply", ImVec2(140, 0))) {
            doc.applyStretch(
                [this](const AudioData& s, int64_t a, int64_t b) { return render(s, a, b); }, name());
            keep = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) keep = false;

        // Same debounce as FilterTool/PitchTool: recomputing on every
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

bool StretchMethod::drawBpm() {
    const bool changed = bpmui::drawInputs(&srcBpm_, &dstBpm_);
    const double want = bpm::stretchPercent(srcBpm_, dstBpm_);
    percent_ = (float)std::clamp(want, 5.0, 2000.0);
    ImGui::TextDisabled("Duration: %.2f%% -- the region will play at %.2f BPM.", (double)percent_,
                        (double)srcBpm_ * 100.0 / (double)percent_);
    if (want < 5.0 - 1e-9 || want > 2000.0 + 1e-9)
        ImGui::TextColored(ImVec4(0.94f, 0.71f, 0.24f, 1.f),
                           "Limited to 5%% .. 2000%% of the duration: it would be %.2f%%.", want);
    return changed;
}
