BLITZ: THE LEAGUE II - native PC recompilation
==============================================

An unofficial native Windows and Linux port of Blitz: The League II (Xbox 360),
made by static recompilation with the ReXGlue SDK. No emulator. This download
contains none of the game's data (models, textures, audio, video): you need
your own copy of the game.

What you need
  - Your own Blitz: The League II disc for Xbox 360 (the USA / Europe release),
    dumped to a disc image (.iso). Other releases won't work: the program only
    matches that exact game executable.
  - Windows 10 or 11, 64-bit, and a GPU with Vulkan (Direct3D 12 also works
    but is much slower); or Linux x86-64 with glibc 2.38 and GCC 13's
    libstdc++ or newer (Ubuntu 24.04, Fedora 39, current Arch / SteamOS /
    Bazzite) and a Vulkan driver.
  - About 7 GB of free space next to the program for the unpacked game files.

First run
  1. Unzip (Windows) or untar (Linux) this folder anywhere you like - it is
     fully portable.
  2. Run blitz2.exe (Windows) or ./blitz2 (Linux). On Linux the file picker
     needs xdg-desktop-portal or zenity; without one, use --blitz.iso=PATH.
  3. Choose "Use my disc image (.iso)" and pick your dump. It is checked, then
     unpacked into a "game" folder next to the program (one time only; you can
     delete the .iso afterwards if you want).
     Already extracted the disc with another tool? Choose "Use an extracted
     game folder" and pick the folder that contains default.xex.
  4. The launcher opens: pick your settings, then START GAME.
  The very first launch shows a black screen for up to a minute while shaders
  compile. Later launches reach the title screen in about 30 seconds.

Controls
  Launcher / menu : arrows or D-pad / left stick to move, Left/Right to change,
                    Enter, A or Start to choose. Mouse works too.
  In game         : F1 or the Guide button (or LB + RB + Back) opens the menu.
                    B, Esc or F1 closes it.  F3 toggles the FPS counter.
  Xbox 360 / XInput controllers work out of the box. A wireless controller
  that went to sleep is picked up again as soon as you press a button.

Playing over a LAN or VPN (Windows)
  Turn on LAN play (launcher or F1) on both PCs and restart the game. Then use
  the game's own Xbox LIVE menus: one player hosts, the other searches and
  joins. Works on one home network or a virtual one (Radmin VPN, ZeroTier).
  Same version on both PCs. F1 > LAN records has rematches and your record.
  It is off by default, because it lets PCs on your network reach yours.
  LAN code by isothetwink (MIT), see THIRD_PARTY_NOTICES.
  New and lightly tested (two copies on one PC): please report problems.

Playing with a friend online by streaming
  The game's own Xbox Live mode is gone, but local 2-player versus can be
  shared over the internet by streaming it. The host runs the game; the
  friend sees a video stream and their controller acts as player 2.
    - Parsec (free, Windows host): host shares the desktop, the friend
      connects and gets gamepad permission.
    - Steam Remote Play Together: add blitz2.exe to Steam (Games > Add a
      Non-Steam Game), start it from Steam, then invite the friend from the
      friends list. Valve does not officially support this for non-Steam
      games, so if the invite option is missing, use Parsec.
    - Linux host: Sunshine on the host, Moonlight on the friend's PC.
  The host should press a button on their own controller first, so they are
  player 1. Expect a little input lag on the friend's side.

Settings
  Saved to blitz2.toml next to the program. Render resolution, anti-aliasing
  and the audio buffer apply at startup; changing them in the launcher
  relaunches once.
  Recommended: 2x render resolution, FXAA (extreme), 16x texture filtering.
  Keep VSync ON: the game runs at 60 fps and its speed follows the frame rate,
  so anything below 60 is slow motion (and with VSync off it doesn't advance
  at all). The menu goes up to 2x (60 fps on an RTX 4070 SUPER); 3x (about
  40 fps there) and 4x still work from the command line
  (--gpu.resolution_scale_x=3 --gpu.resolution_scale_y=3) for much faster
  GPUs.
  On a PC that can't hold 60 fps, set "Frame rate: 30 fps": the game keeps
  full speed with 30 pictures a second. "30 fps catch-up: On" (the default)
  also keeps full speed when the PC can't even draw 30, by skipping more
  pictures; movement then looks choppier. Off lets the game slow down
  instead. It is not used with LAN play.
  "Intro video: Skip" skips the opening logo video at startup.
  "Unlock all extras: On" shows every bonus mode, touchdown code, concept art
  piece and movie as unlocked. Your save keeps only what you really earned,
  so switching it Off puts everything back. Trophies, accolades and campaign
  challenges are not touched.
  "CPU waits: Smart" (the default) lets the game's idle threads sleep instead
  of spinning a whole CPU core each, as they did on the Xbox: about half the
  CPU use, which helps laptops and handhelds keep their speed. "Console"
  brings the old behaviour back.
  "Make a bug report" (launcher and in-game menu, F1) packs the newest logs and
  your settings into one file in logs\bug_reports, with your Windows user name
  hidden. Attach it to a GitHub issue.
  F12 saves a screenshot to screenshots\ as a PNG: the game's own picture at
  its render resolution, without the menus, the FPS counter or upscaling.
  To free F12: --blitz.screenshot_key=false, or RecompLauncher's row.

