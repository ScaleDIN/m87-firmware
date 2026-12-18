# M87 custom firmware (safe shell + USB keyboard) for the Telink B91 (TLSR9511).
# Flags mirror the Telink SDK's B91 targets (cmake_configs/TL_PLATFORM_SDK_B91_cmake.json).
# Build with tools/build_fw.sh (sets up the toolchain paths; see docs/SETUP.md).
cmake_minimum_required(VERSION 3.19)

if(NOT DEFINED TOOLCHAIN_PATH)
  message(FATAL_ERROR "pass -DTOOLCHAIN_PATH=<.../nds32le-elf-mculib-v5f>")
endif()
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv32)
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PATH}/bin/riscv32-elf-gcc.exe)
set(CMAKE_ASM_COMPILER ${TOOLCHAIN_PATH}/bin/riscv32-elf-gcc.exe)
set(CMAKE_OBJCOPY      ${TOOLCHAIN_PATH}/bin/riscv32-elf-objcopy.exe)
set(CMAKE_SIZE         ${TOOLCHAIN_PATH}/bin/riscv32-elf-size.exe)
set(CMAKE_C_COMPILER_FORCED TRUE)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

project(m87fw C ASM)

if(NOT DEFINED SDK)
  set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/tl_platform_sdk)
endif()
# M87_BLE (default OFF): Bluetooth build, links Telink tl_ble_sdk (docs/WIRELESS_PLAN.md)
option(M87_BLE "build with the tl_ble_sdk Bluetooth stack" OFF)
if(NOT DEFINED BLE_SDK)
  set(BLE_SDK ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/tl_ble_sdk/tl_ble_sdk)
endif()

if(M87_BLE)
  # the BLE library is built against tl_ble_sdk's copy of the B91 drivers (same code, plus ext_driver/)
  set(DRV_DIR ${BLE_SDK}/drivers/B91)
  set(LINK_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/link/m87_ble.link)
else()
  set(DRV_DIR ${SDK}/chip/B91/drivers)
  set(LINK_SCRIPT ${SDK}/chip/B91/link/flash_boot.link)
endif()
file(GLOB_RECURSE SDK_DRIVERS ${DRV_DIR}/*.c)
if(M87_BLE)
  file(GLOB BLE_EXT_DRIVERS ${DRV_DIR}/ext_driver/*.c)  # these need the BLE SDK's headers, see BLE_SOURCES
  list(FILTER SDK_DRIVERS EXCLUDE REGEX "/ext_driver/")
endif()
set(SOURCES
  src/main.c
  src/ota_core.c
  src/hal_b91.c
  src/usb_dev.c
  src/dump.c
  src/kb_core.c
  src/kb_cfg.c
  src/kb_scan.c
  src/kb_b91.c
  src/keymap.c
  src/lcd_core.c
  src/lcd_anim.c
  src/via.c
  src/via_frame.c
  src/font_pack.c
  src/lcd_b91.c
  src/lcd_status.c
  src/lcd_font.c
  src/lcd_screen.c
  src/rtc.c
  src/rtc_b91.c
  src/rgb_core.c
  src/rgb_b91.c
  src/rgb_layout.c
  src/rgb_preset.c
  ${SDK_DRIVERS}
  ${SDK}/chip/B91/boot/cstartup_flash.S
  ${SDK}/demo/vendor/common/B91/calibration/calibration.c
  ${SDK}/demo/vendor/common/B91/exception.c
  ${SDK}/demo/vendor/common/common/hal_driver/flash/hal_flash.c
)

if(M87_BLE)
  list(FILTER SOURCES EXCLUDE REGEX "/calibration/calibration\.c$")   # ble_flash.c has the same functions
endif()
add_executable(m87fw.elf ${SOURCES})
target_include_directories(m87fw.elf PRIVATE
  src
  ${DRV_DIR}
  ${SDK}/common
  ${SDK}/demo/vendor/common/B91/calibration
  ${SDK}/demo/vendor/common/common/hal_driver/flash
)
target_compile_definitions(m87fw.elf PRIVATE MCU_STARTUP_FLASH=1 MCU_CORE_B91=1)
if(M87_BLE)
  set(BLE_SOURCES src/ble/ble_kb.c src/ble/ble_att.c src/ble/ble_glue.c src/ble/ble_diag.c src/ble/ble_sleep.c src/ble/ble_batt.c src/ble/rf24.c ${BLE_SDK}/vendor/common/ble_flash.c
    ${BLE_SDK}/common/utility.c ${BLE_EXT_DRIVERS})
  target_sources(m87fw.elf PRIVATE ${BLE_SOURCES})
  target_compile_definitions(m87fw.elf PRIVATE M87_BLE=1 CHIP_TYPE=CHIP_TYPE_B91 ACL_PERIPHR_SMP_ENABLE=1)
  # only the BLE files see the BLE SDK's headers (tl_common.h, stack/, vendor/common/)
  set_source_files_properties(${BLE_SOURCES} PROPERTIES INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ble;${BLE_SDK};${BLE_SDK}/common;${BLE_SDK}/vendor/common;${BLE_SDK}/build/B91")
endif()
set(COMMON_FLAGS -mcmodel=medium -O2 -fmessage-length=0 -ffunction-sections -fdata-sections -flto -g3
                 -mext-dsp -mabi=ilp32f -fomit-frame-pointer -fno-strict-aliasing -fno-jump-tables)
if(NOT M87_BLE)
  # platform SDK ABI; the BLE library (liblt_B91.a) is built without these, so M87_BLE drops them
  list(APPEND COMMON_FLAGS -fpack-struct -fshort-enums)
else()
  list(APPEND COMMON_FLAGS -fshort-wchar)           # tl_ble_sdk's ABI (its common/types.h has a 16-bit wchar_t)
endif()
target_compile_options(m87fw.elf PRIVATE ${COMMON_FLAGS}
  $<$<COMPILE_LANGUAGE:C>:-std=c99 -Wall -Wextra>
  $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>)
# our own sources get the strict warning set
set_source_files_properties(src/main.c src/ota_core.c src/hal_b91.c src/usb_dev.c src/dump.c
  src/kb_core.c src/kb_cfg.c src/kb_scan.c src/kb_b91.c src/keymap.c src/lcd_core.c src/lcd_anim.c src/via.c src/via_frame.c src/font_pack.c src/lcd_b91.c
  src/lcd_status.c src/lcd_screen.c src/rtc.c src/rtc_b91.c src/rgb_core.c src/rgb_b91.c src/rgb_layout.c src/rgb_preset.c
  PROPERTIES COMPILE_OPTIONS "-Werror;-Wshadow")
target_link_options(m87fw.elf PRIVATE ${COMMON_FLAGS} -mcpu=d25f -nostartfiles -fuse-ld=bfd
  -Xlinker --gc-sections -T${LINK_SCRIPT} -Wl,-Map=m87fw.map)
target_link_directories(m87fw.elf PRIVATE ${SDK}/chip/B91/drivers/lib)
if(M87_BLE)
  # tl_ble_sdk's controller/host library also carries every libdriver.a object (rf, pm, plic, sys, pke...)
  target_link_directories(m87fw.elf PRIVATE ${BLE_SDK}/proj_lib)
  target_link_libraries(m87fw.elf PRIVATE lt_B91 axon_driver_lib)
else()
  target_link_libraries(m87fw.elf PRIVATE driver axon_driver_lib)
endif()

add_custom_command(TARGET m87fw.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary m87fw.elf m87fw.bin
  COMMAND ${CMAKE_SIZE} -t m87fw.elf)
