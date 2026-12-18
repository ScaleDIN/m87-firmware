/* lcd_status.c - status-page renderer (lcd_status.h). Mirrored line by line in webui/ui/screen.js for the settings
 * page's preview: keep the two in step (test_lcd.py compares them pixel for pixel through the browser check). */
#include <string.h>
#include "lcd_core.h"
#include "lcd_font.h"
#include "lcd_status.h"

#define MAX_RR    40
#define MAX_TX    40
#define MAX_RING  4
#define MAX_GRAPH 2

typedef struct { int16_t x0, y0, x1, y1; uint8_t r; uint16_t c; } rrect_t;          /* r: corner radius px */
typedef struct { int16_t x, base, y0, y1; const lcd_font_t *f; uint16_t c; char s[20]; } text_t;   /* y0-y1: ink rows */
typedef struct { int32_t cx8, cy8, rin8, rout8; uint8_t k; uint16_t on, off; } ring_t; /* 1/8 px; k/60 lit */
typedef struct { int16_t x0, y0, x1, y1, bw, gap; uint16_t c; uint8_t h[LCD_HIST_MIN]; } graph_t;

static rrect_t rr[MAX_RR];
static text_t tx[MAX_TX];
static ring_t rg[MAX_RING];
static graph_t gr[MAX_GRAPH];
static int nrr, ntx, nrg, ngr;
static uint8_t bg_top[3], bg_bot[3];
static uint16_t pal[LCD_SCR_COLORS];

