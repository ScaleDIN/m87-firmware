#!/usr/bin/env bash
# Build the host simulator DLLs (ota_core tests, kb_core/kb_scan tests) (needs a native gcc, e.g. WinLibs/MinGW on Windows).
set -euo pipefail
cd "$(dirname "$0")"
out=ota_sim.dll
[ "$(uname -s)" = "Linux" ] && out=ota_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Werror -shared -o "$out" sim_hal.c ../src/ota_core.c ../src/dump.c
echo "built firmware/host/$out"
kout=kb_sim.dll
[ "$(uname -s)" = "Linux" ] && kout=kb_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared -o "$kout" kb_sim.c ../src/kb_core.c ../src/kb_cfg.c ../src/kb_scan.c ../src/keymap.c ../src/lcd_screen.c ../src/rtc.c ../src/rgb_core.c ../src/rgb_layout.c ../src/rgb_preset.c ../src/via.c
echo "built firmware/host/$kout"
lout=lcd_sim.dll
[ "$(uname -s)" = "Linux" ] && lout=lcd_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared -o "$lout" lcd_sim.c ../src/lcd_core.c ../src/lcd_anim.c ../src/lcd_status.c ../src/lcd_font.c ../src/font_pack.c ../src/lcd_screen.c
echo "built firmware/host/$lout"
sout=status_sim.dll
[ "$(uname -s)" = "Linux" ] && sout=status_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared -o "$sout" status_preview.c ../src/lcd_status.c ../src/lcd_font.c ../src/font_pack.c ../src/lcd_screen.c -lm
echo "built firmware/host/$sout"
rout=rf24_sim.dll
[ "$(uname -s)" = "Linux" ] && rout=rf24_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared -DRF24_TUNNEL=1 -Irf24_stub -I../src/ble -I../src -o "$rout" ../src/ble/rf24.c
echo "built firmware/host/$rout"
fout=via_frame_sim.dll
[ "$(uname -s)" = "Linux" ] && fout=via_frame_sim.so
gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared -o "$fout" ../src/via_frame.c
echo "built firmware/host/$fout"

# the built-in effects drawn as scenes (rgb_core.c) against the renderer from before (ref/): test_rgb_scene.py
for v in new ref; do
  src=../src/rgb_core.c; [ $v = ref ] && src=ref/rgb_core_builtin_ref.c
  out=rgb_eq_$v.dll; [ "$(uname -s)" = "Linux" ] && out=rgb_eq_$v.so
  def=""; [ $v = ref ] && def=-DEQ_REF
  gcc -std=c99 -O2 -Wall -Wextra -Wshadow -Werror -shared $def -I../src -o "$out" rgb_eq.c "$src" ../src/rgb_layout.c
  echo "built firmware/host/$out"
done
