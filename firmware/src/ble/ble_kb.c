/* M87 Bluetooth keyboard with three host slots (see ble_kb.h). Stack init after tl_ble_sdk's
 * vendor/acl_peripheral_demo (app.c / app_buffer.c, Apache-2.0), cut down to one peripheral link, no power
 * management yet, no Telink BLE OTA (our USB updater is the only one), no debug log. */
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "vendor/common/ble_flash.h"

#include "ble_att.h"
#include "ble_kb.h"

#define PER_MAX        1                                   /* one host connected at a time, as stock */
#define BOND_MAX       4                                   /* 3 slots + one being replaced */
#define RX_OCTETS      27
#define TX_OCTETS      27
#define RX_FIFO_SIZE   CAL_LL_ACL_RX_FIFO_SIZE(RX_OCTETS)
#define RX_FIFO_NUM    8
#define TX_FIFO_SIZE   CAL_LL_ACL_TX_FIFO_SIZE(TX_OCTETS)
#define TX_FIFO_NUM    9
#define ATT_RX_MTU     72                                  /* settings channel: 63-byte reports + 3 (ATT) */
#define L2CAP_BUF      CAL_L2CAP_BUFF_SIZE(ATT_RX_MTU)

_attribute_ble_data_retention_ static u8 acl_rx_fifo[RX_FIFO_SIZE * RX_FIFO_NUM];
_attribute_ble_data_retention_ static u8 acl_tx_fifo[TX_FIFO_SIZE * TX_FIFO_NUM * PER_MAX];
_attribute_ble_data_retention_ static u8 l2cap_rx_buf[PER_MAX * L2CAP_BUF];
_attribute_ble_data_retention_ static u8 l2cap_tx_buf[PER_MAX * L2CAP_BUF];

/* advertising data; the name digit and the flags change with the slot (adv_apply) */
static u8 adv_data[] = {
    8, DT_COMPLETE_LOCAL_NAME, 'M', '8', '7', ' ', 'B', 'T', '1',
    2, DT_FLAGS, 0x06,                                     /* 0x06 discoverable / 0x04 not, no BR/EDR */
    3, DT_APPEARANCE, 0xC1, 0x03,                          /* 0x03C1 HID keyboard */
    5, DT_INCOMPLETE_LIST_16BIT_SERVICE_UUID, 0x12, 0x18, 0x0F, 0x18,   /* HID 0x1812, battery 0x180F */
};
#define ADV_NAME_DIGIT 8
#define ADV_FLAGS      11
static u8 scan_rsp[] = {
    8, DT_COMPLETE_LOCAL_NAME, 'M', '8', '7', ' ', 'B', 'T', '1',
};

/* ---------------------------------------------------------------- slot table (flash 0xF6000, one sector)
 * Records of 32 bytes appended until the sector is full, then it is erased and starts over; the last valid one
 * counts. [0] 'S' [1] 'L' [2] version 2 [3] selected slot, then per slot [valid | GATT_DB_VER << 4][addr type][addr 6] (4..27),
 * [28..31] CRC-32 (zlib, kb_cfg_crc32) of bytes 0..27. A lost table only forgets which host is on which slot
 * (each slot is then discoverable again); the bonding keys themselves stay in the stack's area. */
#define TAB_REC   32u
#define TAB_VER   2u                                       /* 1 = v0.10 bench layout (stack given the whole 8 KB) */
#define TAB_N     (0x1000u / TAB_REC)
typedef struct { u8 valid, type, addr[6], db; } slot_host_t;
/* Version of the GATT table (ble_att.c). Bump it whenever attributes are added, removed or moved: a host bonded
 * under another version gets "Service Changed" on its next reconnection. 1 = v0.10 (keyboard + media), 2 = + the
 * settings report. Kept per slot in the valid byte's high nibble (records from before have 0). */
#define GATT_DB_VER 2u
static u8 g_slot;
static slot_host_t g_host[BLE_SLOTS];
static u32 g_tab_next;                                     /* next free record, TAB_N = sector full */
static int g_tab_ok;                                       /* a version-2 record was found */

extern uint32_t kb_cfg_crc32(uint32_t crc, const uint8_t *p, uint32_t n);   /* kb_cfg.c */
void ble_glue_init(void);                                  /* ble_glue.c: flash write guard */

