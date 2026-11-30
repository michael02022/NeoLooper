#include "stretch_rubberband.hpp"

#include <cmath>

#include "imgui.h"

#include "rubberband_stretch_dsp.hpp"

bool StretchRubberBand::drawParams() {
    bool changed = false;
    if (ImGui::Checkbox("Finer engine (R3)", &finerEngine_)) changed = true;
    ImGui::SetItemTooltip(
        "On: R3 \"Finer\" (best quality). Off: R2 \"Faster\".");
    return changed;
}

std::vector<std::vector<float>> StretchRubberBand::render(const AudioData& src, int64_t s0,
                                                           int64_t s1) {
    return rubberbandstretchdsp::apply(
        src, s0, s1, percent_,
        finerEngine_ ? rubberbandstretchdsp::Engine::Finer : rubberbandstretchdsp::Engine::Faster);
}
