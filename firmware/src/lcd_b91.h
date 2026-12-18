#ifndef LCD_B91_H
#define LCD_B91_H
#include <stdint.h>

/* Sets up HSPI (flash selected) and hands the port to lcd_bus; idempotent. Used by the dump too. */
void lcd_b91_bus_init(void);
/* LCD-only GPIO (D/C, reset, backlight); keyboard mode only, never in safe mode. */
void lcd_b91_pins_init(void);
void lcd_b91_set_dim(uint8_t dim);          /* screen brightness: 0 full .. LCD_DIM_MAX (PWM below full) */
uint32_t lcd_b91_refused(void);   /* calls refused by the pin allow-list (should stay 0) */
/* time spent in SPI transfers (stimer ticks), bytes moved, transfers; reset = zero afterwards */
void lcd_b91_xfer_stats(uint64_t *ticks, uint32_t *bytes, uint32_t *n, int reset);
/* bytes and transfers started by DMA (they run in the background, so no time is counted) */
void lcd_b91_dma_stats(uint32_t *bytes, uint32_t *n, int reset);

#endif
