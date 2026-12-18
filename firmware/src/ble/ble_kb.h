/* M87 Bluetooth keyboard (HID over GATT) on Telink tl_ble_sdk. Built only with M87_BLE (docs/WIRELESS_PLAN.md).
 *
 * Three host slots like stock: "M87 BT1" / "BT2" / "BT3", one connected at a time. Each slot advertises from its
 * own static random address, so every host sees a keyboard of its own and only reconnects while its slot is
 * selected. A slot that has a host is not discoverable (it only waits for that host); an empty slot, or one being
 * re-paired, is discoverable.
 *
 * Recovery rules (RECOVERY.md): main.c starts this only after USB + the OTA updater are up, never in Esc or
 * watchdog safe mode, and only with the slide switch on Bluetooth. The watchdog keeps running.
 *
 * Flash: the stack only READS stock's MAC (0xFF000) and RF calibration (0xFE000); nothing here writes them.
 * Our area (needs the user's approval before this image is flashed), internal 0xF4000-0xF7FFF:
 *   0xF4000-0xF5FFF  the stack's bonding keys (guarded in ble_glue.c: the stack can't write anywhere else).
 *                    The stack uses twice the size it is given (normal area + backup right after it), so it is
 *                    given M87_BLE_SMP_SIZE / 2: normal 0xF4000-0xF4FFF, backup 0xF5000-0xF5FFF.
 *   0xF6000-0xF6FFF  our slot table: selected slot + each slot's host address, 32-byte records appended
 *   0xF7000-0xF7FFF  start-up log, one 16-byte record per boot (ble_diag.c) */
#ifndef M87_BLE_KB_H
#define M87_BLE_KB_H

#include <stdint.h>
#include "../kb_cfg.h"                   /* kb_cfg_hal_t (rf24_init) */

#define M87_BLE_AREA      0xF4000u
#define M87_BLE_AREA_SIZE 0x4000u
#define M87_BLE_SMP_ADDR  0xF4000u
#define M87_BLE_SMP_SIZE  0x2000u
#define M87_BLE_SLOT_ADDR 0xF6000u
#define M87_BLE_DIAG_ADDR 0xF7000u            /* start-up log (ble_diag.c) */
#define BLE_SLOTS         3

/* start-up log: one record per boot, steps 6..15 marked as reached (see ble_diag.c) */
void ble_diag_boot(int wd_reset, int safe_mode, int sw_bt, int pa7, int pc1);
void ble_diag_step(int k);
void ble_diag_guard(unsigned evt, unsigned start, unsigned end);   /* flash guard refused this (ble_glue.c) */
enum { DIAG_BT_START = 6, DIAG_RF = 7, DIAG_MCU = 8, DIAG_STANDBY = 9, DIAG_SMP = 10, DIAG_CHECK = 11,
       DIAG_ADV = 12, DIAG_LOOP1 = 13, DIAG_LOOP_1S = 14, DIAG_LOOP_10S = 15 };

enum { BLE_ST_OFF = 0, BLE_ST_PAIRING = 1, BLE_ST_WAITING = 2, BLE_ST_CONNECTED = 3 };

void ble_kb_calib(void);                        /* RF / ADC calibration from flash, early in main */
int  ble_kb_init(void);                         /* 0 = stack up and advertising on the saved slot */
void ble_kb_poll(void);                         /* main loop, every pass */
int  ble_kb_connected(void);                    /* 1 = a host is connected and has turned the key reports on */
int  ble_kb_send_keyboard(const uint8_t rep[8]); /* boot-style 8 bytes; 0 = queued */
int  ble_kb_send_consumer(uint16_t usage);     /* 0 = queued (0 = released) */

uint8_t ble_kb_host_leds(void);              /* host LEDs over Bluetooth: bit0 Num, bit1 Caps, bit2 Scroll */
int  ble_kb_slot(void);                         /* 0..2 */
int  ble_kb_state(void);                        /* BLE_ST_* for the selected slot */
int  ble_kb_rssi(void);                         /* host's strength in dBm, 0 = not connected (SIGNAL widget) */
void ble_kb_select(int slot);                   /* Fn+Q/W/E: switch host (drops the current link); saved */
void ble_kb_repair(void);                       /* hold: forget this slot's host, discoverable again */
void ble_kb_disconnect(void);
/* passkey entry (the host shows a code): active while it waits; feed key presses (HID usages); screen text */
int  ble_kb_passkey_active(void);
void ble_kb_passkey_key(uint8_t usage);
void ble_kb_passkey_text(char out[16]);
/* settings channel (report 5, as the USB interface): the next command written by the host ([5][cmd]...,
 * 64 bytes), and a reply to it (0 sent, 1 busy: try again, -1 no host listening) */
