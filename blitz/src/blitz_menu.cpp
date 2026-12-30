// blitz - ReXGlue Recompiled Project
//
// Options menu / launcher. See blitz_menu.h (credits darkuni's MIT-licensed menu).

#include "blitz_menu.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <array>
#include <cstdio>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include <rex/app/app.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "blitz_look.h"
#include "blitz_settings.h"
#include "blitz_tools.h"
#include "blitz_ui.h"
#include "blitz_updater.h"
#ifdef _WIN32
#include "blitz_lan_play.h"
#include "blitz_lan_records.h"

uint64_t LanXuid();  // blitz_lan.cpp: this PC's LAN player
namespace blitz::lan {
void ApplyName();          // blitz_lan.cpp: show a changed name in game
uint32_t ActiveBonus();    // blitz_lan.cpp: the bonus mode the LAN session plays now (0 none)
const char* BonusModeName(uint32_t mode);
}
#endif


namespace blitz {
namespace {

using namespace blitz::ui;


// ------------------------------------------------------------------ settings helpers
rex::SettingsRegistry& Reg() { return rex::GetSettingsRegistry(); }

std::string GetText(const char* name) {
  if (auto s = Reg().Find(name); s && *s) return (*s)->GetText();
  return {};
}
bool GetBool(const char* name) { return GetText(name) == "true"; }
int GetInt(const char* name) { return std::atoi(GetText(name).c_str()); }
double GetF64(const char* name) { return std::atof(GetText(name).c_str()); }
bool RestartPending(const char* name) {
  if (auto s = Reg().Find(name); s && *s) return (*s)->IsRestartPending();
  return false;
}
void Set(const char* name, const std::string& value) {
  if (auto r = Reg().SetText(name, value); !r) {
    REXLOG_WARN("blitz menu: could not set {} = {}", name, value);
  }
}
void SetBool(const char* name, bool v) { Set(name, v ? "true" : "false"); }
void SetInt(const char* name, int v) { Set(name, std::to_string(v)); }
void SetF64(const char* name, double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", v);
  Set(name, buf);
}

void Save() {
  const auto path = REX_PATHS().config_file.Get();
  if (auto r = Reg().Save(path); !r) {
    REXLOG_WARN("blitz menu: could not save settings");
  }
}

// ------------------------------------------------------------------ rows
enum Row {
  kStartGame,
  kUpdates,
  kDisplayMode,
  kRenderRes,
  kFrameRate,
  kCatchUp,
  kAntiAlias,
  kUpscaling,
  kFiltering,
  kAspect,
  kScreenShape,
  kVolume,
  kMuteUnfocused,
  kAudioBuffer,
  kFpsCounter,
  kSmartWait,
  kLauncherAtStart,
  kSkipIntro,
  kUnlockAll,
  kLanPlay, kLanRecords, kLanName, kLanBonus, kLanOverall, kLanRank, kLanOpponent, kLanRecord,
  kLanPoints, kLanLast, kLanRematch, kLanHistory, kLanResult, kLanMode, kLanBack,
  kBugReport,
  kCloseMenu,
  kQuit,
};

const std::vector<Row> kLauncherRows = {
    kStartGame, kUpdates, kDisplayMode, kRenderRes,  kFrameRate, kCatchUp, kAntiAlias, kUpscaling, kFiltering,
    kAspect,    kScreenShape, kVolume,  kMuteUnfocused, kAudioBuffer, kFpsCounter,
    kSmartWait, kLauncherAtStart, kSkipIntro, kUnlockAll, kLanPlay, kBugReport, kQuit};
const std::vector<Row> kInGameRows = {
    kDisplayMode, kRenderRes,  kFrameRate,  kCatchUp,  kAntiAlias, kUpscaling, kFiltering,
    kAspect,      kScreenShape, kVolume,     kMuteUnfocused, kAudioBuffer,  kFpsCounter,
    kSmartWait, kLauncherAtStart, kSkipIntro, kUnlockAll, kLanPlay,
    kLanRecords, kBugReport, kCloseMenu, kQuit};

constexpr const char* kRestartSettings[] = {"gpu.resolution_scale_x", "gpu.xenos.swap_post_effect",
                                            "blitz.aspect_ratio",
                                            "apu.max_queued_frames", "blitz.lan_play"};

constexpr int kMaxScale = 4;
// The menu offers only the scales that held 60 fps on an RTX 4070 SUPER (2026-11-27):
// the game's speed follows its frame rate, so a heavier scale plays in slow motion.
// Higher ones still work from blitz.toml or the command line and show as custom.
constexpr int kMenuMaxScale = 2;
const char* const kRenderLabels[] = {"1x  1280x720 (original)", "2x  2560x1440", "3x  3840x2160",
                                     "4x  5120x2880"};

const char* const kAAValues[] = {"none", "fxaa", "fxaa_extreme"};
const char* const kAALabels[] = {"Off", "FXAA", "FXAA (extreme)"};
constexpr int kAACount = 3;

// gpu.anisotropic_override: -1 game, 0 off, 1..5 = 1x..16x. "Off" is not offered:
// it can only look worse than the game's own filtering.
const int kAnisoValues[] = {-1, 2, 3, 4, 5};
const char* const kAnisoLabels[] = {"Game default", "2x", "4x", "8x", "16x"};
constexpr int kAnisoCount = 5;

const int kAudioFrames[] = {8, 16, 32, 64};
const char* const kAudioLabels[] = {"Small (8)", "Medium (16)", "Large (32)", "Max (64)"};
constexpr int kAudioCount = 4;

// gpu.xenos.present_effect: how the picture is scaled to the window.
const char* const kUpscaleValues[] = {"bilinear", "fsr", "cas"};
const char* const kUpscaleLabels[] = {"Off", "AMD FSR 1", "AMD CAS"};
constexpr int kUpscaleCount = 3;

const char* const kShapeValues[] = {"16:9", "21:9", "32:9"};
const char* const kShapeLabels[] = {"16:9 (original)", "21:9 ultrawide", "32:9 super ultrawide"};
constexpr int kShapeCount = 3;

int UpscaleIndex() {
  const std::string v = GetText("gpu.xenos.present_effect");
  for (int i = 0; i < kUpscaleCount; i++)
    if (v == kUpscaleValues[i]) return i;
  return 0;
}
int ShapeIndex() {
  const std::string v = GetText("blitz.aspect_ratio");
  for (int i = 0; i < kShapeCount; i++)
    if (v == kShapeValues[i]) return i;
  return 0;
}
int AAIndex() {
  const std::string v = GetText("gpu.xenos.swap_post_effect");
  for (int i = 0; i < kAACount; i++)
    if (v == kAAValues[i]) return i;
  return 0;
}
int AnisoIndex() {
  const int v = GetInt("gpu.anisotropic_override");
  for (int i = 0; i < kAnisoCount; i++)
    if (kAnisoValues[i] == v) return i;
  return 0;
}
int AudioIndex() {
  const int v = GetInt("apu.max_queued_frames");
  int best = 0;
  for (int i = 0; i < kAudioCount; i++)
    if (kAudioFrames[i] <= v) best = i;
  return best;
}
int ScaleIndex() { return std::clamp(GetInt("gpu.resolution_scale_x"), 1, kMaxScale) - 1; }

const char* Label(Row row) {
  switch (row) {
    case kStartGame: return "START GAME";
    case kUpdates: return "Updates";
    case kDisplayMode: return "Display mode";
    case kRenderRes: return "Render resolution";
    case kFrameRate: return "Frame rate";
    case kCatchUp: return "30 fps catch-up";
    case kAntiAlias: return "Anti-aliasing";
    case kUpscaling: return "Upscaling";
    case kScreenShape: return "Screen shape";
    case kFiltering: return "Texture filtering";
    case kAspect: return "Aspect ratio";
    case kVolume: return "Volume";
    case kMuteUnfocused: return "Mute in background";
    case kAudioBuffer: return "Audio buffer";
    case kFpsCounter: return "FPS counter";
    case kSmartWait: return "CPU waits";
    case kLauncherAtStart: return "Launcher at startup";
    case kSkipIntro: return "Intro video";
    case kUnlockAll: return "Unlock all extras";
    case kLanPlay: return "LAN play";
    case kLanRecords: return "LAN records";
    case kLanName: return "Your name";
    case kLanBonus: return "Host bonus mode";
    case kLanOverall: return "Your LAN record";
    case kLanRank: return "Leaderboard rank";
    case kLanOpponent: return "Opponent";
    case kLanRecord: return "Head-to-head record";
    case kLanPoints: return "Points for / against";
    case kLanLast: return "Last played";
    case kLanRematch: return "Rematch";
    case kLanHistory: return "Match history";
    case kLanResult: return "Result";
    case kLanMode: return "Match mode";
    case kLanBack: return "Back";
    case kBugReport: return "Make a bug report";
    case kCloseMenu: return "Close menu";
    case kQuit: return "Quit";
  }
  return "";
}

const char* Note(Row row) {
  switch (row) {
    case kUpdates: {
      static std::string note;  // outlives this frame's call
      switch (updater::GetState()) {
        case updater::State::kAvailable:
          note = "Enter: download " + updater::Latest() + " and restart. Settings, saves and the game stay.";
          break;
        case updater::State::kDownloading:
        case updater::State::kInstalling: note = "Updating: the launcher restarts when it is done."; break;
        case updater::State::kFailed: note = updater::Message() + ". Enter to try again."; break;
        default:
          note = GetBool("blitz.check_updates") ? "Checks GitHub for a newer release at startup. Enter checks now."
                                                : "Off: no update checks. Enter checks once now.";
      }
      return note.c_str();
    }
    case kStartGame: return "Start Blitz: The League II with these settings.";
    case kDisplayMode: return "Borderless fullscreen or a window.";
    case kRenderRes: return "Below 60 fps the game is in slow motion: pick the highest that holds 60.";
    case kFrameRate: return "30: full game speed on PCs that can't hold 60 (two game steps per frame).";
    case kCatchUp: return "30 fps mode on slow PCs. On: full speed, choppier. Off: slows down instead.";
    case kAntiAlias: return "FXAA smooths jagged edges.";
    case kUpscaling: return "Sharper scaling to your screen. FSR shines at 1x on a big screen.";
    case kScreenShape: return "Ultrawide widens the 3D view; the HUD is stretched to fit.";
    case kFiltering: return "Anisotropic filtering: sharper textures at an angle.";
    case kAspect: return "Keep the game's shape with bars, or stretch to the window.";
    case kVolume: return "Master volume.";
    case kMuteUnfocused: return "Silence the game when its window is in the background.";
    case kAudioBuffer: return "Bigger fixes crackles, smaller has less delay.";
    case kFpsCounter: return "Show frame rate in the corner (also F3).";
    case kSmartWait: return "Smart: idle threads sleep (less CPU, cooler laptops). Console: as the Xbox.";
    case kLauncherAtStart: return "Off starts the game directly. F1 / Esc / Guide still open this menu.";
    case kSkipIntro: return "Skip goes straight to loading instead of the opening logo video.";
    case kUnlockAll: return "Bonus modes, TD codes, concept art and movies. Your save keeps what you earned.";
    case kBugReport: return "Packs the newest logs and your settings (user names hidden) into one file for a GitHub issue.";
    case kLanPlay: return "The game's Xbox LIVE menus play other PCs on your network or VPN. Lets them connect to this PC.";
    case kLanRecords: return "Invite your last opponent to a rematch, browse match history or change LAN settings.";
    case kLanName: return "A / Enter to edit. Type, or Up/Down picks a letter.";
    case kLanBonus: return "The bonus mode of the next LAN game you host. Players who join play it too.";
    case kLanRematch: return "Available for three minutes after a session ends.";
    case kLanOverall:
    case kLanRank:
    case kLanRecord:
    case kLanPoints:
    case kLanLast: return "Saved in user/lan-records.txt after every ranked LAN match.";
    case kLanOpponent: return "Left/Right: everyone you have played on the LAN, most recent first.";
    case kLanHistory:
    case kLanResult:
    case kLanMode: return "Left/Right on Match history: up to 100 ranked results on this PC.";
    case kLanBack:
    case kCloseMenu: return "Back to the game.";
    case kQuit: return nullptr;
  }
  return nullptr;
}

std::string Value(Row row) {
  switch (row) {
    case kUpdates:
      switch (updater::GetState()) {
        case updater::State::kChecking: return "Checking...";
        case updater::State::kUpToDate:
          return std::string(GetBool("blitz.check_updates") ? "Up to date (" : "Off (up to date, ") +
                 updater::Version() + ")";
        case updater::State::kAvailable: return "Version " + updater::Latest() + " - install";
        case updater::State::kDownloading: return "Downloading " + std::to_string(updater::Progress()) + "%";
        case updater::State::kInstalling: return "Installing...";
        case updater::State::kReady: return "Restarting...";
        case updater::State::kFailed: return "Could not update - retry";
        default: return GetBool("blitz.check_updates") ? "Check at startup" : "Off";
      }
    case kDisplayMode: return GetBool("ui.fullscreen") ? "Fullscreen" : "Windowed";
    case kRenderRes:
      return std::string(kRenderLabels[ScaleIndex()]) +
             (ScaleIndex() + 1 > kMenuMaxScale ? " (custom)" : "");
    case kFrameRate: return GetText("blitz.frame_mode") == "30" ? "30 fps" : "60 fps (original)";
    case kCatchUp: return GetBool("blitz.frame_catchup") ? "On" : "Off";
    case kAntiAlias: return kAALabels[AAIndex()];
    case kUpscaling: return kUpscaleLabels[UpscaleIndex()];
    case kScreenShape: return kShapeLabels[ShapeIndex()];
    case kFiltering: return kAnisoLabels[AnisoIndex()];
    case kAspect: return GetBool("gpu.xenos.present_letterbox") ? "Keep shape" : "Stretch";
    case kVolume:
      return std::to_string(static_cast<int>(std::lround(GetF64("apu.gain") * 100.0))) + "%";
    case kMuteUnfocused: return GetBool("apu.mute_unfocused") ? "On" : "Off";
    case kAudioBuffer: return kAudioLabels[AudioIndex()];
    case kFpsCounter: return GetBool("blitz.show_fps") ? "On" : "Off";
    case kSmartWait: return GetBool("blitz.smart_wait") ? "Smart" : "Console";
    case kLauncherAtStart: return GetBool("blitz.launcher") ? "On" : "Off";
    case kSkipIntro: return GetBool("blitz.skip_intro") ? "Skip" : "Play";
    case kUnlockAll: return GetBool("blitz.unlock_all") ? "On" : "Off";
    case kLanPlay: return GetBool("blitz.lan_play") ? "On" : "Off";
    default: return {};
  }
}

bool IsOptionRow(Row row) {
  return row != kLanRecords && row != kLanBack && row != kStartGame && row != kBugReport && row != kCloseMenu && row != kQuit;
}

// Setting that decides the "applies after restart" marker for a row.
const char* RestartSetting(Row row) {
  switch (row) {
    case kRenderRes: return "gpu.resolution_scale_x";
    case kAntiAlias: return "gpu.xenos.swap_post_effect";
    case kScreenShape: return "blitz.aspect_ratio";
    case kAudioBuffer: return "apu.max_queued_frames";
    case kLanPlay: return "blitz.lan_play";
    default: return nullptr;
  }
}

template <typename T>
int Wrap(int i, int dir, T count) {
  return (i + dir + static_cast<int>(count)) % static_cast<int>(count);
}

constexpr const char* kHint =
    "Up/Down select, Left/Right change, Enter/A choose.  * = after restart";

// "LAN records" is listed only while LAN play is on (no identity is made with it off).
std::vector<Row> OptionRows(bool launcher) {
  std::vector<Row> rows = launcher ? kLauncherRows : kInGameRows;
  if (!Settings().lan_play.Get()) std::erase(rows, kLanRecords);
#ifndef _WIN32
  std::erase(rows, kLanPlay);  // LAN play is not ported to Linux
  std::erase(rows, kLanRecords);
#endif
  return rows;
}

// ================================================================== menu
class BlitzMenu final : public rex::ui::IDialog {
 public:
  BlitzMenu(rex::ui::IUISystem& ui, std::atomic<LauncherChoice>* launcher)
      : ui_(ui), launcher_(launcher), rows_(OptionRows(launcher != nullptr)) {}

