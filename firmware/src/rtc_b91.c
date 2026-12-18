/* rtc_b91.c - rtc_hal_t for the B91: the clock chip on PC5 (SCL) / PC6 (SDA). Only these two pins.
 * SCL is driven (as stock); SDA is open-drain: driven low, or an input with the 10 k pull-up. */
#include "driver.h"
#include "usb_dev.h"
#include "rtc.h"
#include "rtc_b91.h"

static void r_scl(int high)
{
    gpio_set_level(GPIO_PC5, high ? 1 : 0);
}

static void r_sda(int release)
{
    if (release) {
        gpio_output_dis(GPIO_PC6);              /* the pull-up takes it high */
    } else {
        gpio_set_low_level(GPIO_PC6);
        gpio_output_en(GPIO_PC6);
    }
}

static int r_sda_in(void)
{
    return gpio_get_level(GPIO_PC6) ? 1 : 0;
}

static void r_delay(uint32_t us)
{
    delay_us(us);
}

static void r_send(const uint8_t rep[64])
{
    usb_dev_send_in(rep, 64);
}

static const rtc_hal_t g_rtc_hal = {r_scl, r_sda, r_sda_in, r_delay, r_send};

const rtc_hal_t *rtc_b91_hal(void)
{
    gpio_function_en(GPIO_PC5);
    gpio_set_high_level(GPIO_PC5);
    gpio_output_en(GPIO_PC5);
    gpio_function_en(GPIO_PC6);
    gpio_set_low_level(GPIO_PC6);                /* only ever driven low */
    gpio_output_dis(GPIO_PC6);
    gpio_input_en(GPIO_PC6);
    gpio_set_up_down_res(GPIO_PC6, GPIO_PIN_PULLUP_10K);
    return &g_rtc_hal;
}
