/* hal_b91.c - ota_core platform layer for the Telink B91 (TLSR9511) in the M87.
 *
 * Second, independent address guard: even if ota_core had a bug, this layer refuses to erase or
 * program anything except the inactive 256 KB bank, plus the single "clear old boot flag" byte
 * (writing 0x00 at running+0x20).
 */
#include "driver.h"
#include "hal_flash.h"
#include "ota_core.h"
#include "usb_dev.h"
#include "hal_b91.h"
#include "dump.h"
#include "kb_cfg.h"
#include "lcd_core.h"
#include "lcd_b91.h"

static volatile uint32_t g_reboot_at;           /* stimer tick, 0 = none */

static uint32_t b91_running_base(void)
{
    /* MSPI multi-boot offset (reg 0x140104 bits 0-2): 0 = 0 KB, 2 or 4 = 256 KB, 1 = 128 KB.
     * Anything but 0 / 256 KB is returned as-is and ota_core refuses to touch flash. */
    switch (reg_mspi_set_l & 0x07) {
    case 0:
        return 0;
    case 2:
    case 4:
        return OTA_BANK_SIZE;
    default:
        return 0x20000u;
    }
}

static int allowed(uint32_t addr, uint32_t len, const uint8_t *data)
{
    uint32_t run = b91_running_base();
    uint32_t target = run ^ OTA_BANK_SIZE;
    if ((run != 0 && run != OTA_BANK_SIZE) || len == 0 || len > OTA_BANK_SIZE) {
        return 0;
    }
    if (addr >= target && addr - target <= OTA_BANK_SIZE - len) {
        return 1;
    }
    /* the one write outside the target bank: clearing the old bank's boot flag at commit */
    return data != 0 && addr == run + OTA_FLAG_OFF && len == 1 && data[0] == 0x00;
}

static void b91_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    flash_dread(addr, len, buf);                 /* command read: never stale XIP data */
}

static int b91_erase_sector(uint32_t addr)
{
    if (!allowed(addr, OTA_SECTOR_SIZE, 0) || (addr & (OTA_SECTOR_SIZE - 1))) {
        return -1;
    }
    flash_erase_sector(addr);
    return 0;
}

static int b91_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (!allowed(addr, len, buf) || ((addr & 0xFF) + len) > 0x100) {
        return -1;
    }
    flash_page_program(addr, len, (unsigned char *)buf);
    return 0;
}

static void b91_unlock(void)
{
    /* Best effort: identify the flash and remove write protection if it supports it. Failures are
     * fine (unknown flash, already unlocked): every write is verified by read-back in ota_core.
     * NB: never hal_flash_lock() and never the SDK's platform_init(), which loops forever on an
     * unknown flash ID (that would kill USB recovery). */
    static flash_hal_user_handler_t h = {0, 0};
    if (hal_flash_init(&h) == 0) {
        (void)hal_flash_unlock();
    }
}

static void b91_send_report(const uint8_t rep[OTA_REPORT_LEN])
{
    usb_dev_send_in(rep, OTA_REPORT_LEN);
}

static void b91_request_reboot(uint32_t delay_ms)
{
    uint32_t t = stimer_get_tick() + delay_ms * SYSTEM_TIMER_TICK_1MS;
    g_reboot_at = t ? t : 1;
}

const ota_hal_t g_b91_ota_hal = {
    b91_running_base, b91_read, b91_erase_sector, b91_program, b91_unlock, b91_send_report, b91_request_reboot,
};

/* ------------------------------------------------------------------ keyboard settings (kb_cfg)
 * Third guard, independent of the OTA one: settings may only erase/program 0xE0000-0xE1FFF
 * (stock never uses it, re/flash_writes.md). Nothing else is reachable through this HAL. */
#define CFG_LO 0xE0000u
#define CFG_HI 0xE2000u

static int cfg_allowed(uint32_t addr, uint32_t len)
{
    return len && addr >= CFG_LO && addr < CFG_HI && len <= CFG_HI - addr;
}

