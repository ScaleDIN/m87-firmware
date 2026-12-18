/* usb_dev.c - minimal USB HID device for the safe-shell firmware.
 *
 * Two configurations, chosen once at init:
 *  - safe mode: exactly the v0.2 device (one vendor HID interface = the stock OTA interface);
 *  - keyboard:  the same OTA interface (interface 0, same endpoints and buffers), plus a boot
 *               keyboard (interface 1, EP1 IN), a consumer-control interface (interface 2, EP2 IN),
 *               an NKRO keyboard (interface 3, EP3 IN) and the VIA app's raw HID (interface 4, EP7 IN /
 *               EP6 OUT, usage page 0xFF60; usb_dev.h, via.h). New interfaces only ever go after the existing ones.
 *
 * Modelled on the Telink SDK USB demo (demo/vendor/USB_Demo/application/usbstd/usb.c): the
 * control endpoint is polled from the main loop (setup / data / status phases), descriptors are
 * answered in 8-byte chunks, and the B91 hardware handles SET_ADDRESS by itself.
 * Deliberately NOT included: the SDK's custom-HID "register access" commands (they let a host
 * write arbitrary chip registers).
 */
#include <string.h>
#include "driver.h"
#include "usb_dev.h"

#define EP0_SIZE   8u
#define EP_IN      USB_EDP4_IN
#define EP_OUT     USB_EDP5_OUT
#define EP_LEN     64u
#define EP_KB      USB_EDP1_IN                  /* keyboard mode only: boot keyboard, 8 B */
#define EP_CONS    USB_EDP2_IN                  /* keyboard mode only: consumer control, 2 B */
#define EP_NKRO    USB_EDP3_IN                  /* keyboard mode only: NKRO keyboard, 22 B */
#define EP_KB_BUF   0x80u                       /* USB RAM (256 B): OTA IN 0x00-0x3F, OTA OUT 0x40-0x7F */
#define EP_CONS_BUF 0x88u
#define EP_NKRO_BUF 0x90u                       /* 0x90-0xAF */
#define EP_VIA_IN   USB_EDP7_IN                  /* keyboard mode only: VIA raw HID, 32 B each way */
#define EP_VIA_OUT  USB_EDP6_OUT
#define VIA_LEN     32u
#define EP_VIA_IN_BUF  0xB0u                     /* 0xB0-0xCF */
#define EP_VIA_OUT_BUF 0xD0u                     /* 0xD0-0xEF */
#define NKRO_LEN    22u
#define NKRO_EP_SIZE 32u

/* ---------------------------------------------------------------- descriptors */
static const uint8_t report_desc[] = {          /* copied from the stock firmware (flash 0x20020869) */
    0x06, 0xEF, 0xFF, 0x09, 0x00, 0xA1, 0x01, 0x85, 0x05, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, 0x3F,
    0x75, 0x08, 0x09, 0x01, 0x81, 0x02, 0x09, 0x02, 0x91, 0x02, 0x09, 0x03, 0xB1, 0x02, 0xC0,
};

static uint8_t device_desc[18] = {
    18, 0x01, 0x00, 0x02,        /* USB 2.0 */
    0x00, 0x00, 0x00, EP0_SIZE,  /* class per interface */
    0x0F, 0x32, 0x55, 0x50,      /* VID 0x320F, PID 0x5055 (same as stock, so existing tools find us) */
    0x00, 0x03,                  /* bcdDevice 3.00 (keyboard) / 3.01 (safe mode), set in usb_dev_init */
    1, 2, 3, 1,                  /* strings, 1 configuration */
};

#define CFG_LEN (9 + 9 + 9 + 7 + 7)
static const uint8_t config_desc[CFG_LEN] = {
    9, 0x02, CFG_LEN, 0, 1, 1, 0, 0x80, 50,                        /* 1 interface, bus powered, 100 mA */
    9, 0x04, 0, 0, 2, 0x03, 0x00, 0x00, 0,                        /* HID, no boot protocol */
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(report_desc), 0,   /* HID 1.11, report descriptor */
    7, 0x05, 0x80 | EP_IN, 0x03, EP_LEN, 0, 1,                    /* interrupt IN, 64 B, 1 ms */
    7, 0x05, EP_OUT, 0x03, EP_LEN, 0, 1,                          /* interrupt OUT, 64 B, 1 ms */
};