static void tab_encode(u8 r[TAB_REC])
{
    u32 c;
    int k;
    r[0] = 'S'; r[1] = 'L'; r[2] = TAB_VER; r[3] = g_slot;
    for (k = 0; k < BLE_SLOTS; k++) {
        r[4 + 8 * k] = (u8)(g_host[k].valid ? (1u | (g_host[k].db & 0x0Fu) << 4) : 0u);
        r[5 + 8 * k] = g_host[k].type;
        memcpy(&r[6 + 8 * k], g_host[k].addr, 6);
    }
    c = kb_cfg_crc32(0, r, 28);
    r[28] = (u8)c; r[29] = (u8)(c >> 8); r[30] = (u8)(c >> 16); r[31] = (u8)(c >> 24);
}

static void tab_load(void)
{
    u8 r[TAB_REC];
    u32 i, j;
    int k;
    g_slot = 0;
    g_tab_ok = 0;
    memset(g_host, 0, sizeof g_host);
    g_tab_next = TAB_N;
    for (i = 0; i < TAB_N; i++) {
        int blank = 1;
        flash_read_page(M87_BLE_SLOT_ADDR + i * TAB_REC, TAB_REC, r);
        for (j = 0; j < TAB_REC; j++) if (r[j] != 0xFF) blank = 0;
        if (blank) { g_tab_next = i; break; }
        if (r[0] == 'S' && r[1] == 'L' && r[2] == TAB_VER && r[3] < BLE_SLOTS &&
            kb_cfg_crc32(0, r, 28) == ((u32)r[28] | (u32)r[29] << 8 | (u32)r[30] << 16 | (u32)r[31] << 24)) {
            g_slot = r[3];
            g_tab_ok = 1;
            for (k = 0; k < BLE_SLOTS; k++) {
                g_host[k].valid = (r[4 + 8 * k] & 0x0Fu) == 1;
                g_host[k].db = (u8)(r[4 + 8 * k] >> 4);
                g_host[k].type = r[5 + 8 * k];
                memcpy(g_host[k].addr, &r[6 + 8 * k], 6);
            }
        }
    }
}

static void tab_save(void)
{
    u8 r[TAB_REC];
    u32 a;
    tab_encode(r);
    if (g_tab_next >= TAB_N) {
        flash_erase_sector(M87_BLE_SLOT_ADDR);
        g_tab_next = 0;
    }
    a = M87_BLE_SLOT_ADDR + g_tab_next * TAB_REC;          /* 32-byte records never cross a 256-byte page */
    if (a >= M87_BLE_SLOT_ADDR && a + TAB_REC <= M87_BLE_SLOT_ADDR + 0x1000u) flash_page_program(a, TAB_REC, r);
    g_tab_next++;
}

/* ---------------------------------------------------------------- state */
static volatile u16 g_conn;          /* connection handle, 0 = none */
static u8 g_peer_type, g_peer[6];    /* address of the connected host (as it connected) */
static u8 g_base[6];                 /* static random address of slot 0; slot k: byte 0 + k */
static int g_up, g_pending;          /* g_pending: advertising has to be set up again once disconnected */
static void vendor_rx(const u8 *data, u32 len);           /* settings channel, below */
/* passkey entry: the host shows a 6-digit code, the user types it here and presses Enter */
static u8  g_sc_drop;                                      /* Service Changed sent: drop the link soon */
static u8  g_new_bond;                                     /* bonded just now: tell the host once security is up */
static u8  g_bat_last = 255;                               /* level last put in the battery characteristic */
static u8  g_bat_push;                                     /* new link: send the battery level once (host caches it) */
static u32 g_sc_tick;
/* Only an encrypted link gets key reports or settings: a host that knows a slot's address could otherwise connect
 * without pairing and subscribe. A slot that has a host also refuses new pairings (hold its key 3 s to re-pair),
 * and drops a link that hasn't encrypted with the stored keys within BT_ENC_WAIT_US. */
