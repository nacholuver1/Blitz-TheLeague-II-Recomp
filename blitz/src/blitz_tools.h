// blitz - ReXGlue Recompiled Project
//
// Player tools that live outside the game code:
//  - save backups: at each start the saves folder (app.user_root) is copied to
//    save_backups\saves_<date>_<time> next to it, the newest blitz.save_backups kept;
//  - bug reports: the newest logs and the settings file, user names hidden, packed into
//    logs\bug_reports\<name>_bugreport_<date>_<time>.zip (.tar.gz on Linux) for a GitHub issue;
//  - screenshots: F12 saves the game's own picture (its render resolution, no menus, FPS
//    counter or upscaling) as screenshots\<name>_<date>_<time>.png.

#pragma once

#include <filesystem>
#include <string>

namespace rex::gpu {
class IGraphicsSystem;
}
namespace rex::ui {
class IUISystem;
}

namespace blitz {

// Hides the player's account name in any paths in `text`.
std::string MaskUserNames(const std::string& text);

// Copies the saves before the game starts. Skipped when blitz.save_backups is 0, when there
// is nothing to back up, when the newest backup already matches, and inside RecompLauncher
// (it keeps its own ten backups of the same folder).
void BackupSaves();

// Writes a bug report. Returns its path, or an empty path with the reason in `error`.
std::filesystem::path MakeBugReport(std::string& error);

// Watches F12 while the game runs (blitz.screenshot_key). Both systems must outlive
// StopScreenshotKey.
void StartScreenshotKey(rex::gpu::IGraphicsSystem& graphics, rex::ui::IUISystem& ui);
void StopScreenshotKey();

}  // namespace blitz