static const uint8_t kb_report_desc[] = {      /* boot keyboard: modifiers, reserved, LEDs (out), 6 keys */
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26, 0xA4, 0x00, 0x05, 0x07, 0x19, 0x00, 0x29, 0xA4, 0x81, 0x00,
    0xC0,
};

static const uint8_t cons_report_desc[] = {    /* consumer control: one 16-bit usage */
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03,
    0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0,
};

static const uint8_t nkro_report_desc[] = {    /* keyboard bitmap: modifiers, usages 0x00-0xA7, LEDs (out) */
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
    0x19, 0x00, 0x29, 0xA7, 0x75, 0x01, 0x95, 0xA8, 0x81, 0x02,
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
    0xC0,
};

/* VIA raw HID, as QMK's: usage page 0xFF60, usage 0x61, 32-byte input and output reports, no report id */
static const uint8_t via_report_desc[] = {
    0x06, 0x60, 0xFF, 0x09, 0x61, 0xA1, 0x01,
    0x09, 0x62, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, VIA_LEN, 0x75, 0x08, 0x81, 0x02,
    0x09, 0x63, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, VIA_LEN, 0x75, 0x08, 0x91, 0x02,
    0xC0,
};

#define KB_CFG_LEN (9 + (9 + 9 + 7 + 7) + (9 + 9 + 7) + (9 + 9 + 7) + (9 + 9 + 7) + (9 + 9 + 7 + 7))
#define KB_HID_OFF_KB   (9 + 32 + 9)
#define KB_HID_OFF_CONS (KB_HID_OFF_KB + 9 + 7 + 9)
#define KB_HID_OFF_NKRO (KB_HID_OFF_CONS + 9 + 7 + 9)
#define KB_HID_OFF_VIA  (KB_HID_OFF_NKRO + 9 + 7 + 9)
static const uint8_t kb_config_desc[KB_CFG_LEN] = {
    9, 0x02, KB_CFG_LEN, 0, 5, 1, 0, 0x80, 50,                     /* 5 interfaces, bus powered, 100 mA */
    /* interface 0: OTA, identical to the safe-mode interface */
    9, 0x04, 0, 0, 2, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(report_desc), 0,
    7, 0x05, 0x80 | EP_IN, 0x03, EP_LEN, 0, 1,
    7, 0x05, EP_OUT, 0x03, EP_LEN, 0, 1,
    /* interface 1: boot keyboard */
    9, 0x04, 1, 0, 1, 0x03, 0x01, 0x01, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(kb_report_desc), 0,
    7, 0x05, 0x80 | EP_KB, 0x03, 8, 0, 1,
    /* interface 2: consumer control (media keys, knob) */
    9, 0x04, 2, 0, 1, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(cons_report_desc), 0,
    7, 0x05, 0x80 | EP_CONS, 0x03, 8, 0, 1,
    /* interface 3: NKRO keyboard (no boot protocol; BIOSes use interface 1) */
    9, 0x04, 3, 0, 1, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(nkro_report_desc), 0,
    7, 0x05, 0x80 | EP_NKRO, 0x03, NKRO_EP_SIZE, 0, 1,
    /* interface 4: VIA raw HID (usevia.app) */
    9, 0x04, 4, 0, 2, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, sizeof(via_report_desc), 0,
    7, 0x05, 0x80 | EP_VIA_IN, 0x03, VIA_LEN, 0, 1,
    7, 0x05, EP_VIA_OUT, 0x03, VIA_LEN, 0, 1,
};
_Static_assert(sizeof kb_config_desc == KB_CFG_LEN, "config length");

