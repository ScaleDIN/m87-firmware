# M87 stock Fn shortcuts

From the M87's printed shortcut sheet (supplied by the user, 2026-11-26). These are the "reset all" defaults of our
firmware's Fn layer (`firmware/host/gen_keymap.py`). The code column is what the stock firmware stores for each
function ([../re/fn_combos.md](../re/fn_combos.md), current-QMK codes); media keys use the QMK media codes.
"Active" = does something in our firmware v0.4.

## Light controls
| Fn + | function | code | active |
|---|---|---|---|
| Backspace | backlight on / off | 0x7820 | not yet |
| Ins | colour effect cycle | 0x7821 | not yet |
| Del | colour cycle | 0x7823 | not yet |
| Pg Up / Pg Dn | side-LED effect cycle / colour cycle | 0x7F05 / 0x7F06 | not yet |
| ↑ / ↓ | LED brightness up / down | 0x7827 / 0x7828 | not yet |
| ← / → | lighting slower / faster | 0x782A / 0x7829 | not yet |

## Media controls (Windows column; the Mac column differs for F1-F3)
| Fn + | Windows | Mac | code | active |
|---|---|---|---|---|
| F1 | My Computer | screen brightness down | 0xB3 | yes |
| F2 | browser | screen brightness up | 0xB5 | yes |
| F3 | mail | task viewer | 0xB1 | yes |
| F4 | calculator | | 0xB2 | yes |
| F5 | player | | 0xAF | yes |
| F6 | stop | | 0xAD | yes |
| F7 | previous track | previous track | 0xAC | yes |
| F8 | play / pause | play / pause | 0xAE | yes |
| F9 | next track | next track | 0xAB | yes |
| F10 | mute | mute | 0xA8 | yes |
| F11 | volume down | volume down | 0xAA | yes |
| F12 | volume up | volume up | 0xA9 | yes |
| Home / End | previous / next LCD page | same | 0x7F08 / 0x7F07 | not yet |
| Tab | Mac / Win mode | same | 0x7F09 | not yet |
| Esc | hold 3 s: reset | same | 0x7C00 | yes: settings back to these defaults |

The knob turns send Volume down / up and the knob press is Mute (base layer), as in stock. Stock sends two
volume presses per knob click; our v0.4.1 sends one by default (configurable).
