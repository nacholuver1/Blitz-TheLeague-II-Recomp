// blitz - ReXGlue Recompiled Project
//
// How fast one core of this PC's processor is. Blitz II's game thread and its job
// workers need fast cores, so the thread count says little: a 28-thread server chip
// ran the game in slow motion. The clock the registry reports is the base clock,
// which says nothing about turbo or work per clock, so this times a short piece of
// work instead. No SDK dependency, so it also builds on its own for calibration.

#pragma once

namespace blitz {

// Rounds of the test loop per microsecond on one core, best of several short
// slices (about 0.1 s in all).
double MeasureCpuRounds();

// The same as a score where the reference PC (Ryzen 7 5700X, 4.6 GHz boost) is
// 100. Measured once per process.
double CpuSpeedScore();

}  // namespace blitz
