// ImGui inputs of the BPM mode (see bpm.hpp), shared by the Pitch and
// Stretch windows.
#pragma once

namespace bpmui {

// "Original BPM" / "Target BPM" inputs plus a Swap button, clamped to
// bpm::kMin..kMax. Returns true if something changed.
bool drawInputs(float* fromBpm, float* toBpm);

} // namespace bpmui