#define BT_ENC_WAIT_US 10000000u
static u8  g_secure;                                       /* this link is encrypted (bonded keys or new pairing) */
static u8  g_refuse;                                       /* drop this link (pairing on a slot that has a host) */
static u32 g_conn_tick;
static u8  g_pk_on, g_pk_n;
static u16 g_pk_conn;
static u32 g_pk_val;


extern u32 _IRAM_BSS_VMA_START, _IRAM_BSS_VMA_END;         /* m87_ble.link */

_attribute_ram_code_ void rf_irq_handler(void)
{
    blc_sdk_irq_handler();
}
PLIC_ISR_REGISTER(rf_irq_handler, IRQ_ZB_RT)

_attribute_ram_code_ void stimer_irq_handler(void)
{
    blc_sdk_irq_handler();
}
PLIC_ISR_REGISTER(stimer_irq_handler, IRQ_SYSTIMER)

static void adv_apply(void)
{
    u8 a[6];
    memcpy(a, g_base, 6);
    a[0] = (u8)(a[0] + g_slot);
    adv_data[ADV_NAME_DIGIT] = scan_rsp[ADV_NAME_DIGIT] = (u8)('1' + g_slot);
    adv_data[ADV_FLAGS] = g_host[g_slot].valid ? 0x04 : 0x06;   /* only an empty slot shows up in "add device" */
    ble_att_set_slot(g_slot);
    blc_ll_setAdvEnable(BLC_ADV_DISABLE);
    blc_ll_setRandomAddr(a);
    blc_ll_setAdvData(adv_data, sizeof adv_data);
    blc_ll_setScanRspData(scan_rsp, sizeof scan_rsp);
    blc_ll_setAdvParam(ADV_INTERVAL_30MS, ADV_INTERVAL_35MS, ADV_TYPE_CONNECTABLE_UNDIRECTED, OWN_ADDRESS_RANDOM,
                       0, NULL, BLT_ENABLE_ADV_ALL, ADV_FP_NONE);
    blc_ll_setAdvEnable(BLC_ADV_ENABLE);
}

static void drop_link_then_readvertise(void)
{
    g_pending = 1;
    if (g_conn) blc_ll_disconnect(g_conn, HCI_ERR_REMOTE_USER_TERM_CONN);   /* adv_apply after the event */
}

static int controller_event(u32 h, u8 *p, int n)
{
    (void)n;
    if (!(h & HCI_FLAG_EVENT_BT_STD)) return 0;
    if ((h & 0xFF) == HCI_EVT_DISCONNECTION_COMPLETE) {
        g_conn = 0;
        g_secure = 0;
        g_refuse = 0;
        g_pk_on = 0;
        g_new_bond = 0;
        ble_att_subscribe(0);
        g_pending = 1;                                     /* advertise again, maybe on another slot */
    } else if ((h & 0xFF) == HCI_EVT_LE_META && p[0] == HCI_SUB_EVT_LE_CONNECTION_COMPLETE) {
        hci_le_connectionCompleteEvt_t *e = (hci_le_connectionCompleteEvt_t *)p;
        if (e->status == BLE_SUCCESS && e->role == ACL_ROLE_PERIPHERAL) {
            g_conn = e->connHandle;
            g_conn_tick = clock_time();
            g_secure = 0;
            g_refuse = 0;
            g_bat_push = 1;
            g_peer_type = e->peerAddrType;
            memcpy(g_peer, e->peerAddr, 6);
        }
    }
    return 0;
}