  bool NeedsContinuousPaint() const override { return true; }
  bool WantsExclusiveInput() const override { return true; }  // the game doesn't see the pad
  bool OnToggle() override { return false; }
  void OnShow() override {
    if (lan_page_) ShowOptions(kLanRecords);
#ifdef _WIN32
    editing_ = false;
#endif
    status_.clear();
    quit_armed_ = false;
    wait_release_ = true;  // swallow the press that opened the menu
    closing_ = false;
  }
  void OnClose() override {}

  bool Draw(ImGuiIO& io) override {
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return true;
    if (closing_) return true;  // the posted ShowOverlay(false) below removes us
    bool keep_open = true;

    // ---- input
    int move = 0, activate = 0;
    back_pressed_ = false;
    const double now = ImGui::GetTime();
    const InputState in = ReadInput();
    bool editing = false;
#ifdef _WIN32
    editing = editing_;
    if (editing_) EditName(in, now);
    else
#endif
    if (wait_release_) {
      if (!in.up && !in.down && !in.left && !in.right && !in.accept && !in.back) {
        wait_release_ = false;
      }
    } else {
      if (up_.Update(in.up, now)) move = -1;
      if (down_.Update(in.down, now)) move = 1;
      if (left_.Update(in.left, now)) activate = -1;
      if (right_.Update(in.right, now)) activate = 2;  // 2 = change only, never "choose"
      if (accept_.Update(in.accept, now, false)) activate = 1;
      back_pressed_ = back_.Update(in.back, now, false);
      if (back_pressed_ && !popup_) {
        if (lan_page_) ShowOptions(kLanRecords);
        else if (!launcher_) keep_open = false;
      }
    }
    if (move && !popup_) {
      sel_ = Wrap(sel_, move, static_cast<int>(rows_.size()));
      quit_armed_ = false;
    }

    // ---- layout
    look::EnsureFonts();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##blitz_menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float scale = std::max(0.6f, io.DisplaySize.y / 900.0f);
    Painter p{dl, look::Body() ? look::Body() : ImGui::GetFont(), 24.0f * scale};
    const float lh = p.size * 1.32f;
    const float label_w = p.TextWidth("Launcher at startup") + p.TextWidth("MMMM");
    const float value_w = p.TextWidth("< Off (up to date, 1.10.10) >  *") + p.TextWidth("MM");
    const float hint_w = p.TextWidth(kHint, 0.75f) + 60 * scale;
    const float pw = std::max(label_w + value_w, hint_w) + 60 * scale;
    const float title_h = launcher_ ? 150 * scale : 78 * scale;
    const int n = static_cast<int>(rows_.size());  // Back may have changed the page
    const float ph = title_h + (static_cast<float>(n) + 2.9f) * lh;
    const float px = (io.DisplaySize.x - pw) / 2;
    const float py = std::max(8 * scale, (io.DisplaySize.y - ph) / 2);
    const float value_x = px + 34 * scale + label_w;

    if (launcher_) {
      // Nothing is running behind the launcher yet: draw the whole scene.
      look::Backdrop(dl, io.DisplaySize, static_cast<float>(now), scale);
    } else {
      p.Rect(0, 0, io.DisplaySize.x, io.DisplaySize.y, kShade);
    }
    look::Panel(dl, ImVec2(px, py), ImVec2(px + pw, py + ph), scale);
    look::Title(dl, px + pw / 2, py + (launcher_ ? 14 : 12) * scale, scale, launcher_ ? 0.9f : 0.45f);

    // a newer release: the popup takes the input until answered
    const updater::State ust = updater::GetState();
    if (launcher_ && ust == updater::State::kAvailable && !offered_) {
      offered_ = true;
      popup_ = true;
      popup_sel_ = 0;
    }
    if (popup_) {
      if (activate == -1) popup_sel_ = 0;
      if (activate == 2) popup_sel_ = 1;
    }

    float y = py + title_h;
    for (int i = 0; i < n; i++) {
      const Row row = rows_[i];
      const float rx = px + 22 * scale, rw = pw - 44 * scale, ry = y - 4 * scale;
      if (!popup_ && !editing) {
        if (ImGui::IsMouseHoveringRect(ImVec2(rx, ry), ImVec2(rx + rw, ry + lh)) &&
            (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
          if (sel_ != i) quit_armed_ = false;
          sel_ = i;
        }
        if (RowClicked(rx, ry, rw, lh, ImGuiMouseButton_Left)) { sel_ = i; activate = 1; }
        if (RowClicked(rx, ry, rw, lh, ImGuiMouseButton_Right)) { sel_ = i; activate = -1; }
      }

      ImU32 text_col = row == kStartGame ? look::Game().accent : look::Game().dim;
      if (i == sel_) text_col = look::Selected(dl, ImVec2(rx, ry), ImVec2(rx + rw, ry + lh), scale);
      p.Text(px + 34 * scale, y, Label(row), text_col);
      if (IsOptionRow(row)) {
        std::string value = Value(row);
#ifdef _WIN32
        if (row >= kLanName && row <= kLanMode) value = LanValue(row);
#endif
        std::string v = "< " + value + " >";
        if (const char* rs = RestartSetting(row); rs && RestartPending(rs)) v += "  *";
        ImU32 vc = i == sel_ ? text_col : look::Game().text;
        if (row == kUpdates && i != sel_ && (ust == updater::State::kAvailable || ust == updater::State::kFailed))
          vc = look::Game().accent;
        dl->PushClipRect(ImVec2(value_x, ry), ImVec2(rx + rw, ry + lh), true);  // long LAN names
        p.Text(value_x, y, v.c_str(), vc);
        dl->PopClipRect();
      } else if (row == kQuit && i == sel_ && quit_armed_) {
        p.Text(value_x, y, "press again to quit", text_col);
      }
      y += lh;
      if (row == kStartGame) y += lh * 0.3f;  // gap under Start game
    }

    // ---- act
    if (popup_) {
      if (activate == 1) {
        if (popup_sel_ == 0) updater::StartInstall();
        popup_ = false;
        wait_release_ = true;
      } else if (back_pressed_) {
        popup_ = false;
        wait_release_ = true;
      }
      activate = 0;
    }
    if (editing) activate = 0;  // the name editor has the input (mouse clicks too)
    if (activate != 0) {
      const Row row = rows_[sel_];
      if (lan_page_) {
        ActLan(row, activate);
      } else if (row == kLanRecords) {
#ifdef _WIN32
        if (activate == 1) OpenLanRecords();
#endif
      } else if (row == kUpdates && activate == 1) {
        const updater::State st = updater::GetState();
        if (st == updater::State::kAvailable || (st == updater::State::kFailed && !updater::Latest().empty()))
          updater::StartInstall();
        else if (st != updater::State::kChecking && !updater::Busy())
          updater::StartCheck();
      } else if (IsOptionRow(row)) {
        Change(row, activate > 0 ? 1 : -1);
      } else if (activate == 1) {
        switch (row) {
          case kStartGame:
            if (updater::Busy()) break;  // the update may replace files the game needs
            Save();
            launcher_->store(LauncherChoice::kStart);
            keep_open = false;
            break;
          case kBugReport: {
            std::string error;
            const std::filesystem::path report = MakeBugReport(error);
            status_ = report.empty() ? "Bug report failed: " + error
                                     : "Saved logs/bug_reports/" + report.filename().string() +
                                           ": attach it to your GitHub issue.";
            break;
          }
          case kCloseMenu: keep_open = false; break;
          case kQuit:
            if (updater::GetState() == updater::State::kInstalling) break;  // let it finish
            if (quit_armed_ || launcher_) {
              if (launcher_) launcher_->store(LauncherChoice::kQuit);
              rex::app::RequestShutdown(0);
              keep_open = false;
            } else {
              quit_armed_ = true;
            }
            break;
          default: break;
        }
      }
    }
    // the update is in place: the new version starts, this one goes
    if (launcher_ && keep_open && updater::GetState() == updater::State::kReady) {
      Save();
      launcher_->store(LauncherChoice::kUpdated);
      keep_open = false;
    }

    const char* note = Note(rows_[sel_]);
    std::string bottom = !status_.empty() ? status_ : (note ? std::string(note) : std::string());
    if (bottom.empty() && rows_[sel_] == kQuit) bottom = launcher_ ? "Exit without playing." : "Exit the game.";
    if (rows_[sel_] == kStartGame && updater::Busy()) bottom = "Wait for the update to finish.";
    const ImU32 hint = look::Game().hint;
    dl->AddLine(ImVec2(px + 30 * scale, y + lh * 0.15f), ImVec2(px + pw - 30 * scale, y + lh * 0.15f),
                IM_COL32(200, 210, 215, 40), 1.0f);
    p.Text(px + 34 * scale, y + lh * 0.4f, bottom.c_str(), status_.empty() ? hint : look::Game().accent, 0.78f);
    const char* close_hint = launcher_ ? kHint : "F1 / Esc / B / Guide: close.   * = after restart";
    p.Text(px + 34 * scale, y + lh * 1.3f, close_hint, hint, 0.75f);
    const std::string ver = std::string("v") + updater::Version();
    p.Text(px + pw - 34 * scale - p.TextWidth(ver.c_str(), 0.75f), y + lh * 1.3f, ver.c_str(), hint, 0.75f);
    if (popup_) DrawPopup(dl, io, p, scale);
    ImGui::End();
    if (!keep_open && !launcher_) {
      // The in-game menu is an overlay: close it through the overlay registry, as F1 and
      // the Guide chord do. Returning false here would only drop the dialog, and the
      // registry would never lift the input block it took for WantsExclusiveInput(), so
      // the game would read a neutral pad for the rest of the session (looked like a
      // freeze after B / Esc / "Close menu"; 1.2.7 and earlier).
      closing_ = true;
      ui_.PostTask([&ui = ui_] { ui.ShowOverlay(kMenuOverlayName, false); });
      return true;
    }
    return keep_open;
  }

  // "VERSION x IS OUT": Update now / Later
  void DrawPopup(ImDrawList* dl, ImGuiIO& io, const Painter& p, float scale) {
    dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 160));
    std::string what = updater::Message();
    if (const size_t c = what.find(": "); c != std::string::npos && c < 12) what = what.substr(c + 2);
    const std::string head = "VERSION " + updater::Latest() + " IS OUT";
    const std::string line1 = std::string("You have ") + updater::Version() + (what.empty() ? "." : ".  New: " + what);
    const char* line2 = "Update now downloads it and restarts. Settings, saves and the game stay.";
    const float pw = std::max({p.TextWidth(line1.c_str(), 0.85f), p.TextWidth(line2, 0.85f), 560 * scale}) + 80 * scale;
    const float ph = 250 * scale;
    const ImVec2 p0((io.DisplaySize.x - pw) / 2, (io.DisplaySize.y - ph) / 2), p1(p0.x + pw, p0.y + ph);
    look::Panel(dl, p0, p1, scale);
    ImFont* heavy = look::Heavy() ? look::Heavy() : ImGui::GetFont();
    const float hs = 44 * scale, cx = (p0.x + p1.x) / 2;
    look::Outlined(dl, heavy, hs,
                   ImVec2(cx - heavy->CalcTextSizeA(hs, FLT_MAX, 0, head.c_str()).x / 2, p0.y + 26 * scale),
                   look::Game().accent, head.c_str(), 2.5f * scale);
    p.Text(cx - p.TextWidth(line1.c_str(), 0.85f) / 2, p0.y + 92 * scale, line1.c_str(), look::Game().text, 0.85f);
    p.Text(cx - p.TextWidth(line2, 0.85f) / 2, p0.y + 124 * scale, line2, look::Game().dim, 0.85f);
    const char* labels[2] = {"UPDATE NOW", "LATER"};
    const float bw = 210 * scale, bh = 48 * scale, gap = 40 * scale, by = p1.y - 76 * scale;
    for (int i = 0; i < 2; i++) {
      const ImVec2 a(cx - bw - gap / 2 + i * (bw + gap), by), b(a.x + bw, by + bh);
      if (ImGui::IsMouseHoveringRect(a, b) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) popup_sel_ = i;
      if (RowClicked(a.x, a.y, bw, bh, ImGuiMouseButton_Left)) {
        if (i == 0) updater::StartInstall();
        popup_ = false;
        wait_release_ = true;
      }
      ImU32 col = look::Game().dim;
      if (i == popup_sel_) col = look::Selected(dl, a, b, scale);
      else dl->AddRect(a, b, IM_COL32(200, 210, 215, 70), 0, 0, std::max(1.0f, scale));
      p.Text(a.x + (bw - p.TextWidth(labels[i])) / 2, by + (bh - p.size) / 2, labels[i], col);
    }
  }

