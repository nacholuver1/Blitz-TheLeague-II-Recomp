<p align="center">
  <img src="docs/banner.png" alt="Blitz: The League II Recompiled" width="520">
</p>

# Blitz: The League II — native PC recompilation

<a href="https://github.com/nacholuver1/Blitz-TheLeague-II-Recomp/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/nacholuver1/Blitz-TheLeague-II-Recomp/total?style=flat-square&label=downloads"></a> <a href="https://github.com/nacholuver1/Blitz-TheLeague-II-Recomp/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/nacholuver1/Blitz-TheLeague-II-Recomp?style=flat-square&label=release"></a> <img alt="Windows x64" src="https://img.shields.io/badge/Windows_x64-0078D6?style=flat-square"> <img alt="Linux x64" src="https://img.shields.io/badge/Linux_x64-333333?style=flat-square&logo=linux&logoColor=white"> <a href="LICENSE"><img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-blue?style=flat-square"></a>

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a> <a href="https://buymeacoffee.com/nacholuver1"><img alt="Buy me a coffee" src="https://img.shields.io/badge/Buy_me_a_coffee-FFDD00?style=for-the-badge&logo=buymeacoffee&logoColor=black" height="48"></a> <a href="https://recompendium.com/en/recomp/blitz-the-league-ii/"><img alt="Recompendium status" src="https://recompendium.com/insignias/recomp/blitz-the-league-ii.svg"></a> <a href="https://quiverlauncher.com/apps/blitz-the-league-ii-blitz-the-league-ii-pc"><img alt="Available on Quiver Launcher" src="https://quiverlauncher.com/badges/available-on-quiver.png" height="48"></a> <a href="https://playported.com/ports/3440-blitz-the-league-ii/"><img alt="Listed on PlayPorted" src="https://playported.com/badge.svg" height="24"></a>

An unofficial native Windows and Linux port of **Blitz: The League II** (Xbox 360, 2008), made
by *static recompilation* with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk).
The game's PowerPC code is translated to C++ ahead of time and compiled into a normal x64
program (`blitz2.exe` on Windows, `blitz2` on Linux). No emulator runs at play time; the SDK
provides the Xbox 360 kernel, GPU (Vulkan / Direct3D 12), audio and input layers.