static int host_event(u32 h, u8 *para, int n)
{
    (void)n;
    if ((h & 0xFF) == GAP_EVT_SMP_TK_REQUEST_PASSKEY) {
        g_pk_conn = ((gap_smp_TkReqPassKeyEvt_t *)para)->connHandle;
        g_pk_on = 1;
        g_pk_n = 0;
        g_pk_val = 0;
        return 0;
    }
    if ((h & 0xFF) == GAP_EVT_SMP_PAIRING_BEGIN) {
        gap_smp_pairingBeginEvt_t *e = (gap_smp_pairingBeginEvt_t *)para;
        if (e->connHandle == g_conn && g_host[g_slot].valid) g_refuse = 1;   /* dropped from ble_kb_poll */
        return 0;
    }
    if ((h & 0xFF) == GAP_EVT_SMP_PAIRING_FAIL) {
        g_pk_on = 0;
        return 0;
    }
    if ((h & 0xFF) == GAP_EVT_SMP_SECURITY_PROCESS_DONE) {
        gap_smp_securityProcessDoneEvt_t *e = (gap_smp_securityProcessDoneEvt_t *)para;
        if (e->connHandle == g_conn && !g_refuse) g_secure = 1;
        if (e->connHandle == g_conn && e->re_connect) {
            slot_host_t *s = &g_host[g_slot];
            ble_att_subscribe(1);                          /* a bonded host is back */
            if (s->valid && s->db != GATT_DB_VER && ble_att_service_changed(g_conn) == 0) {
                s->db = GATT_DB_VER;                       /* told once; it re-reads the table */
                tab_save();
                g_sc_drop = 1;                             /* and a clean reconnection a moment later */
                g_sc_tick = clock_time();
            }
        } else if (e->connHandle == g_conn && g_new_bond) {
            /* A fresh pairing: the host may still hold a table cached from an older build under this address (its
             * cache can outlive "unpair"; BtBridge read the report map at its old handle, 2026-11-28). Tell it once,
             * then the same clean reconnection, so its HID layer parses the map again. Costs one quick reconnect. */
            g_new_bond = 0;
            if (ble_att_service_changed(g_conn) == 0) {
                g_sc_drop = 1;
                g_sc_tick = clock_time();
            }
        }
        return 0;
    }
    if ((h & 0xFF) == GAP_EVT_SMP_PAIRING_SUCCESS) {
        gap_smp_pairingSuccessEvt_t *e = (gap_smp_pairingSuccessEvt_t *)para;
        slot_host_t *s = &g_host[g_slot];
        g_pk_on = 0;
        if (e->connHandle != g_conn || !e->bonding) return 0;
        /* a new host on this slot (empty slot, re-pair, or its old host forgot us): the slot's previous keys go */
        if (s->valid && (s->type != g_peer_type || memcmp(s->addr, g_peer, 6))) {
            blc_smp_deleteBondingPeripheralInfo_by_PeerMacAddress(s->type, s->addr);
        }
        s->valid = 1;
        s->db = GATT_DB_VER;
        s->type = g_peer_type;
        memcpy(s->addr, g_peer, 6);
        tab_save();
        g_new_bond = 1;                                    /* Service Changed at SECURITY_PROCESS_DONE, next */
    }
    return 0;
}

static int gatt_data(u16 conn, u8 *pkt)
{
    (void)conn; (void)pkt;
    return 0;
}

/* Public address from stock's MAC sector, read only. Never written: if it were blank we'd use a random one for
 * this power-up instead of storing it (the SDK's blc_initMacAddress would program 0xFF000). */
static void load_mac(u8 pub[6], u8 rnd[6])
{
    u8 m[8];
    int i, blank = 1;
    flash_read_page(CFG_ADR_MAC_1M_FLASH, 8, m);
    for (i = 0; i < 6; i++) if (m[i] != 0xFF) blank = 0;
    if (blank) generateRandomNum(6, m);
    for (i = 0; i < 6; i++) pub[i] = m[i];
    for (i = 0; i < 6; i++) rnd[i] = pub[i];
    if (m[6] != 0xFF || m[7] != 0xFF) { rnd[3] = m[6]; rnd[4] = m[7]; }
    rnd[0] &= 0xFC;                                        /* room for the slot number in byte 0 */
    rnd[5] |= 0xC0;                                        /* static random address: top two bits set */
}

void ble_kb_calib(void)
{
    blc_readFlashSize_autoConfigCustomFlashSector();
    blc_app_loadCustomizedParameters_normal();             /* RF / ADC calibration from 0xFE000, read only */
}

