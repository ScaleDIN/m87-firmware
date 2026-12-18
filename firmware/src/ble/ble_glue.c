/* M87: what tl_ble_sdk's library expects from the application, for our build.
 *  - the debug-log entry points (the SDK's log goes to a UART we don't have): silent stubs
 *  - flash_prot_op_cb, which the stack calls before and after every flash write / erase it makes (bonding
 *    store). We use it as a guard: a range outside our bonding area reboots before the write happens, back
 *    into USB + the OTA updater (and safe mode if it keeps happening, via the watchdog rule in main.c). */
#include "tl_common.h"
#include "drivers.h"
#include "vendor/common/flash_prot.h"

#include "ble_kb.h"

void tlkapi_send_str_data(char *str, u8 *pData, u32 data_len) { (void)str; (void)pData; (void)data_len; }
void tlkapi_send_str_u8s(char *str, int size, ...) { (void)str; (void)size; }
void tlkapi_send_str_u32s(char *str, int size, ...) { (void)str; (void)size; }
int  tlk_printf(const char *fmt, ...) { (void)fmt; return 0; }

static void flash_guard(unsigned char evt, unsigned int start, unsigned int end)
{
    if (evt & 1) return;                                   /* odd = "...END": the write is over */
    /* "save pairing info" (event 22) comes with no range (0, 0): the stack's page writes that follow still go
     * through guarded_write below, which drops anything outside the bonding area. Seen on the keyboard
     * 2026-11-27 (start-up log): refusing it rebooted the keyboard in the middle of every pairing. */
    if (start == 0 && end == 0) return;
    if (start < M87_BLE_SMP_ADDR || end > M87_BLE_SMP_ADDR + M87_BLE_SMP_SIZE || end < start) {
        ble_diag_guard(evt, start, end);                   /* start-up log: what was refused */
        sys_reboot();                                      /* never reached unless the stack misbehaves */
        for (;;) {
        }
    }
}

_attribute_ble_data_retention_ _attribute_aligned_(4) flash_prot_op_callback_t flash_prot_op_cb = flash_guard;

/* Second guard: the stack programs flash through the flash_write_page pointer (drivers/B91/flash.c), our own
 * code never does (it calls flash_page_program behind hal_b91.c's range checks). So the pointer only has to
 * allow the bonding area; anything else is dropped. Installed by ble_glue_init() before the stack starts. */
static void guarded_write(unsigned long addr, unsigned long len, unsigned char *buf)
{
    if (addr >= M87_BLE_SMP_ADDR && len <= M87_BLE_SMP_SIZE && addr + len <= M87_BLE_SMP_ADDR + M87_BLE_SMP_SIZE) {
        flash_page_program(addr, len, buf);
    } else {
        ble_diag_guard(0xFE, (unsigned)addr, (unsigned)(addr + len));   /* 0xFE = a dropped page write */
    }
}

void ble_glue_init(void)
{
    flash_change_rw_func(flash_read_page, guarded_write);
}
