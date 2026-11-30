#include "stretch_signalsmith.hpp"

#include <cmath>

#include "imgui.h"

#include "signalsmith_stretch_dsp.hpp"

bool StretchSignalsmith::drawParams() {
    bool changed = false;
    if (ImGui::Checkbox("Cheaper preset (lower latency/quality)", &cheaper_)) changed = true;
    return changed;
}

std::vector<std::vector<float>> StretchSignalsmith::render(const AudioData& src, int64_t s0,
                                                            int64_t s1) {
    return signalsmithstretchdsp::apply(src, s0, s1, percent_, cheaper_);
}
