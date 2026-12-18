/* lcd_b91.c - lcd_port_t for the B91: HSPI shared by the external flash (CS PB6) and the LCD (CS PA1).
 *
 * Bus: SCK PA2, MOSI PA4, MISO PA3 (HANDOFF_v0.5.md / HARDWARE_MAP.md). Exactly one chip-select is the
 * HSPI hardware CSN at any time; the other is a plain GPIO output held high. Switching goes through the SDK's
 * hspi_change_csn_pin(), which first parks the old CSN as GPIO high and only then hands the new one to the
 * SPI block, so both are never low together and the flash never sees an LCD transfer.
 *
 * GPIO used here, and nothing else (allow-list below, checked on every call):
 *   PA1 LCD CS, PB6 flash CS (both only through the HSPI pin mux), PE2 LCD D/C, PC3 LCD reset, PE1 backlight.
 * None of them is a matrix pin (kb_scan.c). */
#include "driver.h"
#include "lcd_core.h"
#include "lcd_b91.h"
#include "lcd_screen.h"

#define LCD_SPI_DIV 0u                   /* SPI clock = HCLK 48 MHz / (2 * (div + 1)) = 24 MHz; stock writes the same
                                          * divider (0 to HSPI mode1 @ 0x8988) at the same HCLK, so both chips
                                          * already run at this rate under stock */
#define LCD_TX_DMA  DMA2                 /* as the SDK's SPI DMA demo; nothing else here uses DMA */
#define LCD_RX_DMA  DMA3

static int g_ready;
static int g_dev = LCD_DEV_FLASH;
static uint32_t g_refused;

static int pin_ok(gpio_pin_e pin)
{
    switch ((uint32_t)pin) {
    case GPIO_PE2:
    case GPIO_PC3:
    case GPIO_PE1:
        return 1;
    default:
        g_refused++;
        return 0;
    }
}

static void out_pin(gpio_pin_e pin, int level)
{
    if (!pin_ok(pin)) {
        return;
    }
    if (level) gpio_set_high_level(pin);
    else gpio_set_low_level(pin);
}

static void setup_out(gpio_pin_e pin, int level)
{
    if (!pin_ok(pin)) {
        return;
    }
    gpio_function_en(pin);
    out_pin(pin, level);
    gpio_output_en(pin);
    gpio_input_dis(pin);
}

static void p_select(int dev)
{
    if (dev == g_dev) {
        return;
    }
    if (dev == LCD_DEV_LCD) {
        hspi_change_csn_pin(HSPI_CSN_PB6, HSPI_CSN_PA1);
    } else {
        hspi_change_csn_pin(HSPI_CSN_PA1, HSPI_CSN_PB6);
    }
    g_dev = dev;
}

static void p_dc(int level)
{
    out_pin(GPIO_PE2, level);
}

static uint64_t g_xfer_ticks;
static uint32_t g_xfer_bytes, g_xfer_n;

static void p_xfer(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    uint32_t t0 = stimer_get_tick();
    g_xfer_bytes += wn + rn;
    g_xfer_n++;
    if (rd && rn) {
        spi_master_write_read(HSPI_MODULE, (unsigned char *)wr, wn, rd, rn);
    } else if (wn) {
        spi_master_write(HSPI_MODULE, (unsigned char *)wr, wn);
    }
    g_xfer_ticks += stimer_get_tick() - t0;
}

static uint32_t g_dma_bytes, g_dma_n;

static void p_xfer_start(const uint8_t *wr, uint32_t wn, uint8_t *rd, uint32_t rn)
{
    g_dma_bytes += wn + rn;
    g_dma_n++;
    if (rd && rn) {
        spi_master_write_read_dma(HSPI_MODULE, (unsigned char *)wr, wn, rd, rn);
    } else if (wn) {
        spi_master_write_dma(HSPI_MODULE, (unsigned char *)wr, wn);
    }
}

/* done = the SPI has shifted out the last bit AND both DMA channels have finished (the RX channel may still
 * be storing the last word when the SPI goes idle) */
static int p_busy(void)
{
    return spi_is_busy(HSPI_MODULE) || (reg_dma_ctr0(LCD_TX_DMA) & 1) || (reg_dma_ctr0(LCD_RX_DMA) & 1);
}

void lcd_b91_dma_stats(uint32_t *bytes, uint32_t *n, int reset)
{
    *bytes = g_dma_bytes;
    *n = g_dma_n;
    if (reset) {
        g_dma_bytes = g_dma_n = 0;
    }
}