 private:
  void Change(Row row, int dir) {
    status_.clear();
    switch (row) {
      case kDisplayMode: SetBool("ui.fullscreen", !GetBool("ui.fullscreen")); break;
      case kRenderRes: {
        const int s = Wrap(ScaleIndex(), dir, kMenuMaxScale) + 1;
        SetInt("gpu.resolution_scale_x", s);
        SetInt("gpu.resolution_scale_y", s);
        break;
      }
      case kFrameRate: Set("blitz.frame_mode", GetText("blitz.frame_mode") == "30" ? "60" : "30"); break;
      case kCatchUp: SetBool("blitz.frame_catchup", !GetBool("blitz.frame_catchup")); break;
      case kAntiAlias:
        Set("gpu.xenos.swap_post_effect", kAAValues[Wrap(AAIndex(), dir, kAACount)]);
        break;
      case kUpscaling:
        Set("gpu.xenos.present_effect", kUpscaleValues[Wrap(UpscaleIndex(), dir, kUpscaleCount)]);
        break;
      case kScreenShape:
        Set("blitz.aspect_ratio", kShapeValues[Wrap(ShapeIndex(), dir, kShapeCount)]);
        break;
      case kFiltering:
        SetInt("gpu.anisotropic_override", kAnisoValues[Wrap(AnisoIndex(), dir, kAnisoCount)]);
        break;
      case kAspect:
        SetBool("gpu.xenos.present_letterbox", !GetBool("gpu.xenos.present_letterbox"));
        break;
      case kVolume: {
        int step = static_cast<int>(std::lround(GetF64("apu.gain") * 10.0));
        step = std::clamp(step + dir, 0, 20);  // 0%..200%
        SetF64("apu.gain", step / 10.0);
        break;
      }
      case kMuteUnfocused: SetBool("apu.mute_unfocused", !GetBool("apu.mute_unfocused")); break;
      case kAudioBuffer:
        SetInt("apu.max_queued_frames", kAudioFrames[Wrap(AudioIndex(), dir, kAudioCount)]);
        break;
      case kFpsCounter: {
        const bool on = !GetBool("blitz.show_fps");
        SetBool("blitz.show_fps", on);
        ui_.ShowOverlay("debug", on);
        break;
      }
      case kSmartWait: SetBool("blitz.smart_wait", !GetBool("blitz.smart_wait")); break;
      case kLauncherAtStart: SetBool("blitz.launcher", !GetBool("blitz.launcher")); break;
      case kUpdates: {
        const bool on = !GetBool("blitz.check_updates");
        SetBool("blitz.check_updates", on);
        if (on && updater::GetState() == updater::State::kIdle) updater::StartCheck();
        break;
      }
      case kSkipIntro: SetBool("blitz.skip_intro", !GetBool("blitz.skip_intro")); break;
      case kUnlockAll: SetBool("blitz.unlock_all", !GetBool("blitz.unlock_all")); break;
      case kLanPlay: SetBool("blitz.lan_play", !GetBool("blitz.lan_play")); break;
      default: return;
    }
    if (const char* rs = RestartSetting(row); rs && RestartPending(rs)) {
      status_ = launcher_ ? "Applies when you start the game (it relaunches once)."
                          : "Applies the next time you start the game.";
    }
    Save();
  }

