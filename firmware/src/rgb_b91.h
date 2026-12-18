#ifndef RGB_B91_H
#define RGB_B91_H
/* RGB LEDs on the B91: PSPI (MOSI only, PB7) with DMA, LED supply switch PC2. Keyboard mode only, never in
 * safe mode, started after USB. */
#include "rgb_core.h"

const rgb_port_t *rgb_b91_init(void);
uint32_t rgb_b91_refused(void);

#endif
