/* kb_b91.c - kb_gpio_t for the Telink B91 (SDK gpio driver, register-level per-port masks).
 * Second, independent pin guard: refuses any pin kb_scan's allow-list does not contain. */
#include "driver.h"
#include "kb_scan.h"
#include "kb_b91.h"

static void b_input_pullup(uint16_t pins)
{
    if (!kb_pin_allowed(pins)) return;
    gpio_function_en((gpio_pin_e)pins);
    gpio_output_dis((gpio_pin_e)pins);
    gpio_input_en((gpio_pin_e)pins);
    for (unsigned b = 0; b < 8; b++) {                    /* the SDK sets one pin's pull at a time */
        if (pins & (1u << b)) {
            gpio_set_up_down_res((gpio_pin_e)((pins & 0xF00u) | (1u << b)), GPIO_PIN_PULLUP_10K);
        }
    }
}

static void b_output(uint16_t pins, int high)
{
    if (!kb_pin_allowed(pins)) return;
    gpio_function_en((gpio_pin_e)pins);
    gpio_set_level((gpio_pin_e)pins, high ? 1 : 0);
    gpio_output_en((gpio_pin_e)pins);
}

static void b_dir(uint16_t pins, int output)
{
    if (!kb_pin_allowed(pins)) return;
    if (output) gpio_output_en((gpio_pin_e)pins);
    else gpio_output_dis((gpio_pin_e)pins);
}

static void b_level(uint16_t pins, int high)
{
    if (!kb_pin_allowed(pins)) return;
    gpio_set_level((gpio_pin_e)pins, high ? 1 : 0);
}

static uint8_t b_in(uint16_t pins)
{
    if (!kb_pin_allowed(pins)) return (uint8_t)(pins & 0xFF);   /* reads as "not pressed" */
    return (uint8_t)(reg_gpio_in(pins) & (pins & 0xFF));
}

static void b_delay_us(uint32_t us)
{
    delay_us(us);
}

/* Whole-port writes (kb_scan.h). Second, independent guard: only the bits in kb_pin_allowed's list come from
 * the caller; every other bit of the port is written back as read by b_snap, so a non-matrix pin (LCD CS /
 * D/C / backlight, flash CS, LED data, USB, ...) can't change even if kb_scan passed a wrong value. */
static const uint8_t b_allow[5] = {0x01u, 0x3Fu, 0x90u, 0xFCu, 0xF1u};
static uint8_t s_out[5], s_oen[5], s_valid;

static void b_snap(void)
{
    for (unsigned p = 0; p < 5; p++) {
        s_out[p] = reg_gpio_out(p << 8);
        s_oen[p] = reg_gpio_oen(p << 8);
    }
    s_valid = 1;
}

static void b_put_out(unsigned p, uint8_t v)
{
    if (!s_valid || p >= 5) return;
    s_out[p] = (uint8_t)((s_out[p] & ~b_allow[p]) | (v & b_allow[p]));
    reg_gpio_out(p << 8) = s_out[p];
}

static void b_put_oe(unsigned p, uint8_t v)          /* v: 1 = output; the register is output-enable-low */
{
    if (!s_valid || p >= 5) return;
    s_oen[p] = (uint8_t)((s_oen[p] & ~b_allow[p]) | (~v & b_allow[p]));
    reg_gpio_oen(p << 8) = s_oen[p];
}

const kb_gpio_t g_b91_kb_gpio = {b_input_pullup, b_output, b_dir, b_level, b_in, b_delay_us, b_snap, b_put_out, b_put_oe};
