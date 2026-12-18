#!/usr/bin/env bash
# Build the M87 custom firmware (firmware/) and produce an OTA-ready image with the Telink CRC trailer.
# Usage (Git Bash, repo root):  tools/build_fw.sh            Output: build/fw/m87fw_ota.bin
#                               tools/build_fw.sh --ble      Bluetooth bench build (M87_BLE): build/fw_ble/m87fw_ota.bin
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SHORT="$(cygpath -m "$(cygpath -d "$ROOT")")"      # makefiles break on spaces in the user path
TT="$SHORT/third_party/toolchains/telink_v323f"
TC="$TT/toolchains/nds32le-elf-mculib-v5f"
CMAKE="${CMAKE:-$(command -v cmake)}"
BUILD="$SHORT/build/fw"; OUT="$ROOT/build/fw"; BLE=OFF
if [ "${1:-}" = "--ble" ]; then BUILD="$SHORT/build/fw_ble"; OUT="$ROOT/build/fw_ble"; BLE=ON; fi
[ -x "$(cygpath -u "$TC")/bin/riscv32-elf-gcc.exe" ] || { echo "toolchain missing: see docs/SETUP.md"; exit 1; }
export PATH="$(cygpath -u "$TT")/cygwin/bin:$(cygpath -u "$TC")/bin:$PATH"

"$CMAKE" -S "$SHORT/firmware" -B "$BUILD" -G "Unix Makefiles" \
  -DCMAKE_MAKE_PROGRAM="$SHORT/third_party/toolchains/telink_make/make.exe" \
  -DTOOLCHAIN_PATH="$TC" -DSDK="$SHORT/third_party/tl_platform_sdk" \
  -DBLE_SDK="$SHORT/third_party/tl_ble_sdk/tl_ble_sdk" -DM87_BLE=$BLE >/dev/null
"$CMAKE" --build "$BUILD" -j 8

# Windows' "python" may be the Store stub: prefer the py launcher when it is there
PY=(python); command -v py >/dev/null 2>&1 && PY=(py -3)
"${PY[@]}" -I "$ROOT/flasher/m87flash.py" fixcrc "$OUT/m87fw.bin" "$OUT/m87fw_ota.bin" --append
"${PY[@]}" -I "$ROOT/flasher/m87flash.py" check "$OUT/m87fw_ota.bin"