void lcd_b91_xfer_stats(uint64_t *ticks, uint32_t *bytes, uint32_t *n, int reset)
{
    *ticks = g_xfer_ticks;
    *bytes = g_xfer_bytes;
    *n = g_xfer_n;
    if (reset) {
        g_xfer_ticks = 0;
        g_xfer_bytes = g_xfer_n = 0;
    }
}

static void p_reset(int level)
{
    out_pin(GPIO_PC3, level);
}

/* Backlight on PE1. Full brightness (dim 0): a plain GPIO output, high, as stock and as before. Dimmed: PE1 as
 * PWM1 (pad function 2) at 500 Hz (PCLK 24 MHz / 48000). PWM1 is used for nothing else; deep sleep (ble_sleep.c)
 * makes PE1 a GPIO again.
 * Measured on the keyboard 2026-12-06 (bench command, by eye): the backlight driver reacts slowly. At 10 kHz it
 * barely dimmed (11 % looked like 100 %) and went dark at 8 % (8 us pulses). At 500 Hz: no flicker or whine, 10 %
 * clearly dimmer, lit with 20 us and 40 us pulses, dark with 10 us. So 500 Hz, the dimmest step 30 us (1.5 %) for
 * margin, the steps x0.63 apart (even to the eye). */
#define BL_TMAX 48000u
static const uint16_t bl_per10k[LCD_DIM_MAX + 1] = {10000, 6270, 3930, 2470, 1550, 970, 610, 380, 240, 150};
static uint8_t g_bl_on, g_bl_dim, g_bl_pwm;

static void bl_apply(void)
{
    if (!g_bl_on || g_bl_dim == 0) {
        if (g_bl_pwm) {
            pwm_stop(FLD_PWM1_EN);
            g_bl_pwm = 0;
        }
        gpio_function_en(GPIO_PE1);
        out_pin(GPIO_PE1, g_bl_on);
        return;
    }
    pwm_set_clk(0);                              /* PWM clock = PCLK */
    pwm_set_tmax(PWM1_ID, (unsigned short)BL_TMAX);
    pwm_set_tcmp(PWM1_ID, (unsigned short)(BL_TMAX * bl_per10k[g_bl_dim] / 10000u));
    if (!g_bl_pwm) {
        pwm_set_pin(PWM_PWM1_PE1);
        pwm_start(FLD_PWM1_EN);
        g_bl_pwm = 1;
    }
}

static void p_backlight(int on)
{
    g_bl_on = (uint8_t)(on ? 1 : 0);
    bl_apply();
}

void lcd_b91_set_dim(uint8_t dim)
{
    if (dim > LCD_DIM_MAX) dim = LCD_DIM_MAX;
    if (dim == g_bl_dim) return;
    g_bl_dim = dim;
    bl_apply();
}

static const lcd_port_t g_port = {p_select, p_dc, p_xfer, p_xfer_start, p_busy, p_reset, p_backlight};

void lcd_b91_bus_init(void)
{
    static hspi_pin_config_t pins = {
        .hspi_clk_pin = HSPI_CLK_PA2,
        .hspi_csn_pin = HSPI_CSN_PB6,
        .hspi_mosi_io0_pin = HSPI_MOSI_IO0_PA4,
        .hspi_miso_io1_pin = HSPI_MISO_IO1_PA3,
        .hspi_wp_io2_pin = (hspi_wp_io2_pin_def_e)HSPI_NONE_PIN,     /* PB1/PB0 are matrix columns */
        .hspi_hold_io3_pin = (hspi_hold_io3_pin_def_e)HSPI_NONE_PIN,
    };
    if (g_ready) {
        return;
    }
    g_ready = 1;
    gpio_function_en(GPIO_PA1);                  /* LCD CS: GPIO output, high = deselected (level first) */
    gpio_set_high_level(GPIO_PA1);
    gpio_output_en(GPIO_PA1);
    gpio_input_dis(GPIO_PA1);
    spi_master_init(HSPI_MODULE, (unsigned char)LCD_SPI_DIV, SPI_MODE0);
    hspi_set_pin(&pins);                         /* PB6 = hardware CSN: the flash is the selected device */
    spi_master_config(HSPI_MODULE, SPI_NORMAL);
    hspi_set_tx_dma_config(LCD_TX_DMA);
    hspi_set_rx_dma_config(LCD_RX_DMA);
    g_dev = LCD_DEV_FLASH;
    lcd_bus_init(&g_port);
}

void lcd_b91_pins_init(void)
{
    setup_out(GPIO_PE1, 0);                      /* backlight off until the first picture is up */
    setup_out(GPIO_PE2, 1);
    setup_out(GPIO_PC3, 0);                      /* reset released (inverted) */
}

uint32_t lcd_b91_refused(void)
{
    return g_refused;
}
