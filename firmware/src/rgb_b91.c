/* rgb_b91.c - rgb_port_t for the B91 (HARDWARE_MAP.md "RGB lighting"; stock's LED init @ 0x200128F8).
 *
 * Data: PSPI MOSI on PB7 (pin mux function 1, as stock). Only that one pin is handed to the PSPI block: its
 * clock / chip-select / MISO pin options are PC5 / PC4 / PC6 (clock chip, matrix row, clock chip), PB5 / PB6 /
 * PC0 / PD0-PD2 (matrix and flash), so they all stay unmuxed (PSPI_NONE_PIN).
 * Clock: divider 1, the value stock writes to PSPI mode1 @ 0x2001298E with the same clocks (v0.6: 48/48/24 MHz),
 * so each SPI byte (one LED bit, 0xC0 / 0xF0) takes what stock's does.
 * Power: PC2 GPIO output, high = LEDs powered (stock sets it before each frame, clears it with the lights off).
 * GPIO used here, and nothing else (allow-list below): PC2 as GPIO, PB7 through the PSPI mux. Neither is a matrix
 * pin (kb_b91.c b_allow), an LCD pin (lcd_b91.c) or a clock-chip pin (rtc_b91.c). */
#include "driver.h"
#include "rgb_b91.h"

#define RGB_SPI_DIV  1u
#define RGB_TX_DMA   DMA4                /* LCD uses DMA2 / DMA3 */

static uint32_t g_refused;
static int g_ready;

static int pin_ok(gpio_pin_e pin)
{
    if ((uint32_t)pin == (uint32_t)GPIO_PC2) return 1;
    g_refused++;
    return 0;
}

static void p_power(int on)
{
    if (!pin_ok(GPIO_PC2)) return;
    if (on) gpio_set_high_level(GPIO_PC2);
    else gpio_set_low_level(GPIO_PC2);
}

static void p_send(const uint8_t *buf, uint32_t n)
{
    spi_master_write_dma(PSPI_MODULE, (unsigned char *)buf, n);
}

static __attribute__((section(".ram_code"), noinline)) int p_busy(void)   /* asked every ms: in RAM */
{
    return spi_is_busy(PSPI_MODULE) || (reg_dma_ctr0(RGB_TX_DMA) & 1);
}

static const rgb_port_t g_port = {p_power, p_send, p_busy};

const rgb_port_t *rgb_b91_init(void)
{
    static pspi_pin_config_t pins = {
        .pspi_clk_pin = PSPI_NONE_PIN,
        .pspi_csn_pin = PSPI_NONE_PIN,
        .pspi_mosi_io0_pin = PSPI_MOSI_IO0_PB7_PIN,
        .pspi_miso_io1_pin = PSPI_NONE_PIN,
    };
    if (!g_ready) {
        g_ready = 1;
        if (pin_ok(GPIO_PC2)) {                  /* supply off first (level, then output) */
            gpio_function_en(GPIO_PC2);
            gpio_set_low_level(GPIO_PC2);
            gpio_output_en(GPIO_PC2);
            gpio_input_dis(GPIO_PC2);
        }
        reg_clk_en1 |= FLD_CLK1_PSPI_EN;
        reg_rst1 |= FLD_RST1_PSPI;
        spi_master_init(PSPI_MODULE, (unsigned char)RGB_SPI_DIV, SPI_MODE0);
        pspi_set_pin(&pins);
        spi_master_config(PSPI_MODULE, SPI_NORMAL);
        pspi_set_tx_dma_config(RGB_TX_DMA);
    }
    return &g_port;
}

uint32_t rgb_b91_refused(void)
{
    return g_refused;
}
