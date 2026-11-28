# Symptoms table (Blitz: The League II)

Player-words symptom | usual cause, file, function | first cheap check. Fixed rows are marked.

| Symptom | Usual cause (file, function) | First cheap check |
|---|---|---|
| **Fixed (after 1.2.7).** Game "freezes" after the in-game menu (F1 / Guide) is closed with B, Esc or "Close menu": picture still moves, controller does nothing | The menu closed itself by returning false from `Draw()`; the SDK's ImGui host drops such a dialog without telling the overlay registry, so the input block taken for `WantsExclusiveInput()` was never released and every pad read stayed neutral. Fix: `blitz/src/blitz_menu.cpp` `BlitzMenu::Draw` posts `ShowOverlay(kMenuOverlayName, false)` instead (same fix as Blitz 1, commit 2bf4cdd). | Run with `--blitz.frame_diag=true`: frames keep counting after the "freeze" means input, not a hang. Closing with F1 instead works. |
