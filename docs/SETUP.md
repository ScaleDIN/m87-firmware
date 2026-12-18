# Build environment (Windows)

Everything third-party lives in `third_party/` (git-ignored). Nothing is installed system-wide.

## What's needed and where it came from
| item | source | file / version | SHA-256 |
|---|---|---|---|
| Telink platform SDK | `git clone --depth 1 https://github.com/telink-semi/tl_platform_sdk` → `third_party/tl_platform_sdk` | V4.1.0, commit `e88822226e4702910204e8599f44053065b68432` | (git) |
| B91 compiler **TL32 ELF MCULIB V5F GCC 7.4** (what the SDK release notes require for B91) | Telink, `https://doc.telink-semi.cn/tools/vsc/windows/toolchains/V323f_Windows.tar.xz` (the URL the Telink VS Code extension uses; server is very slow) | 207,969,244 bytes; includes its own Cygwin runtime | `0ace3d42925b395a0d60cc52371d40d1a1f03e0e18aacaa701d5e005d6e55607` |
| same compiler, upstream | Andes, `https://github.com/andestech/Andes-Development-Kit/releases/download/ast-v3_2_3-release-windows/nds32le-elf-mculib-v5f.txz` | 85,439,812 bytes; needs a Cygwin runtime | `2b8743ebfb968c44926097992991adf97d7502a9bb3b0045866b519aac25eb40` |
| `make.exe` (native Windows) | `https://doc.telink-semi.cn/tools/vsc/windows/make.zip` | 154,432 bytes | `88215a96fc28d0baa36d5bf91d2bd30cee002308045f2e37e7bc800ab0fa2d3a` |
| CMake ≥ 3.19 | already on this PC (WinLibs, 4.4.4) | | |
| Cygwin (only needed with the Andes copy) | `https://cygwin.com/setup-x86_64.exe`, signed by Jon Turney (Cygwin) | 1,604,240 bytes | `9d31ffc08b14eaaf5ddf15799a934f6bc1be3d87ed986736cb1980c508ed9502` |

**The Telink and Andes compilers are byte-identical**: `riscv32-elf-gcc-7.4.0.exe`, `as`, `ld.bfd` and `cc1` have the
same SHA-256. Telink only adds a bundled Cygwin and helper scripts. Either one works; the build script uses Telink's.

## Layout
```
third_party/
  tl_platform_sdk/                        SDK (git clone)
  toolchains/telink_v323f/                V323f_Windows.tar.xz unpacked (cygwin/ + toolchains/nds32le-elf-mculib-v5f/)
  toolchains/andes_v323_v5f/              Andes archive unpacked (spare)
  toolchains/telink_make/make.exe
  cygwin/                                 minimal Cygwin (spare; Telink's package has its own)
  build/B91/                              CMake build output
  downloads/                              original archives
```

## Gotchas found while setting up
- **Symlinks:** the archives contain Unix symlinks that Windows tar can't create. Unpack with a script that turns file
  links into copies (what we did). Don't run Telink's `createLinks.bat`: it runs `killd.exe` and opens mintty windows.
  The build doesn't need the missing aliases because the SDK always links with `-fuse-ld=bfd`.
- **Cygwin runtime:** the compiler needs `cygwin1.dll` (Telink's package has it in `cygwin/bin`).
- **Old CMake:** the bundled Cygwin contains CMake 3.13, which is too old; call CMake ≥ 3.19 by full path.
- **Spaces in the path** (a user folder like "First Last") break the makefiles; the build uses the 8.3 short path.
- **Compiler self-tests:** pass `-DCMAKE_C_COMPILER_FORCED=1 -DCMAKE_CXX_COMPILER_FORCED=1`.
- **No CRC trailer:** this SDK version's post-build step only prints the SDK version. It doesn't append the
  Telink CRC that the OTA updater requires. `tools/build_b91.sh` appends it with `m87flash.py fixcrc --append`.

## Build
```
tools/build_b91.sh USB_Demo        # in Git Bash, from the repo root
```
Result: `third_party/build/B91/USB_Demo_crc.bin` (12,180 bytes). It's a valid Telink image (magic, size, CRC), and
`m87flash.py check` **correctly refuses it** for flashing: an SDK demo has no OTA updater, so flashing it would cut
off the way back to stock (RECOVERY.md). Only our own firmware, with the OTA server and the `M87-OTA-SAFE-v1`
marker, passes that check.