  // Back to the main list, with `select` highlighted when it is on it.
  void ShowOptions(int select) {
    lan_page_ = false;
    rows_ = OptionRows(launcher_ != nullptr);
    sel_ = 0;
    for (size_t i = 0; select && i < rows_.size(); ++i)
      if (rows_[i] == select) sel_ = static_cast<int>(i);
    status_.clear();
  }
  void ActLan(Row row, int activate) {
#ifdef _WIN32
    if (row == kLanBack && activate == 1) ShowOptions(kLanRecords);
    else if (row == kLanName && activate == 1) StartNameEdit();
    else if (row == kLanBonus) {
      SetInt("blitz.lan_bonus_mode", Wrap(GetInt("blitz.lan_bonus_mode"), activate < 0 ? -1 : 1, 7));
      Save();
    } else if (row == kLanRematch && activate == 1) {
      lan::ToggleRematch();
    } else if (row == kLanHistory && !history_.empty()) {
      historyIndex_ = Wrap(historyIndex_, activate < 0 ? -1 : 1, history_.size());
    } else if (row == kLanOpponent && !opponents_.empty()) {
      opponent_ = Wrap(opponent_, activate < 0 ? -1 : 1, opponents_.size());
    }
#endif
  }
#ifdef _WIN32
  void OpenLanRecords() {
    lan_page_ = true;
    opponents_ = lan_records::Opponents(LanXuid());
    history_ = lan_records::History(LanXuid());
    opponent_ = historyIndex_ = 0;
    rows_ = {kLanRematch, kLanName, kLanBonus, kLanOverall, kLanRank, kLanOpponent, kLanRecord,
             kLanPoints, kLanLast, kLanHistory, kLanResult, kLanMode, kLanBack};
    sel_ = 0;
    status_.clear();
  }
  std::string LanValue(Row row) const {
    const auto* o = opponents_.empty() ? nullptr : &opponents_[opponent_];
    auto record = [](uint32_t w, uint32_t l, uint32_t t) {
      std::string r = std::to_string(w) + "-" + std::to_string(l);
      return t ? r + "-" + std::to_string(t) : r;
    };
    switch (row) {
      case kLanBonus: {
        std::string v = lan::BonusModeName(static_cast<uint32_t>(GetInt("blitz.lan_bonus_mode")));
        if (v == "none") v = "Off";
        if (const uint32_t now = lan::ActiveBonus()) v += std::string("  (this match: ") + lan::BonusModeName(now) + ")";
        return v;
      }
      case kLanName: {
        if (editing_) {
          std::string v = name_;
          if (cursor_ < v.size()) v = v.substr(0, cursor_) + "[" + v[cursor_] + "]" + v.substr(cursor_ + 1);
          else v += "[ ]";
          return v;
        }
        const std::string set = GetText("blitz.lan_name");
        if (!set.empty()) return set;
        const std::string profile = lan_records::Name(LanXuid());
        return profile.empty() ? "Profile name" : profile + " (profile)";
      }
      case kLanOverall: {
        uint32_t w = 0, l = 0, t = 0;
        for (const auto& x : opponents_) { w += x.wins; l += x.losses; t += x.ties; }
        return opponents_.empty() ? "No ranked LAN matches yet" : record(w, l, t);
      }
      case kLanRank: {
        const auto local = LanXuid();
        const auto board = lan_records::Board(lan_records::kViewOverall);
        for (const auto& e : board)
          if (e.xuid == local)
            return "#" + std::to_string(e.rank) + " of " + std::to_string(board.size()) + "  (rating " +
                   std::to_string(e.rating) + ")";
        return "Unranked";
      }
      case kLanRematch: return lan::RematchLabel();
      case kLanHistory:
      case kLanResult:
      case kLanMode: {
        if (history_.empty()) return row == kLanHistory ? "No completed matches yet" : "-";
        const auto& match = history_[historyIndex_];
        if (row == kLanMode) return match.bonus ? lan::BonusModeName(match.bonus) : "Standard";
        if (row == kLanResult) {
          std::string result = match.result > 0 ? "Win" : match.result < 0 ? "Loss" : "Tie";
          auto name = lan_records::Name(match.opponent);
          if (name.empty()) name = "Player " + std::to_string(match.opponent & 0xFFFF);
          return result + "  " + std::to_string(match.scored) + " - " +
                 std::to_string(match.allowed) + "  vs " + name;
        }
        const std::time_t when = match.when;
        std::tm tm{};
        localtime_s(&tm, &when);
        char date[32];
        std::strftime(date, sizeof date, "%Y-%m-%d  %H:%M", &tm);
        return std::to_string(historyIndex_ + 1) + "/" + std::to_string(history_.size()) + "   " + date;
      }
      case kLanOpponent: {
        if (!o) return "None yet";
        char t[24];
        std::snprintf(t, sizeof t, "Player %04X", unsigned(o->xuid & 0xFFFF));
        return (o->name.empty() ? std::string(t) : o->name) + "  (" + std::to_string(opponent_ + 1) + "/" +
               std::to_string(opponents_.size()) + ")";
      }
      case kLanRecord: return o ? record(o->wins, o->losses, o->ties) : "-";
      case kLanPoints: return o ? std::to_string(o->pointsFor) + " - " + std::to_string(o->pointsAgainst) : "-";
      case kLanLast: {
        if (!o || !o->lastPlayed) return "-";
        const std::time_t when = static_cast<std::time_t>(o->lastPlayed);
        std::tm tm{};
        localtime_s(&tm, &when);
        char t[32];
        std::strftime(t, sizeof t, "%Y-%m-%d %H:%M", &tm);
        return t;
      }
      default: return "";
    }
  }
  std::vector<lan_records::Opponent> opponents_;
  std::string overall_, rank_;
  double next_rank_refresh_ = 0;
  int opponent_ = 0;
  std::vector<lan_records::Match> history_;
  int historyIndex_ = 0;