static const char *const WDAY[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const MON[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

static uint16_t rgb565(const uint8_t c[3])
{
    return (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3));
}

/* ---------------------------------------------------------------- text */
static const lcd_glyph_t *glyph(const lcd_font_t *f, char ch)   /* binary search: the tables sit in flash */
{
    int lo = 0, hi = f->n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint8_t c = f->g[mid].ch;
        if (c == (uint8_t)ch) return &f->g[mid];
        if (c < (uint8_t)ch) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

static int ink_end(const lcd_glyph_t *g)     /* right end of the ink, relative to the next pen position */
{
    return g->w ? g->xo + g->w - g->adv : 0;
}

static int text_width(const lcd_font_t *f, const char *s)
{
    int w = 0;
    const lcd_glyph_t *last = 0;
    for (; *s; s++) {
        const lcd_glyph_t *g = glyph(f, *s);
        if (!g) continue;
        w += g->adv;
        last = g;
    }
    if (last) {                              /* the last glyph: to the end of its ink */
        int e = ink_end(last);
        if (last->ch >= '0' && last->ch <= '9' && f->dink > e) e = f->dink;   /* the widest digit: fixed width */
        w += e;
    }
    return w * f->scale;
}

static int adv_of(const lcd_font_t *f, char ch)
{
    const lcd_glyph_t *g = glyph(f, ch);
    return g ? g->adv * f->scale : 0;
}

/* the widget's font family (colour byte bits 4-6); text falls back to the round family's */
static const lcd_family_t *fam;
#define DF   (fam->digits)
#define NDF  (fam->nd)
#define TF   (fam->nt ? fam->text : lcd_families[0].text)
#define NTF  (fam->nt ? fam->nt : lcd_families[0].nt)

/* largest font of the list whose cap height <= max_cap and in which s is <= max_w wide; 0 if none */
static const lcd_font_t *fit(const lcd_font_t *const *list, int n, const char *s, int max_w, int max_cap)
{
    for (int i = n - 1; i >= 0; i--) {
        if (list[i]->cap <= max_cap && text_width(list[i], s) <= max_w) return list[i];
    }
    return 0;
}

static void add_text(int x, int base, const lcd_font_t *f, uint16_t c, const char *s)
{
    text_t *t;
    unsigned i = 0;
    if (!f || ntx >= MAX_TX) return;
    t = &tx[ntx++];
    t->x = (int16_t)x;
    t->base = (int16_t)base;
    t->f = f;
    t->c = c;
    t->y0 = 32767;
    t->y1 = -32768;
    for (; s[i] && i < sizeof t->s - 1; i++) {
        const lcd_glyph_t *g = glyph(f, s[i]);
        t->s[i] = s[i];
        if (g && g->h) {
            int top = base + g->yo * f->scale, bot = top + g->h * f->scale;
            if (top < t->y0) t->y0 = (int16_t)top;
            if (bot > t->y1) t->y1 = (int16_t)bot;
        }
    }
    t->s[i] = 0;
}

static void add_rrect(int x0, int y0, int x1, int y1, int r, uint16_t c)
{
    rrect_t *q;
    if (nrr >= MAX_RR || x1 <= x0 || y1 <= y0) return;
    if (2 * r > x1 - x0) r = (x1 - x0) / 2;
    if (2 * r > y1 - y0) r = (y1 - y0) / 2;
    q = &rr[nrr++];
    q->x0 = (int16_t)x0; q->y0 = (int16_t)y0; q->x1 = (int16_t)x1; q->y1 = (int16_t)y1;
    q->r = (uint8_t)r;
    q->c = c;
}

static char *put2(char *p, unsigned v)
{
    *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    return p;
}

static char *put_str(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    return p;
}

static char *put_num(char *p, uint32_t v, int sep)    /* decimal, thousands separated by commas */
{
    char tmp[16];
    int n = 0, d = 0;
    do {
        if (sep && d && d % 3 == 0) tmp[n++] = ',';
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
        d++;
    } while (v);
    while (n) *p++ = tmp[--n];
    return p;
}

/* ---------------------------------------------------------------- widgets */
typedef struct { int x0, y0, x1, y1; } box_t;          /* inner box (4 px / 3 px inside the grid cells) */

static int imin(int a, int b) { return a < b ? a : b; }

static void w_clock(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    char hh[4], mm[4], ss[4], *p;
    const char *ampm = 0;
    const lcd_font_t *fd = 0, *fs = 0, *fa = 0;
    int gap, wid = 0, x, base, colon_adv;
    unsigned h = m->hour % 24;
    if (w->opt & 1) {
        ampm = h < 12 ? "AM" : "PM";
        h = h % 12 ? h % 12 : 12;
    }
    if (m->time_ok) {
        p = (w->opt & 1) && h < 10 ? (hh[0] = (char)('0' + h), hh + 1) : put2(hh, h);
        *p = 0;
        *put2(mm, m->min % 60) = 0;
        *put2(ss, m->sec % 60) = 0;
    } else {
        strcpy(hh, "--");
        strcpy(mm, "--");
        strcpy(ss, "--");
        ampm = 0;
    }
    /* the largest digit font where hours, colon, minutes (+ seconds, AM / PM) fit the box */
    for (int i = NDF - 1; i >= 0; i--) {
        const lcd_font_t *f = DF[i];
        if (f->cap > b.y1 - b.y0) continue;
        gap = f->cap / 10 + 1;
        fs = 0;
        fa = 0;
        wid = text_width(f, hh) + gap + adv_of(f, ':') + text_width(f, mm);
        if (w->opt & 2) {
            for (int j = i - 1; j >= 0 && !fs; j--) {
                if (DF[j]->cap * 100 <= f->cap * 48) fs = DF[j];
            }
            if (fs) wid += gap + text_width(fs, ss);
        }
        if (ampm) {
            for (int j = NTF - 1; j >= 0 && !fa; j--) {
                if (TF[j]->cap * 100 <= f->cap * 34) fa = TF[j];
            }
            if (!fa) fa = TF[0];
            if (!fs) wid += gap + text_width(fa, ampm);
        }
        if (wid <= b.x1 - b.x0) {
            fd = f;
            break;
        }
    }
    if (!fd) return;
    gap = fd->cap / 10 + 1;
    x = b.x0 + (b.x1 - b.x0 - wid) / 2;
    base = b.y0 + (b.y1 - b.y0 + fd->cap) / 2;
    colon_adv = adv_of(fd, ':');
    add_text(x, base, fd, pal[w->color], hh);
    x += text_width(fd, hh) + gap;
    add_text(x, base, fd, m->time_ok ? pal[w->arg] : pal[LCD_C_DIM], ":");
    x += colon_adv;
    add_text(x, base, fd, pal[w->color], mm);
    x += text_width(fd, mm) + gap;
    if (fs) add_text(x, base, fs, pal[LCD_C_MUTED], ss);
    if (ampm && fa) {
        if (fs) add_text(x, base - fd->cap + fa->cap, fa, pal[LCD_C_MUTED], ampm);   /* above the seconds */
        else add_text(x, base - fd->cap + fa->cap, fa, pal[LCD_C_MUTED], ampm);
    }
}

/* one line in the largest font of the list that fits the box */
static void line_in(const lcd_font_t *const *list, int n, box_t b, const char *s, int align, uint16_t c)
{
    const lcd_font_t *f = fit(list, n, s, b.x1 - b.x0, b.y1 - b.y0);
    int tw, x;
    if (!f) return;
    tw = text_width(f, s);
    x = align == 0 ? b.x0 : align == 1 ? b.x0 + (b.x1 - b.x0 - tw) / 2 : b.x1 - tw;
    add_text(x, b.y0 + (b.y1 - b.y0 + f->cap) / 2, f, c, s);
}

static void w_text_line(const lcd_widget_t *w, box_t b, const char *s, int align, uint16_t c)
{
    (void)w;
    line_in(TF, NTF, b, s, align, c);
}

static void w_date(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    char s[20], *p = s;
    if (!m->time_ok) {
        w_text_line(w, b, "CLOCK NOT SET", 0, pal[LCD_C_DIM]);
        return;
    }
    switch (w->opt) {
    case 0: p = put_str(p, WDAY[m->wday % 7]); *p++ = ' '; /* fall through */
    case 1: p = put_num(p, m->day, 0); *p++ = ' '; p = put_str(p, MON[(m->month + 11) % 12]); break;
    case 2: p = put_str(p, WDAY[m->wday % 7]); break;
    case 3: p = put2(p, m->day); *p++ = '.'; p = put2(p, m->month); *p++ = '.'; p = put_str(p, "20");
            p = put2(p, m->year); break;
    default: p = put_str(p, "20"); p = put2(p, m->year); *p++ = '-'; p = put2(p, m->month); *p++ = '-';
             p = put2(p, m->day); break;
    }
    *p = 0;
    if (w->opt >= 3 && !fam->nt) line_in(DF, NDF, b, s, 0, pal[w->color]);   /* all digits: a digit-only family's own */
    else w_text_line(w, b, s, 0, pal[w->color]);
}

/* a number in a digit font with a small label after it, right-aligned */
static void w_value(const lcd_widget_t *w, box_t b, uint32_t v, int sep, const char *label, uint16_t vc)
{
    char s[16];
    const lcd_font_t *fd, *fl = 0;
    int lw, vw, base;
    *put_num(s, v, sep) = 0;
    for (int i = NDF - 1; i >= 0; i--) {
        fd = DF[i];
        if (fd->cap > b.y1 - b.y0) continue;
        fl = 0;
        for (int j = NTF - 1; j >= 0 && !fl; j--) {
            if (TF[j]->cap * 100 <= fd->cap * 60) fl = TF[j];
        }
        if (!fl) fl = TF[0];
        lw = text_width(fl, label);
        vw = text_width(fd, s);
        if (vw + fd->cap / 4 + 3 + lw <= b.x1 - b.x0) {
            base = b.y0 + (b.y1 - b.y0 + fd->cap) / 2;
            add_text(b.x1 - lw, base, fl, pal[LCD_C_MUTED], label);
            add_text(b.x1 - lw - fd->cap / 4 - 3 - vw, base, fd, vc, s);
            return;
        }
    }
    (void)w;
    /* too small for a digit font: one text line */
    {
        char t[24], *p = put_str(t, s);
        *p++ = ' ';
        *put_str(p, label) = 0;
        w_text_line(w, b, t, 2, vc);
    }
}

static void w_ring(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    ring_t *r;
    int d = imin(b.x1 - b.x0, b.y1 - b.y0), rout, th;
    if (nrg >= MAX_RING || d < 8) return;
    r = &rg[nrg++];
    rout = d * 4;                                   /* 1/8 px: radius = d / 2 */
    th = d < 30 ? 16 : d * 8 * 15 / 200;            /* ring width ~7.5 % of the diameter, at least 2 px */
    r->cx8 = (b.x0 + b.x1) * 4;
    r->cy8 = (b.y0 + b.y1) * 4;
    r->rout8 = rout - 4;
    r->rin8 = rout - 4 - th;
    r->k = m->time_ok ? (uint8_t)(m->sec % 60 + 1) : 0;
    r->on = pal[w->color];
    r->off = pal[LCD_C_PANEL];
    if (w->opt & 1) {
        char s[4];
        int inner = r->rin8 / 8;
        const lcd_font_t *f;
        if (m->time_ok) *put2(s, m->sec % 60) = 0;
        else strcpy(s, "--");
        f = fit(DF, NDF, s, inner * 3 / 2, inner);
        if (f) add_text(r->cx8 / 8 - text_width(f, s) / 2, r->cy8 / 8 + f->cap / 2, f, pal[LCD_C_TEXT], s);
    }
}

static void w_locks(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    static const char *const name[3] = {"CAPS", "NUM", "SCRL"};
    static const uint8_t led[3] = {0x02, 0x01, 0x04};
    int n = 0, row, cw, ch, x, y;
    const lcd_font_t *lf;
    for (int i = 0; i < 3; i++) n += (w->opt >> i) & 1;
    if (!n) return;
    row = (b.x1 - b.x0 - (n - 1) * 6) / n >= 34;       /* side by side if each chip gets 34 px */
    if (row) {
        cw = (b.x1 - b.x0 - (n - 1) * 6) / n;
        ch = imin(b.y1 - b.y0, 26);
    } else {
        cw = b.x1 - b.x0;
        ch = imin((b.y1 - b.y0 - (n - 1) * 4) / n, 26);
    }
    if (ch < 10) return;
    {                                               /* one label size for every chip: the widest label decides */
        const char *widest = (w->opt & 5) ? "CAPS" : "NUM";
        lf = fit(TF, NTF, widest, cw - 8, ch - 10);
        if (!lf) lf = fit(TF, NTF, widest, cw - 4, ch - 4);
    }
    x = b.x0;
    y = row ? b.y0 + (b.y1 - b.y0 - ch) / 2 : b.y0 + (b.y1 - b.y0 - (n * ch + (n - 1) * 4)) / 2;
    for (int i = 0; i < 3; i++) {
        int on;
        if (!((w->opt >> i) & 1)) continue;
        on = (m->leds & led[i]) != 0;
        add_rrect(x, y, x + cw, y + ch, ch * 4 / 11, on ? pal[w->color] : pal[LCD_C_PANEL]);
        if (lf) {
            add_text(x + (cw - text_width(lf, name[i])) / 2, y + (ch + lf->cap) / 2, lf,
                     on ? pal[LCD_C_BG_TOP] : pal[LCD_C_DIM], name[i]);
        }
        if (row) x += cw + 6;
        else y += ch + 4;
    }
}

/* one chip with a label: the LOCKS chip shape, filled with `fill`, label in `tc` */
static void chip(box_t b, int cw, const char *s, uint16_t fill, uint16_t tc)
{
    int ch = imin(b.y1 - b.y0, 26), y;
    const lcd_font_t *lf;
    if (ch < 10 || cw < 10) return;
    y = b.y0 + (b.y1 - b.y0 - ch) / 2;
    lf = fit(TF, NTF, s, cw - 8, ch - 10);
    if (!lf) lf = fit(TF, NTF, s, cw - 4, ch - 4);
    add_rrect(b.x0, y, b.x0 + cw, y + ch, ch * 4 / 11, fill);
    if (lf) add_text(b.x0 + (cw - text_width(lf, s)) / 2, y + (ch + lf->cap) / 2, lf, tc, s);
}

/* LINK: "USB" or "BT1".."BT3", lit when connected, blinking while pairing / waiting; opt bit0: the state beside it */
static void w_link(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    static const char *const st[4] = {"OFF", "PAIRING", "WAITING", "ON"};
    char name[5] = "USB";
    int on, cw = b.x1 - b.x0;
    unsigned k = m->link_st & 3u;
    if (m->link >= 1 && m->link <= 3) { name[0] = 'B'; name[1] = 'T'; name[2] = (char)('0' + m->link); }
    else if (m->link == 4) memcpy(name, "2.4G", 5);
    on = k == 3 || ((k == 1 || k == 2) && m->blink);
    if ((w->opt & 1) && cw >= 80) cw = imin(cw * 2 / 5, 60);
    if (cw < 34 && cw < b.x1 - b.x0) cw = imin(34, b.x1 - b.x0);
    chip(b, cw, name, on ? pal[w->color] : pal[LCD_C_PANEL], on ? pal[LCD_C_BG_TOP] : pal[LCD_C_DIM]);
    if ((w->opt & 1) && cw < b.x1 - b.x0 - 12) {
        box_t t = b;
        t.x0 = b.x0 + cw + 6;
        t.y0 = b.y0 + (b.y1 - b.y0 - imin(b.y1 - b.y0, 26)) / 2;
        t.y1 = t.y0 + imin(b.y1 - b.y0, 26);
        line_in(TF, NTF, t, st[k], 0, pal[k == 3 ? LCD_C_TEXT : LCD_C_MUTED]);
    }
}

/* OS: "WIN" or "MAC" in a lit chip; with the Win key lock on (Windows mode, mac bit1) a padlock before "WIN",
 * three rounded rectangles: the shackle, its opening in the chip colour, the body */
static void w_os(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    int cw = b.x1 - b.x0, ch = imin(b.y1 - b.y0, 26), y, lh, lw, bh, t, gap, tw, x, ly, sx0, sx1, sy1;
    const lcd_font_t *lf;
    uint16_t fill = pal[w->color], ink = pal[LCD_C_BG_TOP];
    if ((m->mac & 1) || !(m->mac & 2)) {
        chip(b, cw, (m->mac & 1) ? "MAC" : "WIN", fill, ink);
        return;
    }
    if (ch < 10 || cw < 10) return;
    y = b.y0 + (b.y1 - b.y0 - ch) / 2;
    lh = ch * 7 / 10;                               /* the padlock's height: shackle + body */
    lw = lh * 7 / 10;
    bh = lh / 2;
    t = lw / 5 < 1 ? 1 : lw / 5;                    /* shackle thickness: the opening stays visible on small chips */
    gap = ch / 8 < 2 ? 2 : ch / 8;
    lf = fit(TF, NTF, "WIN", cw - 8 - lw - gap, ch - 10);
    if (!lf) lf = fit(TF, NTF, "WIN", cw - 4 - lw - gap, ch - 4);
    tw = lf ? gap + text_width(lf, "WIN") : 0;
    x = b.x0 + (cw - lw - tw) / 2;
    ly = y + (ch - lh) / 2;
    sx0 = x + lw / 8;
    sx1 = x + lw - lw / 8;
    sy1 = ly + lh - bh + bh / 2;
    add_rrect(b.x0, y, b.x0 + cw, y + ch, ch * 4 / 11, fill);
    add_rrect(sx0, ly, sx1, sy1, (sx1 - sx0) / 2, ink);
    add_rrect(sx0 + t, ly + t, sx1 - t, sy1, (sx1 - sx0 - 2 * t) / 2, fill);
    add_rrect(x, ly + lh - bh, x + lw, ly + lh, lw / 6 < 1 ? 1 : lw / 6, ink);
    if (lf) add_text(x + lw + gap, y + (ch + lf->cap) / 2, lf, ink, "WIN");
}

/* BATT: a battery icon filled to the level; opt bit0 the percentage beside it */
static void w_batt(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    char t[5];
    int bw = b.x1 - b.x0, ih = imin(b.y1 - b.y0, 26), cw = bw, nub, r, y, x1;
    unsigned p = m->bat;
    if (ih < 10) return;
    if ((w->opt & 1) && bw >= 80) cw = imin(bw * 2 / 5, 60);
    cw = imin(cw, ih * 3);                          /* keeps the shape of a battery in a wide box */
    if (cw < 16) return;
    y = b.y0 + (b.y1 - b.y0 - ih) / 2;
    nub = ih / 6 < 2 ? 2 : ih / 6;
    r = ih / 5;
    x1 = b.x0 + cw - nub;
    add_rrect(b.x0, y, x1, y + ih, r, pal[LCD_C_DIM]);                                   /* case */
    add_rrect(b.x0 + 2, y + 2, x1 - 2, y + ih - 2, r > 2 ? r - 2 : 0, pal[LCD_C_PANEL]);  /* inside */
    add_rrect(x1, y + ih / 3, x1 + nub, y + ih - ih / 3, 0, pal[LCD_C_DIM]);              /* terminal */
    if (p <= 100) {
        int fw = (x1 - 4 - (b.x0 + 4)) * (int)p / 100;
        if (p && fw < 2) fw = 2;
        if (fw > 0) add_rrect(b.x0 + 4, y + 4, b.x0 + 4 + fw, y + ih - 4, r > 4 ? r - 4 : 0,
                              pal[p <= 20 ? LCD_C_ACCENT2 : w->color]);
    }
    if ((w->opt & 1) && cw < bw - 12) {
        box_t tb = b;
        int n = 0;
        if (p <= 100) {
            if (p >= 100) t[n++] = '1';
            if (p >= 10) t[n++] = (char)('0' + p / 10 % 10);
            t[n++] = (char)('0' + p % 10);
            t[n++] = '%';
        } else {
            t[n++] = '-';
            t[n++] = '-';
        }
        t[n] = 0;
        tb.x0 = b.x0 + cw + 6;
        tb.y0 = y;
        tb.y1 = y + ih;
        line_in(TF, NTF, tb, t, 0, pal[p <= 100 ? LCD_C_TEXT : LCD_C_MUTED]);
    }
}

/* SIGNAL: 4 bars rising to the right, lit up to the strength; opt bit0 the dBm beside it */
int lcd_sig_bars(int rssi)
{
    return !rssi ? 0 : rssi >= -60 ? 4 : rssi >= -70 ? 3 : rssi >= -80 ? 2 : rssi >= -90 ? 1 : 0;
}

static void w_sig(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    char t[5];
    int bw = b.x1 - b.x0, ih = imin(b.y1 - b.y0, 26), cw = bw, gap, barw, y, i, r = m->rssi, lit = lcd_sig_bars(r);
    if (ih < 10) return;
    if ((w->opt & 1) && bw >= 60) cw = imin(bw * 2 / 5, 40);
    cw = imin(cw, ih * 3 / 2);
    gap = cw / 12 < 1 ? 1 : cw / 12;
    barw = (cw - 3 * gap) / 4;
    if (barw < 2) return;
    cw = 4 * barw + 3 * gap;
    y = b.y0 + (b.y1 - b.y0 - ih) / 2;
    for (i = 0; i < 4; i++) {
        int x0 = b.x0 + i * (barw + gap), h = ih * (i + 1) / 4;
        add_rrect(x0, y + ih - h, x0 + barw, y + ih, barw > 4 ? 1 : 0,
                  pal[i >= lit ? LCD_C_DIM : lit <= 1 ? LCD_C_ACCENT2 : w->color]);
    }
    if ((w->opt & 1) && cw < bw - 12) {
        box_t tb = b;
        int n = 0, v = r < -99 ? 99 : -r;
        t[n++] = '-';
        if (r) {
            if (v >= 10) t[n++] = (char)('0' + v / 10);
            t[n++] = (char)('0' + v % 10);
        } else {
            t[n++] = '-';
        }
        t[n] = 0;
        tb.x0 = b.x0 + cw + 6;
        tb.y0 = y;
        tb.y1 = y + ih;
        line_in(TF, NTF, tb, t, 0, pal[r ? LCD_C_TEXT : LCD_C_MUTED]);
    }
}

static void w_graph(const lcd_widget_t *w, const lcd_status_t *m, box_t b)
{
    graph_t *g;
    int top = 20, bw;
    if (ngr >= MAX_GRAPH) return;
    g = &gr[ngr++];
    bw = (b.x1 - b.x0) / LCD_HIST_MIN;
    if (bw < 1) bw = 1;
    g->bw = (int16_t)bw;
    g->gap = (int16_t)(bw >= 3 ? 1 : 0);
    g->x1 = (int16_t)b.x1;
    g->x0 = (int16_t)(b.x1 - bw * LCD_HIST_MIN);
    g->y0 = (int16_t)b.y0;
    g->y1 = (int16_t)b.y1;
    g->c = pal[w->color];
    for (int i = 0; i < LCD_HIST_MIN; i++) {
        if (m->hist[i] > top) top = m->hist[i];
    }
    for (int i = 0; i < LCD_HIST_MIN; i++) {             /* bar heights in px, at least 1 px for the baseline */
        int h = m->hist[i] * (b.y1 - b.y0) / top;
        g->h[i] = (uint8_t)(h < 1 ? 1 : h);
    }
    add_rrect(g->x0, b.y1, b.x1, b.y1 + 1, 0, pal[LCD_C_DIM]);   /* baseline under the bars */
}

static int g_page;

void lcd_status_begin(const lcd_status_t *m, const lcd_screen_t *s, int page)
{
    nrr = ntx = nrg = ngr = 0;
    memcpy(bg_top, s->colors[LCD_C_BG_TOP], 3);
    memcpy(bg_bot, s->colors[LCD_C_BG_BOT], 3);
    for (int i = 0; i < LCD_SCR_COLORS; i++) pal[i] = rgb565(s->colors[i]);
    if (page < 0 || page >= s->npages || page >= LCD_SCR_PAGES) page = 0;
    g_page = page;
    if (m->pop[0]) {                                  /* pop-up: a panel with the message (and a level bar) only */
        char t[sizeof m->pop + 1];
        box_t b = {24, 34, 216, m->pop_bar ? 74 : 100};
        memcpy(t, m->pop, sizeof m->pop);
        t[sizeof m->pop] = 0;
        fam = &lcd_families[0];
        add_rrect(10, 22, 230, 113, 12, pal[LCD_C_PANEL]);
        line_in(TF, NTF, b, t, 1, pal[LCD_C_TEXT]);
        if (m->pop_bar) {
            const int w = 180 * (m->pop_bar - 1) / 254;
            add_rrect(30, 84, 210, 96, 6, pal[LCD_C_DIM]);
            if (w > 0) add_rrect(30, 84, 30 + (w < 12 ? 12 : w), 96, 6, m->pop_col ? m->pop_col : pal[LCD_C_ACCENT]);
        }
        return;
    }
    for (int i = 0; i < LCD_SCR_WIDGETS; i++) {
        const lcd_widget_t *w = &s->w[page][i];
        lcd_widget_t wc;
        box_t b;
        if (w->type == LCD_W_NONE || w->type >= LCD_W_TYPES || w->x + w->w > LCD_GRID_COLS ||
            w->y + w->h > LCD_GRID_ROWS || !w->w || !w->h) {
            continue;
        }
        wc = *w;
        wc.color = (uint8_t)(w->color & 7);           /* bits 4-5: font family */
        fam = &lcd_families[((w->color >> 4) & 7) % LCD_FAMILIES];
        w = &wc;
        b.x0 = w->x * 20 + 4;
        b.x1 = (w->x + w->w) * 20 - 4;
        b.y0 = w->y * 45 / 2 + 3;
        b.y1 = (w->y + w->h) * 45 / 2 - 3;
        switch (w->type) {
        case LCD_W_CLOCK: w_clock(w, m, b); break;
        case LCD_W_DATE: w_date(w, m, b); break;
        case LCD_W_RING: w_ring(w, m, b); break;
        case LCD_W_LOCKS: w_locks(w, m, b); break;
        case LCD_W_WPM: w_value(w, b, m->wpm > 999 ? 999u : m->wpm, 0, "WPM", m->wpm ? pal[w->color] : pal[LCD_C_DIM]); break;
        case LCD_W_KEYS: w_value(w, b, m->keys_today, 1, "KEYS", pal[w->color]); break;
        case LCD_W_GRAPH: w_graph(w, m, b); break;
        case LCD_W_LINK: w_link(w, m, b); break;
        case LCD_W_OS: w_os(w, m, b); break;
        case LCD_W_BATT: w_batt(w, m, b); break;
        case LCD_W_SIG: w_sig(w, m, b); break;
        case LCD_W_TEXT: {
            char t[LCD_SCR_TEXTLEN + 1];
            memcpy(t, s->text[w->arg % LCD_SCR_TEXTS], LCD_SCR_TEXTLEN);
            t[LCD_SCR_TEXTLEN] = 0;
            if (t[0]) w_text_line(w, b, t, w->opt, pal[w->color]);
            break;
        }
        case LCD_W_PANEL:
            add_rrect(b.x0 - 2, b.y0 - 2, b.x1 + 2, b.y1 + 2, 8, pal[w->color]);
            break;
        case LCD_W_LINE:
            if (b.x1 - b.x0 >= b.y1 - b.y0) add_rrect(b.x0, (b.y0 + b.y1) / 2, b.x1, (b.y0 + b.y1) / 2 + 1, 0, pal[w->color]);
            else add_rrect((b.x0 + b.x1) / 2, b.y0, (b.x0 + b.x1) / 2 + 1, b.y1, 0, pal[w->color]);
            break;
        default: break;
        }
    }
}

int lcd_status_same(const lcd_status_t *a, const lcd_status_t *b)
{
    return a->time_ok == b->time_ok && a->hour == b->hour && a->min == b->min && a->sec == b->sec &&
           a->wday == b->wday && a->day == b->day && a->month == b->month && a->year == b->year &&
           a->leds == b->leds && a->wpm == b->wpm && a->keys_today == b->keys_today &&
           memcmp(a->hist, b->hist, sizeof a->hist) == 0 && memcmp(a->pop, b->pop, sizeof a->pop) == 0 &&
           a->pop_bar == b->pop_bar && a->pop_col == b->pop_col && a->link == b->link && a->link_st == b->link_st &&
           a->blink == b->blink && a->mac == b->mac && a->bat == b->bat &&
           a->rssi == b->rssi;
}

/* ---------------------------------------------------------------- raster (integer only) */
static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static void gradient(uint16_t *line, int y)
{
    int ch[3];
    for (int k = 0; k < 3; k++) {
        ch[k] = bg_top[k] * 16 + (bg_bot[k] - bg_top[k]) * 16 * y / (LCD_H - 1);   /* 8.4 fixed point */
    }
    for (int x = 0; x < LCD_W; x++) {
        int d = bayer[y & 3][x & 3];
        int r = (ch[0] + d * 8) >> 7, g = (ch[1] + d * 4) >> 6, b = (ch[2] + d * 8) >> 7;
        if (r > 31) r = 31;
        if (g > 63) g = 63;
        if (b > 31) b = 31;
        line[x] = (uint16_t)(r << 11 | g << 5 | b);
    }
}

static uint16_t blend(uint16_t b, uint16_t f, unsigned a)   /* a: 0..16 */
{
    unsigned br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    unsigned fr = f >> 11, fg = (f >> 5) & 63, fb = f & 31;
    if (a >= 16) return f;
    br = (br * (16 - a) + fr * a + 8) >> 4;
    bg = (bg * (16 - a) + fg * a + 8) >> 4;
    bb = (bb * (16 - a) + fb * a + 8) >> 4;
    return (uint16_t)(br << 11 | bg << 5 | bb);
}

/* 16 samples per pixel, at (8x + 2i + 1, 8y + 2j + 1) / 8 */
static unsigned rr_cover(const rrect_t *q, int x, int y)
{
    int r8 = q->r * 8, n = 0;
    int ax = q->x0 * 8 + r8, bx = q->x1 * 8 - r8, ay = q->y0 * 8 + r8, by = q->y1 * 8 - r8;
    int px = x * 8 + 4, py = y * 8 + 4;
    if (!q->r || ((px - 4 >= ax && px + 4 <= bx) || (py - 4 >= ay && py + 4 <= by))) return 16;
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            int sx = x * 8 + 2 * i + 1, sy = y * 8 + 2 * j + 1, dx = 0, dy = 0;
            if (sx < ax) dx = ax - sx;
            else if (sx > bx) dx = sx - bx;
            if (sy < ay) dy = ay - sy;
            else if (sy > by) dy = sy - by;
            if (dx * dx + dy * dy <= r8 * r8) n++;
        }
    }
    return (unsigned)n;
}

