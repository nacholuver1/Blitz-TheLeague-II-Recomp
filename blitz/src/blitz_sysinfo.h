// blitz - ReXGlue Recompiled Project
//
// Logs the version, the player's PC (OS, CPU, RAM, GPU, display, audio format, drive
// type) and the options in effect, for bug reports. No user or device names.

#pragma once

namespace blitz {

// At the start of every log: version, PC and settings. Call after the app has
// initialised (the GPU settings are registered by then).
void LogSystemInfo();

// Right before the game starts: the game folder's drive, and the settings again
// if the setup screen or the launcher changed any.
void LogLaunchInfo();

}  // namespace blitz
