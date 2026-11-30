#include "pitch_builtin.hpp"

#include "imgui.h"

bool PitchBuiltin::drawParams(const Document&) {
    bool changed = false;
    changed |= ImGui::Checkbox("Preserve duration (stretch)", &preserveDuration_);
    ImGui::SetItemTooltip(
        "Off: plain resample, duration changes with the pitch (like tape).\nOn: "
        "phase vocoder, keeps the duration (more CPU, can smear transients).");
    if (preserveDuration_) {
        static const char* kSizeLabels[] = {"128", "256", "512", "1024", "2048", "4096", "8192"};
        ImGui::SetNextItemWidth(120);
        if (ImGui::Combo("FFT size", &fftSizeIdx_, kSizeLabels, 7)) changed = true;
        ImGui::SetItemTooltip(
            "Larger: cleaner sustained tones. Smaller: less smearing on transients.");
    }
    return changed;
}

std::vector<std::vector<float>> PitchBuiltin::render(const AudioData& src, int64_t s0, int64_t s1) {
    return pitchdsp::apply(src, s0, s1, spec_, kFftSizes[fftSizeIdx_], preserveDuration_);
}