  // ---- name editor: keyboard typing, or a controller picking letters
  static constexpr size_t kMaxName = 15;
  static constexpr const char* kNameChars =
      " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  bool editing_ = false;
  std::string name_;
  size_t cursor_ = 0;
  std::array<bool, 256> keys_{};
  void StartNameEdit() {
    editing_ = true;
    name_ = GetText("blitz.lan_name");
    if (name_.empty()) name_ = lan_records::Name(LanXuid());
    name_ = name_.substr(0, kMaxName);
    cursor_ = name_.size();
    for (int vk = 0; vk < 256; ++vk) keys_[vk] = KeyDown(vk);  // the key that opened it is already down
    status_.clear();
  }
  void InsertChar(char c) {
    if (name_.size() >= kMaxName) return;
    name_.insert(name_.begin() + static_cast<std::ptrdiff_t>(cursor_), c);
    ++cursor_;
  }
  void EditName(const InputState& in, double now) {
    const bool front = OurWindowInFront();
    auto pressed = [&](int vk) {
      const bool down = front && KeyDown(vk);
      const bool edge = down && !keys_[vk];
      keys_[vk] = down;
      return edge;
    };
    bool save = false, cancel = false;
    const bool shift = front && KeyDown(VK_SHIFT);
    for (int vk = 'A'; vk <= 'Z'; ++vk)
      if (pressed(vk)) InsertChar(static_cast<char>(shift ? vk : vk - 'A' + 'a'));
    for (int vk = '0'; vk <= '9'; ++vk)
      if (pressed(vk)) InsertChar(static_cast<char>(vk));
    for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk)
      if (pressed(vk)) InsertChar(static_cast<char>('0' + vk - VK_NUMPAD0));
    if (pressed(VK_SPACE)) InsertChar(' ');
    if (pressed(VK_OEM_MINUS)) InsertChar(shift ? '_' : '-');
    if (pressed(VK_BACK) && cursor_ > 0) name_.erase(--cursor_, 1);
    if (pressed(VK_DELETE) && cursor_ < name_.size()) name_.erase(cursor_, 1);
    if (pressed(VK_HOME)) cursor_ = 0;
    if (pressed(VK_END)) cursor_ = name_.size();
    if (pressed(VK_RETURN)) save = true;
    if (pressed(VK_ESCAPE)) cancel = true;
    // Controller (and arrow keys). The keyboard's Space/Enter/Esc/Backspace were handled above.
    const bool kb_accept = front && (KeyDown(VK_SPACE) || KeyDown(VK_RETURN));
    const bool kb_back = front && (KeyDown(VK_ESCAPE) || KeyDown(VK_BACK));
    if (accept_.Update(in.accept && !kb_accept, now, false)) save = true;
    if (back_.Update(in.back && !kb_back, now, false)) cancel = true;
    if (left_.Update(in.left, now) && cursor_ > 0) --cursor_;
    if (right_.Update(in.right, now) && cursor_ < name_.size()) ++cursor_;
    const bool up = up_.Update(in.up, now), down = down_.Update(in.down, now);
    if ((up || down) && (cursor_ < name_.size() || name_.size() < kMaxName)) {
      if (cursor_ == name_.size()) name_.push_back(' ');
      const std::string chars = kNameChars;
      const size_t at = chars.find(name_[cursor_]);
      const int n = static_cast<int>(chars.size());
      const int i = at == std::string::npos ? 0 : static_cast<int>(at);
      name_[cursor_] = chars[static_cast<size_t>((i + (up ? 1 : n - 1)) % n)];
    }
    if (cancel) { editing_ = false; wait_release_ = true; return; }
    if (save) {
      const size_t a = name_.find_first_not_of(' ');
      const std::string name = a == std::string::npos ? "" : name_.substr(a, name_.find_last_not_of(' ') - a + 1);
      Set("blitz.lan_name", name);
      Save();
      lan::ApplyName();
      status_ = name.empty() ? "Name cleared: your profile's name is back."
                             : "Saved. Other players see it from your next match.";
      editing_ = false;
      wait_release_ = true;
    }
  }
#endif