/* clockwise from 12 o'clock, is (dx, dy) before k/60 of a turn? (screen coordinates, y down) */
static int ring_lit(int dx, int dy, int k)
{
    int ex, ey;
    long long c;
    if (k >= 60) return 1;
    if (k <= 0) return 0;
    ex = lcd_ring_vec[k][0];
    ey = lcd_ring_vec[k][1];
    c = (long long)dx * ey - (long long)dy * ex;        /* > 0: the end is clockwise of the point */
    if (k <= 30) return dx >= 0 && !(dx == 0 && dy > 0) && c > 0;
    return (dx > 0 || (dx == 0 && dy < 0)) || c > 0;
}

static void ring_row(const ring_t *r, uint16_t *line, int y)
{
    int x0 = (r->cx8 - r->rout8) / 8 - 1, x1 = (r->cx8 + r->rout8) / 8 + 1;
    int ri2 = r->rin8 * r->rin8, ro2 = r->rout8 * r->rout8;
    if (y * 8 + 8 < r->cy8 - r->rout8 || y * 8 > r->cy8 + r->rout8) return;
    for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < LCD_W; x++) {
        int n = 0;
        for (int j = 0; j < 4; j++) {
            for (int i = 0; i < 4; i++) {
                int dx = x * 8 + 2 * i + 1 - r->cx8, dy = y * 8 + 2 * j + 1 - r->cy8, d2 = dx * dx + dy * dy;
                if (d2 >= ri2 && d2 <= ro2) n++;
            }
        }
        if (n) {
            int dx = x * 8 + 4 - r->cx8, dy = y * 8 + 4 - r->cy8;
            line[x] = blend(line[x], ring_lit(dx, dy, r->k) ? r->on : r->off, (unsigned)n);
        }
    }
}