static const uint8_t str_lang[] = {4, 0x03, 0x09, 0x04};
static const uint8_t str_mfr[] = {22, 0x03, 'M', 0, '8', 0, '7', 0, ' ', 0, 'c', 0, 'u', 0, 's', 0, 't', 0, 'o', 0, 'm', 0};
static const uint8_t str_prod[] = {30, 0x03, 'M', 0, '8', 0, '7', 0, ' ', 0, 's', 0, 'a', 0, 'f', 0, 'e', 0, ' ', 0,
                                   's', 0, 'h', 0, 'e', 0, 'l', 0, 'l', 0};
static const uint8_t str_prod_kb[] = {48, 0x03, 'M', 0, '8', 0, '7', 0, ' ', 0, 's', 0, 'a', 0, 'f', 0, 'e', 0, ' ', 0,
                                      's', 0, 'h', 0, 'e', 0, 'l', 0, 'l', 0, ' ', 0,
                                      'k', 0, 'e', 0, 'y', 0, 'b', 0, 'o', 0, 'a', 0, 'r', 0, 'd', 0};
static const uint8_t str_serial[] = {10, 0x03, '0', 0, '0', 0, '0', 0, '1', 0};

/* ---------------------------------------------------------------- control endpoint state */
static struct {
    uint8_t  type, req;
    uint16_t value, index, length;
} setup;
static const uint8_t *g_resp;
static uint16_t g_resp_left, g_resp_total, g_last_chunk;
static int g_stall;
static uint8_t g_config, g_idle;
static volatile uint8_t g_in_toggle;
static usb_out_cb_t g_out_cb;
static int g_kb_mode;                           /* 0 = safe mode (v0.2 device), 1 = keyboard */
static volatile uint8_t g_kb_toggle, g_cons_toggle, g_nkro_toggle, g_via_toggle;
static usb_via_cb_t g_via_cb;
static uint8_t g_kb_protocol = 1;
static uint8_t g_kb_leds;                       /* last LED output report: bit0 Num, bit1 Caps, bit2 Scroll */
static uint8_t g_kb_last[8], g_cons_last[2], g_nkro_last[NKRO_LEN];

static void set_response(const uint8_t *p, uint16_t len)
{
    g_resp = p;
    g_resp_left = len < setup.length ? len : setup.length;
    g_resp_total = g_resp_left;
}

static void send_chunk(void)
{
    uint16_t n = g_resp_left < EP0_SIZE ? g_resp_left : EP0_SIZE;
    usbhw_reset_ctrl_ep_ptr();
    for (uint16_t i = 0; i < n; i++) {
        usbhw_write_ctrl_ep_data(g_resp[i]);
    }
    g_resp += n;
    g_resp_left -= n;
    g_last_chunk = n;
}

static void get_descriptor(int interface_recipient)
{
    uint8_t dtype = setup.value >> 8, idx = setup.value & 0xFF;
    g_resp_left = 0;
    if (interface_recipient) {
        uint8_t intf = setup.index & 0xFF;
        if (intf == 0 && dtype == 0x22) {
            set_response(report_desc, sizeof report_desc);
        } else if (intf == 0 && dtype == 0x21) {
            set_response(&config_desc[18], 9);
        } else if (g_kb_mode && intf == 1 && dtype == 0x22) {
            set_response(kb_report_desc, sizeof kb_report_desc);
        } else if (g_kb_mode && intf == 1 && dtype == 0x21) {
            set_response(&kb_config_desc[KB_HID_OFF_KB], 9);
        } else if (g_kb_mode && intf == 2 && dtype == 0x22) {
            set_response(cons_report_desc, sizeof cons_report_desc);
        } else if (g_kb_mode && intf == 2 && dtype == 0x21) {
            set_response(&kb_config_desc[KB_HID_OFF_CONS], 9);
        } else if (g_kb_mode && intf == 3 && dtype == 0x22) {
            set_response(nkro_report_desc, sizeof nkro_report_desc);
        } else if (g_kb_mode && intf == 3 && dtype == 0x21) {
            set_response(&kb_config_desc[KB_HID_OFF_NKRO], 9);
        } else if (g_kb_mode && intf == 4 && dtype == 0x22) {
            set_response(via_report_desc, sizeof via_report_desc);
        } else if (g_kb_mode && intf == 4 && dtype == 0x21) {
            set_response(&kb_config_desc[KB_HID_OFF_VIA], 9);
        } else {
            g_stall = 1;
        }
        return;
    }
    switch (dtype) {
    case 0x01: set_response(device_desc, sizeof device_desc); break;
    case 0x02:
        if (g_kb_mode) set_response(kb_config_desc, sizeof kb_config_desc);
        else set_response(config_desc, sizeof config_desc);
        break;
    case 0x03:
        if (idx == 0) set_response(str_lang, sizeof str_lang);
        else if (idx == 1) set_response(str_mfr, sizeof str_mfr);
        else if (idx == 2 && g_kb_mode) set_response(str_prod_kb, sizeof str_prod_kb);
        else if (idx == 2) set_response(str_prod, sizeof str_prod);
        else if (idx == 3) set_response(str_serial, sizeof str_serial);
        else g_stall = 1;
        break;
    default: g_stall = 1; break;
    }
}