int ble_kb_init(void)
{
    u8 pub[6];
    u32 *p;

    for (p = &_IRAM_BSS_VMA_START; p < &_IRAM_BSS_VMA_END; p++) *p = 0;   /* our startup doesn't clear it */

    ble_diag_step(DIAG_BT_START);
    ble_glue_init();                                       /* before anything in the stack can write */
    rf_drv_ble_init();
    ble_diag_step(DIAG_RF);
    random_generator_init();
    load_mac(pub, g_base);
    tab_load();
    if (!g_tab_ok) {
        /* No version-2 slot table: first start of this layout (or a blank area). Start the whole Bluetooth area
         * over once: the stack's two pairing areas and our slot table (with the v0.10 layout no bond was ever
         * saved, and the stack's mark at 0xF5FF0 would now sit in its backup area). Then one v2 record, so this
         * happens only once. All three sectors are ours (RECOVERY.md rule 5). */
        flash_erase_sector(M87_BLE_SMP_ADDR);
        flash_erase_sector(M87_BLE_SMP_ADDR + 0x1000u);
        flash_erase_sector(M87_BLE_SLOT_ADDR);
        memset(g_host, 0, sizeof g_host);
        g_slot = 0;
        g_tab_next = 0;
        tab_save();
        g_tab_ok = 1;
    }

    blc_ll_initBasicMCU();
    ble_diag_step(DIAG_MCU);
    blc_ll_initStandby_module(pub);
    ble_diag_step(DIAG_STANDBY);
    blc_ll_initLegacyAdvertising_module();
    blc_ll_initAclConnection_module();
    blc_ll_initAclPeriphrRole_module();
    blc_ll_setMaxConnectionNumber(0, PER_MAX);
    blc_ll_setAclConnMaxOctetsNumber(RX_OCTETS, TX_OCTETS, TX_OCTETS);
    blc_ll_initAclConnRxFifo(acl_rx_fifo, RX_FIFO_SIZE, RX_FIFO_NUM);
    blc_ll_initAclPeriphrTxFifo(acl_tx_fifo, TX_FIFO_SIZE, TX_FIFO_NUM, PER_MAX);

    blc_hci_registerControllerDataHandler(blc_l2cap_pktHandler);
    blc_hci_registerControllerEventHandler(controller_event);
    blc_hci_setEventMask_cmd(HCI_EVT_MASK_DISCONNECTION_COMPLETE);
    blc_hci_le_setEventMask_cmd(HCI_LE_EVT_MASK_CONNECTION_COMPLETE | HCI_LE_EVT_MASK_CONNECTION_UPDATE_COMPLETE);

    blc_gap_init();
    blc_l2cap_initAclPeripheralBuffer(l2cap_rx_buf, L2CAP_BUF, l2cap_tx_buf, L2CAP_BUF);
    blc_att_setPeripheralRxMtuSize(ATT_RX_MTU);
    my_gatt_init();
    ble_att_set_vendor_rx(vendor_rx);
    blc_gatt_register_data_handler(gatt_data);

    /* half: the stack adds a backup area of the same size right after it (ble_flash.h), so both stay inside
     * 0xF4000-0xF5FFF. Given the whole 8 KB (v0.10 bench builds) its backup was 0xF6000-0xF7FFF. */
    blc_smp_configPairingSecurityInfoStorageAddressAndSize(M87_BLE_SMP_ADDR, M87_BLE_SMP_SIZE / 2);
    blc_smp_setBondingDeviceMaxNumber(0, BOND_MAX);
    blc_smp_setSecurityLevel_central(No_Security);
    blc_smp_setSecurityLevel_periphr(Unauthenticated_Pairing_with_Encryption);
    /* We can type: a host that shows a code (Windows, BtBridge) gets passkey entry, as stock; a host that can't
     * show one still pairs with "Just Works" */
    blc_smp_setIoCapability_periphr(IO_CAPABILITY_KEYBOARD_ONLY);
    blc_smp_smpParamInit();
    ble_diag_step(DIAG_SMP);
    blc_gap_registerHostEventHandler(host_event);
    blc_gap_setEventMask(GAP_EVT_MASK_SMP_PAIRING_BEGIN | GAP_EVT_MASK_SMP_PAIRING_SUCCESS |
                         GAP_EVT_MASK_SMP_PAIRING_FAIL | GAP_EVT_MASK_SMP_SECURITY_PROCESS_DONE |
                         GAP_EVT_MASK_SMP_TK_REQUEST_PASSKEY);

    if (blc_contr_checkControllerInitialization() != INIT_SUCCESS ||
        blc_host_checkHostInitialization() != INIT_SUCCESS) {
        return -1;                                         /* stay USB-only; never spin here (watchdog) */
    }
    ble_diag_step(DIAG_CHECK);

    rf_set_power_level_index(RF_POWER_P0dBm);
    adv_apply();
    core_interrupt_enable();                               /* the stack runs from the RF + system-timer IRQs */
    ble_diag_step(DIAG_ADV);
    g_up = 1;
    return 0;
}

