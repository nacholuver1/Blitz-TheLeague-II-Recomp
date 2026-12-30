# 30 fps catch-up (blitz.frame_catchup, on by default since 2026-12-30, user's decision)

Trigger: player report 246394 (i3-1115G4, UHD Graphics, 30 fps mode, "a little slow"). 30 mode
runs two game steps per drawn frame, so below 30 pictures a second the game slows down.

## Pass marks (written 2026-12-30, before any run)

Attract demo, in-play seconds only (game mode 22), from the "blitz speed" log lines.

| Run | Catch-up | Pass |
|---|---|---|
| 20 +-4 ms injected GPU delay | on | median at least 57 game steps/s, never above 61 |
| 20 +-4 ms injected GPU delay | off | the comparison (earlier build: about 36 steps/s, 11 samples) |
| no delay, and 12 ms delay | on | 59-61 steps/s, 29-31 pictures/s |
| CPU limit (4 cores + SMT, boost off) | on | steps/s not more than 5% below the same run with it off |

Then the user's own look at a match, a kickoff and the in-game scenes. With LAN play on, catch-up
does nothing.

Not covered: the stop record can't be triggered on demand. `--blitz.frame_diag=true` logs one
call chain through the same walk, which checks the walk itself.

## Run 1 (2026-12-30, 20 +-4 ms delay, off then on): inconclusive

Each run ended 5-7 s after play began (the demo loads slowly under the delay), and with catch-up
off the game still held 60 steps/s and 30 pictures/s in play, so the delay did not create the
condition under test. No verdict on catch-up. Seen working: speed lines, the stack walk (8 frames
logged), no stops. Next: 40 +-4 ms delay and 300 s per run; pass marks unchanged.

## Run 2 (2026-12-30, 40 +-4 ms delay, 300 s each, off then on): pass mark not measured

Neither run reached play (game mode 22): under this delay loading advances about one step per drawn
frame and outlasted the run. Outside the pass mark, in game mode 3 (before the demo match) the speed
lines showed about 20 pictures/s in both runs, with about 40 game steps/s off and about 60 on.
Logs: work\log_catchup40_off.txt, log_catchup40_on.txt. A run that reaches play needs about 8
minutes at this delay, or a delay switched on after loading.

## Run 3 (2026-12-30, 40 +-4 ms delay, 510 s each): both runs froze during loading

In both (catch-up off and on) the frame task stopped being called about 45 s into loading (game
mode 17; off 16:08:22, on 16:16:27) and never resumed; the GPU kept presenting 20 swaps/s and the
sound went silent. So the pass mark is still not measured. It happens with catch-up off; whether
the build before this change does it too is not tested, and nobody saw the screen. Logs:
work\log_catchup40b_off.txt, log_catchup40b_on.txt. Next: thread stacks from a frozen run.
Possible link, unproven: report 159199 (stuck on the load screen).

## Freeze capture (2026-12-30, 40 ms delay, catch-up off, other work running on the PC)

Froze again in game mode 17 (third of three runs long enough to reach that point). All threads near
idle (top 2.8% of a core), so not a busy spin. One snapshot (work\freeze_stacks.txt): the main thread
is in the game step, waiting for its jobs (sub_82636DA8 -> sub_827493B0); a job worker is in the
graphics wait under present (sub_824B33A0 -> sub_824A9D58 -> sub_827493B0). None of the catch-up
pacing code is on a waiting stack. Cause not known. Next cheap split: the same run with
--blitz.smart_wait=false (smart wait hooks both waits).

## Opus review of the freeze (2026-12-30, read-only): correction

"Froze" above is too strong: the runs had stalled and had not finished when they were closed. The
20 ms runs show 53-64 s gaps of the same kind and recovered (also the 2026-11-28 build). Likely
cause, not yet proven: the loading-screen pump sub_82202B70 draws when >= 30,000 us have built up,
but stamps its time (0x82974688) before drawing, so the draw's own wait counts toward the next one.
With frames of 30 ms or more it draws on every call. Next: count pump calls and draws during a
stall, then refresh the stamp after a draw (flag from sub_823D7B80) and see whether loading ends.

