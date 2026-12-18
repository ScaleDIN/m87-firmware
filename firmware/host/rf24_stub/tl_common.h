/* Host stand-ins for building src/ble/rf24.c in the test DLL (rf24_sim): only what rf24.c uses. */
#ifndef RF24_STUB_TL_COMMON_H
#define RF24_STUB_TL_COMMON_H
#include <stdint.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define rf_tx_packet_dma_len(n) ((((n) + 3) / 4) | (((n) % 4) << 22))
#define rf_pri_tpll_packet_crc_ok(p) ((p[((p[4] & 0x3f) + 11 + 3)] & 0x01) == 0x00)
enum { FLD_RF_IRQ_RX = 1, FLD_RF_IRQ_TX = 2, FLD_RF_IRQ_RX_TIMEOUT = 4, FLD_RF_IRQ_ALL = 0xffff };
typedef int rf_power_level_e;
#define SYSTEM_TIMER_TICK_1MS 24000u
static inline void flash_read_page(uint32_t a, uint32_t n, uint8_t *b) { (void)a; memset(b, 0xff, n); }
static inline void write_reg8(uint32_t a, uint8_t v) { (void)a; (void)v; }
static inline void write_reg32(uint32_t a, uint32_t v) { (void)a; (void)v; }
static inline uint8_t read_reg8(uint32_t a) { (void)a; return 0; }
uint32_t sim_now;                        /* the test's clock (system timer ticks, 24 per us); one TU only */
static inline uint32_t clock_time(void) { return sim_now; }
static inline int clock_time_exceed(uint32_t t, uint32_t us) { return (uint32_t)(sim_now - t) > us * 24u; }
static inline uint32_t stimer_get_tick(void) { return 0; }
static inline void rf_mode_init(void) {}
static inline void rf_set_pri_2M_mode(void) {}
static inline void rf_tx_acc_code_pipe_en(int p) { (void)p; }
int sim_power = -1;                      /* the last rf_set_power_level */
static inline void rf_set_power_level(int l) { sim_power = l; }
static inline void rf_set_tx_dma(int d, int s) { (void)d; (void)s; }
static inline void rf_set_rx_dma(uint8_t *b, int m, int s) { (void)b; (void)m; (void)s; }
static inline void rf_set_rx_timeout(int us) { (void)us; }
static inline void rf_set_irq_mask(int m) { (void)m; }
static inline void rf_set_tx_rx_off(void) {}
static inline void rf_clr_irq_status(int m) { (void)m; }
static inline void rf_set_chn(signed char c) { (void)c; }
static inline void rf_start_stx2rx(void *b, uint32_t t) { (void)b; (void)t; }
static inline uint16_t rf_get_irq_status(int m) { (void)m; return 0; }
static inline signed char rf_get_latched_rssi(void) { return -60; }
static inline uint8_t *rf_get_rx_packet_addr(int n, int d, uint8_t *b) { (void)n; (void)d; return b; }
#endif
