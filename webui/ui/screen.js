/* screen.js - the status-page renderer for the settings page's preview: a line-by-line copy of
   firmware/src/lcd_status.c (layout + integer-only rasteriser) and firmware/src/lcd_screen.c (defaults, checks), so the
   preview shows the keyboard's pixels exactly. Keep it in step with the C files: firmware/host/check_parity.py
   compares the two through the browser. Fonts: fonts.js (M87F), generated with lcd_font.c. */
const M87S = (() => {
  const W = 240, H = 135, COLS = 12, ROWS = 6, PAGES = 4, WIDGETS = 12, TEXTS = 4, TEXTLEN = 16, COLORS = 8, HIST = 30;
  const T = { NONE: 0, CLOCK: 1, DATE: 2, RING: 3, LOCKS: 4, WPM: 5, KEYS: 6, GRAPH: 7, TEXT: 8, PANEL: 9, LINE: 10, LINK: 11, OS: 12, BATT: 13, SIG: 14, TYPES: 15 };
  const C = { BG_TOP: 0, BG_BOT: 1, TEXT: 2, MUTED: 3, DIM: 4, ACCENT: 5, ACCENT2: 6, PANEL: 7 };
  const OFF = { version: 0, npages: 1, colors: 4, w: 28, text: 412, reserved1: 476 };   // within the 512-byte block
  const idiv = (a, b) => Math.trunc(a / b);                                                // C integer division
  const WDAY = ['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'];
  const MON = ['JAN', 'FEB', 'MAR', 'APR', 'MAY', 'JUN', 'JUL', 'AUG', 'SEP', 'OCT', 'NOV', 'DEC'];

  // ---------------------------------------------------------------- lcd_screen.c
  const DEFAULT_PAGE = [[T.LINK, 0, 0, 3, 1, 1, C.ACCENT, 0], [T.BATT, 9, 0, 3, 1, 1, C.ACCENT, 0],
    [T.CLOCK, 0, 1, 9, 3, 0, C.TEXT, C.ACCENT], [T.RING, 9, 1, 3, 3, 1, C.ACCENT, 0],
    [T.DATE, 0, 4, 6, 1, 0, C.MUTED, 0], [T.KEYS, 6, 4, 6, 1, 0, C.MUTED, 0], [T.LOCKS, 0, 5, 7, 1, 7, C.ACCENT, 0],
    [T.WPM, 7, 5, 5, 1, 0, C.ACCENT2, 0], [T.OS, 3, 0, 3, 1, 0, C.ACCENT2, 0], [T.SIG, 6, 0, 3, 1, 1, C.ACCENT, 0]];
  const DEFAULT_COLORS = [[0x0A, 0x0F, 0x1E], [0x1C, 0x18, 0x38], [0xF1, 0xF4, 0xFF], [0x8C, 0x94, 0xBA],
    [0x4C, 0x55, 0x7C], [0x5E, 0xEA, 0xD4], [0xF5, 0xA3, 0xC7], [0x1D, 0x23, 0x42]];
  function defaults() {
    const s = new Uint8Array(512);
    s[OFF.version] = 1; s[OFF.npages] = 1;
    DEFAULT_COLORS.forEach((c, i) => s.set(c, OFF.colors + i * 3));
    DEFAULT_PAGE.forEach((w, i) => s.set(w, OFF.w + i * 8));
    return s;
  }
  const textCharOk = (c) => /[A-Z0-9 .,\-/:%]/.test(c);
  /* -1 if valid, else the byte offset of the first bad field (as lcd_screen_check) */
  function check(s) {
    if (s[0] !== 1) return 0;
    if (s[1] < 1 || s[1] > PAGES) return 1;
    if (s[2] > 9) return 2;                             // screen brightness (v0.11): 0 full .. 9, as lcd_screen.c
    if (s[3]) return 3;
    for (let p = 0; p < PAGES; p++) {
      for (let i = 0; i < WIDGETS; i++) {
        const off = OFF.w + (p * WIDGETS + i) * 8, w = s.subarray(off, off + 8);
        const [type, x, y, ww, hh, opt, color, arg] = w;
        if (type === T.NONE) { if (w.some((v) => v)) return off; continue; }
        if (type >= T.TYPES) return off;
        if (ww < 1 || hh < 1 || x + ww > COLS || y + hh > ROWS) return off + 1;
        if ((color & 0x88) || ((color >> 4) & 7) >= M87F.families.length) return off + 6;
        switch (type) {
          case T.CLOCK: if (opt & ~3) return off + 5; if (arg >= COLORS) return off + 7; break;
          case T.DATE: if (opt > 4) return off + 5; if (arg) return off + 7; break;
          case T.RING: if (opt & ~1) return off + 5; if (arg) return off + 7; break;
          case T.LOCKS: if ((opt & ~7) || !opt) return off + 5; if (arg) return off + 7; break;
          case T.LINK: case T.BATT: case T.SIG: if (opt & ~1) return off + 5; if (arg) return off + 7; break;
          case T.TEXT: if (opt > 2) return off + 5; if (arg >= TEXTS) return off + 7; break;
          default: if (opt) return off + 5; if (arg) return off + 7;
        }
      }
    }
    for (let t = 0; t < TEXTS; t++) {
      let ended = false;
      for (let i = 0; i < TEXTLEN; i++) {
        const c = s[OFF.text + t * TEXTLEN + i];
        if (!c) ended = true;
        else if (ended || !textCharOk(String.fromCharCode(c))) return OFF.text + t * TEXTLEN + i;
      }
    }
    if (s[2] > 9) return 2;                               // 514: screen dim 0 (full) .. 9
    if (s[3]) return 3;
    for (let i = OFF.reserved1; i < 512; i++) if (s[i]) return i;
    return -1;
  }

  // ---------------------------------------------------------------- lcd_status.c: text
  const glyph = (f, ch) => f.g[ch.charCodeAt(0)] || null;          // [w, h, xo, yo, adv, off]
  function textWidth(f, s) {
    let w = 0, last = null, lastCh = 0;
    for (const ch of s) { const g = glyph(f, ch); if (!g) continue; w += g[4]; last = g; lastCh = ch.charCodeAt(0); }
    const inkEnd = (g) => (g[0] ? g[2] + g[0] - g[4] : 0);
    if (last) {                                                        // digits: the widest one (fixed width)
      let e = inkEnd(last);
      if (lastCh >= 48 && lastCh <= 57) for (let d = 48; d <= 57; d++) { const q = f.g[d]; if (q && inkEnd(q) > e) e = inkEnd(q); }
      w += e;
    }
    return w * f.scale;
  }
  const advOf = (f, ch) => { const g = glyph(f, ch); return g ? g[4] * f.scale : 0; };
  let fam = null;
  const DF = () => fam.digits, TF = () => (fam.text.length ? fam.text : M87F.families[0].text);
  function fit(list, s, maxW, maxCap) {
    for (let i = list.length - 1; i >= 0; i--) if (list[i].cap <= maxCap && textWidth(list[i], s) <= maxW) return list[i];
    return null;
  }

  // ---------------------------------------------------------------- scene
  let rr, tx, rg, gr, pal, bgTop, bgBot;
  const rgb565 = (c) => ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3);
  function addText(x, base, f, c, s) { if (!f || tx.length >= 40) return; tx.push({ x, base, f, c, s: s.slice(0, 19) }); }
  function addRrect(x0, y0, x1, y1, r, c) {
    if (rr.length >= 40 || x1 <= x0 || y1 <= y0) return;
    if (2 * r > x1 - x0) r = idiv(x1 - x0, 2);
    if (2 * r > y1 - y0) r = idiv(y1 - y0, 2);
    rr.push({ x0, y0, x1, y1, r, c });
  }
  const p2 = (v) => String(idiv(v, 10) % 10) + String(v % 10);
  function num(v, sep) {
    const d = String(v);
    if (!sep) return d;
    let out = '';
    for (let i = 0; i < d.length; i++) { if (i && (d.length - i) % 3 === 0) out += ','; out += d[i]; }
    return out;
  }

  function wClock(w, m, b) {
    let hh, mm, ss, ampm = null, fd = null, fs = null, fa = null, gap, wid = 0;
    let h = m.hour % 24;
    if (w.opt & 1) { ampm = h < 12 ? 'AM' : 'PM'; h = h % 12 ? h % 12 : 12; }
    if (m.time_ok) {
      hh = (w.opt & 1) && h < 10 ? String(h) : p2(h);
      mm = p2(m.min % 60); ss = p2(m.sec % 60);
    } else { hh = mm = ss = '--'; ampm = null; }
    const D = DF(), Tx = TF();
    for (let i = D.length - 1; i >= 0; i--) {
      const f = D[i];
      if (f.cap > b.y1 - b.y0) continue;
      gap = idiv(f.cap, 10) + 1;
      fs = null; fa = null;
      wid = textWidth(f, hh) + gap + advOf(f, ':') + textWidth(f, mm);
      if (w.opt & 2) {
        for (let j = i - 1; j >= 0 && !fs; j--) if (D[j].cap * 100 <= f.cap * 48) fs = D[j];
        if (fs) wid += gap + textWidth(fs, ss);
      }
      if (ampm) {
        for (let j = Tx.length - 1; j >= 0 && !fa; j--) if (Tx[j].cap * 100 <= f.cap * 34) fa = Tx[j];
        if (!fa) fa = Tx[0];
        if (!fs) wid += gap + textWidth(fa, ampm);
      }
      if (wid <= b.x1 - b.x0) { fd = f; break; }
    }
    if (!fd) return;
    gap = idiv(fd.cap, 10) + 1;
    let x = b.x0 + idiv(b.x1 - b.x0 - wid, 2);
    const base = b.y0 + idiv(b.y1 - b.y0 + fd.cap, 2);
    const colonAdv = advOf(fd, ':');
    addText(x, base, fd, pal[w.color], hh);
    x += textWidth(fd, hh) + gap;
    addText(x, base, fd, m.time_ok ? pal[w.arg] : pal[C.DIM], ':');
    x += colonAdv;
    addText(x, base, fd, pal[w.color], mm);
    x += textWidth(fd, mm) + gap;
    if (fs) addText(x, base, fs, pal[C.MUTED], ss);
    if (ampm && fa) addText(x, base - fd.cap + fa.cap, fa, pal[C.MUTED], ampm);
  }

  function wTextLine(b, s, align, c, list = TF()) {
    const f = fit(list, s, b.x1 - b.x0, b.y1 - b.y0);
    if (!f) return;
    const tw = textWidth(f, s);
    const x = align === 0 ? b.x0 : align === 1 ? b.x0 + idiv(b.x1 - b.x0 - tw, 2) : b.x1 - tw;
    addText(x, b.y0 + idiv(b.y1 - b.y0 + f.cap, 2), f, c, s);
  }

  function wDate(w, m, b) {
    if (!m.time_ok) { wTextLine(b, 'CLOCK NOT SET', 0, pal[C.DIM]); return; }
    let s;
    switch (w.opt) {
      case 0: s = WDAY[m.wday % 7] + ' ' + String(m.day) + ' ' + MON[(m.month + 11) % 12]; break;
      case 1: s = String(m.day) + ' ' + MON[(m.month + 11) % 12]; break;
      case 2: s = WDAY[m.wday % 7]; break;
      case 3: s = p2(m.day) + '.' + p2(m.month) + '.20' + p2(m.year); break;
      default: s = '20' + p2(m.year) + '-' + p2(m.month) + '-' + p2(m.day);
    }
    if (w.opt >= 3 && !fam.text.length) wTextLine(b, s, 0, pal[w.color], DF());   // all digits: the family's own
    else wTextLine(b, s, 0, pal[w.color]);
  }

  function wValue(b, v, sep, label, vc) {
    const s = num(v, sep), D = DF(), Tx = TF();
    for (let i = D.length - 1; i >= 0; i--) {
      const fd = D[i];
      if (fd.cap > b.y1 - b.y0) continue;
      let fl = null;
      for (let j = Tx.length - 1; j >= 0 && !fl; j--) if (Tx[j].cap * 100 <= fd.cap * 60) fl = Tx[j];
      if (!fl) fl = Tx[0];
      const lw = textWidth(fl, label), vw = textWidth(fd, s);
      if (vw + idiv(fd.cap, 4) + 3 + lw <= b.x1 - b.x0) {
        const base = b.y0 + idiv(b.y1 - b.y0 + fd.cap, 2);
        addText(b.x1 - lw, base, fl, pal[C.MUTED], label);
        addText(b.x1 - lw - idiv(fd.cap, 4) - 3 - vw, base, fd, vc, s);
        return;
      }
    }
    wTextLine(b, (s + ' ' + label).slice(0, 23), 2, vc);
  }

  function wRing(w, m, b) {
    const d = Math.min(b.x1 - b.x0, b.y1 - b.y0);
    if (rg.length >= 4 || d < 8) return;
    const rout = d * 4, th = d < 30 ? 16 : idiv(d * 8 * 15, 200);
    const r = { cx8: (b.x0 + b.x1) * 4, cy8: (b.y0 + b.y1) * 4, rout8: rout - 4, rin8: rout - 4 - th,
      k: m.time_ok ? m.sec % 60 + 1 : 0, on: pal[w.color], off: pal[C.PANEL] };
    rg.push(r);
    if (w.opt & 1) {
      const s = m.time_ok ? p2(m.sec % 60) : '--', inner = idiv(r.rin8, 8);
      const f = fit(DF(), s, idiv(inner * 3, 2), inner);
      if (f) addText(idiv(r.cx8, 8) - idiv(textWidth(f, s), 2), idiv(r.cy8, 8) + idiv(f.cap, 2), f, pal[C.TEXT], s);
    }
  }

  function wLocks(w, m, b) {
    const name = ['CAPS', 'NUM', 'SCRL'], led = [0x02, 0x01, 0x04];
    let n = 0;
    for (let i = 0; i < 3; i++) n += (w.opt >> i) & 1;
    if (!n) return;
    const row = idiv(b.x1 - b.x0 - (n - 1) * 6, n) >= 34;
    let cw, ch;
    if (row) { cw = idiv(b.x1 - b.x0 - (n - 1) * 6, n); ch = Math.min(b.y1 - b.y0, 26); }
    else { cw = b.x1 - b.x0; ch = Math.min(idiv(b.y1 - b.y0 - (n - 1) * 4, n), 26); }
    if (ch < 10) return;
    const widest = (w.opt & 5) ? 'CAPS' : 'NUM';
    let lf = fit(TF(), widest, cw - 8, ch - 10);
    if (!lf) lf = fit(TF(), widest, cw - 4, ch - 4);
    let x = b.x0;
    let y = row ? b.y0 + idiv(b.y1 - b.y0 - ch, 2) : b.y0 + idiv(b.y1 - b.y0 - (n * ch + (n - 1) * 4), 2);
    for (let i = 0; i < 3; i++) {
      if (!((w.opt >> i) & 1)) continue;
      const on = (m.leds & led[i]) !== 0;
      addRrect(x, y, x + cw, y + ch, idiv(ch * 4, 11), on ? pal[w.color] : pal[C.PANEL]);
      if (lf) addText(x + idiv(cw - textWidth(lf, name[i]), 2), y + idiv(ch + lf.cap, 2), lf, on ? pal[C.BG_TOP] : pal[C.DIM], name[i]);
      if (row) x += cw + 6; else y += ch + 4;
    }
  }

  // one chip with a label: the LOCKS chip shape (lcd_status.c chip)
  function chip(b, cw, s, fill, tc) {
    const ch = Math.min(b.y1 - b.y0, 26);
    if (ch < 10 || cw < 10) return;
    const y = b.y0 + idiv(b.y1 - b.y0 - ch, 2);
    let lf = fit(TF(), s, cw - 8, ch - 10);
    if (!lf) lf = fit(TF(), s, cw - 4, ch - 4);
    addRrect(b.x0, y, b.x0 + cw, y + ch, idiv(ch * 4, 11), fill);
    if (lf) addText(b.x0 + idiv(cw - textWidth(lf, s), 2), y + idiv(ch + lf.cap, 2), lf, tc, s);
  }

  // LINK: USB / BT1-3, lit when connected, blinking while pairing / waiting; opt bit0 the state beside it
  function wLink(w, m, b) {
    const st = ['OFF', 'PAIRING', 'WAITING', 'ON'];
    const name = m.link >= 1 && m.link <= 3 ? 'BT' + m.link : m.link === 4 ? '2.4G' : 'USB';
    const k = m.link_st & 3;
    const on = k === 3 || ((k === 1 || k === 2) && !!m.blink);
    let cw = b.x1 - b.x0;
    if ((w.opt & 1) && cw >= 80) cw = Math.min(idiv(cw * 2, 5), 60);
    if (cw < 34 && cw < b.x1 - b.x0) cw = Math.min(34, b.x1 - b.x0);
    chip(b, cw, name, on ? pal[w.color] : pal[C.PANEL], on ? pal[C.BG_TOP] : pal[C.DIM]);
    if ((w.opt & 1) && cw < b.x1 - b.x0 - 12) {
      const h = Math.min(b.y1 - b.y0, 26), y0 = b.y0 + idiv(b.y1 - b.y0 - h, 2);
      wTextLine({ x0: b.x0 + cw + 6, x1: b.x1, y0, y1: y0 + h }, st[k], 0, pal[k === 3 ? C.TEXT : C.MUTED]);
    }
  }

  // OS: WIN / MAC in a lit chip; with the Win key lock on (Windows mode, mac bit1) a padlock before WIN (lcd_status.c w_os)
  function wOs(w, m, b) {
    const cw = b.x1 - b.x0, ch = Math.min(b.y1 - b.y0, 26), fill = pal[w.color], ink = pal[C.BG_TOP];
    if ((m.mac & 1) || !(m.mac & 2)) { chip(b, cw, (m.mac & 1) ? 'MAC' : 'WIN', fill, ink); return; }
    if (ch < 10 || cw < 10) return;
    const y = b.y0 + idiv(b.y1 - b.y0 - ch, 2);
    const lh = idiv(ch * 7, 10), lw = idiv(lh * 7, 10), bh = idiv(lh, 2);
    const t = idiv(lw, 5) < 1 ? 1 : idiv(lw, 5), gap = idiv(ch, 8) < 2 ? 2 : idiv(ch, 8);
    let lf = fit(TF(), 'WIN', cw - 8 - lw - gap, ch - 10);
    if (!lf) lf = fit(TF(), 'WIN', cw - 4 - lw - gap, ch - 4);
    const tw = lf ? gap + textWidth(lf, 'WIN') : 0;
    const x = b.x0 + idiv(cw - lw - tw, 2), ly = y + idiv(ch - lh, 2);
    const sx0 = x + idiv(lw, 8), sx1 = x + lw - idiv(lw, 8), sy1 = ly + lh - bh + idiv(bh, 2);
    addRrect(b.x0, y, b.x0 + cw, y + ch, idiv(ch * 4, 11), fill);
    addRrect(sx0, ly, sx1, sy1, idiv(sx1 - sx0, 2), ink);
    addRrect(sx0 + t, ly + t, sx1 - t, sy1, idiv(sx1 - sx0 - 2 * t, 2), fill);
    addRrect(x, ly + lh - bh, x + lw, ly + lh, idiv(lw, 6) < 1 ? 1 : idiv(lw, 6), ink);
    if (lf) addText(x + lw + gap, y + idiv(ch + lf.cap, 2), lf, ink, 'WIN');
  }

  // BATT: a battery icon filled to the level; opt bit0 the percentage beside it
  function wBatt(w, m, b) {
    const bw = b.x1 - b.x0, ih = Math.min(b.y1 - b.y0, 26), p = m.bat;
    if (ih < 10) return;
    let cw = bw;
    if ((w.opt & 1) && bw >= 80) cw = Math.min(idiv(bw * 2, 5), 60);
    cw = Math.min(cw, ih * 3);
    if (cw < 16) return;
    const y = b.y0 + idiv(b.y1 - b.y0 - ih, 2), nub = idiv(ih, 6) < 2 ? 2 : idiv(ih, 6), r = idiv(ih, 5), x1 = b.x0 + cw - nub;
    addRrect(b.x0, y, x1, y + ih, r, pal[C.DIM]);
    addRrect(b.x0 + 2, y + 2, x1 - 2, y + ih - 2, r > 2 ? r - 2 : 0, pal[C.PANEL]);
    addRrect(x1, y + idiv(ih, 3), x1 + nub, y + ih - idiv(ih, 3), 0, pal[C.DIM]);
    if (p <= 100) {
      let fw = idiv((x1 - 4 - (b.x0 + 4)) * p, 100);
      if (p && fw < 2) fw = 2;
      if (fw > 0) addRrect(b.x0 + 4, y + 4, b.x0 + 4 + fw, y + ih - 4, r > 4 ? r - 4 : 0, pal[p <= 20 ? C.ACCENT2 : w.color]);
    }
    if ((w.opt & 1) && cw < bw - 12) {
      wTextLine({ x0: b.x0 + cw + 6, x1: b.x1, y0: y, y1: y + ih }, p <= 100 ? p + '%' : '--', 0, pal[p <= 100 ? C.TEXT : C.MUTED]);
    }
  }

  // SIGNAL: 4 bars rising to the right, lit up to the strength; opt bit0 the dBm beside it
  const sigBars = (r) => (!r ? 0 : r >= -60 ? 4 : r >= -70 ? 3 : r >= -80 ? 2 : r >= -90 ? 1 : 0);
  function wSig(w, m, b) {
    const bw = b.x1 - b.x0, ih = Math.min(b.y1 - b.y0, 26), r = m.rssi | 0, lit = sigBars(r);
    if (ih < 10) return;
    let cw = bw;
    if ((w.opt & 1) && bw >= 60) cw = Math.min(idiv(bw * 2, 5), 40);
    cw = Math.min(cw, idiv(ih * 3, 2));
    const gap = idiv(cw, 12) < 1 ? 1 : idiv(cw, 12), barw = idiv(cw - 3 * gap, 4);
    if (barw < 2) return;
    cw = 4 * barw + 3 * gap;
    const y = b.y0 + idiv(b.y1 - b.y0 - ih, 2);
    for (let i = 0; i < 4; i++) {
      const x0 = b.x0 + i * (barw + gap), h = idiv(ih * (i + 1), 4);
      addRrect(x0, y + ih - h, x0 + barw, y + ih, barw > 4 ? 1 : 0, pal[i >= lit ? C.DIM : lit <= 1 ? C.ACCENT2 : w.color]);
    }
    if ((w.opt & 1) && cw < bw - 12) {
      wTextLine({ x0: b.x0 + cw + 6, x1: b.x1, y0: y, y1: y + ih }, r ? '-' + Math.min(-r, 99) : '--', 0, pal[r ? C.TEXT : C.MUTED]);
    }
  }

  function wGraph(w, m, b) {
    if (gr.length >= 2) return;
    let top = 20, bw = idiv(b.x1 - b.x0, HIST);
    if (bw < 1) bw = 1;
    const g = { bw, gap: bw >= 3 ? 1 : 0, x1: b.x1, x0: b.x1 - bw * HIST, y0: b.y0, y1: b.y1, c: pal[w.color], h: [] };
    gr.push(g);
    for (let i = 0; i < HIST; i++) if (m.hist[i] > top) top = m.hist[i];
    for (let i = 0; i < HIST; i++) { const h = idiv(m.hist[i] * (b.y1 - b.y0), top); g.h.push(h < 1 ? 1 : h); }
    addRrect(g.x0, b.y1, b.x1, b.y1 + 1, 0, pal[C.DIM]);
  }

  function begin(m, s, page) {
    rr = []; tx = []; rg = []; gr = [];
    bgTop = Array.from(s.subarray(OFF.colors, OFF.colors + 3));
    bgBot = Array.from(s.subarray(OFF.colors + 3, OFF.colors + 6));
    pal = [];
    for (let i = 0; i < COLORS; i++) pal.push(rgb565(s.subarray(OFF.colors + i * 3, OFF.colors + i * 3 + 3)));
    if (page < 0 || page >= s[1] || page >= PAGES) page = 0;
    for (let i = 0; i < WIDGETS; i++) {
      const o = OFF.w + (page * WIDGETS + i) * 8;
      const w = { type: s[o], x: s[o + 1], y: s[o + 2], w: s[o + 3], h: s[o + 4], opt: s[o + 5], color: s[o + 6], arg: s[o + 7] };
      if (w.type === T.NONE || w.type >= T.TYPES || w.x + w.w > COLS || w.y + w.h > ROWS || !w.w || !w.h) continue;
      fam = M87F.families[((w.color >> 4) & 7) % M87F.families.length];
      w.color &= 7;
      const b = { x0: w.x * 20 + 4, x1: (w.x + w.w) * 20 - 4, y0: idiv(w.y * 45, 2) + 3, y1: idiv((w.y + w.h) * 45, 2) - 3 };
      switch (w.type) {
        case T.CLOCK: wClock(w, m, b); break;
        case T.DATE: wDate(w, m, b); break;
        case T.RING: wRing(w, m, b); break;
        case T.LOCKS: wLocks(w, m, b); break;
        case T.WPM: wValue(b, m.wpm > 999 ? 999 : m.wpm, 0, 'WPM', m.wpm ? pal[w.color] : pal[C.DIM]); break;
        case T.KEYS: wValue(b, m.keys_today, 1, 'KEYS', pal[w.color]); break;
        case T.GRAPH: wGraph(w, m, b); break;
        case T.LINK: wLink(w, m, b); break;
        case T.OS: wOs(w, m, b); break;
        case T.BATT: wBatt(w, m, b); break;
        case T.SIG: wSig(w, m, b); break;
        case T.TEXT: {
          const t = text(s, w.arg % TEXTS);
          if (t) wTextLine(b, t, w.opt, pal[w.color]);
          break;
        }
        case T.PANEL: addRrect(b.x0 - 2, b.y0 - 2, b.x1 + 2, b.y1 + 2, 8, pal[w.color]); break;
        case T.LINE:
          if (b.x1 - b.x0 >= b.y1 - b.y0) addRrect(b.x0, idiv(b.y0 + b.y1, 2), b.x1, idiv(b.y0 + b.y1, 2) + 1, 0, pal[w.color]);
          else addRrect(idiv(b.x0 + b.x1, 2), b.y0, idiv(b.x0 + b.x1, 2) + 1, b.y1, 0, pal[w.color]);
          break;
      }
    }
  }
  function text(s, t) {
    let out = '';
    for (let i = 0; i < TEXTLEN; i++) { const c = s[OFF.text + t * TEXTLEN + i]; if (!c) break; out += String.fromCharCode(c); }
    return out;
  }

  // ---------------------------------------------------------------- raster (integer only)
  const BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]];
  function gradient(line, y) {
    const ch = [0, 1, 2].map((k) => bgTop[k] * 16 + idiv((bgBot[k] - bgTop[k]) * 16 * y, H - 1));
    for (let x = 0; x < W; x++) {
      const d = BAYER[y & 3][x & 3];
      let r = (ch[0] + d * 8) >> 7, g = (ch[1] + d * 4) >> 6, b = (ch[2] + d * 8) >> 7;
      if (r > 31) r = 31; if (g > 63) g = 63; if (b > 31) b = 31;
      line[x] = (r << 11) | (g << 5) | b;
    }
  }
  function blend(b, f, a) {
    if (a >= 16) return f;
    const br = ((b >> 11) * (16 - a) + (f >> 11) * a + 8) >> 4;
    const bg = (((b >> 5) & 63) * (16 - a) + ((f >> 5) & 63) * a + 8) >> 4;
    const bb = ((b & 31) * (16 - a) + (f & 31) * a + 8) >> 4;
    return (br << 11) | (bg << 5) | bb;
  }
  function rrCover(q, x, y) {
    const r8 = q.r * 8;
    const ax = q.x0 * 8 + r8, bx = q.x1 * 8 - r8, ay = q.y0 * 8 + r8, by = q.y1 * 8 - r8;
    const px = x * 8 + 4, py = y * 8 + 4;
    if (!q.r || ((px - 4 >= ax && px + 4 <= bx) || (py - 4 >= ay && py + 4 <= by))) return 16;
    let n = 0;
    for (let j = 0; j < 4; j++) for (let i = 0; i < 4; i++) {
      const sx = x * 8 + 2 * i + 1, sy = y * 8 + 2 * j + 1;
      let dx = 0, dy = 0;
      if (sx < ax) dx = ax - sx; else if (sx > bx) dx = sx - bx;
      if (sy < ay) dy = ay - sy; else if (sy > by) dy = sy - by;
      if (dx * dx + dy * dy <= r8 * r8) n++;
    }
    return n;
  }
  function ringLit(dx, dy, k) {
    if (k >= 60) return true;
    if (k <= 0) return false;
    const [ex, ey] = M87F.ring[k];
    const c = dx * ey - dy * ex;
    if (k <= 30) return dx >= 0 && !(dx === 0 && dy > 0) && c > 0;
    return (dx > 0 || (dx === 0 && dy < 0)) || c > 0;
  }
  function ringRow(r, line, y) {
    const x0 = idiv(r.cx8 - r.rout8, 8) - 1, x1 = idiv(r.cx8 + r.rout8, 8) + 1;
    const ri2 = r.rin8 * r.rin8, ro2 = r.rout8 * r.rout8;
    if (y * 8 + 8 < r.cy8 - r.rout8 || y * 8 > r.cy8 + r.rout8) return;
    for (let x = x0 < 0 ? 0 : x0; x <= x1 && x < W; x++) {
      let n = 0;
      for (let j = 0; j < 4; j++) for (let i = 0; i < 4; i++) {
        const dx = x * 8 + 2 * i + 1 - r.cx8, dy = y * 8 + 2 * j + 1 - r.cy8, d2 = dx * dx + dy * dy;
        if (d2 >= ri2 && d2 <= ro2) n++;
      }
      if (n) line[x] = blend(line[x], ringLit(x * 8 + 4 - r.cx8, y * 8 + 4 - r.cy8, r.k) ? r.on : r.off, n);
    }
  }
  function row(line, y) {
    gradient(line, y);
    for (const q of rr) {
      if (y < q.y0 || y >= q.y1) continue;
      for (let x = q.x0 < 0 ? 0 : q.x0; x < q.x1 && x < W; x++) line[x] = blend(line[x], q.c, rrCover(q, x, y));
    }
    for (const r of rg) ringRow(r, line, y);
    for (const g of gr) {
      if (y < g.y0 || y >= g.y1) continue;
      for (let k = 0; k < HIST; k++) {
        if (y < g.y1 - g.h[k]) continue;
        for (let x = g.x0 + k * g.bw; x < g.x0 + (k + 1) * g.bw - g.gap && x < W; x++) if (x >= 0) line[x] = g.c;
      }
    }
    for (const t of tx) {
      const f = t.f, k = f.scale;
      let pen = t.x;
      for (const ch of t.s) {
        const g = glyph(f, ch);
        if (!g) continue;
        const [gw, gh, xo, yo, adv, off] = g;
        const gx = pen + xo * k, gy = t.base + yo * k;
        pen += adv * k;
        if (y < gy || y >= gy + gh * k) continue;
        const bpr = (gw + 1) >> 1, rr_ = idiv(y - gy, k);
        for (let i2 = 0; i2 < gw * k; i2++) {
          const c = idiv(i2, k), b = f.px[off + rr_ * bpr + (c >> 1)];
          const a = (c & 1) ? (b & 15) : (b >> 4);
          const x = gx + i2;
          if (a && x >= 0 && x < W) line[x] = blend(line[x], t.c, a === 15 ? 16 : a);
        }
      }
    }
  }
  /* model: {time_ok, hour, min, sec, wday, day, month, year, leds, wpm, keys_today, hist[30]}; s: 512-byte block.
     Returns the frame as RGB565 values (Uint16Array, 240 x 135). */
  function render(m, s, page) {
    begin(m, s, page);
    const out = new Uint16Array(W * H), line = new Uint16Array(W);
    for (let y = 0; y < H; y++) { row(line, y); out.set(line, y * W); }
    return out;
  }
  return { W, H, COLS, ROWS, PAGES, WIDGETS, TEXTS, TEXTLEN, COLORS, T, C, OFF, defaults, check, render, textCharOk };
})();
