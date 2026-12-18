#ifndef USB_DEV_H
#define USB_DEV_H
#include <stdint.h>

/* Interface 0 is always identical to the stock firmware's OTA interface:
 * VID 0x320F PID 0x5055, usage page 0xFFEF, report id 5, 63-byte input/output/feature reports.
 * IN = EP4 (0x84), OUT = EP5 (0x05), interrupt, 64 bytes, 1 ms.
 * keyboard = 0 (Esc safe mode): nothing else, the exact v0.2 device ("M87 safe shell").
 * keyboard = 1: plus a boot keyboard (interface 1, EP1 IN, 8 B), consumer control
 *               (interface 2, EP2 IN, one 16-bit usage) and an NKRO keyboard (interface 3, EP3 IN, 22 B:
 *               modifier bits + one bit per usage 0x00-0xA7) ("M87 safe shell keyboard"), and the VIA app's
 *               raw HID (interface 4, usage page 0xFF60 usage 0x61, EP7 IN / EP6 OUT, 32 B; via.h).
 * Keys go out on interface 1 OR interface 3, never both (main.c): NKRO unless the host put interface 1
 * into boot protocol (BIOS) or the user turned NKRO off. The unused one is left all-released. */

typedef void (*usb_out_cb_t)(const uint8_t *data, uint32_t len);
typedef void (*usb_via_cb_t)(uint8_t rep[32]);          /* changes rep into the answer, which is then sent */

void usb_dev_init(usb_out_cb_t on_out_report, int keyboard);
void usb_dev_poll(void);                                 /* call from the main loop */
int  usb_dev_send_in(const uint8_t *data, uint32_t len); /* 0 = queued, -1 = timeout/not configured */
#if M87_BLE
/* Bluetooth build: fn sees every interface-0 reply first; it returns -2 to let USB send it, else the result */
void usb_dev_set_in_hook(int (*fn)(const uint8_t *data, uint32_t len));
#endif
int  usb_dev_configured(void);
int  usb_dev_send_keyboard(const uint8_t rep[8]);        /* non-blocking: 0 = queued, -1 = busy */
int  usb_dev_send_consumer(uint16_t usage);              /* non-blocking: 0 = queued, -1 = busy */
int  usb_dev_send_nkro(const uint8_t rep[22]);           /* non-blocking: 0 = queued, -1 = busy */
int  usb_dev_boot_protocol(void);                       /* 1 = host set interface 1 to boot protocol */
void usb_dev_disconnect(void);
uint8_t usb_dev_kb_leds(void);
void usb_dev_set_via(usb_via_cb_t cb);                  /* keyboard mode: the VIA interface's handler */
int  usb_dev_send_via(const uint8_t rep[32]);           /* 0 = queued, -1 = not configured / timeout */                          /* keyboard LED byte from the host, bit1 = Caps Lock */

#endif
