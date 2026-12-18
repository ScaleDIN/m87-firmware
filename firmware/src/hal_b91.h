#ifndef HAL_B91_H
#define HAL_B91_H
#include "ota_core.h"
#include "dump.h"
#include "kb_cfg.h"

extern const ota_hal_t g_b91_ota_hal;
void hal_b91_poll(void);                    /* performs a requested reboot once its delay has passed */
const dump_hal_t *hal_b91_dump_hal(void);
const kb_cfg_hal_t *hal_b91_cfg_hal(void);  /* settings: erase/program only 0xE0000-0xE1FFF */
const kb_cfg_hal_t *hal_b91_preset_hal(void);   /* RGB presets: erase/program only 0xE2000-0xE3FFF */
const kb_cfg_hal_t *hal_b91_font_hal(void);     /* font pack: erase/program only 0xB0000-0xDFFFF */
const kb_cfg_hal_t *hal_b91_pair_hal(void);     /* 2.4 GHz pairing record: erase/program only 0xE4000-0xE4FFF */
uint32_t hal_b91_running_base(void);            /* the bank we run from: 0 or 0x40000 (flash is mapped from there) */

#endif