int  ble_kb_vendor_pop(uint8_t rep[64]);
int  ble_kb_send_vendor(const uint8_t rep[64]);                   /* before deep sleep: tell the host we're going */
/* battery (ble_batt.c): stock's PD1 reading, 0-100 %, once a second from ble_kb_poll */
void ble_batt_init(void);
int  ble_batt_poll(void);                       /* 1 = the percentage changed */
int  ble_batt_pct(void);
int  ble_batt_mv(void);                         /* last reading at PD1 (mV), 0 = none yet */
int  ble_batt_empty(void);                      /* 1 = on battery at stock's 0 % level for 30 s: shut down */
void ble_batt_fake(int mv);                     /* test (cmd 0x2F sub 6): use mv instead of the ADC, 0 = off */
/* 2.4 GHz link to the stock dongle (rf24.c, docs/DONGLE_PROTOCOL.md): uses stock's stored pairing (0xFB000, read
 * only). init: 0 = radio up (a pairing exists); push: 0 queued, 1 full, -1 off; poll: one send attempt at most per ms */
int  rf24_init(const kb_cfg_hal_t *store);      /* store: our pairing record's flash (hal_b91_pair_hal) */
void rf24_pair_start(void);                     /* Fn+R held: search for a new dongle (up to 60 s) */
int  rf24_searching(void);
/* pairing pieces (host-tested): the search packet, the dongle's reply, our record at 0xE4000 */
void rf24_build_search(uint8_t out[64], uint32_t kb_id, uint32_t mac_word);
int  rf24_parse_pair_reply(const uint8_t *p, int n, uint32_t mac_word, uint32_t *id, int *nosave);
void rf24_prec_encode(uint8_t r[32], uint32_t id, uint32_t mac_word, uint32_t kb_id);
int  rf24_prec_valid(const uint8_t r[32], uint32_t *id);
int  rf24_prec_load(const kb_cfg_hal_t *st, uint32_t *id);
int  rf24_prec_store(const kb_cfg_hal_t *st, uint32_t id, uint32_t mac_word, uint32_t kb_id);
int  rf24_push(uint8_t type, const uint8_t *data, uint8_t len);
void rf24_poll(void);
int  rf24_linked(void);                         /* acked since the last report that went unanswered */
int  rf24_rssi(void);                           /* dongle's strength in dBm (average of its acks), 0 = no link */
void rf24_rssi_add(int dbm);                    /* one received packet's strength (txrx; host tests) */
int  rf24_queued(void);                         /* reports waiting for an ack */
int  rf24_state(void);                          /* BLE_ST_* for the LINK widget */
uint8_t rf24_leds(void);                        /* host lock lights from the dongle's acks (most likely) */
uint16_t rf24_crc16(const uint8_t *p, int n);
uint8_t  rf24_tx_level(uint8_t b, int search);   /* MAC-sector power byte -> level, blank = stock default */
void rf24_build(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1, uint8_t type, uint8_t len, const uint8_t *data);
int  rf24_parse_ack(const uint8_t *p, int n, uint8_t *leds);
int  rf24_diag(uint8_t *out);
int  rf24_keepalive_due(int queued, int tunnel, uint32_t last_send, uint32_t now);   /* stock's 10 ms idle packet */
int  rf24_diag_long(uint8_t *out);            /* diagnostics: the last long packet from the dongle */
int  rf24_diag_log(uint8_t *out, uint8_t start);   /* diagnostics: exchanges after the last tunnel command */
/* command tunnel: VIA app -> dongle (raw HID 0xFF60) -> keyboard and back, as stock (docs/DONGLE_PROTOCOL.md) */
int  rf24_parse_tunnel(const uint8_t *p, int n, uint8_t *data, uint8_t *len);
void rf24_build_reply(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1, const uint8_t *data, uint8_t n);
int  rf24_tunnel_rx(const uint8_t *p, int n);  /* a frame-07 packet from the dongle: 1 = a tunnel packet */
int  rf24_tunnel_packet(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1);   /* 1 = send this, not a report */
int  rf24_tunnel_state(void);                  /* 0 idle, 1 command waiting, 2 reply going out, 3 B7 packets */
int  rf24_host_asleep(void);                    /* 1 once per B3 from the dongle: the PC sleeps (stock: deep sleep ~3 s later) */
int  rf24_b5_packet(uint8_t out[64], uint8_t seq, uint8_t mac0, uint8_t mac1);   /* B4's echo, once */
void rf24_tunnel_tick(void);                   /* the ~10 s timeout (rf24_poll calls it) */
int  rf24_tunnel_take(uint8_t cmd[32]);        /* 1 = a VIA command to run; answer with rf24_tunnel_reply */
void rf24_tunnel_reply(const uint8_t rep[32]);
void rf24_nkro_split(const uint8_t *nk, uint8_t boot[8], uint8_t bitmap[15]);   /* NKRO -> 0x24 + 0x27 */                    /* diagnostics for cmd 0x2F: bytes written (<= 60) */
void ble_sleep_now(int cable_only);            /* ble_sleep.c: deep sleep, wakes (= reboots) on a key / knob /
                                                 * switch / USB cable; cable_only (empty battery): only the cable.
                                                 * Only on battery (no USB power). */

#endif