static void arm_out(void)
{
    usbhw_data_ep_ack(EP_OUT);                  /* ready to receive the next OUT packet */
    if (g_kb_mode) usbhw_data_ep_ack(EP_VIA_OUT);
}

static void handle_request(int is_setup)
{
    usbhw_reset_ctrl_ep_ptr();
    switch (setup.type) {
    case 0x80:                                   /* standard, device-to-host, device */
        if (setup.req == 0x06) {                 /* GET_DESCRIPTOR */
            if (is_setup) get_descriptor(0);
            if (!g_stall) send_chunk();
        } else if (setup.req == 0x08) {          /* GET_CONFIGURATION */
            usbhw_write_ctrl_ep_data(g_config);
        } else if (setup.req == 0x00) {          /* GET_STATUS */
            usbhw_write_ctrl_ep_data(0);
            usbhw_write_ctrl_ep_data(0);
        } else {
            g_stall = 1;
        }
        break;
    case 0x81:                                   /* standard, device-to-host, interface */
        if (setup.req == 0x06) {
            if (is_setup) get_descriptor(1);
            if (!g_stall) send_chunk();
        } else if (setup.req == 0x00) {
            usbhw_write_ctrl_ep_data(0);
            usbhw_write_ctrl_ep_data(0);
        } else {
            g_stall = 1;
        }
        break;
    case 0x00:                                   /* standard, host-to-device, device */
        if (setup.req == 0x09) {                 /* SET_CONFIGURATION */
            g_config = setup.value & 0xFF;
            g_kb_toggle = 0;                     /* a (re)configured endpoint starts at DATA0 */
            g_cons_toggle = 0;
            g_nkro_toggle = 0;
            g_via_toggle = 0;
            if (g_config) arm_out();
        }
        break;
    case 0x01:                                   /* SET_INTERFACE / features: accept */
        break;
    case 0x21:                                   /* HID class, host-to-device */
        if (setup.req == 0x0A) {                 /* SET_IDLE */
            g_idle = setup.value >> 8;
        } else if (setup.req == 0x09) {          /* SET_REPORT: OTA goes over the OUT endpoint; */
            if (!is_setup) {                     /* drain the data stage; keep the keyboard's LED byte */
                for (int i = 0; i < (int)EP0_SIZE; i++) {
                    uint8_t b = usbhw_read_ctrl_ep_data();
                    uint8_t intf = setup.index & 0xFF;     /* both keyboards have the LED byte */
                    if (i == 0 && g_kb_mode && (intf == 1 || intf == 3) && setup.length >= 1) g_kb_leds = b;
                }
            }
        } else if (setup.req == 0x0B) {          /* SET_PROTOCOL: boot = keys on interface 1 only */
            if ((setup.index & 0xFF) == 1) g_kb_protocol = setup.value & 1;
        } else {
            g_stall = 1;
        }
        break;
    case 0xA1:                                   /* HID class, device-to-host */
        if (setup.req == 0x02) {                 /* GET_IDLE */
            usbhw_write_ctrl_ep_data(g_idle);
        } else if (setup.req == 0x03) {          /* GET_PROTOCOL */
            usbhw_write_ctrl_ep_data(((setup.index & 0xFF) == 1) ? g_kb_protocol : 1);
        } else if (setup.req == 0x01) {          /* GET_REPORT */
            static const uint8_t zero_rep[EP_LEN] = {5};   /* OTA: report id 5, zeros */
            if (is_setup) {
                uint8_t intf = setup.index & 0xFF;
                if (g_kb_mode && intf == 1) set_response(g_kb_last, sizeof g_kb_last);
                else if (g_kb_mode && intf == 2) set_response(g_cons_last, sizeof g_cons_last);
                else if (g_kb_mode && intf == 3) set_response(g_nkro_last, sizeof g_nkro_last);
                else if (g_kb_mode && intf == 4) set_response(zero_rep + 1, VIA_LEN);
                else set_response(zero_rep, EP_LEN);
            }
            send_chunk();
        } else {
            g_stall = 1;
        }
        break;
    default:
        g_stall = 1;
        break;
    }
}

