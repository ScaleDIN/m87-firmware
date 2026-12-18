/* fontpack_host.h - the font pack area (internal flash 0xB0000-0xDFFFF) for the host simulators: NOR behaviour
 * (erase to 0xFF, program clears bits), the same range guard as hal_b91.c, every write outside it counted. Included
 * once per simulator DLL. */
#ifndef FONTPACK_HOST_H
#define FONTPACK_HOST_H
#include <stdint.h>
#include <string.h>
#include "../src/font_pack.h"

static uint8_t fp_area[FONT_PACK_SIZE];
static int fp_violations, fp_erases, fp_programs;
static uint8_t fp_last_rep[64];
static int fp_sent;

static int fp_in(uint32_t a, uint32_t n) { return n && a >= FONT_PACK_BASE && a < FONT_PACK_BASE + FONT_PACK_SIZE && n <= FONT_PACK_BASE + FONT_PACK_SIZE - a; }
static void fp_read(uint32_t a, uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) b[i] = fp_in(a + i, 1) ? fp_area[a + i - FONT_PACK_BASE] : 0xFF;
}
static int fp_erase(uint32_t a)
{
    if (!fp_in(a, 0x1000) || (a & 0xFFFu)) { fp_violations++; return -1; }
    memset(fp_area + (a - FONT_PACK_BASE), 0xFF, 0x1000);
    fp_erases++;
    return 0;
}
static int fp_program(uint32_t a, const uint8_t *b, uint32_t n)
{
    if (!fp_in(a, n) || (a & 0xFFu) + n > 0x100u) { fp_violations++; return -1; }
    for (uint32_t i = 0; i < n; i++) fp_area[a - FONT_PACK_BASE + i] &= b[i];
    fp_programs++;
    return 0;
}
static void fp_send(const uint8_t rep[64]) { memcpy(fp_last_rep, rep, 64); fp_sent++; }
static const kb_cfg_hal_t fp_hal = {fp_read, fp_erase, fp_program, fp_send};

/* bin: lcd_font_pack.bin as installed (0 = blank area); xip_ok 0 = the memory map shows other flash */
static int fp_load(const uint8_t *bin, uint32_t len, int xip_ok)
{
    static uint8_t other[FONT_PACK_SIZE];
    memset(fp_area, 0xFF, sizeof fp_area);
    if (bin) memcpy(fp_area, bin, len < sizeof fp_area ? len : sizeof fp_area);
    memset(other, 0x5A, sizeof other);
    fp_violations = fp_erases = fp_programs = 0;
    {
        const uint8_t *x[2] = {other, xip_ok ? fp_area : other};   /* a wrong candidate first, as on the keyboard */
        return font_pack_init(&fp_hal, x, 2);
    }
}
#endif
