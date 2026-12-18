/* M87 Bluetooth build: deep sleep, as stock's 0x20011F98 (static RE, 2026-11-28). Only main.c calls it, only in
 * Bluetooth mode on battery (no USB power), so the USB updater is never asleep while a cable is in.
 *
 * Pins as stock leaves them (pulls are analog and stay on in deep sleep):
 *   matrix  direct columns PE4-7, PA0, PB0-2 driven low + 100 k pull-down; decoder inputs PB3-5 inputs with
 *           100 k pull-down (code 000: its column low too); rows PD2-6, PE0 inputs with 1 M pull-up
 *   switch  PA7, PC1 and PC4 10 k pull-up
 *   LCD     backlight PE1 and reset PC3 100 k pull-down, D/C PE2 1 M pull-up; LED supply PC2 100 k pull-down
 * Wake pins (each armed for the level it does NOT have now): rows PE0, PD2-6, then PC4, PC1, PA7, PE3 (USB power),
 * PD7, PC7 (knob). So a key, the knob, the slide switch or a USB cable wakes it. Waking is a full reboot.
 * With an empty battery (cable_only) only PE3 is armed: keys would just boot it into the same shutdown again. */
#include "tl_common.h"
#include "drivers.h"

#include "ble_kb.h"

static void pull(gpio_pin_e p, gpio_pull_type_e t)
{
    gpio_set_up_down_res(p, t);
}

static void out_low(gpio_pin_e p)
{
    gpio_function_en(p);
    gpio_set_low_level(p);
    gpio_output_en(p);
    gpio_input_dis(p);
    pull(p, GPIO_PIN_PULLDOWN_100K);
}

static void in_pull(gpio_pin_e p, gpio_pull_type_e t)
{
    gpio_function_en(p);
    gpio_output_dis(p);
    gpio_input_en(p);
    pull(p, t);
}

static void arm(gpio_pin_e p)
{
    pm_set_gpio_wakeup(p, gpio_get_level(p) ? WAKEUP_LEVEL_LOW : WAKEUP_LEVEL_HIGH, 1);
}

void ble_sleep_now(int cable_only)
{
    static const gpio_pin_e cols[] = {GPIO_PE4, GPIO_PE5, GPIO_PE6, GPIO_PE7, GPIO_PA0, GPIO_PB0, GPIO_PB1, GPIO_PB2};
    static const gpio_pin_e dec[] = {GPIO_PB3, GPIO_PB4, GPIO_PB5};
    static const gpio_pin_e rows[] = {GPIO_PE0, GPIO_PD2, GPIO_PD3, GPIO_PD4, GPIO_PD5, GPIO_PD6};
    static const gpio_pin_e wake_other[] = {GPIO_PC4, GPIO_PC1, GPIO_PA7, GPIO_PE3, GPIO_PD7, GPIO_PC7};
    unsigned i;

    core_interrupt_disable();                              /* the radio stops here; the host sees a timeout */

    /* screen and LEDs dark */
    out_low(GPIO_PE1);                                     /* backlight */
    out_low(GPIO_PC2);                                     /* LED supply */
    pull(GPIO_PC3, GPIO_PIN_PULLDOWN_100K);
    pull(GPIO_PE2, GPIO_PIN_PULLUP_1M);

    for (i = 0; i < sizeof cols / sizeof cols[0]; i++) out_low(cols[i]);
    for (i = 0; i < sizeof dec / sizeof dec[0]; i++) in_pull(dec[i], GPIO_PIN_PULLDOWN_100K);
    for (i = 0; i < sizeof rows / sizeof rows[0]; i++) in_pull(rows[i], GPIO_PIN_PULLUP_1M);
    in_pull(GPIO_PC4, GPIO_PIN_PULLUP_10K);
    in_pull(GPIO_PC1, GPIO_PIN_PULLUP_10K);
    gpio_input_en(GPIO_PA7);                               /* SWS stays SWS; input + pull-up as stock */
    pull(GPIO_PA7, GPIO_PIN_PULLUP_10K);
    gpio_input_en(GPIO_PE3);
    gpio_input_en(GPIO_PD7);
    gpio_input_en(GPIO_PC7);

    delay_us(10000);                                       /* pulls settle (stock: 10 ms) */
    if (cable_only) {
        arm(GPIO_PE3);                                     /* empty battery: only USB power wakes it */
    } else {
        for (i = 0; i < sizeof rows / sizeof rows[0]; i++) arm(rows[i]);
        for (i = 0; i < sizeof wake_other / sizeof wake_other[0]; i++) arm(wake_other[i]);
    }

    cpu_sleep_wakeup_32k_rc(DEEPSLEEP_MODE, PM_WAKEUP_PAD, 0);
    sys_reboot();                                          /* a wake level was already there: start over */
}
