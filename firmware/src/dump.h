/*
 * dump - READ-ONLY flash readout over the OTA HID interface (report id 5). Portable C99.
 *
 * There is deliberately no write/erase command for the external flash, and internal-flash writes
 * remain possible only through ota_core's bank-safe update. The external flash is only touched when a
 * host asks (never at boot), so a problem there can't stop USB + the updater from coming up.
 *
 *   host -> [5][0x10][0][0]                                   INFO
 *   dev  -> [5][0x10][n][0][proto u8][int_mid u32][int_size u32][ext_jedec 3][ext_rems 2]
 *   host -> [5][0x11|0x12][8][0][addr u32][len u32]           READ internal (0x11) / external (0x12)
 *   dev  -> [5][cmd][n][0][addr u32][n data bytes]            n <= 56, addresses consecutive
 *           ... then [5][cmd|0x80][9][0][status u8][len u32][crc32 u32]   (zlib CRC-32 of all data)
 *   status 0 = ok, 1 = bad range, 2 = USB stall (host stopped reading), 3 = no external flash
 */
#ifndef DUMP_H
#define DUMP_H
#include <stdint.h>

#define DUMP_PROTO_VERSION 1u
#define DUMP_CMD_INFO      0x10u
#define DUMP_CMD_READ_INT  0x11u
#define DUMP_CMD_READ_EXT  0x12u
#define DUMP_CHUNK         56u
#define DUMP_MAX_LEN       0x100000u   /* per request */

enum { DUMP_OK = 0, DUMP_ERR_RANGE = 1, DUMP_ERR_STALL = 2, DUMP_ERR_NO_EXT = 3 };

typedef struct {
    void (*read_internal)(uint32_t addr, uint8_t *buf, uint32_t len);
    uint32_t internal_size;               /* bytes */
    uint32_t internal_mid;
    int  (*read_external)(uint32_t addr, uint8_t *buf, uint32_t len);   /* 0 = ok */
    uint32_t (*external_size)(void);      /* bytes, 0 = not present; may set up the SPI on first call */
    void (*external_ids)(uint8_t jedec[3], uint8_t rems[2]);
    int  (*send_wait)(const uint8_t rep[64]);   /* blocks until queued; 0 = ok, -1 = host gone */
    void (*kick)(void);                   /* watchdog feed etc. during long transfers */
} dump_hal_t;

void dump_init(const dump_hal_t *hal);
int  dump_handle_report(const uint8_t *rep, uint32_t len);   /* 1 = handled (a dump command) */
uint32_t dump_crc32_update(uint32_t crc, const uint8_t *p, uint32_t n);   /* zlib: start 0, as crc32() */

#endif