void ble_kb_poll(void)
{
    if (!g_up) return;
    blc_sdk_main_loop();
    /* Battery level: notify on a change, and once on every new link. Windows doesn't read the value again on a
     * reconnection; it shows what it last got, so a level measured before it connected never reached it. */
    if (ble_batt_mv() && ble_batt_pct() != g_bat_last) {   /* main.c polls ble_batt */
        g_bat_last = (u8)ble_batt_pct();
        ble_att_set_battery(g_bat_last);
        g_bat_push = 1;
    }
    if (g_bat_push && ble_kb_connected() && ble_att_battery_enabled() && ble_batt_mv() &&
        blc_gatt_pushHandleValueNotify(g_conn, BATT_LEVEL_INPUT_DP_H, (u8[]){(u8)ble_batt_pct()}, 1) == BLE_SUCCESS)
        g_bat_push = 0;
    if (g_conn && !g_pending && (g_refuse ||
                   (!g_secure && g_host[g_slot].valid && clock_time_exceed(g_conn_tick, BT_ENC_WAIT_US)))) {
        g_refuse = 0;
        g_secure = 0;
        blc_ll_disconnect(g_conn, HCI_ERR_AUTH_FAILURE);   /* advertises again on the same slot after the event */
        g_conn_tick = clock_time();                        /* once; the disconnect event clears g_conn */
    }
    if (g_sc_drop && clock_time_exceed(g_sc_tick, 3000000)) {   /* 3 s after Service Changed: reconnect afresh */
        g_sc_drop = 0;
        if (g_conn) drop_link_then_readvertise();
    }
    if (g_pending && !g_conn) {
        g_pending = 0;
        adv_apply();
    }
}

int ble_kb_connected(void)
{
    return g_up && g_conn && g_secure && !g_pending && ble_att_keys_enabled();   /* g_pending: switching, old link going */
}

int ble_kb_send_keyboard(const uint8_t rep[8])
{
    if (!ble_kb_connected()) return -1;
    return blc_gatt_pushHandleValueNotify(g_conn, HID_NORMAL_KB_REPORT_INPUT_DP_H, (u8 *)rep, 8) == BLE_SUCCESS
               ? 0 : -1;
}

int ble_kb_send_consumer(uint16_t usage)
{
    u8 v[2];
    if (!g_up || !g_conn || !g_secure || g_pending || !ble_att_consumer_enabled()) return -1;
    v[0] = (u8)usage;
    v[1] = (u8)(usage >> 8);
    return blc_gatt_pushHandleValueNotify(g_conn, HID_CONSUME_REPORT_INPUT_DP_H, v, 2) == BLE_SUCCESS ? 0 : -1;
}

uint8_t ble_kb_host_leds(void)
{
    return ble_kb_connected() ? ble_att_host_leds() : 0;
}

int ble_kb_slot(void)
{
    return g_slot;
}

/* SIGNAL widget: the host's strength in dBm (the link layer's running average), 0 = not connected. The SDK returns
 * it as a u8: taken as signed dBm, or as dBm + 110 if that reads positive (older Telink stacks) */
int ble_kb_rssi(void)
{
    int r;
    if (!g_up || !g_conn || !ble_kb_connected()) return 0;
    r = (signed char)blc_ll_getAclLatestAvgRSSI(g_conn);
    if (r >= 0) r = r ? r - 110 : 0;
    return r < -127 ? -127 : r > -1 ? -1 : r;
}

int ble_kb_state(void)
{
    if (!g_up) return BLE_ST_OFF;
    if (ble_kb_connected()) return BLE_ST_CONNECTED;
    return g_host[g_slot].valid ? BLE_ST_WAITING : BLE_ST_PAIRING;
}