## Pump run (2026-12-30, 40 ms delay, catch-up off, blitz.pump_diag): cause confirmed

In the stall every pump call drew (533 of 533 in 33 s). After restamping (from 16:40:28) there were
about 14,000 calls with 51 draws in 6 s, and the match started at 16:40:43. Gameplay followed for
the rest of the run (log work\log_pump40.txt). One run; the fix is not yet a shipped option, has no
Codex review, and Blitz 1 is not checked.

## Loading redraw fix (blitz.loading_redraw_fix, on by default)

Restamps after a loading-screen draw of 20 ms or more and adds the skipped time back to the
animation before the next draw. Blitz 1 has no such timed routine (Opus, 2026-12-30: its likely
counterpart redraws every 1000 calls). Not yet run in this form. Limits, written before the runs
(same build, frame_diag on, catch-up off, fix false then true):
- 40 +-4 ms delay: fix off shows 5 s windows with draws/calls >= 0.95; fix on shows none,
  restamps/draws >= 0.95, and loading (first mode 17 to first mode 22) under 45 s.
- 20 +-4 ms delay: loading clearly shorter with the fix on.
- No delay: restamps near 0, loading time within 5%.

## Combined run (limits written 2026-12-30 before it): 40 +-4 ms, fix on, catch-up on, one run

Pass: loading (first mode 17 to first mode 22) under 45 s; restamps/draws >= 0.95; in play median
at least 57 game steps/s and never sustained above 61. Comparisons are earlier builds (stalled
loads; 30 steps/s and 15 pictures/s in the pump run), so this is a proof of concept.

Result (16:50 build, other work running on the PC): loading 29.8 s (pass); 412 in-play seconds, median
59.8 steps/s and 15.5 pictures/s, 5th percentile 53.8, 38 seconds above 61 but never two in a row
(pass); no stops. Restamps/draws 147/208 = 0.71 (FAIL against 0.95; the cause of the unstamped
draws is assumed to be draws under 20 ms, not checked). Calls 25,965 for 208 draws. User's view of
the run: looked normal speed.

Sideline faces (user, by eye): black smudges in the test copy (1x, 30 mode) both with slowdown + catch-up
and with neither, so neither causes it. Normal in the user's play copy (60 mode, 2x, FSR, FXAA).
Open: 30 mode or the 1x default settings.
Still smudged in the same test copy in 60 mode, so 30 mode is not the cause either. Likely the basic
1x settings (not proven; 2x not tried in the test copy). Not pursued.

## Weak-processor run (written before it)

Limit tightened from 4 cores to 2 cores + SMT (mask 0xF), boost off, to match the reporter's shape
(2 cores, 4 threads). 30 mode, no delay, catch-up off then on. Pass: median in-play steps/s with it on
not more than 5% below off.
Result: off 35.8 steps/s and 18 pictures/s (median, 160 s in play); on 60.0 and 29 (165 s). Pass.
Boost restored (2). Unexpected: pictures/s rose too, cause not checked; one run each, off first, and
whether other work was running on the PC is not recorded. Repeat in reverse order before relying on it.
Reversed pair (on, then off), other programs using about 4 cores before it: on 60.0 steps/s and 30
pictures/s (p5 58.8), off 59.2 and 29.1 (p5 50.5). The first pair's large gap did NOT repeat, so no
gain under a processor limit is established. Both pairs: catch-up on was not worse (pass).

User play test (release-like settings, 30 mode, 30 +-4 ms delay, catch-up at its default): "seemed ok".
Log: 159 s in play, median 60 steps/s (p5 58.1), 20 pictures/s, no stops. Controller worked when the
user started it by double-click (not when started from the background).

1.3.1 release package (fresh copy, first-run setup): user tested, "It works".
1.3.1: Windows exe VT 0/70. Linux blitz2 (e52702...) flagged 1/65, Microsoft Wacatac.B!ml. Publishing held;
nothing pushed. Flagged copy: work/flagged_1.3.1/.