static void row(uint16_t *line, int y)
{
    const uint8_t *fd = lcd_font_data();
    gradient(line, y);
    for (int i = 0; i < nrr; i++) {
        const rrect_t *q = &rr[i];
        if (y < q->y0 || y >= q->y1) continue;
        for (int x = q->x0 < 0 ? 0 : q->x0; x < q->x1 && x < LCD_W; x++) {
            line[x] = blend(line[x], q->c, rr_cover(q, x, y));
        }
    }
    for (int i = 0; i < nrg; i++) ring_row(&rg[i], line, y);
    for (int i = 0; i < ngr; i++) {
        const graph_t *g = &gr[i];
        if (y < g->y0 || y >= g->y1) continue;
        for (int k = 0; k < LCD_HIST_MIN; k++) {
            if (y < g->y1 - g->h[k]) continue;
            for (int x = g->x0 + k * g->bw; x < g->x0 + (k + 1) * g->bw - g->gap && x < LCD_W; x++) {
                if (x >= 0) line[x] = g->c;
            }
        }
    }
    for (int i = 0; i < ntx && fd; i++) {               /* no font pack: no text */
        const text_t *t = &tx[i];
        const lcd_font_t *f = t->f;
        int pen = t->x;
        const int k = f->scale;
        if (y < t->y0 || y >= t->y1) continue;       /* no glyph lookups on rows the text doesn't reach */
        for (const char *s = t->s; *s; s++) {
            const lcd_glyph_t *g = glyph(f, *s);
            int gx, gy, bpr, r;
            if (!g) continue;
            gx = pen + g->xo * k;
            gy = t->base + g->yo * k;
            pen += g->adv * k;
            if (y < gy || y >= gy + g->h * k) continue;
            bpr = (g->w + 1) / 2;
            r = (y - gy) / k;
            for (int i2 = 0; i2 < g->w * k; i2++) {
                int c = i2 / k;
                uint8_t b = fd[f->poff + g->off + r * bpr + c / 2];
                unsigned a = (c & 1) ? (b & 15u) : (b >> 4);
                int x = gx + i2;
                if (a && x >= 0 && x < LCD_W) line[x] = blend(line[x], t->c, a == 15 ? 16 : a);
            }
        }
    }
}

void lcd_status_rows(uint8_t *fb, int y0, int y1)
{
    uint16_t line[LCD_W];
    (void)g_page;
    if (y0 < 0) y0 = 0;
    if (y1 > LCD_H) y1 = LCD_H;
    for (int y = y0; y < y1; y++) {
        uint8_t *o = fb + (uint32_t)y * LCD_W * 2u;
        row(line, y);
        for (int x = 0; x < LCD_W; x++) {
            o[2 * x] = (uint8_t)(line[x] >> 8);
            o[2 * x + 1] = (uint8_t)line[x];
        }
    }
}
