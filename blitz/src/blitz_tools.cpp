// blitz - ReXGlue Recompiled Project
//
// Save backups, bug reports and screenshots. See blitz_tools.h.

#include "blitz_tools.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <imgui.h>

#include <rex/gpu/graphics_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/ui/ui_system.h>

#include "blitz_settings.h"
#include "blitz_ui.h"
#include "blitz_updater.h"

#ifdef _WIN32
#include <Windows.h>
#endif

namespace fs = std::filesystem;

namespace blitz {
namespace {

constexpr const char* kBackupPrefix = "saves_";
constexpr int kReportLogs = 3;  // newest log files in a bug report

std::string Utf8(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

// "20261129_141502", local time.
std::string Stamp() {
  const std::time_t now = std::time(nullptr);
  std::tm t{};
#ifdef _WIN32
  localtime_s(&t, &now);
#else
  localtime_r(&now, &t);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &t);
  return buf;
}

// A name in `dir` that doesn't exist yet: base, base_2, base_3...
fs::path FreeName(const fs::path& dir, const std::string& base, const std::string& ext = {}) {
  std::error_code ec;
  fs::path p = dir / (base + ext);
  for (int i = 2; fs::exists(p, ec) || fs::exists(fs::path(p).concat(".tmp"), ec); i++) {
    p = dir / (base + "_" + std::to_string(i) + ext);
  }
  return p;
}

bool ReadFile(const fs::path& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return !f.bad();
}

bool WriteFile(const fs::path& path, std::string_view data) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(data.data(), std::streamsize(data.size()));
  return bool(f);
}

// Every regular file under `root`, as sorted relative paths. `ok` is false when the walk failed
// part way (the list is then incomplete).
std::vector<fs::path> FilesUnder(const fs::path& root, bool* ok = nullptr) {
  std::vector<fs::path> files;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_regular_file(ec) || ec) continue;
    fs::path rel = fs::relative(it->path(), root, ec);
    if (!ec) files.push_back(std::move(rel));
  }
  if (ok) *ok = !ec;
  std::sort(files.begin(), files.end());
  return files;
}

// True only when both trees were read completely and hold the same files and bytes.
bool SameTree(const fs::path& a, const fs::path& b) {
  bool ok_a = false, ok_b = false;
  const std::vector<fs::path> fa = FilesUnder(a, &ok_a), fb = FilesUnder(b, &ok_b);
  if (!ok_a || !ok_b || fa != fb) return false;
  std::string da, db;
  for (const fs::path& rel : fa) {
    if (!ReadFile(a / rel, da) || !ReadFile(b / rel, db) || da != db) return false;
  }
  return true;
}

// Finished backups in `dir`, oldest first (the names sort by date).
std::vector<fs::path> Backups(const fs::path& dir) {
  std::vector<fs::path> out;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = Utf8(it->path().filename());
    if (!it->is_directory(ec) || name.rfind(kBackupPrefix, 0) != 0) continue;
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
      fs::remove_all(it->path(), ec);  // left by a start that was killed mid-copy
      continue;
    }
    out.push_back(it->path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool CopyMasked(const fs::path& from, const fs::path& to) {
  std::string text;
  return ReadFile(from, text) && WriteFile(to, MaskUserNames(text));
}

// Runs a program (no shell) and waits; true when it returned 0.
bool Run(const std::vector<std::string>& argv) { return updater::RunCommand(argv); }

// ------------------------------------------------------------------ screenshots
// "Screenshot saved" in the bottom-left corner for 2 s. Drawn over the game, never captured.
class ScreenshotNote final : public rex::ui::DialogBase {
 public:
  explicit ScreenshotNote(std::string text)
      : text_(std::move(text)), until_(std::chrono::steady_clock::now() + std::chrono::seconds(2)) {}

  bool Draw(ImGuiIO& io) override {
    if (std::chrono::steady_clock::now() >= until_) return false;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float scale = std::max(1.0f, io.DisplaySize.y / 720.0f);
    const float size = ImGui::GetFontSize() * scale, pad = 8.0f * scale;
    ImFont* font = ImGui::GetFont();
    const ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text_.c_str());
    const ImVec2 p0(20.0f * scale, io.DisplaySize.y - 20.0f * scale - text.y - 2 * pad);
    const ImVec2 p1(p0.x + text.x + 2 * pad, p0.y + text.y + 2 * pad);
    dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 180), 4.0f * scale);
    dl->AddText(font, size, ImVec2(p0.x + pad, p0.y + pad), IM_COL32(255, 255, 255, 255),
                text_.c_str());
    return true;
  }

 private:
  std::string text_;
  std::chrono::steady_clock::time_point until_;
};