static int cfg_erase(uint32_t addr)
{
    if (!cfg_allowed(addr, 0x1000) || (addr & 0xFFFu)) {
        return -1;
    }
    b91_unlock();
    flash_erase_sector(addr);
    return 0;
}

static int cfg_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (!cfg_allowed(addr, len) || ((addr & 0xFF) + len) > 0x100) {
        return -1;
    }
    flash_page_program(addr, len, (unsigned char *)buf);
    return 0;
}

static void cfg_send(const uint8_t rep[64])
{
    usb_dev_send_in(rep, 64);
}

static const kb_cfg_hal_t g_cfg_hal = {b91_read, cfg_erase, cfg_program, cfg_send};

const kb_cfg_hal_t *hal_b91_cfg_hal(void)
{
    return &g_cfg_hal;
}

/* ------------------------------------------------------------------ 2.4 GHz pairing record (rf24.c, Fn+R)
 * Sixth guard: the dongle pairing may only erase/program 0xE4000-0xE4FFF (one sector stock never uses,
 * re/flash_writes.md; RECOVERY.md exception approved 2026-12-09). Stock's own record at 0xFB000 is only read. */
#define PAIR_LO 0xE4000u
#define PAIR_HI 0xE5000u

static int pair_allowed(uint32_t addr, uint32_t len)
{
    return len && addr >= PAIR_LO && addr < PAIR_HI && len <= PAIR_HI - addr;
}

static int pair_erase(uint32_t addr)
{
    if (!pair_allowed(addr, 0x1000) || (addr & 0xFFFu)) {
        return -1;
    }
    b91_unlock();
    flash_erase_sector(addr);
    return 0;
}

static int pair_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (!pair_allowed(addr, len) || ((addr & 0xFF) + len) > 0x100) {
        return -1;
    }
    flash_page_program(addr, len, (unsigned char *)buf);
    return 0;
}

static const kb_cfg_hal_t g_pair_hal = {b91_read, pair_erase, pair_program, cfg_send};

const kb_cfg_hal_t *hal_b91_pair_hal(void)
{
    return &g_pair_hal;
}

/* ------------------------------------------------------------------ RGB presets (rgb_preset)
 * Fourth guard, independent of the settings one: presets may only erase/program 0xE2000-0xE3FFF (stock never uses
 * it, re/flash_writes.md; RECOVERY.md exception extended 2026-11-27). */
#define PRE_LO 0xE2000u
#define PRE_HI 0xE4000u

static int pre_allowed(uint32_t addr, uint32_t len)
{
    return len && addr >= PRE_LO && addr < PRE_HI && len <= PRE_HI - addr;
}

static int pre_erase(uint32_t addr)
{
    if (!pre_allowed(addr, 0x1000) || (addr & 0xFFFu)) {
        return -1;
    }
    b91_unlock();
    flash_erase_sector(addr);
    return 0;
}

static int pre_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (!pre_allowed(addr, len) || ((addr & 0xFF) + len) > 0x100) {
        return -1;
    }
    flash_page_program(addr, len, (unsigned char *)buf);
    return 0;
}

static const kb_cfg_hal_t g_pre_hal = {b91_read, pre_erase, pre_program, cfg_send};

const kb_cfg_hal_t *hal_b91_preset_hal(void)
{
    return &g_pre_hal;
}

/* ------------------------------------------------------------------ font pack (font_pack.c)
 * Fifth guard, independent of the others: the font pack may only erase/program 0xB0000-0xDFFFF (stock never uses
 * 0x8C000-0xF9FFF, re/flash_writes.md; RECOVERY.md exception 2026-11-27). */
#define FONT_LO 0xB0000u
#define FONT_HI 0xE0000u

static int font_allowed(uint32_t addr, uint32_t len)
{
    return len && addr >= FONT_LO && addr < FONT_HI && len <= FONT_HI - addr;
}

