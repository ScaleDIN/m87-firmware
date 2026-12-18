#!/usr/bin/env bash
# Build a Telink tl_platform_sdk B91 target and append the Telink CRC trailer.
# Usage (Git Bash, from the repo root):  tools/build_b91.sh [TARGET]      (default: USB_Demo)
# Setup and pinned downloads: docs/SETUP.md. Output: third_party/build/B91/<TARGET>_crc.bin
set -euo pipefail
TARGET="${1:-USB_Demo}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# makefiles break on the space in the user path: use the 8.3 short form
SHORT="$(cygpath -m "$(cygpath -d "$ROOT")")"
TT="$SHORT/third_party/toolchains/telink_v323f"
TC="$TT/toolchains/nds32le-elf-mculib-v5f"
MAKE_EXE="$SHORT/third_party/toolchains/telink_make/make.exe"
CMAKE="${CMAKE:-$(command -v cmake)}"     # needs >= 3.19; the bundled Cygwin one (3.13) is too old
BUILD="$SHORT/third_party/build/B91"

[ -x "$(cygpath -u "$TC")/bin/riscv32-elf-gcc.exe" ] || { echo "toolchain missing: see docs/SETUP.md"; exit 1; }
"$CMAKE" --version | head -1
export PATH="$(cygpath -u "$TT")/cygwin/bin:$(cygpath -u "$TC")/bin:$PATH"

if [ ! -f "$(cygpath -u "$BUILD")/Makefile" ]; then
  "$CMAKE" -S "$SHORT/third_party/tl_platform_sdk" -B "$BUILD" -G "Unix Makefiles" \
    -DCMAKE_MAKE_PROGRAM="$MAKE_EXE" -DPROJECT_NAME=TL_PLATFORM_SDK_B91 \
    -DTOOLCHAIN_NAME="TL32 ELF MCULIB V5F GCC7.4" -DTOOLCHAIN_PATH="$TC" \
    -DCMAKE_C_COMPILER_FORCED:STRING=1 -DCMAKE_CXX_COMPILER_FORCED:STRING=1
fi
"$CMAKE" --build "$BUILD" --target "$TARGET" -j 8

# the SDK's post-build step doesn't add the CRC trailer the OTA updater requires
python -I "$ROOT/flasher/m87flash.py" fixcrc "$ROOT/third_party/build/B91/$TARGET.bin" \
  "$ROOT/third_party/build/B91/${TARGET}_crc.bin" --append
python -I "$ROOT/flasher/m87flash.py" check "$ROOT/third_party/build/B91/${TARGET}_crc.bin" || true
