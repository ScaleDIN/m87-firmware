/* M87 Bluetooth build: start-up log in the approved spare sector 0xF7000 (RECOVERY.md rule 5), so a boot that
 * hangs (watchdog -> safe mode, no screen) can be read back over USB afterwards (m87flash.py dump, read only).
 *
 * One 16-byte record per boot, appended; when the sector is full it is erased at the next boot and starts over.
 *   [0] 'B' [1] 'D' [2..3] boot number (LE)
 *   [4] flags: bit0 last reset was the watchdog, bit1 safe mode, bit2 USB power present (PE3), bit3 switch = BT
 *   [5] raw switch pins: bit0 PA7, bit1 PC1
 *   [6..15] steps: 0xFF = not reached, 0x00 = reached (one byte programmed per step, no erase needed)
 * Boot records use the first half (0xF7000-0xF77FF, 128 boots). The second half (0xF7800-0xF7FFF) holds what the
 * flash guard (ble_glue.c) refused, 16 bytes each: [0] 'G' [1] 'D' [2] event [3] 0 [4..7] start [8..11] end
 * [12..13] boot number. Both halves start over together when the boot half is full. */
#include "tl_common.h"
#include "drivers.h"

#include "ble_kb.h"

#define DIAG_REC 16u
#define DIAG_N   (0x800u / DIAG_REC)
#define GUARD_AT (M87_BLE_DIAG_ADDR + 0x800u)

static u32 g_rec;                    /* address of this boot's record, 0 = none */
static u16 g_seq;

static int in_area(u32 a, u32 n)
{
    return a >= M87_BLE_DIAG_ADDR && n <= 0x1000u && a + n <= M87_BLE_DIAG_ADDR + 0x1000u;
}

void ble_diag_boot(int wd_reset, int safe_mode, int sw_bt, int pa7, int pc1)
{
    u8 r[DIAG_REC];
    u32 i, a = 0;
    u16 seq = 0;
    int usb;

    gpio_function_en(GPIO_PE3);
    gpio_output_dis(GPIO_PE3);
    gpio_input_en(GPIO_PE3);
    delay_us(20);
    usb = gpio_get_level(GPIO_PE3) ? 1 : 0;

    for (i = 0; i < DIAG_N; i++) {
        flash_read_page(M87_BLE_DIAG_ADDR + i * DIAG_REC, DIAG_REC, r);
        if (r[0] == 0xFF && r[1] == 0xFF) { a = M87_BLE_DIAG_ADDR + i * DIAG_REC; break; }
        if (r[0] == 'B' && r[1] == 'D') seq = (u16)(r[2] | r[3] << 8);
    }
    if (!a) {                                              /* full (or foreign data): start over */
        flash_erase_sector(M87_BLE_DIAG_ADDR);
        a = M87_BLE_DIAG_ADDR;
    }
    seq++;
    g_seq = seq;
    r[0] = 'B'; r[1] = 'D'; r[2] = (u8)seq; r[3] = (u8)(seq >> 8);
    r[4] = (u8)((wd_reset ? 1 : 0) | (safe_mode ? 2 : 0) | (usb ? 4 : 0) | (sw_bt ? 8 : 0));
    r[5] = (u8)((pa7 ? 1 : 0) | (pc1 ? 2 : 0));
    if (in_area(a, 6)) {
        flash_page_program(a, 6, r);
        g_rec = a;
    }
}

void ble_diag_step(int k)
{
    u8 z = 0;
    if (!g_rec || k < 6 || k >= (int)DIAG_REC) return;
    if (in_area(g_rec + (u32)k, 1)) flash_page_program(g_rec + (u32)k, 1, &z);
}

/* the flash guard is about to refuse a write / erase: note what it was (first free slot, never erases) */
void ble_diag_guard(unsigned evt, unsigned start, unsigned end)
{
    u8 r[DIAG_REC];
    u32 i;
    for (i = 0; i < 0x800u / DIAG_REC; i++) {
        u32 a = GUARD_AT + i * DIAG_REC;
        flash_read_page(a, 2, r);
        if (r[0] != 0xFF || r[1] != 0xFF) continue;
        r[0] = 'G'; r[1] = 'D'; r[2] = (u8)evt; r[3] = 0;
        r[4] = (u8)start; r[5] = (u8)(start >> 8); r[6] = (u8)(start >> 16); r[7] = (u8)(start >> 24);
        r[8] = (u8)end; r[9] = (u8)(end >> 8); r[10] = (u8)(end >> 16); r[11] = (u8)(end >> 24);
        r[12] = (u8)g_seq; r[13] = (u8)(g_seq >> 8); r[14] = 0xFF; r[15] = 0xFF;
        if (in_area(a, DIAG_REC)) flash_page_program(a, DIAG_REC, r);
        return;
    }
}