  rex::ui::IUISystem& ui_;
  std::atomic<LauncherChoice>* launcher_;
  std::vector<Row> rows_;
  bool lan_page_ = false;
  int sel_ = 0;
  bool quit_armed_ = false;
  bool wait_release_ = true;
  bool closing_ = false;  // in-game close posted, waiting for the overlay registry
  bool back_pressed_ = false;
  bool offered_ = false;  // the update popup was shown for the release found
  bool popup_ = false;
  int popup_sel_ = 0;     // 0 Update now, 1 Later
  std::string status_;
  Repeater up_, down_, left_, right_, accept_, back_;
};

#ifdef _WIN32
// "Ping 12 ms" / rematch invite in the top right during a LAN session.
class LanPing final : public rex::ui::DialogBase {
 public:
  bool NeedsContinuousPaint() const override { return false; }
  bool Draw(ImGuiIO& io) override {
    const auto label = lan::PingLabel();
    if (label.empty()) return true;
    const float scale = std::clamp(io.DisplaySize.y / 900.f, .65f, 2.5f);
    const float size = 18 * scale, pad = 8 * scale;
    auto* font = ImGui::GetFont();
    const auto width = font->CalcTextSizeA(size, FLT_MAX, 0, label.c_str()).x;
    const float x = io.DisplaySize.x - width - 4 * pad;
    auto* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled({x, 2 * pad}, {x + width + 2 * pad, 4 * pad + size}, IM_COL32(0,0,0,170), 4 * scale);
    dl->AddText(font, size, {x + pad, 3 * pad}, IM_COL32(245,245,245,255), label.c_str());
    return true;
  }
};

