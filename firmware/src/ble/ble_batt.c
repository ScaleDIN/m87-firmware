/* M87 battery level, as stock (static RE of 0x20012500 and the ADC set-up at 0x8B60-0x8C78, 2026-11-28).
 *
 * Stock samples GPIO PD1 against GND (analog 0xEB = 0xAF: P = PD1, N = GND), Vref 1.2 V, pre-scale 1/4, with the
 * ADC calibration from flash / efuse (ble_kb_calib loads it). The cell reaches PD1 through a divider: stock's
 * thresholds are 1510 mV = 0 % and 2035 mV = 100 % at the pin (0x113A / 0x1138 in its retention data), about
 * 3.0-4.1 V at the cell if the divider is 1:2. A reading of 1200 mV or less is not trusted.
 * Per reading: 8 ADC codes, sorted, the middle 4 averaged, then the SDK's code-to-mV formula (same as stock's).
 * Percent: linear between the two thresholds. Hysteresis as stock: with USB power (PE3 high) it may only rise,
 * without it only fall; USB power + the charger's "done" output (PC0, active low) for 3 readings = 100 %.
 * Only in Bluetooth builds, once a second from ble_kb_poll. */
#include "tl_common.h"
#include "drivers.h"
#include "ble_kb.h"

#define BAT_MV_EMPTY   1510u                     /* stock [0x113A] */
#define BAT_MV_FULL    2035u                     /* stock [0x1138] */
#define BAT_MV_INVALID 1200u                     /* stock: at or below this the reading is ignored */
#define BAT_PERIOD_US  1000000u
#define BAT_SETTLE     3                         /* first readings taken as they are */
#define BAT_EMPTY_N    30                        /* readings in a row at or below empty, on battery: shut down */

static u8  g_on, g_pct = 100, g_n, g_full_cnt, g_empty_cnt;
static u16 g_mv, g_fake_mv;                      /* g_fake_mv: test reading (cmd 0x2F sub 6), RAM only */
static u32 g_tick;

static void pc0_init(void)
{
    gpio_function_en(GPIO_PC0);
    gpio_output_dis(GPIO_PC0);
    gpio_input_en(GPIO_PC0);
    gpio_set_up_down_res(GPIO_PC0, GPIO_PIN_PULLUP_1M);   /* charger status is usually open-drain */
}

void ble_batt_init(void)
{
    adc_gpio_sample_init(ADC_GPIO_PD1, ADC_VREF_1P2V, ADC_PRESCALE_1F4, ADC_SAMPLE_FREQ_96K);
    pc0_init();
    g_on = 1;
    g_n = 0;
    g_tick = clock_time() - BAT_PERIOD_US * SYSTEM_TIMER_TICK_1US;   /* first reading on the next poll */
}

static u16 read_mv(void)
{
    u16 c[8], t;
    u32 sum = 0;
    int i, j;
    adc_power_on();
    delay_us(200);                               /* let the ADC settle after power-on */
    for (i = 0; i < 8; i++) {
        delay_us(25);                            /* > 2 sample periods at 96 kHz between reads (adc_get_code) */
        c[i] = adc_get_code();
    }
    adc_power_off();
    for (i = 1; i < 8; i++) {                    /* insertion sort, as stock */
        t = c[i];
        for (j = i - 1; j >= 0 && c[j] > t; j--) c[j + 1] = c[j];
        c[j + 1] = t;
    }
    for (i = 2; i < 6; i++) sum += c[i];
    return adc_calculate_voltage((u16)(sum / 4));
}

static u8 mv_to_pct(u16 mv)
{
    if (mv <= BAT_MV_EMPTY) return 0;
    if (mv >= BAT_MV_FULL) return 100;
    return (u8)((u32)(mv - BAT_MV_EMPTY) * 100u / (BAT_MV_FULL - BAT_MV_EMPTY));
}

/* 1 when the percentage changed */
int ble_batt_poll(void)
{
    u8 p, old = g_pct;
    int usb;
    if (!g_on || !clock_time_exceed(g_tick, BAT_PERIOD_US)) return 0;
    g_tick = clock_time();
    g_mv = g_fake_mv ? g_fake_mv : read_mv();
    usb = gpio_get_level(GPIO_PE3) ? 1 : 0;
    if (usb && !gpio_get_level(GPIO_PC0)) {
        if (g_full_cnt < 3) g_full_cnt++;
    } else {
        g_full_cnt = 0;
    }
    /* empty: valid readings at or below stock's 0 % level, on battery, 30 s in a row (a load peak doesn't count) */
    if (!usb && g_mv > BAT_MV_INVALID && g_mv <= BAT_MV_EMPTY) {
        if (g_empty_cnt < BAT_EMPTY_N) g_empty_cnt++;
    } else {
        g_empty_cnt = 0;
    }
    if (g_full_cnt >= 3) {
        g_pct = 100;
    } else if (g_mv > BAT_MV_INVALID) {
        p = mv_to_pct(g_mv);
        if (g_n < BAT_SETTLE) { g_pct = p; g_n++; }
        else if (usb ? p > g_pct : p < g_pct) g_pct = p;
    }
    return g_pct != old;
}

int ble_batt_pct(void) { return g_pct; }
int ble_batt_mv(void)  { return g_mv; }
int ble_batt_empty(void) { return g_empty_cnt >= BAT_EMPTY_N; }
void ble_batt_fake(int mv) { g_fake_mv = (u16)mv; g_n = 0; }   /* 0 = real readings again; gone at the next restart */
