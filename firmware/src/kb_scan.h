#ifndef KB_SCAN_H
#define KB_SCAN_H
/* kb_scan - M87 matrix/encoder pin sequencing (portable; GPIO access through kb_gpio_t).
 *
 * Pins use the Telink SDK encoding: port << 8 | bit mask (PA = 0x000 ... PE = 0x400). A value may
 * hold several bits of one port. Every access is checked against the allow-list below; anything
 * else (LED power PC2 / data PB7, LCD PA1-PA4 / PE1 / PE2 / PC3, ext-flash CS PB6, mode switch
 * PA7 / PC1, USB PA5 / PA6, ...) is refused and counted in kb_scan_violations(). */
#include <stdint.h>
#include "kb_core.h"

#define KB_PA 0x000u
#define KB_PB 0x100u
#define KB_PC 0x200u
#define KB_PD 0x300u
#define KB_PE 0x400u

#define KB_ROW_PE     (KB_PE | 0x01u)    /* row 0 = PE0 */
#define KB_ROW_PD     (KB_PD | 0x7Cu)    /* rows 1..5 = PD2..PD6 */
#define KB_DEC_PINS   (KB_PB | 0x38u)    /* decoder inputs PB5 PB4 PB3 */
#define KB_PIN_PC4    (KB_PC | 0x10u)    /* row 6, read with column 14 */
#define KB_PIN_ENC_A  (KB_PD | 0x80u)    /* PD7 */
#define KB_PIN_ENC_B  (KB_PC | 0x80u)    /* PC7 */

#define KB_SETTLE_US    3u               /* column driven low -> rows sampled */
#define KB_PRECHARGE_US 1u               /* rows driven high before each column (as stock) */

typedef struct {
    void    (*input_pullup)(uint16_t pins);          /* GPIO function, input enabled, pull-up, output off */
    void    (*output)(uint16_t pins, int high);      /* GPIO function, level set, output enabled */
    void    (*dir)(uint16_t pins, int output);       /* output enable on / off (level kept) */
    void    (*level)(uint16_t pins, int high);
    uint8_t (*in)(uint16_t pins);                    /* input register & mask */
    void    (*delay_us)(uint32_t us);
    /* Whole-port writes for the matrix scan (v0.6.1): one register write each instead of a read-modify-write.
     * snap() reads every port's output and output-enable registers once at the start of a scan; put_out /
     * put_oe then write a whole port, taking the matrix pins from v (oe: 1 = output) and every other pin from
     * that copy, so they can't change. Valid because nothing else touches the GPIOs during a scan (no
     * interrupts; the LCD code runs between scans). */
    void    (*snap)(void);
    void    (*put_out)(unsigned port, uint8_t v);
    void    (*put_oe)(unsigned port, uint8_t v);
} kb_gpio_t;

extern const uint16_t kb_col_direct[8];               /* columns 0..7 */
extern const uint8_t  kb_col_code[KB_COLS];           /* decoder code (PB5 PB4 PB3) for cols 8..14 */

/* Pins for the Esc check only: idle all columns, drive col 0 low, read row 0 (n samples, 1 ms apart).
 * Returns 1 if Esc is held. Leaves the columns idle. */
int  kb_scan_esc_held(const kb_gpio_t *g, int n);

void kb_scan_init(const kb_gpio_t *g);               /* all matrix + encoder pins */
void kb_scan_matrix(const kb_gpio_t *g, uint8_t cols[KB_COLS]);   /* ~8 register accesses per column */
uint8_t kb_scan_encoder(const kb_gpio_t *g);         /* (!PD7) | (!PC7) << 1 */
int  kb_scan_violations(void);
int  kb_pin_allowed(uint16_t pins);

#endif
