// BPM mode shared by Process > Pitch and Process > Stretch: the change is
// given as the tempo the sample is in (Original BPM) and the one wanted
// (Target BPM) instead of semitones / a percentage. No ImGui here (the
// input widgets are in bpm_ui.hpp), so the DSP side and core_test use it.
#pragma once

namespace bpm {

constexpr double kMin = 1.0, kMax = 999.0;

// Tempo multiplier (>1 = faster): toBpm / fromBpm.
inline double ratio(double fromBpm, double toBpm) {
    return (fromBpm > 0.0 && toBpm > 0.0) ? toBpm / fromBpm : 1.0;
}

// Stretch: the duration, as % of the original, that plays at toBpm.
inline double stretchPercent(double fromBpm, double toBpm) { return 100.0 / ratio(fromBpm, toBpm); }

} // namespace bpm