Save backups
  Each start copies your saves (user\) to save_backups\saves_<date>_<time>,
  unless they haven't changed since the last copy; the newest 10 are kept
  (--blitz.save_backups=N, 0 turns it off). To go back to one: close the game,
  then replace the contents of user\ with the backup folder's contents.
  Inside RecompLauncher the launcher keeps its own save backups instead.

Updates
  The launcher asks GitHub for a newer release when it opens. When there is
  one, a popup offers UPDATE NOW or LATER: Update now downloads it, checks it
  against the checksum GitHub lists, puts the new files in place and
  restarts. Your settings, saves (user\) and game files (game\) stay. The
  Updates row shows the status; Left/Right turns the check off.

Command-line options (every setting in blitz2.toml works as --section.name=value)
  --blitz.game=PATH           your disc image or extracted folder; starts the
                              game directly (what RecompLauncher passes)
  --blitz.iso=PATH            set up from this disc image without the menu
  --title.game_root=PATH      play from this extracted game folder
  --blitz.launcher=false      skip the launcher and start the game directly
  --blitz.check_updates=false no update check this time
  --blitz.skip_intro=true     skip the opening logo video
  --blitz.unlock_all=true     show every extra as unlocked (save unchanged)
  --ui.fullscreen=true|false  fullscreen or windowed
  --gpu.driver=d3d12          use Direct3D 12 instead of Vulkan (Windows only;
                              much slower in this game)
  --gpu.resolution_scale_x=2 --gpu.resolution_scale_y=2   render resolution
  --gpu.xenos.present_effect=fsr|cas|bilinear   scaling to your screen: AMD FSR 1
                              upscaling, AMD CAS sharpening, or plain (default)
  --blitz.aspect_ratio=21:9|32:9|16:9   ultrawide: widens the 3D view (the HUD
                              keeps its layout and is stretched to fit)
  --blitz.frame_mode=30|60    frame rate (default 60)
  --blitz.frame_catchup=false no catch-up in 30 fps mode
  --blitz.loading_redraw_fix=false   the game's own loading-screen redraws
  --blitz.smart_wait=false    the Xbox's busy waits (more CPU; for testing)
  --blitz.wait_spin_us=100 --blitz.wait_sleep_us=100   smart wait timing
  --blitz.save_backups=10     save backups kept (0: off)
  --blitz.bug_report          write a bug report to logs\bug_reports and quit
  --blitz.screenshot_key=false  F12 takes no screenshots
  Note: options given on the command line are saved to blitz2.toml if you
  change a setting in the menu during that run.

Everything stays in this folder
  game\       the unpacked game files (from your disc)
  user\       profiles, campaign saves, achievements
  blitz2.toml settings
  cache\      compiled shaders (safe to delete; rebuilt on first use)
  logs\       a log of each run (bug reports in logs\bug_reports)
  save_backups\ copies of user\ from the last starts
  screenshots\  pictures taken with F12
  crashes\    crash dumps, if it ever crashes
  Delete the folder and it's all gone. The launcher updates in place; to
  update by hand, copy the new blitz2.exe
  and DLLs over the old ones; keep game\, user\, save_backups\ and blitz2.toml.

Known issues
  - A rare shutdown during play has been reported and its cause is not known
    yet. If it happens, use "Make a bug report" after the next start and
    attach the file.
  - The first time a new effect appears there can be a short stutter while its
    shader compiles (cached afterwards).
  - Linux has been tested under WSL2 only; reports from real Linux / Steam Deck
    hardware are welcome.

Credits and licenses
  AI-assisted: the code was written by Claude (Anthropic's AI, via Claude
  Code), directed and play-tested by nacholuver1.
  ReXGlue SDK (https://github.com/rexglue/rexglue-sdk), based on Xenia
  (https://xenia.jp). Options menu design adapted from darkuni's MIT-licensed
  recomp menus (https://github.com/darkuni/outrun-arcade-recomp). See the
  licenses folder. Blitz: The League II is a trademark of its owners; this
  project is not affiliated with or endorsed by them.