// Saves the newest frame as a PNG. Returns its path, or empty with the reason in `error`.
fs::path SaveScreenshot(rex::gpu::IGraphicsSystem& graphics, std::string& error) {
  u32 width = 0, height = 0;
  std::vector<u8> rgba;
  // the 16384 cap keeps width * 4 inside SDL's int pitch
  if (!graphics.CaptureFrame(width, height, rgba) || width == 0 || height == 0 ||
      width > 16384 || height > 16384 || rgba.size() < size_t(width) * height * 4) {
    error = "no picture to save yet";
    return {};
  }
  const fs::path config = REX_PATHS().config_file.Get();
  const fs::path dir = config.parent_path() / "screenshots";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const fs::path file = FreeName(dir, config.stem().string() + "_" + Stamp(), ".png");
  SDL_Surface* surface = SDL_CreateSurfaceFrom(int(width), int(height), SDL_PIXELFORMAT_RGBA32,
                                               rgba.data(), int(width * 4));
  const bool saved = surface && SDL_SavePNG(surface, Utf8(file).c_str());  // SDL takes UTF-8
  if (!saved) error = SDL_GetError();
  if (surface) SDL_DestroySurface(surface);
  if (!saved) {
    fs::remove(file, ec);
    return {};
  }
  return file;
}

std::atomic<bool> g_shot_running{false};
std::thread g_shot_thread;

}  // namespace