static int font_erase(uint32_t addr)
{
    if (!font_allowed(addr, 0x1000) || (addr & 0xFFFu)) {
        return -1;
    }
    b91_unlock();
    flash_erase_sector(addr);
    return 0;
}

static int font_program(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (!font_allowed(addr, len) || ((addr & 0xFF) + len) > 0x100) {
        return -1;
    }
    flash_page_program(addr, len, (unsigned char *)buf);
    return 0;
}

static const kb_cfg_hal_t g_font_hal = {b91_read, font_erase, font_program, cfg_send};

const kb_cfg_hal_t *hal_b91_font_hal(void)
{
    return &g_font_hal;
}

uint32_t hal_b91_running_base(void)
{
    return b91_running_base();
}

/* ------------------------------------------------------------------ read-only dump support
 * External SPI NOR on the HSPI bus shared with the LCD. All traffic goes through lcd_bus (lcd_core.c), which
 * selects the flash itself and only has read commands: 0x9F (JEDEC ID), 0x90 (REMS ID), 0x03 (read). */
static int g_ext_ready;
static uint32_t g_ext_size;

static void ext_init(void)
{
    uint8_t jedec[3], rems[2];
    if (g_ext_ready) {
        return;
    }
    g_ext_ready = 1;
    lcd_b91_bus_init();                          /* no-op when the LCD already set it up */
    lcd_bus_flash_ids(jedec, rems);
    /* JEDEC byte 2 = log2(size); accept 512 KB .. 32 MB, else treat as absent */
    if (jedec[0] != 0x00 && jedec[0] != 0xFF && jedec[2] >= 0x13 && jedec[2] <= 0x19) {
        g_ext_size = 1u << jedec[2];
    }
}

static uint32_t d_ext_size(void);

static void d_read_internal(uint32_t addr, uint8_t *buf, uint32_t len)
{
    flash_dread(addr, len, buf);
}

static int d_read_external(uint32_t addr, uint8_t *buf, uint32_t len)
{
    if (!d_ext_size() || addr >= g_ext_size || len > g_ext_size - addr) {
        return -1;
    }
    return lcd_bus_flash_read(addr, buf, len);
}

static void d_ext_ids(uint8_t jedec[3], uint8_t rems[2])
{
    ext_init();
    lcd_bus_flash_ids(jedec, rems);
}

static uint32_t d_ext_size(void)
{
    ext_init();                                  /* first use (in keyboard mode the LCD has set up the bus already) */
    return g_ext_size;
}

static int d_send_wait(const uint8_t rep[64])
{
    uint32_t start = stimer_get_tick();
    while (usb_dev_send_in(rep, 64) != 0) {       /* each attempt waits up to 50 ms */
        wd_clear();
        if (stimer_get_tick() - start > 3000u * SYSTEM_TIMER_TICK_1MS) {
            return -1;                           /* host stopped reading */
        }
    }
    return 0;
}

static void d_kick(void)
{
    wd_clear();
}

static dump_hal_t g_dump_hal;

const dump_hal_t *hal_b91_dump_hal(void)
{
    uint32_t mid = flash_read_mid();
    uint32_t cap = (mid >> 16) & 0xFF;            /* e.g. 0x14 = 1 MB */
    g_dump_hal.read_internal = d_read_internal;
    g_dump_hal.internal_size = (cap >= 0x10 && cap <= 0x18) ? (1u << cap) : 0;
    g_dump_hal.internal_mid = mid;
    g_dump_hal.read_external = d_read_external;
    g_dump_hal.external_size = d_ext_size;
    g_dump_hal.external_ids = d_ext_ids;
    g_dump_hal.send_wait = d_send_wait;
    g_dump_hal.kick = d_kick;
    return &g_dump_hal;
}

void hal_b91_poll(void)
{
    uint32_t t = g_reboot_at;
    if (t && (int32_t)(stimer_get_tick() - t) >= 0) {
        usb_dev_disconnect();                    /* let the host see us go away cleanly */
        sys_reboot();
    }
}