#endif

// ------------------------------------------------------------------ chord watcher
std::atomic<bool> g_watch_running{false};
std::thread g_watch_thread;

}  // namespace

std::unique_ptr<rex::ui::IDialog> MakeMenu(rex::ui::IUISystem& ui) {
  return std::make_unique<BlitzMenu>(ui, nullptr);
}

std::unique_ptr<rex::ui::IDialog> MakeLauncher(rex::ui::IUISystem& ui,
                                               std::atomic<LauncherChoice>& choice) {
  return std::make_unique<BlitzMenu>(ui, &choice);
}

bool AnyRestartPending() {
  for (const char* name : kRestartSettings) {
    if (RestartPending(name)) return true;
  }
  return RestartPending("gpu.resolution_scale_y");
}

void StartMenuChordWatcher(rex::ui::IUISystem& ui) {
  if (g_watch_running.exchange(true)) return;
#ifdef _WIN32
  if (Settings().lan_play.Get())
    ui.PostTask([&ui] { ui.AddDialog(std::make_unique<LanPing>()); });
#endif
  g_watch_thread = std::thread([&ui] {
    bool was_down = false;
    while (g_watch_running.load()) {
#ifdef _WIN32
      if (Settings().lan_play.Get()) lan::PollPeer();
#endif
      const bool down = MenuChordDown();
      if (down && !was_down) {
        ui.PostTask([&ui] { ui.ToggleOverlay(kMenuOverlayName); });
      }
      was_down = down;
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
  });
}

void StopMenuChordWatcher() {
  if (!g_watch_running.exchange(false)) return;
  if (g_watch_thread.joinable()) g_watch_thread.join();
#ifdef _WIN32
  lan::Shutdown();
#endif
}

}  // namespace blitz
