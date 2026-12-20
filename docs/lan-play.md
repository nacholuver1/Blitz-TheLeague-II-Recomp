# LAN play (since 1.3.0)

The game's own Xbox LIVE calls are answered on the local network (`blitz/src/blitz_lan.cpp`,
records in `blitz_lan_records.cpp`). Windows only. `blitz.lan_play` is off by default; off leaves
the console's behaviour untouched. From
[isothetwink's fork](https://github.com/isothetwink/Online-Blitz-TheLeague-II-Recomp) v1.3.0 (MIT),
without its save editor and cheats, with robustness fixes on top.

Ports used (UDP): 14340 discovery (`lan_discovery_port`, +1..8 on loopback for more copies on one
PC), 1000..1007 the game's own traffic.

## Tested for 1.3.0
- LAN off and on: attract demo at 60 fps; off opens no socket beyond the game's own.
- Two copies on one PC: search, join, session start, game traffic without errors.

Not yet tested: a match played to the final whistle (records, rematch), two separate PCs, VPN.

## Testing two copies on one PC
Start the game twice from separate folders (separate `[app] root`). The controller drives the window
in front. Each copy gets its own LAN id and records file.