static void ctl_setup(void)
{
    reg_usb_sups_cyc_cali = 0x38;
    usbhw_reset_ctrl_ep_ptr();
    setup.type = usbhw_read_ctrl_ep_data();
    setup.req = usbhw_read_ctrl_ep_data();
    setup.value = usbhw_read_ctrl_ep_u16();
    setup.index = usbhw_read_ctrl_ep_u16();
    setup.length = usbhw_read_ctrl_ep_u16();
    g_stall = 0;
    g_resp_left = 0;
    g_resp_total = 0;
    g_last_chunk = 0;
    handle_request(1);
    usbhw_write_ctrl_ep_ctrl(g_stall ? FLD_EP_DAT_STALL : FLD_EP_DAT_ACK);
}

static void ctl_data(void)
{
    reg_usb_sups_cyc_cali = 0x38;
    usbhw_reset_ctrl_ep_ptr();
    g_stall = 0;
    handle_request(0);
    if (g_stall) {
        usbhw_write_ctrl_ep_ctrl(FLD_EP_DAT_STALL);
    } else {
        /* SDK quirk kept verbatim: after a response that is a multiple of the EP0 size and shorter
         * than requested, signal the zero-length packet this way */
        if (g_resp_total && (g_resp_total % EP0_SIZE == 0) && g_last_chunk == 0 && g_resp_total != setup.length) {
            reg_usb_sups_cyc_cali = 0x18;
        }
        usbhw_write_ctrl_ep_ctrl(FLD_EP_DAT_ACK);
    }
}

static void ctl_status(void)
{
    reg_usb_sups_cyc_cali = 0x38;
    usbhw_write_ctrl_ep_ctrl(g_stall ? FLD_EP_STA_STALL : FLD_EP_STA_ACK);
}

/* ---------------------------------------------------------------- public */
uint8_t usb_dev_kb_leds(void)
{
    return g_kb_leds;
}

void usb_dev_init(usb_out_cb_t on_out_report, int keyboard)
{
    g_out_cb = on_out_report;
    g_kb_mode = keyboard ? 1 : 0;
    device_desc[12] = g_kb_mode ? 0x00 : 0x01;   /* bcdDevice 3.00 / 3.01 */
    usbhw_enable_manual_interrupt(FLD_CTRL_EP_AUTO_STD | FLD_CTRL_EP_AUTO_DESC | FLD_CTRL_EP_AUTO_CFG);
    usbhw_reset_wkup_en();
    usbhw_set_irq_mask(USB_IRQ_RESET_MASK | USB_IRQ_SUSPEND_MASK);
    usbhw_set_eps_max_size(EP_LEN);
    usbhw_set_ep_addr(EP_IN, 0x00);
    usbhw_set_ep_addr(EP_OUT, EP_LEN);
    if (g_kb_mode) {
        usbhw_set_ep_addr(EP_KB, EP_KB_BUF);
        usbhw_set_ep_addr(EP_CONS, EP_CONS_BUF);
        usbhw_set_ep_addr(EP_NKRO, EP_NKRO_BUF);
        usbhw_set_ep_addr(EP_VIA_IN, EP_VIA_IN_BUF);
        usbhw_set_ep_addr(EP_VIA_OUT, EP_VIA_OUT_BUF);
        reg_usb_iso_mode &= (uint8_t)~(BIT(EP_VIA_OUT) | BIT(EP_VIA_IN));   /* EP6 / EP7 start isochronous (audio):
                                                                      * VIA needs plain interrupt transfers */
        usbhw_set_eps_en(FLD_USB_EDP4_EN | FLD_USB_EDP5_EN | FLD_USB_EDP1_EN | FLD_USB_EDP2_EN | FLD_USB_EDP3_EN |
                         FLD_USB_EDP6_EN | FLD_USB_EDP7_EN);
    } else {
        usbhw_set_eps_en(FLD_USB_EDP4_EN | FLD_USB_EDP5_EN);
    }
    usb_set_pin(1);                              /* DP/DM to USB; keeps SWire-over-DP available */
    usb_dp_pullup_en(1);
}

