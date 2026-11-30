#include "bpm_ui.hpp"

#include <algorithm>
#include <utility>

#include "imgui.h"

#include "bpm.hpp"

namespace bpmui {

bool drawInputs(float* fromBpm, float* toBpm) {
    bool changed = false;
    auto input = [&](const char* label, float* v, const char* tip) {
        ImGui::SetNextItemWidth(180.f);
        if (ImGui::InputFloat(label, v, 1.f, 10.f, "%.2f")) changed = true;
        *v = std::clamp(*v, (float)bpm::kMin, (float)bpm::kMax);
        ImGui::SetItemTooltip("%s", tip);
    };
    input("Original BPM", fromBpm, "The tempo the sample is in now.");
    input("Target BPM", toBpm, "The tempo you want it at.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Swap")) {
        std::swap(*fromBpm, *toBpm);
        changed = true;
    }
    return changed;
}

} // namespace bpmui