Companion to [Blitz-TheLeague-Recomp](https://github.com/nacholuver1/Blitz-TheLeague-Recomp)
(the first game); most of what that project worked out carried over.

**This repository contains no game data.** No disc image, no game files, and none of the
C++ that the recompiler generates from the game's executable. To play, you need your own
copy of the game.

> **AI-assisted project.** The code, build scripts, debugging and documentation in this
> repository were written by [Claude](https://claude.com/claude-code) (Anthropic's AI, via
> Claude Code), directed and play-tested by [nacholuver1](https://github.com/nacholuver1).
> Every commit carries a `Co-Authored-By: Claude` trailer. Treat it like any community
> project: read the code, and report problems in Issues.

## Playing

1. Download the latest release from [Releases](../../releases): the `-win64.zip` for Windows or
   the `-linux-x64.tar.gz` for Linux. Extract it anywhere (it's portable).
2. Dump your own **Blitz: The League II** disc (USA / Europe release) to an `.iso`.
3. Run `blitz2.exe` (Windows) or `./blitz2` (Linux), choose **Use my disc image (.iso)** and
   pick your dump. It checks the game executable, then unpacks the disc into a `game` folder
   next to the program (about 6.7 GB, one time).
4. The launcher opens: pick settings, then **START GAME**.

Runs at full speed (60 fps) at 2x render resolution (2560x1440) with FXAA and 16x texture
filtering on an RTX 4070 SUPER. Keep **VSync on**: game speed follows the frame rate, and the
game needs the vertical blank to advance.

The player README ([release/README.txt](release/README.txt)) covers controls, settings and
command-line flags (`--blitz.game=` (a disc image or extracted folder, started without the launcher menu), `--blitz.iso=`, `--title.game_root=`, `--blitz.launcher=false`, `--blitz.check_updates=false`,
`--blitz.skip_intro=true`, `--ui.fullscreen=`, `--gpu.driver=`, and any `--section.name=value`
from `blitz2.toml`).

Everything (game files, saves, settings, shader cache, logs) lives in the program's folder.

### LAN and VPN play (Windows)

Turn on **LAN play** (launcher or F1, then restart the game) on both PCs. The game's own
**Xbox LIVE** menus then find games hosted by other copies on the same network, or the same
virtual LAN such as Radmin VPN or ZeroTier. No Microsoft service is used. One player hosts a
session, the other searches for the same match type and joins. **F1 > LAN records** (in game)
shows your record, rematch invites, match history and the host's bonus mode.

It is off by default: while it is on, other PCs on your network can reach this one. Both players
need the same version. Windows may ask to let the game through the firewall. If the host does not
show up, set `lan_address` (this PC) and `lan_peers` (the other PC) under `[blitz]` in
`blitz2.toml`; discovery uses UDP port 14340.

The LAN code comes from [isothetwink's fork](https://github.com/isothetwink/Online-Blitz-TheLeague-II-Recomp).

### Online by streaming

To play over the internet without a VPN, stream local 2-player versus: the host runs the game and the friend joins with
[Parsec](https://parsec.app/) (Windows host), Steam Remote Play Together (add `blitz2.exe` as a
non-Steam game; not officially supported by Valve for those) or
[Sunshine](https://github.com/LizardByte/Sunshine) + Moonlight (Linux host). The friend's
controller becomes player 2. Press a button on the host's controller first so the host is player 1.

## Building from source

Requirements (Windows x64):

- Visual Studio 2022 Build Tools (C++ workload, Windows SDK 10.0.26100)
- LLVM / Clang ≥ 20 (built with Clang 23) at `C:\Program Files\LLVM`
- Vulkan SDK (built with 1.4.363) at `C:\VulkanSDK\1.4.363.0`
- CMake ≥ 3.25 and Ninja (both come with the Build Tools)
- Python 3 (only for the helper scripts in `tools/`)
- Your own dump of the game

Different install paths: set `BLITZ_VCVARS` (path to `vcvars64.bat`), `LLVM_DIR` and
`VULKAN_SDK` before running the scripts.

```bat
git clone --recursive https://github.com/nacholuver1/Blitz-TheLeague-II-Recomp.git
cd Blitz-TheLeague-II-Recomp

rem 1. ReXGlue SDK v0.11.0 (submodule) + this project's patches, then build and install it
git -C deps/rexglue-sdk apply ../../patches/rexglue-dcbz-128.patch ../../patches/rexglue-audio-diag.patch ../../patches/rexglue-vsync-relaxed.patch ../../patches/rexglue-ffx-present.patch ../../patches/rexglue-vsync-guest-pacing.patch ../../patches/rexglue-first-press-user0.patch ../../patches/rexglue-audio-starve-snapshot.patch ../../patches/rexglue-gpu-pacing.patch ../../patches/rexglue-no-watermark.patch ../../patches/rexglue-frame-capture.patch
tools\build_sdk.bat

rem 2. Put your extracted disc in game\ (must contain default.xex), e.g.
python tools\extract_xiso.py "path\to\your.iso" game

rem 3. Build. The first build runs `rexglue codegen` (reads game\default.xex, writes the
rem    recompiled C++ to blitz\generated\), reconfigures, then compiles.
tools\build_blitz.bat release

rem 4. Player zip (blitz2.exe + DLLs + README + licenses, no game data) in dist\
powershell -ExecutionPolicy Bypass -File tools\make_release.ps1 -Version 1.0.0
```

`tools\build_blitz.bat package` builds Release and copies the program files into a local
`BlitzPC\` play folder without touching its saves or settings.

### Linux (x86-64)

Tested on Ubuntu 24.04 (under WSL2). Build on the oldest distro you want to support: the
binary needs that glibc (2.38+) and libstdc++ (GCC 13+) or newer.

```bash
git clone --recursive https://github.com/nacholuver1/Blitz-TheLeague-II-Recomp.git
cd Blitz-TheLeague-II-Recomp
sudo bash tools/linux_deps.sh          # cmake, ninja, clang-20 (apt.llvm.org), SDL/GTK/audio dev packages
source ~/vulkan/<version>/setup-env.sh # Vulkan SDK 1.4.313+ from https://vulkan.lunarg.com/sdk/home#linux
tools/build_linux.sh sdk               # applies patches/, builds and installs the SDK
python3 tools/extract_xiso.py /path/to/your.iso game
tools/build_linux.sh release           # codegen + build: blitz/out/build/linux-amd64/Release/blitz2
tools/make_release_linux.sh 1.0.0 --no-build   # dist/BlitzTheLeagueII-1.0.0-linux-x64.tar.gz
```

With 8 GB of RAM or less, limit parallel jobs (`export CMAKE_BUILD_PARALLEL_LEVEL=6`).

### Game version

The setup screen only accepts the exact `default.xex` this project was made against (title
`4D5707E8`, SHA-256 in [blitz/src/blitz_setup.cpp](blitz/src/blitz_setup.cpp)). Another
release of the game needs its own addresses in the manifest and hooks, and a new hash.

## How it works (and what it took)

| Where | What |
|---|---|
| [tools/port_addresses.py](tools/port_addresses.py) | Finds functions from Blitz 1 in Blitz 2 by instruction pattern (whole functions from `.pdata`, with branch targets and address immediates masked). Ported the CRT `setjmp`/`longjmp`, the XAPI fiber functions, the engine's recursive-lock wrapper and `XUserCheckPrivilege` in minutes instead of re-deriving them. |
| [blitz/blitz2_manifest.toml](blitz/blitz2_manifest.toml) | Codegen manifest: `setjmp`/`longjmp`, XAPI fibers mapped to SDK host-fiber shims, and **console-exact vector math** — with the SDK's fast `vmaddfp`/estimates, player faces and arms shot out into long spikes in close-ups. |
| [blitz/src/main.cpp](blitz/src/main.cpp) | **Vulkan by default** — on Direct3D 12 the game ran at ~10 fps in play (the same was reported for Xenia: [#1628](https://github.com/xenia-project/game-compatibility/issues/1628), [#332](https://github.com/xenia-canary/game-compatibility/issues/332)). **Resolve readback `some`** — `full` (Blitz 1's setting) stalled the CPU on every resolve and held the game at 30 fps, i.e. slow motion; `none` left motion-blur ghost trails; `fast` (the default until 1.2.6) read every resolve back and dipped into the 30s–40s at 2x, while `some` reads back only uncached resolves and holds 59–60 fps with the same picture. **Adaptive VSync** (relaxed FIFO, SDK patch `patches/rexglue-vsync-relaxed.patch`) — strict VSync turned a frame just over 16.7 ms into 30 fps, i.e. half speed. **Faster heavy scenes** — `execute_unclipped_draw_vs_on_cpu` on (Xenia's default) and `clear_memory_page_state` off: full-field kickoffs at 2x went from ~50 to ~60 fps. Synchronous shader compilation, game-folder discovery. |
| [blitz/src/blitz_hooks.cpp](blitz/src/blitz_hooks.cpp) | Offline user-created content (`XUserCheckPrivilege` grants privilege 247 for campaign create-a-team saves). Optional intro skip: detours CRI Sofdec's `mwPlyStartFname` so the boot movie can't open, and the game moves straight on. Optional **unlock all extras**: the profile keeps 353 item slots (state 3/0 = unlocked) read through `sub_8241D510`; with the setting on, callers that only read a slot get a shadow copy marked unlocked for bonus modes, touchdown codes, concept art and movies, while the earn/buy/save paths keep the real slot, so the save is never changed (research: [docs/unlocks_research.md](docs/unlocks_research.md)). Blitz 1's boot-deadlock fix isn't needed — Blitz 2 ships the corrected lock release. |
| [blitz/src/blitz_setup.cpp](blitz/src/blitz_setup.cpp) | First-run setup: XDVDFS disc-image unpacker, XEX title-ID / hash check, setup screen. |
| [blitz/src/blitz_menu.cpp](blitz/src/blitz_menu.cpp) | Pre-game launcher and in-game options menu (F1 / Guide / LB+RB+Back). |
| [blitz/src/blitz_look.cpp](blitz/src/blitz_look.cpp) | The menus' look, after the game's own menus (scene and colours in `blitz_palette.h`): all drawn, no game art; Impact / Bahnschrift from Windows, DejaVu / Liberation on Linux. |
| [blitz/src/blitz_updater.cpp](blitz/src/blitz_updater.cpp) | Updates from GitHub releases: the launcher checks `releases/latest`, a newer release opens an Update now / Later popup, the package must match GitHub's SHA-256 digest, files are swapped with `.old` backups (rolled back on failure; `*.toml`, `game`, `user`, `cache`, `logs` never touched) and the new version restarts. WinHTTP + `tar.exe` on Windows, `curl` + `tar` on Linux. The version is `project(VERSION)` in `blitz/CMakeLists.txt`; `BLITZ_UPDATE_URL` points it at a test server. |
| [patches/](patches/) | SDK patches shared with Blitz 1: `dcbz` clears a 128-byte cache line on Xenon (the codegen cleared 32), and extra audio-stream diagnostics in the log. `rexglue-ffx-present.patch` adds AMD FidelityFX FSR 1 / CAS upscaling to the presenter (ported from Xenia) and a presentation shape setting for ultrawide. `rexglue-vsync-relaxed` / `rexglue-vsync-guest-pacing` add relaxed VSync and keep guest vblanks at the refresh rate with VSync off; `rexglue-first-press-user0` makes the first pad pressed player 1; `rexglue-audio-starve-snapshot` logs audio-starve diagnostics; `rexglue-gpu-pacing` adds GPU frame-pacing diagnostics (pacing log, test-only swap delay), the opt-in late-frame vblank hold (`gpu.xenos.late_frame_vblank`) and Vulkan command buffer / shared memory work. `rexglue-frame-capture` reads the game's frame back for the F12 screenshot key (ported from Xenia, BSD 3-Clause). Apply them in the order listed above (as `tools/build_linux.sh` does). |
| [tools/](tools/) | Build scripts (Windows and Linux), release packers, ISO extractor, XEX header dump, and debugging helpers. |

## Known issues

- LAN play is new and lightly tested: two copies on one PC found each other, joined and started
  a match. Two separate PCs, VPNs, full matches, records and rematches have not been tested yet;
  please report problems. Linux builds don't have it.
- 3x / 4x render resolution is GPU-bound (about 40 / 28 fps on an RTX 4070 SUPER), and the
  game slows down below 60 fps. 2x (1440p) holds ~60 fps, including full-field kickoffs, so
  the menus stop at 2x; 3x and 4x remain available from the command line.
- The first launch shows a black screen for up to a minute while shaders compile; later
  launches reach the title screen in about 30 seconds.
- Direct3D 12 (`--gpu.driver=d3d12`) works but runs at ~10 fps in play.
- Linux: builds and runs (tested under WSL2 with software rendering); not yet play-tested on
  real Linux hardware with a GPU driver.

## Credits

- Written with [Claude Code](https://claude.com/claude-code) (Anthropic); project direction
  and play-testing by nacholuver1.
- LAN play (discovery, sessions, records, rematch and ping) by
  [isothetwink](https://github.com/isothetwink/Online-Blitz-TheLeague-II-Recomp) (MIT).
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) by Tom Clay, built on [Xenia](https://xenia.jp).
- Menu layout adapted from [darkuni's outrun-arcade-recomp](https://github.com/darkuni/outrun-arcade-recomp) (MIT).
- Xenia testers' compatibility reports for this game pointed at the Direct3D 12 slowdown and
  the importance of VSync.
- Play-testing on handhelds by [audiowylde2345](https://github.com/audiowylde2345) (ROG Ally X)
  and [marsjoint](https://github.com/marsjoint) (Steam Deck): their FPS reports, logs and the
  Xenia VSync tip led to the 30 fps mode, and they tested it on real hardware
  ([issue #1](https://github.com/nacholuver1/Blitz-TheLeague-II-Recomp/issues/1)).
- See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Legal

This project's own code is MIT licensed ([LICENSE](LICENSE)). Blitz: The League II and its
code, assets and trademarks belong to their owners; this project is not affiliated with or
endorsed by them. The repository contains none of the game's files; the release `blitz2.exe`
contains code recompiled from the game's executable and loads all game data (models,
textures, audio, video) from your own disc. Use it only with a copy of the game you own.