void usb_dev_poll(void)
{
    unsigned int irq = usbhw_get_ctrl_ep_irq();
    if (irq & FLD_CTRL_EP_IRQ_SETUP) {
        usbhw_clr_ctrl_ep_irq(FLD_CTRL_EP_IRQ_SETUP);
        ctl_setup();
    }
    if (irq & FLD_CTRL_EP_IRQ_DATA) {
        usbhw_clr_ctrl_ep_irq(FLD_CTRL_EP_IRQ_DATA);
        ctl_data();
    }
    if (irq & FLD_CTRL_EP_IRQ_STA) {
        usbhw_clr_ctrl_ep_irq(FLD_CTRL_EP_IRQ_STA);
        ctl_status();
    }
    if (usbhw_get_irq_status(USB_IRQ_RESET_STATUS)) {
        usbhw_clr_irq_status(USB_IRQ_RESET_STATUS);
        for (int i = 0; i < 8; i++) {
            reg_usb_ep_ctrl(i) = 0;
        }
        g_in_toggle = 0;
        g_kb_toggle = 0;
        g_cons_toggle = 0;
        g_nkro_toggle = 0;
        g_via_toggle = 0;
        g_kb_protocol = 1;                       /* HID: report protocol after a reset */
        g_config = 0;
        arm_out();                               /* SDK note: without this, OUT irqs never come */
    }
    if (usbhw_get_irq_status(USB_IRQ_SUSPEND_STATUS)) {
        usbhw_clr_irq_status(USB_IRQ_SUSPEND_STATUS);
    }
    if (usbhw_get_eps_irq() & BIT(EP_OUT)) {
        uint8_t buf[EP_LEN];
        uint32_t n = reg_usb_ep_ptr(EP_OUT);
        usbhw_clr_eps_irq(BIT(EP_OUT));
        usbhw_reset_ep_ptr(EP_OUT);
        if (n > EP_LEN) n = EP_LEN;
        for (uint32_t i = 0; i < n; i++) {
            buf[i] = usbhw_read_ep_data(EP_OUT);
        }
        if (g_out_cb && n) {
            g_out_cb(buf, n);                    /* may take a while (flash): host waits for our reply */
        }
        arm_out();
    }
    if (g_kb_mode && (usbhw_get_eps_irq() & BIT(EP_VIA_OUT))) {   /* VIA app: 32-byte request, answered in place */
        uint8_t buf[VIA_LEN];
        uint32_t n = reg_usb_ep_ptr(EP_VIA_OUT);
        usbhw_clr_eps_irq(BIT(EP_VIA_OUT));
        usbhw_reset_ep_ptr(EP_VIA_OUT);
        if (n > VIA_LEN) n = VIA_LEN;
        memset(buf, 0, sizeof buf);
        for (uint32_t i = 0; i < n; i++) {
            buf[i] = usbhw_read_ep_data(EP_VIA_OUT);
        }
        if (g_via_cb && n) {
            g_via_cb(buf);
            (void)usb_dev_send_via(buf);
        }
        usbhw_data_ep_ack(EP_VIA_OUT);
    }
}

void usb_dev_set_via(usb_via_cb_t cb)
{
    g_via_cb = cb;
}

