# PCs below 30 fps: leads (Opus review, 2026-12-30; read-only, nothing run or measured)

Status: next idea to try after the catch-up tests (docs/frame-catchup.md). Check each claim in the
code before building on it.

- `sub_82629F78` builds the render targets from a table. Active layout (`0x828D1054`): two 640x720
  tiles, antialiasing word `0x828D107C` = 1 (2x). Two tiles is why the host draws about twice the
  game's draws.
- First experiment: a throwaway off-by-default hook at its entry: 1 tile, 1280x720, antialiasing 0.
  Risk: effects may depend on two tiles or 2x antialiasing.
- The table also has an unused single-tile 640x480 layout.
- `sub_82629E38` overwrites the reported video mode with 1280x720, so "report an SD video mode"
  cannot work; the size needs a hook.
- Test: `stats_log` draw counts and picture first; then A-B-B-A runs under 4x scale and under a CPU
  limit. The injected swap delay is a fixed sleep and can't show a saving.
- Crimson Skies on Android fixed wasted CPU from spinning, not low fps. Blitz 2 already has the
  matching fix (smart wait).