void ble_kb_select(int slot)
{
    if (!g_up || slot < 0 || slot >= BLE_SLOTS || slot == g_slot) return;
    g_slot = (u8)slot;
    tab_save();
    drop_link_then_readvertise();
}

void ble_kb_repair(void)
{
    slot_host_t *s = &g_host[g_slot];
    if (!g_up) return;
    if (s->valid) blc_smp_deleteBondingPeripheralInfo_by_PeerMacAddress(s->type, s->addr);
    s->valid = 0;
    tab_save();
    drop_link_then_readvertise();
}

void ble_kb_disconnect(void)
{
    uint32_t t;
    if (!g_up || !g_conn) return;
    blc_ll_disconnect(g_conn, HCI_ERR_REMOTE_USER_TERM_CONN);
    t = clock_time();
    while (g_conn && !clock_time_exceed(t, 60000)) {      /* up to 60 ms for the terminate to go out */
        blc_sdk_main_loop();
        wd_clear();
    }
}

/* ---------------------------------------------------------------- settings channel (report 5)
 * Writes from the host are queued here (the stack's callback runs inside blc_sdk_main_loop) and handed to main.c
 * one at a time; replies go out as notifications. Up to 8 commands wait; more are dropped (the page waits for each
 * reply anyway). */
#define VQ_N 8
static u8 vq[VQ_N][64];
static u8 vq_len[VQ_N];
static u8 vq_head, vq_cnt;

static void vendor_rx(const u8 *data, u32 len)
{
    u8 *q;
    if (vq_cnt >= VQ_N || !g_secure) return;              /* settings only from an encrypted (paired) host */
    q = vq[(vq_head + vq_cnt) % VQ_N];
    q[0] = 5;                                              /* as the USB report: [5][cmd][len][0][payload] */
    memcpy(q + 1, data, len);
    if (len < 63) memset(q + 1 + len, 0, 63 - len);
    vq_len[(vq_head + vq_cnt) % VQ_N] = 64;
    vq_cnt++;
}

int ble_kb_vendor_pop(uint8_t rep[64])
{
    if (!vq_cnt) return 0;
    memcpy(rep, vq[vq_head], 64);
    vq_head = (u8)((vq_head + 1) % VQ_N);
    vq_cnt--;
    return 1;
}

int ble_kb_send_vendor(const uint8_t rep[64])
{
    if (!g_up || !g_conn || !g_secure || !ble_att_vendor_enabled()) return -1;
    return blc_gatt_pushHandleValueNotify(g_conn, HID_VENDOR_REPORT_INPUT_DP_H, (u8 *)rep + 1, 63) == BLE_SUCCESS ? 0 : 1;
}

/* ---------------------------------------------------------------- passkey entry */
int ble_kb_passkey_active(void)
{
    return g_up && g_conn && g_pk_on;
}

/* one key press (HID usage) while the host waits for the code: digits (row and keypad), Backspace, Enter */
void ble_kb_passkey_key(uint8_t k)
{
    int d = -1;
    if (!ble_kb_passkey_active()) return;
    if (k >= 0x1E && k <= 0x26) d = k - 0x1E + 1;          /* 1-9 */
    else if (k == 0x27) d = 0;
    else if (k >= 0x59 && k <= 0x61) d = k - 0x59 + 1;     /* keypad 1-9 */
    else if (k == 0x62) d = 0;
    if (d >= 0 && g_pk_n < 6) {
        g_pk_val = g_pk_val * 10u + (u32)d;
        g_pk_n++;
    } else if (k == 0x2A && g_pk_n) {                      /* Backspace */
        g_pk_val /= 10u;
        g_pk_n--;
    } else if ((k == 0x28 || k == 0x58) && g_pk_n) {       /* Enter: send it (a wrong code just fails the pairing) */
        blc_smp_setTK_by_PasskeyEntry(g_pk_conn, g_pk_val);
        g_pk_on = 0;
    }
}

/* "CODE ------" .. "CODE 123456" for the screen (the font has no underscore) */
void ble_kb_passkey_text(char out[16])
{
    u32 v = g_pk_val;
    int i;
    memcpy(out, "CODE ------", 12);
    for (i = g_pk_n - 1; i >= 0; i--) { out[5 + i] = (char)('0' + v % 10u); v /= 10u; }
}