int usb_dev_send_via(const uint8_t rep[32])
{
    uint32_t start = stimer_get_tick();
    if (!g_kb_mode || !g_config) {
        return -1;
    }
    while (usbhw_is_ep_busy(EP_VIA_IN)) {        /* the previous answer not collected yet */
        if (stimer_get_tick() - start > 50 * SYSTEM_TIMER_TICK_1MS) {
            return -1;
        }
    }
    reg_usb_ep_ptr(EP_VIA_IN) = 0;
    for (uint32_t i = 0; i < VIA_LEN; i++) {
        reg_usb_ep_dat(EP_VIA_IN) = rep[i];
    }
    reg_usb_ep_ctrl(EP_VIA_IN) = FLD_EP_DAT_ACK | (g_via_toggle ? FLD_USB_EP_DAT1 : FLD_USB_EP_DAT0);
    g_via_toggle ^= 1;
    return 0;
}

#if M87_BLE
static int (*g_in_hook)(const uint8_t *data, uint32_t len);
void usb_dev_set_in_hook(int (*fn)(const uint8_t *data, uint32_t len)) { g_in_hook = fn; }
#endif

int usb_dev_send_in(const uint8_t *data, uint32_t len)
{
    uint32_t start = stimer_get_tick();
#if M87_BLE
    if (g_in_hook) {                             /* Bluetooth build: the reply may belong to the Bluetooth host */
        int r = g_in_hook(data, len);
        if (r != -2) return r;
    }
#endif
    if (!g_config) {
        return -1;
    }
    while (usbhw_is_ep_busy(EP_IN)) {            /* previous IN packet not collected yet */
        if (stimer_get_tick() - start > 50 * SYSTEM_TIMER_TICK_1MS) {
            return -1;
        }
    }
    reg_usb_ep_ptr(EP_IN) = 0;
    for (uint32_t i = 0; i < len && i < EP_LEN; i++) {
        reg_usb_ep_dat(EP_IN) = data[i];
    }
    reg_usb_ep_ctrl(EP_IN) = FLD_EP_DAT_ACK | (g_in_toggle ? FLD_USB_EP_DAT1 : FLD_USB_EP_DAT0);
    g_in_toggle ^= 1;
    return 0;
}

int usb_dev_configured(void)
{
    return g_config != 0;
}

/* Non-blocking: -1 if not in keyboard mode, not configured, or the previous packet is still queued. */
static int send_small(unsigned ep, volatile uint8_t *toggle, const uint8_t *data, uint32_t len)
{
    if (!g_kb_mode || !g_config || usbhw_is_ep_busy(ep)) {
        return -1;
    }
    reg_usb_ep_ptr(ep) = 0;
    for (uint32_t i = 0; i < len; i++) {
        reg_usb_ep_dat(ep) = data[i];
    }
    reg_usb_ep_ctrl(ep) = FLD_EP_DAT_ACK | (*toggle ? FLD_USB_EP_DAT1 : FLD_USB_EP_DAT0);
    *toggle ^= 1;
    return 0;
}

int usb_dev_send_keyboard(const uint8_t rep[8])
{
    if (send_small(EP_KB, &g_kb_toggle, rep, 8) != 0) {
        return -1;
    }
    for (int i = 0; i < 8; i++) g_kb_last[i] = rep[i];
    return 0;
}

int usb_dev_send_consumer(uint16_t usage)
{
    uint8_t d[2] = {(uint8_t)usage, (uint8_t)(usage >> 8)};
    if (send_small(EP_CONS, &g_cons_toggle, d, 2) != 0) {
        return -1;
    }
    g_cons_last[0] = d[0];
    g_cons_last[1] = d[1];
    return 0;
}

int usb_dev_send_nkro(const uint8_t rep[NKRO_LEN])
{
    if (send_small(EP_NKRO, &g_nkro_toggle, rep, NKRO_LEN) != 0) {
        return -1;
    }
    for (uint32_t i = 0; i < NKRO_LEN; i++) g_nkro_last[i] = rep[i];
    return 0;
}

int usb_dev_boot_protocol(void)
{
    return g_kb_protocol == 0;
}

void usb_dev_disconnect(void)
{
    usb_dp_pullup_en(0);
}
