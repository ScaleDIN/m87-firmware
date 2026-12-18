/*
 * ota_core - USB OTA updater compatible with the stock M87 firmware and its vendor tool.
 *
 * Portable C99, no chip dependencies: all flash/USB/reboot access goes through ota_hal_t, so the
 * same code runs on the keyboard and in the host-side test harness (firmware/host/).
 *
 * Protocol (see FIRMWARE_NOTES.md): HID report id 5, 64-byte reports  [5][cmd][len][0][payload...]
 *   cmd 1            -> reply [5,1,8,0, version u32, crc u32 of the running image]
 *   cmd 2 sub 1      start
 *   cmd 2 len 20*n   n x {idx u16, 16 data bytes, crc16 (Modbus) over idx+data}
 *   cmd 2 sub 2      end: last idx u16, (-last) u16  -> result [5,2,3,0,6,0xFF,status]
 *
 * Bank rule (same as stock): images live at 0x00000 and 0x40000. We ONLY ever erase/program the
 * bank we are NOT running from. The new image is written with its boot flag (byte 0x20, 'K' of
 * "KNLT") blanked to 0xFF, verified (every write read back, whole-image CRC), and only then
 * flagged; the old bank's flag byte is cleared last. An interrupted or bad update leaves the
 * running firmware as the only bootable one.
 */
#ifndef OTA_CORE_H
#define OTA_CORE_H

#include <stdint.h>

#define OTA_REPORT_ID      0x05u
#define OTA_REPORT_LEN     64u          /* incl. report id */
#define OTA_BANK_SIZE      0x40000u
#define OTA_SECTOR_SIZE    0x1000u
#define OTA_SELFTEST_OFF   0x3F000u     /* last sector of the inactive bank: boot-time write test */
#define OTA_MAX_IMAGE      OTA_SELFTEST_OFF
#define OTA_FLAG_OFF       0x20u        /* "KNLT" magic; byte 0 ('K') is the boot flag */

/* version-reply flag bits (ORed into the version word we report) */
#define OTA_VER_FLAG_SELFTEST_FAILED 0x80000000u

/* result status codes (byte 6 of the result report) */
enum {
    OTA_OK = 0,
    OTA_ERR_BLOCK_CRC = 1,
    OTA_ERR_SEQUENCE = 2,
    OTA_ERR_RANGE = 3,
    OTA_ERR_PROGRAM = 4,
    OTA_ERR_ERASE = 5,
    OTA_ERR_END_INDEX = 6,
    OTA_ERR_IMAGE = 7,
    OTA_ERR_IMAGE_CRC = 8,
    OTA_ERR_COMMIT = 9,
    OTA_ERR_NOT_STARTED = 10,
    OTA_ERR_BANK = 11,
    OTA_ERR_GUARD = 12,
};

typedef struct {
    uint32_t (*running_base)(void);                               /* 0 or 0x40000 */
    void (*read)(uint32_t addr, uint8_t *buf, uint32_t len);
    int (*erase_sector)(uint32_t addr);                          /* 4 KB aligned; 0 = ok */
    int (*program)(uint32_t addr, const uint8_t *buf, uint32_t len); /* within one 256 B page; 0 = ok */
    void (*unlock)(void);                                         /* best effort, may be NULL */
    void (*send_report)(const uint8_t rep[OTA_REPORT_LEN]);
    void (*request_reboot)(uint32_t delay_ms);
} ota_hal_t;

void     ota_init(const ota_hal_t *hal);
int      ota_selftest(void);                        /* 0 = can erase+program+verify the inactive bank */
void     ota_handle_report(const uint8_t *rep, uint32_t len);
uint32_t ota_running_crc(void);
uint16_t ota_crc16_modbus(const uint8_t *p, uint32_t n);
uint32_t ota_telink_crc32_update(uint32_t crc, const uint8_t *p, uint32_t n);  /* start 0xFFFFFFFF */

#endif
