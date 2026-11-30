#include "stretch_builtin.hpp"

#include <cmath>

#include "imgui.h"

bool StretchBuiltin::drawParams() {
    bool changed = false;
    static const char* kSizeLabels[] = {"128", "256", "512", "1024", "2048", "4096", "8192"};
    ImGui::SetNextItemWidth(120);
    if (ImGui::Combo("FFT size", &fftSizeIdx_, kSizeLabels, 7)) changed = true;
    ImGui::SetItemTooltip(
        "Larger: cleaner sustained tones. Smaller: less smearing on transients.");
    return changed;
}

std::vector<std::vector<float>> StretchBuiltin::render(const AudioData& src, int64_t s0, int64_t s1) {
    stretchdsp::StretchSpec spec;
    spec.percent = percent_;
    return stretchdsp::apply(src, s0, s1, spec, kFftSizes[fftSizeIdx_]);
}
