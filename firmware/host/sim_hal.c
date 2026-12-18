/* Host-side simulator for ota_core: NOR flash + boot ROM bank selection + report queue.
 * Built as a DLL (firmware/host/build_sim.sh) and driven from Python (test_ota_core.py).
 * Any erase/program outside the inactive bank (except the single old-flag byte at commit)
 * is recorded as a violation; tests assert there are none. */
#include <stdint.h>
#include <string.h>

#include "../src/ota_core.h"
#include "../src/dump.h"
#include <stdlib.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

#define FLASH_SIZE 0x100000u
static uint8_t flash[FLASH_SIZE];
static uint32_t running;
static int violations, fail_program_at_off = -1, fail_erase_all, reboot_pending, unlock_calls;
#define QLEN 4096                              /* > one 64 KB dump request (1172 reports) */
static uint8_t queue[QLEN][OTA_REPORT_LEN];
static int q_head, q_tail;

static uint32_t h_running(void) { return running; }

static void h_read(uint32_t a, uint8_t *b, uint32_t n)
{
    if (a + n <= FLASH_SIZE) memcpy(b, flash + a, n); else memset(b, 0xFF, n);
}

static int allowed(uint32_t a, uint32_t n)
{
    uint32_t target = running ^ 0x40000u;
    if (a >= target && a + n <= target + 0x40000u) return 1;
    if (a == running + OTA_FLAG_OFF && n == 1) return 1;      /* clearing the old flag at commit */
    return 0;
}

static int h_erase(uint32_t a)
{
    if (!allowed(a, 0x1000)) { violations++; return -1; }
    if (fail_erase_all) return -1;
    memset(flash + a, 0xFF, 0x1000);
    return 0;
}

static int h_program(uint32_t a, const uint8_t *b, uint32_t n)
{
    if (!allowed(a, n) || (a & 0xFFu) + n > 0x100u) { violations++; return -1; }
    if (fail_program_at_off >= 0 && (a & 0x3FFFFu) == (uint32_t)fail_program_at_off) return 0; /* silent failure */
    for (uint32_t i = 0; i < n; i++) flash[a + i] &= b[i];   /* NOR: can only clear bits */
    return 0;
}

static void h_unlock(void) { unlock_calls++; }

static void h_send(const uint8_t rep[OTA_REPORT_LEN])
{
    memcpy(queue[q_tail], rep, OTA_REPORT_LEN);
    q_tail = (q_tail + 1) % QLEN;
}

static void h_reboot(uint32_t ms) { (void)ms; reboot_pending = 1; }

static const ota_hal_t hal = {h_running, h_read, h_erase, h_program, h_unlock, h_send, h_reboot};

/* ---- read-only dump support: internal = the flash above, external = an 8 MB Zbit-like chip */
#define EXT_SIZE 0x800000u
static uint8_t *ext;
static int ext_present = 1, ext_reads, send_fail_after = -1, sends;
static uint32_t d_ext_size(void) { return ext_present ? EXT_SIZE : 0; }
static int d_read_ext(uint32_t a, uint8_t *b, uint32_t n)
{
    if (!ext_present || a + n > EXT_SIZE) return -1;
    memcpy(b, ext + a, n); ext_reads++; return 0;
}
static void d_ids(uint8_t j[3], uint8_t r[2]) { j[0] = 0x5E; j[1] = 0x40; j[2] = 0x17; r[0] = 0x5E; r[1] = 0x16; }
static int d_send(const uint8_t rep[64])
{
    if (send_fail_after >= 0 && sends++ >= send_fail_after) return -1;   /* host stopped reading */
    h_send(rep); return 0;
}
static const dump_hal_t dhal = {h_read, FLASH_SIZE, 0x146085u, d_read_ext, d_ext_size, d_ids, d_send, 0};

/* ---------------------------------------------------------------- exported test API */
EXPORT void sim_reset(void)
{
    if (!ext) ext = malloc(EXT_SIZE);
    for (uint32_t i = 0; i < EXT_SIZE; i++) ext[i] = (uint8_t)(i * 7u + (i >> 11));
    ext_present = 1; ext_reads = 0; send_fail_after = -1; sends = 0;
    memset(flash, 0xFF, sizeof flash);
    running = 0; violations = 0; fail_program_at_off = -1; fail_erase_all = 0;
    reboot_pending = 0; unlock_calls = 0; q_head = q_tail = 0;
}
EXPORT void sim_load(uint32_t addr, const uint8_t *data, uint32_t len) { memcpy(flash + addr, data, len); }
EXPORT void sim_get(uint32_t addr, uint8_t *out, uint32_t len) { memcpy(out, flash + addr, len); }
EXPORT void sim_set_running(uint32_t base) { running = base; }
EXPORT uint32_t sim_get_running(void) { return running; }
EXPORT void sim_fail_program_at(int bank_offset) { fail_program_at_off = bank_offset; }
EXPORT void sim_fail_erase(int on) { fail_erase_all = on; }
EXPORT int sim_violations(void) { return violations; }
EXPORT int sim_unlock_calls(void) { return unlock_calls; }
EXPORT int sim_reboot_pending(void) { return reboot_pending; }

/* boot ROM model: boot the first bank (0, then 0x40000) whose flag+magic read "KNLT"; -1 if none */
EXPORT int sim_boot(void)
{
    static const uint32_t banks[2] = {0u, 0x40000u};
    reboot_pending = 0; q_head = q_tail = 0;
    for (int i = 0; i < 2; i++) {
        if (memcmp(flash + banks[i] + OTA_FLAG_OFF, "KNLT", 4) == 0) {
            running = banks[i];
            ota_init(&hal);
            (void)ota_selftest();          /* main.c runs the self-test at every boot */
            dump_init(&dhal);
            return (int)running;
        }
    }
    return -1;
}
EXPORT void sim_init(void) { ota_init(&hal); dump_init(&dhal); }
EXPORT int sim_selftest(void) { return ota_selftest(); }
EXPORT void sim_handle(const uint8_t *rep, uint32_t len)
{
    if (!dump_handle_report(rep, len)) ota_handle_report(rep, len);   /* same routing as main.c */
}
EXPORT void sim_ext_get(uint32_t a, uint8_t *out, uint32_t n) { memcpy(out, ext + a, n); }
EXPORT void sim_ext_present(int on) { ext_present = on; }
EXPORT void sim_send_fail_after(int n) { send_fail_after = n; sends = 0; }
EXPORT int sim_ext_reads(void) { return ext_reads; }
EXPORT int sim_pop(uint8_t *out)
{
    if (q_head == q_tail) return 0;
    memcpy(out, queue[q_head], OTA_REPORT_LEN);
    q_head = (q_head + 1) % QLEN;
    return 1;
}