// Hides the player's account name in paths: C:\Users\<name>, /home/<name>, /Users/<name>.
std::string MaskUserNames(const std::string& text) {
  static const std::regex kHome(R"(((?:[A-Za-z]:)?[\\/](?:[Uu]sers|home)[\\/]+)([^\\/\s"'<>|:]+))");
  return std::regex_replace(text, kHome, "$1<user>");
}

void BackupSaves() {
  const int keep = Settings().save_backups.Get();
  if (keep <= 0) return;
  if (const char* rl = std::getenv("RECOMPLAUNCHER"); rl && std::string_view(rl) == "1") {
    REXLOG_INFO("blitz: save backups left to RecompLauncher");
    return;
  }
  const fs::path user = REX_PATHS().user_root.Get();
  std::error_code ec;
  if (!fs::is_directory(user, ec) || FilesUnder(user).empty()) return;
  const fs::path dir = user.parent_path() / "save_backups";
  fs::create_directories(dir, ec);
  if (ec) {
    REXLOG_WARN("blitz: could not create save_backups ({}); no backup this time", ec.message());
    return;
  }
  std::vector<fs::path> old = Backups(dir);
  if (!old.empty() && SameTree(user, old.back())) {
    REXLOG_INFO("blitz: saves unchanged since backup {}", Utf8(old.back().filename()));
    return;
  }
  const fs::path dest = FreeName(dir, kBackupPrefix + Stamp());
  const fs::path tmp = fs::path(dest).concat(".tmp");
  fs::copy(user, tmp, fs::copy_options::recursive, ec);
  if (!ec) fs::rename(tmp, dest, ec);
  if (ec) {
    REXLOG_WARN("blitz: save backup failed ({}); the game starts anyway", ec.message());
    fs::remove_all(tmp, ec);
    return;
  }
  old.push_back(dest);
  while (old.size() > size_t(keep)) {
    fs::remove_all(old.front(), ec);
    old.erase(old.begin());
  }
  REXLOG_INFO("blitz: saves backed up to save_backups/{} ({} kept)", Utf8(dest.filename()), old.size());
}

fs::path MakeBugReport(std::string& error) {
  std::error_code ec;
  const fs::path config = REX_PATHS().config_file.Get();
  const fs::path root = config.parent_path();
  const fs::path logs = root / "logs";
  const fs::path out_dir = logs / "bug_reports";
  fs::create_directories(out_dir, ec);
  if (ec) {
    error = "could not create logs/bug_reports";
    return {};
  }
  const std::string base = config.stem().string() + "_bugreport_" + Stamp();
  const fs::path staging = FreeName(out_dir, "." + base);
  fs::create_directories(staging, ec);
  if (ec) {
    error = "could not create a folder in logs/bug_reports";
    return {};
  }

  // newest log files first (the current session's is still being written: that's fine)
  std::vector<fs::directory_entry> log_files;
  for (fs::directory_iterator it(logs, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->is_regular_file(ec) && it->path().extension() == ".log") log_files.push_back(*it);
  }
  std::sort(log_files.begin(), log_files.end(), [](const auto& a, const auto& b) {
    std::error_code e1, e2;
    return a.last_write_time(e1) > b.last_write_time(e2);
  });
  int copied = 0;
  for (const auto& f : log_files) {
    if (copied == kReportLogs) break;
    if (CopyMasked(f.path(), staging / f.path().filename())) copied++;
  }
  if (fs::is_regular_file(config, ec)) CopyMasked(config, staging / config.filename());

  std::ostringstream about;
  about << "Bug report from " << config.stem().string() << " " << updater::Version() << ", made " << Stamp()
        << ".\nNewest " << copied << " log file(s) and the settings file; user names in paths are"
        << " replaced by <user>.\nCrash dumps (crashes folder) are not included: they hold game memory.\n";
  WriteFile(staging / "about.txt", about.str());

#ifdef _WIN32
  wchar_t sys[MAX_PATH];
  const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
  const fs::path report = FreeName(out_dir, base, ".zip");
  const bool packed = n > 0 && n < MAX_PATH &&
                      Run({Utf8(fs::path(sys) / "tar.exe"), "-a", "-c", "-f", Utf8(report), "-C",
                           Utf8(staging), "."});
#else
  const fs::path report = FreeName(out_dir, base, ".tar.gz");
  const bool packed = Run({"tar", "-czf", report.string(), "-C", staging.string(), "."});
#endif
  if (packed && fs::is_regular_file(report, ec)) {
    fs::remove_all(staging, ec);
    REXLOG_INFO("blitz: bug report written: logs/bug_reports/{}", Utf8(report.filename()));
    return report;
  }
  // no tar: leave the files as a plain folder
  fs::remove(report, ec);
  const fs::path folder = FreeName(out_dir, base);
  fs::rename(staging, folder, ec);
  if (ec) {
    error = "could not write the bug report";
    fs::remove_all(staging, ec);
    return {};
  }
  REXLOG_INFO("blitz: bug report written as a folder: logs/bug_reports/{}", Utf8(folder.filename()));
  return folder;
}

void StartScreenshotKey(rex::gpu::IGraphicsSystem& graphics, rex::ui::IUISystem& ui) {
  if (!Settings().screenshot_key.Get() || g_shot_running.exchange(true)) return;
  g_shot_thread = std::thread([&graphics, &ui] {
    bool was_down = true;  // a key held at start is not a press
    while (g_shot_running.load()) {
      const bool down = ui::ScreenshotKeyDown();
      if (down && !was_down) {
        std::string error;
        const fs::path file = SaveScreenshot(graphics, error);
        std::string note;
        if (file.empty()) {
          REXLOG_WARN("blitz: screenshot failed: {}", error);
          note = "Screenshot failed: " + error;
        } else {
          REXLOG_INFO("blitz: screenshot saved: screenshots/{}", Utf8(file.filename()));
          note = "Screenshot saved: screenshots/" + Utf8(file.filename());
        }
        ui.PostTask([&ui, note = std::move(note)]() mutable {
          ui.AddDialog(std::make_unique<ScreenshotNote>(std::move(note)));
        });
      }
      was_down = down;
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
  });
}

void StopScreenshotKey() {
  if (!g_shot_running.exchange(false)) return;
  if (g_shot_thread.joinable()) g_shot_thread.join();
}

}  // namespace blitz
