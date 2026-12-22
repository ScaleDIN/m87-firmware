/* M87 settings page: talks to the keyboard's vendor HID interface over WebHID (Chrome / Edge).
   Protocol: firmware/src/kb_cfg.h (report id 5, commands 0x20-0x25; 0x01 = version, from the updater).
   Safety: commands are only sent to a device whose product name starts with "M87 safe shell" (our firmware);
   the stock firmware shares VID/PID and the update interface, and its reaction to unknown commands isn't known.
   ?demo runs against a simulated keyboard (same protocol), for trying the page without one. */
(() => {
  const $ = K.$;
  K.init({ storePrefix: 'm87-' });

  // ------------------------------------------------------------------ key codes
  const HID = { 0x28: 'Enter', 0x29: 'Esc', 0x2A: 'Backspace', 0x2B: 'Tab', 0x2C: 'Space', 0x2D: '-', 0x2E: '=', 0x2F: '[',
    0x30: ']', 0x31: '\\', 0x32: 'Non-US #', 0x33: ';', 0x34: "'", 0x35: '`', 0x36: ',', 0x37: '.', 0x38: '/', 0x39: 'Caps Lock',
    0x46: 'Print Screen', 0x47: 'Scroll Lock', 0x48: 'Pause', 0x49: 'Insert', 0x4A: 'Home', 0x4B: 'Page Up', 0x4C: 'Delete',
    0x4D: 'End', 0x4E: 'Page Down', 0x4F: 'Right', 0x50: 'Left', 0x51: 'Down', 0x52: 'Up', 0x53: 'Num Lock', 0x54: 'Keypad /',
    0x55: 'Keypad *', 0x56: 'Keypad -', 0x57: 'Keypad +', 0x58: 'Keypad Enter', 0x62: 'Keypad 0', 0x63: 'Keypad .',
    0x64: 'Non-US \\', 0x65: 'Menu', 0x66: 'Power', 0x67: 'Keypad =', 0x74: 'Execute', 0x75: 'Help', 0x76: 'Menu (Sun)',
    0x77: 'Select', 0x78: 'Stop (key)', 0x79: 'Again', 0x7A: 'Undo', 0x7B: 'Cut', 0x7C: 'Copy', 0x7D: 'Paste', 0x7E: 'Find',
    0x7F: 'Mute (key)', 0x80: 'Volume up (key)', 0x81: 'Volume down (key)', 0x85: 'Keypad ,', 0x99: 'Alt Erase', 0x9A: 'SysReq',
    0x9B: 'Cancel', 0x9C: 'Clear', 0xE0: 'Left Ctrl', 0xE1: 'Left Shift', 0xE2: 'Left Alt', 0xE3: 'Left Win', 0xE4: 'Right Ctrl',
    0xE5: 'Right Shift', 0xE6: 'Right Alt', 0xE7: 'Right Win',
    0xA8: 'Mute', 0xA9: 'Volume up', 0xAA: 'Volume down', 0xAB: 'Next track', 0xAC: 'Previous track', 0xAD: 'Stop',
    0xAE: 'Play / pause', 0xAF: 'Media player', 0xB0: 'Eject', 0xB1: 'Mail', 0xB2: 'Calculator', 0xB3: 'My Computer',
    0xB4: 'Search', 0xB5: 'Browser', 0x5F10: 'Fn', 0x5101: 'Fn (MO 1)', 0x7C00: 'Reset settings (hold 3 s)',
    0x7820: 'RGB lights on/off', 0x7821: 'Colour effect cycle', 0x7822: 'Previous colour effect', 0x7823: 'Colour cycle',
    0x7824: 'Colour cycle back', 0x7825: 'Saturation +', 0x7826: 'Saturation -', 0x7827: 'LED brightness +',
    0x7828: 'LED brightness -', 0x7829: 'Lighting faster', 0x782A: 'Lighting slower', 0x7F00: '2.4 GHz pairing',
    0x7F01: 'Bluetooth host 1', 0x7F02: 'Bluetooth host 2', 0x7F03: 'Bluetooth host 3', 0x7F04: 'Win key lock',
    0x7F05: 'RGB preset next', 0x7F06: 'RGB preset previous', 0x7F07: 'Next LCD page', 0x7F08: 'Previous LCD page',
    0x7F09: 'Mac / Win mode', 0x7F0A: 'Battery level', 0x7F0B: 'LCD still / animated', 0x7F0C: 'Screen brighter',
    0x7F0D: 'Screen dimmer' };
  for (let i = 0; i < 26; i++) HID[0x04 + i] = String.fromCharCode(65 + i);
  for (let i = 0; i < 10; i++) HID[0x1E + i] = String((i + 1) % 10);
  for (let i = 0; i < 12; i++) { HID[0x3A + i] = 'F' + (i + 1); HID[0x68 + i] = 'F' + (i + 13); }
  for (let i = 0; i < 9; i++) { HID[0x59 + i] = 'Keypad ' + (i + 1); HID[0x87 + i] = 'International ' + (i + 1); HID[0x90 + i] = 'Language ' + (i + 1); }
  const SHORT = { 0x28: 'Enter', 0x2A: 'Bksp', 0x39: 'Caps', 0x46: 'PrtSc', 0x47: 'ScrLk', 0x49: 'Ins', 0x4A: 'Home',
    0x4B: 'PgUp', 0x4C: 'Del', 0x4D: 'End', 0x4E: 'PgDn', 0x4F: '→', 0x50: '←', 0x51: '↓', 0x52: '↑', 0x65: 'Menu',
    0xE0: 'Ctrl', 0xE1: 'Shift', 0xE2: 'Alt', 0xE3: 'Win', 0xE4: 'Ctrl', 0xE5: 'Shift', 0xE6: 'Alt', 0xE7: 'Win',
    0xA8: 'Mute', 0xA9: 'Vol+', 0xAA: 'Vol−', 0xAB: '⏭', 0xAC: '⏮', 0xAD: '⏹', 0xAE: '⏯', 0xAF: 'Player', 0xB0: 'Eject',
    0xB1: 'Mail', 0xB2: 'Calc', 0xB3: 'My PC', 0xB4: 'Search', 0xB5: 'Web', 0x5F10: 'Fn', 0x5101: 'Fn', 0x7C00: 'Reset',
    0x7820: 'LED', 0x7821: 'Effect', 0x7823: 'Colour', 0x7827: '☀+', 0x7828: '☀−', 0x7829: 'Fast', 0x782A: 'Slow',
    0x7F05: 'Preset+', 0x7F06: 'Preset−', 0x7F07: 'LCD ▸', 0x7F08: 'LCD ◂', 0x7F09: 'Mac/Win', 0x7F04: 'Win lock', 0x7F0C: 'Scr☀+', 0x7F0D: 'Scr☀−' };
  const known = (c) => c === 0 || (c >= 0x04 && c <= 0xA4) || (c >= 0xA8 && c <= 0xB5) || (c >= 0xE0 && c <= 0xE7) ||
    c === 0x5F10 || c === 0x5101 || (c >= 0x7820 && c <= 0x782A) || c === 0x7C00 || (c >= 0x7F00 && c <= 0x7F0D);
  const name = (c) => HID[c] || (c >= 0x04 && c <= 0xA4 ? 'Key 0x' + c.toString(16).toUpperCase() : '0x' + c.toString(16).toUpperCase());
  const short = (c) => SHORT[c] || (HID[c] && HID[c].length <= 4 ? HID[c] : (HID[c] || '?').replace(/^(Keypad|International|Language) /, (m, a) => a[0] + a[1]).slice(0, 7));
  // the public repository, for the AI prompts' links (raw files: plain text an AI can read)
  const REPO = 'https://github.com/ScaleDIN/m87-firmware', REPO_RAW = 'https://raw.githubusercontent.com/ScaleDIN/m87-firmware/main/';
  const rgbLive = () => !!(info && info.proto >= 5);                                     // v0.8: RGB keys work
  const inactive = (c) => (c >= 0x7820 && c <= 0x782A && !rgbLive()) || ((c === 0x7F05 || c === 0x7F06) && !(info && info.proto >= 7))
    || ((c === 0x7F01 || c === 0x7F02 || c === 0x7F03 || c === 0x7F09) && !(info && info.proto >= 13))   // v0.10: Bluetooth, Mac
    || ((c === 0x7F0C || c === 0x7F0D) && !(info && info.proto >= 16))                                    // v0.11: screen brightness
    || (c === 0x7F00 && !(info && info.proto >= 17))                                                      // v0.12: Fn+R pairs the dongle (main.c rf_key)
    || ((c === 0x7F04 || c === 0x7F0A) && !(info && info.proto >= 20))                                      // v0.12: Win key lock, battery level
    || c === 0x7F0B;                                                                                       // LCD still / animated: not offered
  const GROUPS = [
    ['Letters', range(0x04, 0x1D)], ['Numbers', range(0x1E, 0x27)], ['Function keys', [...range(0x3A, 0x45), ...range(0x68, 0x73)]],
    ['Editing and navigation', [0x29, 0x28, 0x2A, 0x2B, 0x2C, 0x39, 0x49, 0x4C, 0x4A, 0x4D, 0x4B, 0x4E, 0x52, 0x51, 0x50, 0x4F, 0x46, 0x47, 0x48, 0x65]],
    ['Symbols', [0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x32, 0x64]],
    ['Modifiers', range(0xE0, 0xE7)], ['Media and apps', range(0xA8, 0xB5)],
    ['Keyboard', [0x5F10, 0x7C00]],
    ['Keypad', [0x53, 0x54, 0x55, 0x56, 0x57, 0x58, ...range(0x59, 0x63), 0x67, 0x85]],
    ['RGB lighting', [...range(0x7820, 0x782A), 0x7F05, 0x7F06]],
    ['Screen and other stock keys', [0x7F07, 0x7F08, 0x7F0C, 0x7F0D, 0x7F04, 0x7F09, 0x7F0A]],   // 0x7F0B (LCD still) left out: the pages replace it
    ['Bluetooth', [0x7F01, 0x7F02, 0x7F03, 0x7F00]],
    ['Other keys', [0x66, ...range(0x74, 0x81), ...range(0x87, 0x98), 0x99, 0x9A, 0x9B, 0x9C]],
  ];
  function range(a, b) { const r = []; for (let i = a; i <= b; i++) r.push(i); return r; }

  // ------------------------------------------------------------------ layout (x, y, w in key units; idx = row*15+col)
  const LAY = [];
  const put = (idx, x, y, w = 1) => LAY.push({ idx, x, y, w });
  put(0, 0, 0); [1, 2, 3, 4].forEach((k, i) => put(k, 2 + i, 0)); [5, 6, 7, 8].forEach((k, i) => put(k, 6.5 + i, 0));
  [9, 10, 11, 12].forEach((k, i) => put(k, 11 + i, 0));
  for (let i = 0; i < 13; i++) put(15 + i, i, 1.25); put(28, 13, 1.25, 2); put(29, 15.25, 1.25); put(79, 16.25, 1.25); put(59, 17.25, 1.25);
  put(30, 0, 2.25, 1.5); for (let i = 0; i < 12; i++) put(31 + i, 1.5 + i, 2.25); put(43, 13.5, 2.25, 1.5);
  put(44, 15.25, 2.25); put(80, 16.25, 2.25); put(81, 17.25, 2.25);
  put(45, 0, 3.25, 1.75); for (let i = 0; i < 11; i++) put(46 + i, 1.75 + i, 3.25); put(58, 12.75, 3.25, 2.25);
  put(60, 0, 4.25, 2.25); for (let i = 0; i < 10; i++) put(62 + i, 2.25 + i, 4.25); put(73, 12.25, 4.25, 2.75); put(74, 16.25, 4.25);
  put(75, 0, 5.25, 1.25); put(76, 1.25, 5.25, 1.25); put(77, 2.5, 5.25, 1.25); put(83, 3.75, 5.25, 6.25); put(84, 10, 5.25, 1.25);
  put(85, 11.25, 5.25, 1.25); put(86, 12.5, 5.25, 1.25); put(87, 13.75, 5.25, 1.25); put(88, 15.25, 5.25); put(89, 16.25, 5.25); put(82, 17.25, 5.25);
  const KNOB = { 14: 'Knob press', 105: 'Knob turn left', 106: 'Knob turn right' };
  const KW = 18.25, KH = 6.25;

  // ------------------------------------------------------------------ settings bytes <-> fields
  let SIZE = 1024;                            // 512 before firmware v0.7 (settings protocol < 4)
  const P_OFF = 480, R_OFF = 481, PG_OFF = 482, FL_OFF = 483, DL_OFF = 484, KF_OFF = 486, BR_OFF = 514;   // 514: screen dim 0-9 (protocol 16)
  const RGB_OFF = 487, RGB_DEF = [1, 1, 2, 0, 255, 128, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xAB, 0xAA, 0x55, 0x15, 0, 0, 0];   // kb_rgb_t: ver, flags (bit0 on), effect, hue, sat, bright, speed, power,
  const ZONE_OFF = RGB_OFF + 8, MAP_OFF = RGB_OFF + 17, WB_OFF = RGB_OFF + 22;   // then zone[3] {mode, hue, sat}, map[5], wb_cut[3]
  // second RGB block (firmware protocol 8, bytes 1024-1087): ver, range, bg hue / sat / brightness, ripple distance, fade
  const R2 = 1024, R2_DEF = [1, 255, 0, 0, 16, 100, 71];
  const RANGE_OFF = R2 + 1, BGH_OFF = R2 + 2, BGS_OFF = R2 + 3, BGB_OFF = R2 + 4, DIST_OFF = R2 + 5, FADE_OFF = R2 + 6;
  const RGB_RANGES = () => (work && work.length >= 1088 ? [[RGB_OFF, 512], [R2, 1088]] : [[RGB_OFF, 512]]);
  const rgbSame = (a, b) => RGB_RANGES().every(([x, y]) => { for (let i = x; i < y; i++) if (a[i] !== b[i]) return false; return true; });
  const rgbCopy = (dst, src) => { for (const [x, y] of RGB_RANGES()) dst.set(src.subarray(x, y), x); };
  const code = (b, l, i) => b[(l * 120 + i) * 2] | (b[(l * 120 + i) * 2 + 1] << 8);
  const setCode = (b, l, i, c) => { b[(l * 120 + i) * 2] = c & 255; b[(l * 120 + i) * 2 + 1] = c >> 8; };
  const same = (a, b) => a && b && a.length === b.length && a.every((v, i) => v === b[i]);
  const CRC = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
  const crc32 = (b) => { let c = 0xFFFFFFFF; for (const x of b) c = CRC[(c ^ x) & 255] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };
  const u16 = (b, o) => b[o] | (b[o + 1] << 8), u32 = (b, o) => (u16(b, o) | (u16(b, o + 2) << 16)) >>> 0;

  // ------------------------------------------------------------------ transport
  const TIMEOUT = 1500, SAVE_TIMEOUT = 4000;
  class HidDev {
    constructor(d) { this.d = d; this.q = Promise.resolve(); this.wait = null;
      d.addEventListener('inputreport', (e) => { if (e.reportId !== 5 || !this.wait) return;
        const b = new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength);
        if (b[0] === this.wait.cmd) { const w = this.wait; this.wait = null; clearTimeout(w.t); w.ok(b.slice(3, 3 + b[1])); } });
      d.addEventListener('inputreport', (e) => { if (e.reportId === 5 && this.stream) this.stream(new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength)); }); }
    get product() { return this.d.productName || ''; }
    cmd(c, payload = [], ms = TIMEOUT) {
      const run = () => new Promise((ok, fail) => {
        const out = new Uint8Array(63); out[0] = c; out[1] = payload.length; out.set(payload, 3);
        this.wait = { cmd: c, ok, t: setTimeout(() => { this.wait = null; fail(new Error('no answer')); }, ms) };
        this.d.sendReport(5, out).catch((e) => { clearTimeout(this.wait && this.wait.t); this.wait = null; fail(e); });
      });
      const p = this.q.then(run, run); this.q = p.catch(() => {}); return p;
    }
    // the read-only dump (firmware/src/dump.h): 0x11 the keyboard's own flash, 0x12 the screen's. Data reports
    // [cmd][n][0][addr u32][n bytes] ..., then [cmd | 0x80][9][0][status][len][crc]
    readExt(addr, len, ms = 20000) { return this.readMem(0x12, addr, len, ms); }
    readInt(addr, len, ms = 20000) { return this.readMem(0x11, addr, len, ms); }
    readMem(c, addr, len, ms) {
      const run = () => new Promise((ok, fail) => {
        const out = new Uint8Array(len);
        const t = setTimeout(() => { this.stream = null; fail(new Error('the read stopped')); }, ms);
        this.stream = (b) => {
          if (b[0] === c) { const a = u32(b, 3) - addr, n = b[1]; if (a >= 0 && a + n <= len) out.set(b.slice(7, 7 + n), a); return; }
          if (b[0] !== (c | 0x80)) return;
          this.stream = null; clearTimeout(t);
          if (b[3] !== 0) fail(new Error('read refused (status ' + b[3] + ')'));
          else if (u32(b, 8) !== crc32(out)) fail(new Error('the read came back damaged'));
          else ok(out);
        };
        const p = new Uint8Array(63); p[0] = c; p[1] = 8; p.set([addr & 255, (addr >> 8) & 255, (addr >> 16) & 255, addr >>> 24, len & 255, (len >> 8) & 255, (len >> 16) & 255, len >>> 24], 3);
        this.d.sendReport(5, p).catch((e) => { this.stream = null; clearTimeout(t); fail(e); });
      });
      const p = this.q.then(run, run); this.q = p.catch(() => {}); return p;
    }
    send(c, payload = []) {                              // a report the keyboard doesn't answer (0x38 streamed writes)
      const run = () => { const out = new Uint8Array(63); out[0] = c; out[1] = payload.length; out.set(payload, 3); return this.d.sendReport(5, out); };
      const p = this.q.then(run, run); this.q = p.catch(() => {}); return p;
    }
    close() { return this.d.close().catch(() => {}); }
  }
  // simulated keyboard (?demo): the same protocol, defaults built into the page at build time
  // The settings commands in pieces inside VIA's 32-byte packets (firmware/src/via_frame.h): the 2.4 GHz dongle's
  // VIA interface (320F:5088, usage page 0xFF60) forwards them over the air; ?via also offers the keyboard's own USB
  // VIA interface, to try this over the cable. Message [cmd][len][payload] in 30-byte pieces [F5][n | 0x80 last][...];
  // the answer to the last piece is reply piece 0, more with [F5][0x40 | n]. One packet at a time.
  const VIAF_ERR = { 1: 'pieces out of order', 2: 'bad length', 3: 'not over this link (USB only)', 4: 'no such reply piece', 5: 'bad request' };
  const VIA_PKT_MS = 2500;                             // per packet: keep-alive every 10 ms, then the tunnel; spare margin
  class ViaDev {
    constructor(d) {
      this.d = d; this.q = Promise.resolve(); this.wait = null; this.pending = 0;
      this.viaRf = d.productId !== 0x5055;
      d.addEventListener('inputreport', (e) => {
        if (!this.wait) return;
        const b = new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength);
        if (b[0] !== 0xF5) return;
        const w = this.wait; this.wait = null; clearTimeout(w.t); w.ok(b.slice(0, 32));
      });
    }
    get product() { return this.viaRf ? 'M87 over the 2.4 GHz dongle' : (this.d.productName || 'M87') + ' (VIA interface)'; }
    pkt(op, data, ms) {
      return new Promise((ok, fail) => {
        const out = new Uint8Array(32); out[0] = 0xF5; out[1] = op; out.set(data, 2);
        this.wait = { ok, t: setTimeout(() => { this.wait = null; fail(new Error('no answer')); }, ms) };
        this.d.sendReport(0, out).catch((e) => { clearTimeout(this.wait && this.wait.t); this.wait = null; fail(e); });
      });
    }
    async xfer(c, payload, want, ms) {
      const msg = [c, payload.length, ...payload], n = Math.ceil(msg.length / 30);
      let a;
      for (let i = 0; i < n; i++) {
        const last = i === n - 1;
        a = await this.pkt(i | (last ? 0x80 : 0), msg.slice(30 * i, 30 * i + 30), last ? ms + VIA_PKT_MS : VIA_PKT_MS);
        if (a[1] === 0xFF) throw new Error(VIAF_ERR[a[2]] || 'refused');
        if (!last && a[1] !== i) throw new Error('out of step');
      }
      const out = [];
      for (let k = 0; ; k++) {
        if ((a[1] & 0x3F) !== k || a[1] === 0xFF) throw new Error('out of step');
        out.push(...a.slice(2, 32));
        if (a[1] & 0x80) break;
        a = await this.pkt(0x40 | (k + 1), [], VIA_PKT_MS);
      }
      if (!want) return null;
      if (out[0] !== c) throw new Error('no answer');
      return new Uint8Array(out.slice(2, 2 + out[1]));
    }
    run(c, payload, want, ms) {
      if (want && (c === 0x25 || c === 0x2D) && this.pending > 1) return Promise.reject(new Error('busy'));   // pollers: don't pile up
      this.pending++;
      const go = () => this.xfer(c, payload, want, ms);
      const p = this.q.then(go, go).finally(() => { this.pending--; }); this.q = p.catch(() => {}); return p;
    }
    cmd(c, payload = [], ms = TIMEOUT) { return this.run(c, payload, true, ms); }
    send(c, payload = []) { return this.run(c, payload, false, TIMEOUT); }
    readExt() { return Promise.reject(new Error('USB only: connect with the cable to read flash back')); }
    readInt() { return this.readExt(); }
    close() { return this.d.close().catch(() => {}); }
  }
  const DEFAULTS = /*DEFAULTS*/[];
  class DemoDev {
    constructor() { this.def = new Uint8Array(1088); DEFAULTS.forEach((c, i) => setCode(this.def, i >= 120 ? 1 : 0, i % 120, c));
      this.def[P_OFF] = 1; this.def.set(M87S.defaults(), 512); this.def.set(RGB_DEF, RGB_OFF); this.def.set(R2_DEF, R2);
      this.live = this.def.slice(); this.stage = this.def.slice(); this.seq = 0; this.src = 0; this.unsaved = 0;
      this.down = new Set(); this.clock = null;
      this.crc = /[?&]stock\b/.test(location.search) ? M87OTA.STOCK_CRC   // ?demo&old: the release before this page's
        : /[?&]old\b/.test(location.search) && FWOLD.length ? FWOLD[FWOLD.length - 1].crc : 0x5EED0004; this.d = demoOtaHid(this); }
    get product() { return this.crc === M87OTA.STOCK_CRC ? 'M87 (demo, original firmware)' : 'M87 safe shell keyboard (demo)'; }
    async cmd(c, p = []) {
      await new Promise((r) => setTimeout(r, c === 0x23 || c === 0x24 ? 120 : 8));
      const o16 = (v) => [v & 255, v >> 8], o32 = (v) => [v & 255, (v >> 8) & 255, (v >> 16) & 255, v >>> 24];
      if (c === 0x01) return new Uint8Array([0, 0, 0, 0, ...o32(this.crc)]);
      if (c === 0x20) return new Uint8Array([20, 1, ...o16(1088), 120, 2, 8, this.src, ...o32(this.seq), this.unsaved]);
      if (c === 0x2E) { const l = this.live[1042] ? this.live[1042] * 100 : 3000;   // start-up lighting: [status][len_ms]
        return new Uint8Array([this.live[1041] && (this.live[488] & 1) && this.live[492] ? 0 : 2, ...o16(l)]); }
      if (c === 0x21) { const off = u16(p, 0), n = p[2], src = p[3] ? this.def : this.live; return new Uint8Array([0, ...o16(off), n, ...src.slice(off, off + n)]); }
      if (c === 0x22) { const off = u16(p, 0), n = p[2]; this.stage.set(p.slice(3, 3 + n), off); return new Uint8Array([0, ...o16(off)]); }
      if (c === 0x23) { if (crc32(this.stage) !== u32(p, 0)) return new Uint8Array([2, ...o32(this.seq), 255, 255]);
        this.live = this.stage.slice(); if (p[4] & 1) { this.seq++; this.src = this.src === 1 ? 2 : 1; this.unsaved = 0; } else this.unsaved = 1;
        return new Uint8Array([0, ...o32(this.seq), 255, 255]); }
      if (c === 0x24) { this.live = this.def.slice(); this.stage = this.def.slice(); if (p[0] & 1) { this.seq++; this.src = this.src === 1 ? 2 : 1; this.unsaved = 0; } return new Uint8Array([0, ...o32(this.seq)]); }
      if (c === 0x25) { const b = new Uint8Array(16); this.down.forEach((i) => { b[1 + (i >> 3)] |= 1 << (i & 7); }); return b; }
      if (c === 0x26) {
        if (!this.clock) return new Uint8Array([2, 0, 0, 0, 0, 0, 0, 0]);
        const d = new Date(this.clock.t + Date.now() - this.clock.at);
        return new Uint8Array([0, d.getUTCSeconds(), d.getUTCMinutes(), d.getUTCHours(), d.getUTCDate(), d.getUTCDay(), d.getUTCMonth() + 1, d.getUTCFullYear() % 100]);
      }
      if (c === 0x27) { this.clock = { t: Date.UTC(2000 + p[6], p[5] - 1, p[3], p[2], p[1], p[0]), at: Date.now() }; return new Uint8Array([0]); }
      if (c === 0x31) return new Uint8Array([0, p[0] < 104 ? p[0] : 255]);
      if (c === 0x2D) return new Uint8Array([0, 0x02, 1, 3, 0, 72, 62, 0, ...o32(12345)]);   // live status: BT1, Caps on
      if (c >= 0x3A && c <= 0x3D) {                     // font pack: the demo keeps it in RAM
        const need = FONTPACK_BIN();
        if (!this.fp) { this.fp = new Uint8Array(0x30000).fill(0xFF); if (!/[?&](stock|nofonts)\b/.test(location.search)) this.fp.set(need); }
        if (c === 0x3B) { this.fp.fill(0xFF, p[0] * 4096, p[0] * 4096 + 4096); return new Uint8Array([0, p[0]]); }
        if (c === 0x3C) { const off = p[0] | (p[1] << 8) | (p[2] << 16); for (let i = 0; i < p[3]; i++) this.fp[off + i] &= p[4 + i]; return new Uint8Array([0]); }
        const ok = this.fpOk ?? (need.length > 16 && need.every((v, i) => this.fp[i] === v)) ? 1 : 0;
        if (c === 0x3D) { this.fpOk = undefined; return new Uint8Array([0, ok]); }
        return new Uint8Array([0, ok, ...need.slice(8, 16), 0, 0, 0, 0, 0, 0, 0, 0]);
      }
      if (c >= 0x32 && c <= 0x39) {                     // animations: the screen's flash from block 0x3B, sparse
        this.fl = this.fl || new Map();
        const blk = (a) => { const k = a >>> 16; if (!this.fl.has(k)) this.fl.set(k, new Uint8Array(0x10000).fill(0xFF)); return this.fl.get(k); };
        const a24 = (o) => p[o] | (p[o + 1] << 8) | (p[o + 2] << 16);
        if (c === 0x38) c = 0x34;                       // streamed write: the same, the reply is dropped
        if (c === 0x32) { this.held = 1; return new Uint8Array([0, 69, this.n1 ?? 45, this.n2 ?? 24, 100, 0, 100, 0]); }
        if (c === 0x35) return new Uint8Array([0, 0, this.held ? 1 : 0, 0]);
        if (c === 0x39) return new Uint8Array([0, this.n1 ?? 45, this.n2 ?? 24, 100, 0, 100, 0, this.nb ?? 50, 100, 0]);
        if (c === 0x36) { const a = a24(0), l = a24(3); return new Uint8Array([0, ...o32(crc32(blk(a).subarray(a & 0xFFFF, (a & 0xFFFF) + l)))]); }
        if (!this.held) return new Uint8Array([6]);
        if (c === 0x33) { if (p[0] < 0x09 || p[0] > 0x7F) return new Uint8Array([1, p[0]]); this.fl.delete(p[0]); return new Uint8Array([0, p[0]]); }
        if (c === 0x34) { const a = a24(0), n = p[3]; if (a < 0x090000 || ((a & 255) + n) > 256) return new Uint8Array([1]);
          const b = blk(a); for (let i = 0; i < n; i++) b[(a & 0xFFFF) + i] &= p[4 + i]; return new Uint8Array([0]); }
        if (c === 0x37 && (p[6] & 2)) { this.held = 0; this.nb = p[0] === 0xFF ? 50 : p[0]; return new Uint8Array([0, this.nb, 0]); }
        if (c === 0x37) { if (p[6] & 1) { this.n1 = p[0] === 0xFF ? 45 : p[0]; this.n2 = p[0] === 0xFF ? 24 : p[1]; } this.held = 0;
          return new Uint8Array([0, this.n1 ?? 45, this.n2 ?? 24]); }
      }
      if (c >= 0x2A && c <= 0x2C) {
        this.sc = this.sc || Array.from({ length: 4 }, () => new Uint8Array(224));
        if (p[0] > 3) return new Uint8Array([1, p[0], p[1] || 0]);
        if (c === 0x2A) return new Uint8Array([0, p[0], p[1], p[2], ...this.sc[p[0]].slice(p[1], p[1] + p[2])]);
        if (c === 0x2B) { this.st = this.st && this.stk === p[0] ? this.st : this.sc[p[0]].slice(); this.stk = p[0]; this.st.set(p.slice(3, 3 + p[2]), p[1]); return new Uint8Array([0, p[0], p[1]]); }
        if (crc32(this.st) !== u32(p, 1)) return new Uint8Array([2, p[0], 255]);
        this.sc[p[0]] = this.st.slice(); return new Uint8Array([0, p[0], 255]);
      }
      if (c === 0x28 || c === 0x29) {
        this.pre = this.pre || Array.from({ length: 8 }, () => new Uint8Array(41));
        if (p[0] > 7) return new Uint8Array([1, p[0]]);
        if (c === 0x29) { this.pre[p[0]] = p[1] ? Uint8Array.from(p.slice(1, 42)) : new Uint8Array(41); return new Uint8Array([0, p[0]]); }
        return new Uint8Array([0, p[0], ...this.pre[p[0]]]);
      }
      throw new Error('no answer');
    }
    send(c, p = []) { return this.cmd(c, p).then(() => {}); }
    async readExt(addr, len) {                           // the screen memory as the demo has it (blank where unwritten)
      await new Promise((r) => setTimeout(r, 30));
      const out = new Uint8Array(len).fill(0xFF), fl = this.fl || new Map();
      for (let i = 0; i < len; i++) { const b = fl.get((addr + i) >>> 16); if (b) out[i] = b[(addr + i) & 0xFFFF]; }
      return out;
    }
    async readInt(addr, len) {                           // the keyboard's own flash: blank in the demo but for a marker
      await new Promise((r) => setTimeout(r, 30));
      const out = new Uint8Array(len).fill(0xFF);
      if (addr <= 0xFF000 && addr + len > 0xFF000) out.set([0xDE, 0x40, 0x7A, 0x11, 0x5E, +(/[?&]kb=(\d)/.exec(location.search) || [0, 0])[1]], 0xFF000 - addr);   // a made-up "MAC"
      return out;
    }
    close() { return Promise.resolve(); }
  }

  // ?demo: the keyboard's updater, simulated with ota_core.c's checks: blocks in order with their CRC-16, the end
  // report names the last block, (size - 4) = last * 16, the image CRC. Restarts 1.5 s after a good image.
  function demoOtaHid(demo) {
    const ls = new Set();
    let buf = null, next = 0, err = 0, quietUntil = 0;
    const reply = (bytes) => setTimeout(() => {
      const b = new Uint8Array(63); b.set(bytes);
      ls.forEach((f) => f({ reportId: 5, data: new DataView(b.buffer) }));
    }, 3);
    return {
      addEventListener: (n, f) => ls.add(f), removeEventListener: (n, f) => ls.delete(f),
      async sendReport(id, b) {
        if (id !== 5 || Date.now() < quietUntil) return;        // restarting: nobody answers
        const c = demo.crc;
        if (b[0] === 0x01) return reply([1, 8, 0, 0, 0, 0, 0, c & 255, (c >> 8) & 255, (c >> 16) & 255, c >>> 24]);
        if (b[0] !== 0x02) return;
        if (b[1] === 2 && b[3] === 1) { buf = new Uint8Array(0x40000).fill(0xFF); next = 0; err = 0; return reply([2, 0, 0]); }
        if (!buf) return reply([2, 3, 0, 6, 0xFF, 1]);
        if (b[1] === 6 && b[3] === 2) {
          const last = u16(b, 5), size = last * 16 + 4;
          if (!err && (((last + u16(b, 7)) & 0xFFFF) !== 0 || next !== last + 1 || u32(buf, 0x18) !== size)) err = 11;
          if (!err && M87OTA.telinkCrc(buf.subarray(0, size - 4)) !== u32(buf, size - 4)) err = 12;
          const st = err, crc = u32(buf, size - 4); buf = null;
          if (!st) { demo.crc = crc; quietUntil = Date.now() + 1500; }
          return reply([2, 3, 0, 6, 0xFF, st]);
        }
        for (let k = 0; k + 20 <= b[1] && !err; k += 20) {
          const blk = b.subarray(3 + k, 3 + k + 18), idx = u16(blk, 0);
          let cr = 0xFFFF; for (const x of blk) { cr ^= x; for (let j = 0; j < 8; j++) cr = cr & 1 ? (cr >>> 1) ^ 0xA001 : cr >>> 1; }
          if (cr !== u16(b, 3 + k + 18)) err = 5; else if (idx !== next) err = 6;
          else { buf.set(blk.subarray(2), idx * 16); next++; }
        }
        return reply(err ? [2, 3, 0, 6, 0xFF, err] : [2, 0, 0]);
      },
    };
  }

  // ------------------------------------------------------------------ state
  let dev = null, info = null, ver = null, defs = null, saved = null, work = null;
  // saved = what the keyboard runs now (re-read every few seconds, so Fn-key changes show up); work = the page's copy.
  // rgbBase / sbBase: the RGB bytes / the whole record from before a live preview, for Cancel.
  let rgbBase = null, sbBase = null;
  let ktHook = null;                           // key test labels, set once its picture exists
  let layer = 0, sel = null, busy = false, pickTimer = null, lastDown = new Set(), manualOff = false;
  const DEMO = location.search.includes('demo');
  const say = (t, cls) => { const m = $('msg'); m.textContent = t || ''; m.className = 'msg' + (cls ? ' ' + cls : ''); };
  // Long reads and writes: one strip, moved under the row of the button that started them, with the text, a bar and
  // the percentage. The result stays there until the next message of that kind. While its place is scrolled out of
  // view the running strip sticks to the bottom of the window (class away).
  const job = (() => {
    const el = document.createElement('div');
    el.className = 'job'; el.hidden = true;
    el.innerHTML = '<div class="jobin"><div class="jobt"><span class="msg" aria-live="polite"></span><b></b></div><progress max="1"></progress></div>';
    const box = el.firstChild, txt = box.querySelector('.msg'), pc = box.querySelector('b'), pr = box.querySelector('progress');
    let live = false, seen = true;
    const away = () => { el.style.minHeight = live && !seen ? el.offsetHeight + 'px' : ''; box.classList.toggle('away', live && !seen); };
    new IntersectionObserver((e) => { seen = e[e.length - 1].isIntersecting; away(); }).observe(el);
    const j = {
      get live() { return live; },
      say(t, cls) { txt.textContent = t || ''; txt.className = 'msg' + (cls ? ' ' + cls : ''); },
      set(v) { pr.value = v; pc.textContent = Math.floor(v * 100) + ' %'; },
      clear() { if (!live) { el.hidden = true; j.say(''); } },
      // runs fn with the strip at btn; one at a time (the keyboard answers one transfer at a time)
      async run(btn, fn) {
        if (live) { el.scrollIntoView({ block: 'nearest' }); return; }
        btn.closest('.bar, .crow').insertAdjacentElement('afterend', el);
        live = true; setTimeout(away, 200); j.say(''); pr.removeAttribute('value'); pc.textContent = '';
        el.hidden = false; el.classList.add('on'); btn.classList.add('jobbtn');
        try { return await fn(); }
        finally { live = false; away(); el.classList.remove('on'); btn.classList.remove('jobbtn'); el.hidden = !txt.textContent; }
      },
    };
    return j;
  })();
  const dirty = () => !!(work && saved) && (!same(work, saved) || rgbPending() || sbShown);

  // ------------------------------------------------------------------ keyboard picture
  const kb = $('kb');
  kb.style.setProperty('--kw', KW); kb.style.setProperty('--kh', KH);
  const keyEls = {};
  for (const k of LAY) {
    const e = document.createElement('button');
    e.type = 'button'; e.className = 'k'; e.dataset.idx = k.idx;
    e.style.cssText = `--x:${k.x};--y:${k.y};--w:${k.w}`;
    e.onclick = () => select(k.idx);
    kb.appendChild(e); keyEls[k.idx] = e;
  }
  const scr = document.createElement('div'); scr.className = 'scr'; scr.textContent = 'screen';
  scr.style.cssText = '--x:15.25;--y:0;--w:1.85'; kb.appendChild(scr);
  const knob = document.createElement('button'); knob.type = 'button'; knob.className = 'k knob'; knob.dataset.idx = 14;
  knob.style.cssText = '--x:17.25;--y:0;--w:1'; knob.title = 'Knob: press and turn'; knob.onclick = () => select(sel === 14 || sel === 105 || sel === 106 ? sel : 14);
  kb.appendChild(knob); keyEls[14] = knob;

  function draw() {
    for (const [idx, e] of Object.entries(keyEls)) {
      const i = +idx, b = work ? code(work, layer, i) : 0, base = work ? code(work, 0, i) : 0;
      const shown = layer && !b ? base : b;
      e.textContent = i === 14 ? '◉' : work ? (shown ? short(shown) : '') : '';
      e.classList.toggle('longk', e.textContent.length > 3);
      e.classList.toggle('fb', !!(work && layer && !b));
      const parts = i === 14 ? [14, 105, 106] : [i];          // the knob stands for press and both turns
      const differs = (ref) => !!(work && ref) && parts.some((j) => code(work, layer, j) !== code(ref, layer, j));
      e.classList.toggle('chg', differs(defs));
      e.classList.toggle('edt', differs(saved));
      e.classList.toggle('sel', sel === i || (i === 14 && (sel === 105 || sel === 106)));
      e.classList.toggle('na', !!(work && inactive(shown)));
      e.title = work ? (i === 14 ? 'Knob: press ' + name(code(work, layer, 14) || base) : (shown ? name(shown) : 'nothing')) + (inactive(shown) ? ' (not active yet)' : '') : '';
    }
    drawEditor(); drawKnob(); drawScreen(); drawFp(); drawFw(); drawNeed(); anDraw(); drawRgb(); drawFn(); drawState(); if (ktHook) ktHook(); drawBuilder();
  }

  // ------------------------------------------------------------------ key editor
  const selEl = $('edSel');
  function fillOptions() {
    const opts = [`<option value="0">${layer ? 'Same as base layer' : 'Nothing'}</option>`];
    for (const [g, list] of GROUPS) opts.push(`<optgroup label="${K.esc(g)}">` + list.map((c) => `<option value="${c}">${K.esc(name(c))}</option>`).join('') + '</optgroup>');
    selEl.innerHTML = opts.join('');
  }
  function drawEditor() {
    const on = !!(work && sel != null && !busy);
    selEl.disabled = !on; $('edDef').disabled = !on;
    let ks = document.querySelector('#ed .kseg');
    if (!ks) { ks = document.createElement('span'); ks.className = 'seg kseg';
      ks.innerHTML = [14, 105, 106].map((i) => `<button type="button" data-i="${i}">${{ 14: 'Press', 105: 'Turn ◂', 106: 'Turn ▸' }[i]}</button>`).join('');
      ks.onclick = (e) => { const b = e.target.closest('button'); if (b) select(+b.dataset.i); };
      $('edKey').after(ks); }
    const isKnob = sel === 14 || sel === 105 || sel === 106;
    ks.style.display = isKnob ? '' : 'none';             // the row is one line (no wrap): only its width changes
    ks.querySelectorAll('button').forEach((b) => b.classList.toggle('on', +b.dataset.i === sel));
    if (sel == null || !work) { $('edKey').textContent = 'Pick a key'; $('edWhere').textContent = ''; return; }
    const c = code(work, layer, sel), d = defs ? code(defs, layer, sel) : 0, base = code(work, 0, sel);
    const keyName = KNOB[sel] || name(code(defs || work, 0, sel)) + ' key';
    $('edKey').textContent = (layer ? 'Fn + ' : '') + keyName;
    $('edWhere').textContent = `row ${Math.floor(sel / 15)}, column ${sel % 15}`;
    $('edKey').title = $('edKey').textContent + ' (matrix ' + $('edWhere').textContent + ')';
    if (!selEl.options.length || selEl.dataset.layer != layer) { fillOptions(); selEl.dataset.layer = layer; }
    if (![...selEl.options].some((o) => +o.value === c)) selEl.insertAdjacentHTML('beforeend', `<option value="${c}">${K.esc(name(c))}</option>`);
    selEl.value = String(c);
    let note = 'Stock: ' + (d ? name(d) : layer ? 'same as base' : 'nothing') + '.';
    if (layer && !c) note = `Sends ${name(base)} (the base layer key). ` + note;
    if (inactive(c)) note = 'Kept from the stock keyboard; does nothing yet in this firmware. ' + note;
    if (c === 0x7C00) note = 'Hold 3 s to put every setting back to stock. ' + note;
    if (c === 0x5F10 || c === 0x5101) note = 'Holding it switches to the Fn layer. ' + note;
    $('edNote').textContent = note;
  }
  function select(i) { sel = i; draw(); }
  selEl.onchange = () => { if (!work || sel == null) return; setCode(work, layer, sel, +selEl.value); say(''); draw(); };
  $('edDef').onclick = () => { if (!work || sel == null || !defs) return; setCode(work, layer, sel, code(defs, layer, sel)); draw(); };
  $('layers').onclick = (e) => { const b = e.target.closest('button'); if (!b) return; layer = +b.dataset.l;
    $('layers').querySelectorAll('button').forEach((x) => x.classList.toggle('on', x === b)); selEl.dataset.layer = ''; draw(); };

  // ------------------------------------------------------------------ knob card
  const kf = $('kf'), ked = K.edits(kf, () => {});
  kf.elements.presses.addEventListener('input', () => { if (!work) return; const v = Math.round(+kf.elements.presses.value);
    if (v >= 1 && v <= 8) { work[P_OFF] = v; drawState(); } });
  kf.elements.presses.addEventListener('change', () => { if (work) { kf.elements.presses.value = work[P_OFF]; } });
  $('dir').onclick = (e) => { const b = e.target.closest('button'); if (!b || !work || busy) return; work[R_OFF] = +b.dataset.v; draw(); };
  function drawKnob() {
    const on = !!work && !busy;
    kf.elements.presses.disabled = !on;
    $('dir').querySelectorAll('button').forEach((b) => { b.disabled = !on; b.classList.toggle('on', !!work && +b.dataset.v === work[R_OFF]); });
    if (work) {
      if (document.activeElement !== kf.elements.presses) kf.elements.presses.value = work[P_OFF];
      const pe = kf.elements.presses; if (saved && work[P_OFF] !== saved[P_OFF]) pe.dataset.edited = '1'; else delete pe.dataset.edited;
      $('dir').classList.toggle('edt', !!(saved && work[R_OFF] !== saved[R_OFF]));
    }
  }

  // ------------------------------------------------------------------ screen card (firmware v0.5, settings protocol 2)
  const sf = $('sf');
  K.edits(sf, () => {});
  const scrOk = () => !!work && !!info && info.proto >= 2;
  const delayOk = (v) => v === 0 || (v >= 10 && v <= 2000);
  sf.elements.delay.addEventListener('input', () => { if (!scrOk()) return; const v = Math.round(+sf.elements.delay.value);
    if (sf.elements.delay.value !== '' && delayOk(v)) { work[DL_OFF] = v & 255; work[DL_OFF + 1] = v >> 8; drawScreen(); drawState(); } });
  sf.elements.delay.addEventListener('change', () => { if (work) sf.elements.delay.value = u16(work, DL_OFF); });
  $('spage').onclick = (e) => { const b = e.target.closest('button'); if (!b || !scrOk() || busy) return; work[PG_OFF] = +b.dataset.v; draw(); scrPush(); };
  $('sboot').onclick = (e) => { const b = e.target.closest('button'); if (!b || !scrOk() || busy) return; work[FL_OFF] = (work[FL_OFF] & ~1) | +b.dataset.v; draw(); scrPush(); };
  sf.elements.delay.addEventListener('change', () => scrPush());
  const brOk = () => scrOk() && info.proto >= 16;
  $('sbr').addEventListener('input', () => { if (!brOk() || busy) return; work[BR_OFF] = 9 - +$('sbr').value; drawScreen(); drawState(); });
  $('sbr').addEventListener('change', () => { if (brOk()) scrPush(); });
  // the screen bytes (482-485) go to the keyboard at once, not saved (as the RGB card); scrBase: what the flash has,
  // for Cancel, while the keyboard shows something else
  let scrBase = null;
  async function scrPush() {
    if (!dev || !saved || !work || busy || !scrOk()) return;
    while (rgbBusy || refreshing) await new Promise((r) => setTimeout(r, 15));
    rgbBusy = true;
    try {
      for (let tries = 0; tries < 2; tries++) {
        const buf = saved.slice();
        const br = brOk();
        for (let i = PG_OFF; i < PG_OFF + 4; i++) buf[i] = work[i];
        if (br) buf[BR_OFF] = work[BR_OFF];
        if (!scrBase) scrBase = [...saved.slice(PG_OFF, PG_OFF + 4), saved[BR_OFF]];
        if (tries) for (let off = 0; off < SIZE; off += 56) { const n = Math.min(56, SIZE - off); await dev.cmd(0x22, [off & 255, off >> 8, n, ...buf.slice(off, off + n)]); }
        else {
          await dev.cmd(0x22, [PG_OFF & 255, PG_OFF >> 8, 4, ...buf.slice(PG_OFF, PG_OFF + 4)]);
          if (br) await dev.cmd(0x22, [BR_OFF & 255, BR_OFF >> 8, 1, buf[BR_OFF]]);
        }
        const crc = crc32(buf), r = await dev.cmd(0x23, [crc & 255, (crc >> 8) & 255, (crc >> 16) & 255, crc >>> 24, 0]);
        if (r[0] === 0) { saved = buf; break; }
        if (r[0] !== 2) { say('Not shown on the keyboard: it refused the setting (status ' + r[0] + ').', 'bad'); break; }
        merge(await readSettings(0));
      }
    } catch (e) { say('Not shown on the keyboard: ' + e.message + '.', 'bad'); }
    rgbBusy = false; draw();
  }
  function drawScreen() {
    const on = scrOk() && !busy, old = !!(work && info && info.proto < 2);
    const pages = work && info && info.proto >= 4 ? [...Array.from({ length: work[513] || 1 }, (_, i) => [i, 'Page ' + (i + 1)]), [4, 'Anim 1'], [5, 'Anim 2']]
      : [[0, 'Status'], [1, 'Anim 1'], [2, 'Anim 2']];
    const html = pages.map(([v, n]) => `<button type="button" data-v="${v}">${n}</button>`).join('');
    if ($('spage').dataset.html !== html) { $('spage').innerHTML = html; $('spage').dataset.html = html; }
    sf.elements.delay.disabled = !on;
    for (const [id, off, m] of [['spage', PG_OFF, 255], ['sboot', FL_OFF, 1]]) {
      $(id).querySelectorAll('button').forEach((b) => { b.disabled = !on; b.classList.toggle('on', scrOk() && +b.dataset.v === (work[off] & m)); });
      $(id).classList.toggle('edt', !!(scrOk() && saved && (work[off] & m) !== (saved[off] & m)));
    }
    $('sbr').disabled = !(brOk() && !busy);
    $('sbrrow').title = work && info && info.proto < 16 ? 'Needs firmware with settings protocol 16 (v0.11 with screen brightness)'
      : 'Screen backlight. Fn + knob on the keyboard does the same.';
    if (brOk()) {
      const d = Math.min(9, work[BR_OFF]);
      if (document.activeElement !== $('sbr')) $('sbr').value = 9 - d;
      $('sbrv').textContent = (10 - d) + ' / 10';                     // levels: lcd_b91.c, even steps to the eye
      $('sbr').classList.toggle('edt', !!(saved && work[BR_OFF] !== saved[BR_OFF]));
    } else $('sbrv').textContent = '';
    if (scrOk()) {
      if (document.activeElement !== sf.elements.delay) sf.elements.delay.value = u16(work, DL_OFF);
      const de = sf.elements.delay; if (saved && u16(work, DL_OFF) !== u16(saved, DL_OFF)) de.dataset.edited = '1'; else delete de.dataset.edited;
    }
    $('scrNote').classList.toggle('bad', old);
    $('scrNote').textContent = old ? 'The screen settings need firmware v0.5 or later; this keyboard runs an older build.'
      : 'The animations can be changed in the Animations card below. The status page shows Caps Lock. Changes here show on the keyboard at once; Save keeps them. Fn+End / Fn+Home change the page on the keyboard; it remembers the page about 10 s after the last press.';
  }

  // ------------------------------------------------------------------ font pack (settings protocol 12, 0x3A-0x3D)
  // The fonts' pixels live in the keyboard's flash at 0xB0000, apart from the firmware (firmware/src/font_pack.h);
  // the pack this page carries is the one built with the firmware of this page's version.
  const FONTPACK_B64 = /*FONTPACK*/'';
  let fpBin = null;
  function FONTPACK_BIN() { if (!fpBin) fpBin = Uint8Array.from(atob(FONTPACK_B64), (c) => c.charCodeAt(0)); return fpBin; }
  let fpState = null;                                   // null: not known / old firmware; {ok, needLen, needCrc}
  const fpOk = () => !!(dev && info && info.proto >= 12 && info.mode);
  async function fpCheck() {
    fpState = null;
    if (fpOk()) {
      try { const r = await dev.cmd(0x3A); fpState = { ok: !!r[1], needLen: u32(r, 2), needCrc: u32(r, 6) }; } catch (e) { /* stays unknown */ }
    }
    drawFp();
  }
  // What the keyboard still needs, at the top of the page until it's fixed: the screen fonts (no text without them) and
  // a clock that was never set or is more than a day off (the clock chip comes with the factory's date).
  let kbId = '';                                       // tells keyboards apart for the backups (connect)
  let needFixed = false, setupRun = false;              // needFixed: fixed from this card, so it says so until Close
  function needs() {
    const l = [];
    if (!dev || !info || !info.mode) return l;
    if (fpState && !fpState.ok) l.push('font');
    const n = new Date(), now = Date.UTC(n.getFullYear(), n.getMonth(), n.getDate(), n.getHours(), n.getMinutes(), n.getSeconds());
    if (kbClock && (kbClock.status === 2 || (!kbClock.status && Math.abs(kbClock.t + Date.now() - kbClock.at - now) > 864e5))) l.push('clock');
    return l;
  }
  function drawNeed() {
    const l = needs(), done = !l.length && needFixed && !!dev;
    $('needcard').hidden = fwRun || setupRun || !(l.length || done);
    $('needcard').classList.toggle('done', done);
    $('needh').textContent = done ? 'Nothing is missing: your keyboard is ready' : 'Setup isn\u2019t finished';
    $('needfont').hidden = !l.includes('font') && !done;
    $('needfont').querySelector('.bar').hidden = !l.includes('font');
    $('needclock').hidden = !l.includes('clock');
    $('needok').hidden = !done;
    if (l.includes('font')) {
      const b = FONTPACK_BIN(), match = u32(b, 8) === fpState.needLen && u32(b, 12) === fpState.needCrc;
      $('needfontt').textContent = match ? 'The keyboard\u2019s screen shows only parts of its widgets: no text, no numbers. Installing them takes a moment; your settings stay as they are.'
        : 'This page has other fonts than the keyboard\u2019s firmware needs: use the settings page that came with that firmware, or install this page\u2019s firmware (Firmware update, below).';
      $('needfontb').hidden = !match; $('needfontb').disabled = busy || !!dev.viaRf;
    }
    if (l.includes('clock')) $('needclockh').textContent = kbClock.status === 2 ? 'The clock isn\u2019t set.' : 'The clock has the wrong date.';
    $('needclockb').disabled = busy;
  }
  $('needfontb').onclick = () => job.run($('needfontb'), async () => { await fpInstall(); needFixed = !!(fpState && fpState.ok); drawNeed(); });
  $('needclockb').onclick = async () => {
    $('needclockm').textContent = '';
    try { await clockSet(); needFixed = true; }
    catch (e) { $('needclockm').textContent = 'Could not set the clock: ' + e.message + '.'; $('needclockm').className = 'msg bad'; }
    draw();
  };
  $('needclose').onclick = () => { needFixed = false; drawNeed(); };
  function drawFp() {
    const b = FONTPACK_BIN(), match = !!(fpState && u32(b, 8) === fpState.needLen && u32(b, 12) === fpState.needCrc);
    $('fprow').hidden = !fpOk();
    $('fpst').textContent = !fpState ? '' : fpState.ok ? 'installed' : match ? 'missing: the screen shows no text' : 'missing, and this page has another version';
    $('fpst').className = fpState && !fpState.ok ? 'bad' : 'mut';
    $('fpinst').textContent = fpState && fpState.ok ? 'Install again' : 'Install';
    $('fpinst').disabled = busy || !fpState || !match || !!(dev && dev.viaRf);
  }
  $('fpinst').onclick = () => job.run($('fpinst'), fpInstall);
  async function fpInstall() {
    if (!fpOk() || busy) return;
    const b = FONTPACK_BIN();
    busy = true; draw();
    try {
      for (let sec = 0; sec < Math.ceil(b.length / 4096); sec++) {
        job.set(sec / Math.ceil(b.length / 4096) * 0.2);         // erasing: about a fifth of the time
        job.say(`Font pack: erasing ${sec + 1} of ${Math.ceil(b.length / 4096)}…`);
        const r = await dev.cmd(0x3B, [sec], SAVE_TIMEOUT); if (r[0] !== 0) throw new Error('erase refused (status ' + r[0] + ')');
      }
      for (let off = 0, k = 0; off < b.length; k++) {
        const n = Math.min(56, 256 - (off & 255), b.length - off);
        if (!(k % 200)) job.say('Writing the font pack…');
        const r = await dev.cmd(0x3C, [off & 255, (off >> 8) & 255, off >> 16, n, ...b.subarray(off, off + n)]);
        if (r[0] !== 0) throw new Error('write refused (status ' + r[0] + ')');
        off += n; job.set(0.2 + 0.8 * off / b.length);
      }
      const r = await dev.cmd(0x3D);
      job.say(r[1] ? 'Font pack installed: the screen shows text again.' : 'The font pack was written but doesn\u2019t check out; try again.', r[1] ? 'ok' : 'bad');
    } catch (e) { job.say('Font pack not installed: ' + e.message + '.', 'bad'); }
    busy = false;
    await fpCheck(); draw();
  }

  // ------------------------------------------------------------------ firmware installer (Firmware card, ui/ota.js)
  // The page carries one firmware image (firmware/release/, checked by build.py with the Python flasher's rules) and
  // installs it over the USB cable onto the original firmware v1.0.0.7 (CRC 0xE8EEF457; other versions are refused,
  // as nobody has checked them) or onto our firmware. Over Bluetooth our firmware ignores updates (main.c
  // ble_commands), and the page doesn't offer it. Afterwards: the new image's CRC must answer, then the font pack.
  const FW_B64 = /*FIRMWARE*/'';
  const FW = /*FWINFO*/{};
  const FWOLD = /*FWOLD*/[];                             // earlier releases {v, crc}, oldest first (firmware/README.md)
  let fwBin = null, fwStock = null, fwRun = false, fwPending = null;   // fwStock: a keyboard on the original firmware
  const FW_BIN = () => { if (!fwBin) fwBin = Uint8Array.from(atob(FW_B64), (c) => c.charCodeAt(0)); return fwBin; };
  const FW_CRC = () => (FW_B64 ? M87OTA.imageCrc(FW_BIN()) : null);
  const hex8 = (v) => '0x' + (v >>> 0).toString(16).toUpperCase().padStart(8, '0');
  const fwSay = (t, cls) => { if (job.live) job.say(t, cls); else job.clear(); const m = $('fwmsg'); m.textContent = t || ''; m.className = 'msg' + (cls ? ' ' + cls : ''); };
  const fwUsb = (d) => !!d && !d.viaBt && !d.viaRf && !!d.product;   // Bluetooth: Chrome gets no product name
  function fwTarget() { return fwStock || (dev && dev.d && fwUsb(dev) ? dev : null); }
  const fwLaterKey = () => hex8(ver) + '>' + FW.crc;      // "Not now" holds until the keyboard or the page changes
  function drawFw() {
    const t = fwTarget(), same = !fwStock && ver != null && ver === FW_CRC();
    const differs = !fwStock && !!dev && ver != null && !!FW_B64 && ver !== FW_CRC();
    const old = differs ? FWOLD.find((o) => o.crc === ver) : null;   // a known earlier release: offer the update
    let later = false; try { later = !!old && localStorage.getItem('m87.fwLater') === fwLaterKey(); } catch (e) { /* no storage */ }
    const notice = !!old && !later && !fwRun;
    const msg = !!$('fwmsg').textContent;
    const done = !fwRun && !fwStock && same && msg;        // just installed: say so, nothing more to install
    const closeable = !fwRun && !fwStock && !notice && msg; // a result (done or failed) stays until Close
    $('fwcard').hidden = !(fwRun || fwStock || notice || msg);
    $('fwlater').hidden = !notice;
    $('fwclose').hidden = !closeable;
    $('fwinst').hidden = done;
    $('fwh').textContent = fwRun ? `Installing firmware ${FW.version}` : done ? `Firmware ${FW.version} is installed`
      : notice ? `Firmware ${FW.version} is available` : 'Install the M87 firmware';
    if (notice) $('fwlead').textContent = `Your keyboard runs v${old.v}. This page has v${FW.version} (${FW.date}): ${String(FW.notes || '').split('. ')[0].replace(/\.?$/, '.')}`
      + (fwUsb(dev) ? '' : ' Plug in the USB cable (switch on USB) and connect again to install it.');
    else if (!fwStock) $('fwlead').textContent = '';
    $('fwinst').disabled = $('fwinst2').disabled = !t || busy || fwRun || !FW_B64;
    $('fwinst').textContent = `Install firmware ${FW.version || ''}`;
    if (fwPending != null && !t) {                         // installed, but the browser lost the keyboard: one click left
      $('fwh').textContent = 'Not finished yet: connect the keyboard again';
      $('fwinst').textContent = 'Connect to finish'; $('fwinst').disabled = busy; $('fwinst').hidden = false; $('fwclose').hidden = true;
    }
    $('fwinst2').textContent = same ? 'Install it again' : "Install this page's firmware";
    if (fwStock) $('fwlead').textContent = `This keyboard runs its original firmware. This page installs the M87 firmware ${FW.version} (${FW.date}): `
      + 'USB, Bluetooth and the 2.4 GHz dongle as before, plus a keymap editor, a status screen you lay out yourself, your own animations, '
      + 'lighting scenes and VIA. One click, about a minute, then the screen fonts go in by themselves.';
    const rows = [['This page has', FW.version ? `v${FW.version} (${FW.date}), CRC ${FW.crc}, ${Math.round(FW.size / 1024)} KB` : '—'],
      ['Keyboard runs', fwStock ? 'the original firmware v1.0.0.7' : ver == null ? '—' : same ? 'this same firmware'
        : old ? `v${old.v} (older), CRC ${hex8(ver)}` : 'a build this page doesn\u2019t know, CRC ' + hex8(ver)]];
    if (dev && !fwUsb(dev)) rows.push(['', 'Firmware goes in over the USB cable only (switch on USB).']);
    $('fwtab').tBodies[0].innerHTML = rows.map(([a, b]) => `<tr><th>${K.esc(a)}</th><td>${K.esc(b)}</td></tr>`).join('');
  }
  // after the restart: the keyboard whose updater answers with `crc` (the old firmware may answer first), or null
  async function fwFind(crc, ms) {
    const end = Date.now() + ms;
    while (Date.now() < end) {
      const ds = DEMO ? [fwFind.demo] : (await navigator.hid.getDevices()).filter((x) => x.vendorId === 0x320F && x.productId === 0x5055
        && x.productName && x.collections.some((c) => c.usagePage === 0xFFEF));
      for (const d of ds) {
        try { if (!DEMO && !d.opened) await d.open(); } catch (e) { continue; }
        const v = await M87OTA.version(DEMO ? d.d : d, 800);
        if (v && v.crc === crc) return { d, v };
      }
      await new Promise((r) => setTimeout(r, 500));
    }
    return null;
  }
  async function fwInstall() {
    const t = fwTarget();
    if (!t || busy || fwRun) return;
    const img = FW_BIN(), bad = M87OTA.problems(img), crc = M87OTA.imageCrc(img);
    if (bad.length) return fwSay('This page\u2019s firmware image is damaged (' + bad[0] + '); nothing was sent.', 'bad');
    const before = await M87OTA.version(t.d, 1500);
    if (!before) return fwSay('The keyboard\u2019s updater doesn\u2019t answer. Unplug it and plug it back in (cable, switch on USB), then try again.', 'bad');
    const stock = before.crc === M87OTA.STOCK_CRC;
    if (!stock && !t.product.startsWith('M87 safe shell')) return fwSay('This keyboard runs firmware this page doesn\u2019t know (CRC ' + hex8(before.crc) + '), so it installs nothing.', 'bad');
    if (!confirm(`Install the M87 firmware ${FW.version} on this keyboard?\n\n` + (before.crc === crc ? 'It runs this firmware already: this installs it again.\n\n' : '')
      + 'It takes about a minute. Keep the cable in and this page open. If it stops half way, the keyboard keeps the firmware it has now.\n\n'
      + 'To go back to the original firmware later, use the maker\u2019s "M87 Firmware Update" tool.')) return;
    fwRun = true; fwStock = null; manualOff = true; fwFind.demo = DEMO ? t : null;
    if (dev) await disconnect('', true);              // keep the HID device open for the update, stop every poll
    draw();
    const done = (t2, cls) => { fwRun = false; manualOff = false; fwSay(t2, cls); draw(); };
    let status;
    try {
      status = await M87OTA.run(t.d, M87OTA.reports(img), { progress: (i, n) => {
        if (i % 30 === 0 || i === n) { job.set(i / n); fwSay(`Installing firmware ${FW.version}\u2026`); } } });
    } catch (e) {
      return done('The transfer stopped (' + e.message + '). The keyboard keeps the firmware it had: unplug it, plug it back in and try again.', 'bad');
    }
    if (status !== 0) return done(`The keyboard refused the image (status ${status}). It keeps the firmware it had.`, 'bad');
    fwSay('Sent and accepted. The keyboard restarts into the new firmware\u2026');
    if (!DEMO) t.close();
    const found = DEMO && /[?&]lost\b/.test(location.search) ? null : await fwFind(crc, 30000);
    if (!found) { fwPending = crc; return done('The firmware is in, but the browser lost sight of the keyboard when it restarted. Click Connect to finish and pick the M87 again: the page then checks the firmware and installs the screen fonts (the screen shows no text without them).', 'warn'); }
    if (found.v.ver & M87OTA.SELFTEST_FAILED) return done('The new firmware runs but reports that its flash self-test failed. Put the original firmware back now with the maker\u2019s M87 Firmware Update tool.', 'bad');
    fwRun = false; manualOff = false;
    fwSay(`Firmware ${FW.version} installed and checked: it runs, and its updater answers.`, 'ok');
    await connect(DEMO ? found.d : new HidDev(found.d));
    await fwFinish();
  }
  // after the new firmware answers, straight away or after a reconnect: the screen fonts, then the backup offer
  async function fwFinish() {
    setupRun = true; drawNeed();
    try { await fwFonts(); } finally { setupRun = false; draw(); }
    if (!$('offercard').hidden) $('offercard').scrollIntoView({ block: 'nearest' });   // the backup: next step
  }
  // first install: the screen's fonts (font pack) aren't there yet
  async function fwFonts() {
    if (!(dev && fpState && !fpState.ok) || $('fpinst').disabled) return;
    fwSay(`Firmware ${FW.version} installed. Now the screen fonts\u2026`);
    await fpInstall();
    fwSay(fpState && fpState.ok ? `Done: firmware ${FW.version} and the screen fonts are installed. Your keyboard is ready.` : 'The firmware is installed, but the screen fonts didn\u2019t go in: press Install screen fonts below.', fpState && fpState.ok ? 'ok' : 'warn');
    $('fwcard').hidden = false;
  }
  for (const id of ['fwinst', 'fwinst2']) $(id).onclick = () => (fwPending != null && !fwTarget() ? $('conn').click() : job.run($(id), fwInstall));
  $('fwlater').onclick = () => { try { localStorage.setItem('m87.fwLater', fwLaterKey()); } catch (e) { /* no storage */ } drawFw(); };
  $('fwclose').onclick = () => { fwSay(''); drawFw(); };

  // ------------------------------------------------------------------ Animations card (settings protocol 11: 0x32-0x37)
  // Stock's own format on the screen's flash: one raw 240x135 RGB565 (big-endian) frame per 64 KB block, animation 1
  // from block 0x3B, animation 2 right after it, 69 blocks for both (firmware/src/lcd_anim.h). GIFs etc. are decoded
  // with the browser's ImageDecoder, thinned out evenly to the frames given, scaled (fill / fit) and dithered to 16 bits.
  const AW = 240, AH = 135, AFRAME = AW * AH * 2, AMAX = 69, ABLK = 0x10000, ABASE = 0x3B, BMAX = 50, BBASE = 0x09;
  const ALIM = [AMAX, AMAX, BMAX];                       // slot 2 = the boot animation (blocks 0x09-0x3A, 50 frames)
  // USB cable only: a frame is ~1,160 reports, one per connection interval over Bluetooth (tens of minutes a set)
  // and far slower through the dongle
  const anOk = () => !!(dev && info && info.proto >= 11 && info.mode && !dev.viaRf && !dev.viaBt);
  // end: source frames kept (the "Ends at" slider), so a GIF that loops back to its start can be cut short
  const an = [0, 1, 2, 3].map(() => ({ src: null, n: 0, d: 100, fit: 'fill', name: '', cache: null, key: '', end: 0 }));
  const anPos = [0, 0, 0, 0], anPaused = [false, false, false, false];   // preview: ms into each slot, paused
  const anRestart = (s) => { anPos[s] = 0; anPaused[s] = false; };
  const anLen = (a) => (a.end >= a.src.frames.length ? a.src.total : a.src.start[a.end]);   // ms of the source used
  let anBusy = false, anTick = 0;
  const anSay = (t, cls) => { if (job.live) return job.say(t, cls); job.clear(); anNote(t, cls); };
  const anNote = (t, cls) => { $('anmsg').textContent = t || ''; $('anmsg').className = 'msg' + (cls ? ' ' + cls : ''); };
  const clampN = (v, a, b) => Math.max(a, Math.min(b, v));

  // source: { frames: [ImageBitmap], start: [ms], total: ms }
  async function anDecode(file) {
    const frames = [], start = [];
    let t = 0;
    if (window.ImageDecoder && /gif|webp|png/.test(file.type) && await ImageDecoder.isTypeSupported(file.type)) {
      const dec = new ImageDecoder({ data: await file.arrayBuffer(), type: file.type });
      await dec.tracks.ready;
      await dec.completed;                               // all of the file parsed: the frame count is final
      const n = Math.min(dec.tracks.selectedTrack ? dec.tracks.selectedTrack.frameCount : 0, 600);
      for (let i = 0; i < n; i++) {
        const { image } = await dec.decode({ frameIndex: i });
        frames.push(await createImageBitmap(image));
        start.push(t);
        t += Math.max(20, (image.duration || 100000) / 1000);   // µs -> ms; browsers treat < 20 ms as 100 ms-ish
        image.close();
      }
      dec.close();
    }
    if (!frames.length) { frames.push(await createImageBitmap(file)); start.push(0); t = 1000; }
    return { frames, start, total: t };
  }
  // the source frame shown at time ms
  const anAt = (src, ms) => { let k = 0; while (k + 1 < src.frames.length && src.start[k + 1] <= ms) k++; return src.frames[k]; };
  const BAYER = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5];
  const anCv = document.createElement('canvas'); anCv.width = AW; anCv.height = AH;
  const anCx = anCv.getContext('2d', { willReadFrequently: true });
  // frame i of slot s: { img: ImageData as the screen shows it, raw: 64800 bytes RGB565 BE }
  function anFrame(s, i) {
    const a = an[s], bmp = anAt(a.src, i * anLen(a) / a.n);
    if (a.src.exact) {                                   // read from the keyboard: already the screen's own pixels
      anCx.drawImage(bmp, 0, 0);
      const img = anCx.getImageData(0, 0, AW, AH), raw = a.src.raw.get(bmp);
      return { img, raw };
    }
    anCx.fillStyle = '#000'; anCx.fillRect(0, 0, AW, AH);
    const k = (a.fit === 'fit' ? Math.min : Math.max)(AW / bmp.width, AH / bmp.height), w = bmp.width * k, h = bmp.height * k;
    anCx.imageSmoothingEnabled = true; anCx.imageSmoothingQuality = 'high';
    anCx.drawImage(bmp, (AW - w) / 2, (AH - h) / 2, w, h);
    const img = anCx.getImageData(0, 0, AW, AH), p = img.data, raw = new Uint8Array(AFRAME);
    for (let y = 0, o = 0, q = 0; y < AH; y++) {
      for (let x = 0; x < AW; x++, o += 4, q += 2) {
        const t = BAYER[(y & 3) * 4 + (x & 3)] / 16 - 0.5;          // ordered dither: smooth gradients in 16 bits
        const r = clampN(Math.round((p[o] + t * 8) / 255 * 31), 0, 31), g = clampN(Math.round((p[o + 1] + t * 4) / 255 * 63), 0, 63),
          b = clampN(Math.round((p[o + 2] + t * 8) / 255 * 31), 0, 31), v = (r << 11) | (g << 5) | b;
        raw[q] = v >> 8; raw[q + 1] = v & 255;
        p[o] = (r * 255 / 31) | 0; p[o + 1] = (g * 255 / 63) | 0; p[o + 2] = (b * 255 / 31) | 0;
      }
    }
    return { img, raw };
  }
  function anFrames(s) {                                 // all frames of slot s, made once per setting
    const a = an[s], key = a.src ? `${a.n}/${a.fit}/${a.end}` : '';
    if (a.key !== key) { a.cache = a.src ? Array.from({ length: a.n }, (_, i) => anFrame(s, i)) : null; a.key = key; }
    return a.cache;
  }
  const anUsed = (s) => (an[s].src ? an[s].n : 0);
  const anSpeed = (a) => clampN(Math.round(anLen(a) / a.n / 10) * 10, 10, 2000);   // keeps the original length
  function anSet(s, src, name) {                        // a new source: as many frames as fit, keeping its speed
    const a = an[s];
    a.src = src; a.name = name; a.key = '';
    if (!src) { a.n = 0; a.end = 0; anDraw(); return; }
    a.end = src.frames.length;
    anRestart(s);
    anFit(s, src.frames.length);
  }
  function anFit(s, want) {                              // frame count for `want` source frames, then the speed
    const a = an[s], o = s === 2 ? -1 : 1 - s;
    const other = o < 0 ? 0 : anUsed(o), lim = ALIM[s];
    a.n = want + other <= lim ? want : Math.min(want, lim, Math.max(lim - other, Math.ceil(lim / 2)));   /* at least half */
    a.d = anSpeed(a);
    if (o >= 0 && other + a.n > AMAX) { an[o].n = AMAX - a.n; an[o].d = anSpeed(an[o]); an[o].key = ''; }
    anDraw();
  }
  function anDraw() {
    const total = anUsed(0) + anUsed(1);
    $('anbudget').textContent = `${anUsed(0)} + ${anUsed(1)} of ${AMAX} frames` + (an[2].src ? `, boot ${anUsed(2)} of ${BMAX}` : '');
    $('anbudget').className = total > AMAX ? 'bad' : 'mut';
    const usbOnly = !!(dev && (dev.viaBt || dev.viaRf));
    for (const s of [0, 1, 2]) {
      const a = an[s], el = $('an' + s);
      $('an' + s + 'src').textContent = a.src ? `${a.name}: ${a.src.frames.length} frame${a.src.frames.length > 1 ? 's' : ''}, ${(a.src.total / 1000).toFixed(1)} s` : 'empty';
      el.querySelector('[data-a=n]').value = a.src ? a.n : '';
      el.querySelector('[data-a=d]').value = a.src ? a.d : '';
      const er = el.querySelector('[data-a=end]'), sn = a.src ? a.src.frames.length : 1;
      er.max = sn; er.value = a.src ? a.end : 1;
      el.querySelector('[data-a=endv]').textContent = !a.src ? '' : a.end >= sn ? 'the whole GIF'
        : `frame ${a.end} of ${sn} (${(anLen(a) / 1000).toFixed(1)} of ${(a.src.total / 1000).toFixed(1)} s)`;
      el.querySelectorAll('input, button').forEach((b) => { b.disabled = anBusy || (!a.src && b.dataset.a !== 'file' && b.dataset.a !== 'load')
        || (b.dataset.a === 'end' && a.src && a.src.frames.length < 2) || ((b.dataset.a === 'load' || b.dataset.a === 'install') && !anOk()); });
      el.querySelector('[data-a=install]').title = usbOnly ? 'USB only: connect with the cable (switch on USB) to install it'
        : !dev ? 'Connect the keyboard to install it' : !a.src ? 'Open a GIF or use AI code first'
        : `Write this slot into the keyboard's screen memory; the other ${s === 2 ? 'animations stay' : 'animation and the boot animation stay'} as they are`;
      el.querySelector('[data-a=load]').title = usbOnly ? 'USB only: connect with the cable (switch on USB) to read it back'
        : !dev ? 'Connect the keyboard to show what it has in this slot'
        : `Show what the keyboard has now in this slot (reads every frame back; about 1.3 s each)`;
      el.querySelectorAll('[data-a=fit] button').forEach((b) => b.classList.toggle('on', b.dataset.v === a.fit));
      if (!a.src) { const c = $('an' + s + 'cv').getContext('2d'); c.fillStyle = '#000'; c.fillRect(0, 0, AW, AH); }
    }
    $('anfac').disabled = $('anfacb').disabled = anBusy || !anOk();
    if (bkReady) bkDraw();
    for (const id of ['anfac', 'anfacb']) { const b = $(id); if (b.dataset.tip == null) b.dataset.tip = b.title;
      b.title = usbOnly ? 'USB only: connect with the cable (switch on USB) to install animations' : b.dataset.tip; }
    for (const id of ['anrun0', 'anrun1', 'anrun2', 'anai', 'anex']) $(id).disabled = anBusy;
    const cur = $('anmsg').textContent;
    if (!anBusy && (!cur || cur === anHint[0])) {         // the page's own hint follows the connection; other messages stay
      const h = dev && info && info.proto < 11 ? ['Installing needs firmware with animation support (settings protocol 11); the previews work anyway.', 'warn']
        : !dev ? ['Previews work without the keyboard; connect it to install.', '']
        : dev.viaBt || dev.viaRf ? ['Installing animations needs the USB cable (switch on USB): over '
          + (dev.viaBt ? 'Bluetooth it takes tens of minutes' : 'the 2.4 GHz dongle it would take hours') + '. The previews work anyway.', 'warn']
        : ['', ''];
      if (h[0] !== cur) anNote(h[0], h[1]);
      anHint = h;
    }
  }
  var anHint = ['', ''];                                 // var: draw() may run before this line
  var bkReady = false;                                   // the memory backups' code has run (bkDraw)
  // previews, each at its own frame time. Animations 1 and 2 loop as on the screen; the boot animation plays once
  // and stays on its last frame, as the keyboard shows it before the status page. Play / Pause / Restart per slot.
  setInterval(() => {
    if (document.hidden) return;
    anTick += 40;
    for (const s of [0, 1, 2, 3]) {
      const a = an[s], el = $('an' + s);
      const pb = el.querySelector('[data-a=play]'), pos = el.querySelector('[data-a=pos]');
      if (!a.src) { pb.textContent = 'Pause'; pos.textContent = ''; continue; }
      const fr = anFrames(s), n = fr.length;
      if (!anPaused[s]) anPos[s] += 40;
      let i = Math.floor(anPos[s] / a.d);
      const once = s === 2 || (s === 3 && a.src.once);
      if (once && i >= n) { i = n - 1; anPaused[s] = true; anPos[s] = (n - 1) * a.d; }   // once: hold the last frame
      else i %= n;
      pb.textContent = anPaused[s] ? 'Play' : 'Pause';
      pos.textContent = `frame ${i + 1} of ${n}` + (once && anPaused[s] && i === n - 1 ? ' (end)' : '');
      if (a.shown !== `${a.key}#${i}`) { a.shown = `${a.key}#${i}`; $('an' + s + 'cv').getContext('2d').putImageData(fr[i].img, 0, 0); }
    }
  }, 40);

  let anPick = 0;
  for (const s of [0, 1, 2]) {
    const el = $('an' + s);
    el.querySelector('[data-a=file]').onclick = () => { anPick = s; $('anfile').value = ''; $('anfile').click(); };
    el.querySelector('[data-a=clear]').onclick = () => anSet(s, null, '');
    el.querySelector('[data-a=load]').onclick = (e) => job.run(e.currentTarget, () => anLoad(s));
    el.querySelector('[data-a=install]').onclick = (e) => job.run(e.currentTarget, () => anInstall(s));
    el.querySelector('[data-a=fit]').onclick = (e) => { const b = e.target.closest('button'); if (b) { an[s].fit = b.dataset.v; anDraw(); } };
    el.querySelector('[data-a=n]').addEventListener('change', (e) => {
      const a = an[s]; if (!a.src) return;
      a.n = clampN(Math.round(+e.target.value) || 1, 1, s === 2 ? Math.min(BMAX, a.end) : AMAX - anUsed(1 - s));
      a.d = anSpeed(a); anRestart(s); anDraw();
    });
    const endIn = el.querySelector('[data-a=end]');
    endIn.addEventListener('input', () => {             // live: the preview stops on the new last frame
      const a = an[s]; if (!a.src) return;
      a.end = clampN(Math.round(+endIn.value) || 1, 1, a.src.frames.length);
      if (a.n > a.end) a.n = a.end;                      // never more frames than are left
      a.d = anSpeed(a); anPaused[s] = true; anPos[s] = (a.n - 1) * a.d; anDraw();
    });
    el.querySelector('[data-a=play]').onclick = () => {
      const a = an[s]; if (!a.src) return;
      if (anPaused[s] && s === 2 && anPos[s] >= (a.n - 1) * a.d) anRestart(s);   // at the end: play it again
      else anPaused[s] = !anPaused[s];
    };
    el.querySelector('[data-a=restart]').onclick = () => anRestart(s);
    $('an' + s + 'cv').onclick = () => el.querySelector('[data-a=play]').click();
    endIn.addEventListener('change', () => { const a = an[s]; if (a.src) anSay(`${['Animation 1', 'Animation 2', 'Boot animation'][s]}: `
      + `${a.end >= a.src.frames.length ? 'the whole GIF' : 'ends at frame ' + a.end + ' of ' + a.src.frames.length}, ${a.n} frames at ${a.d} ms.`, 'ok'); });
    el.querySelector('[data-a=d]').addEventListener('change', (e) => { const a = an[s]; if (a.src) { a.d = clampN(Math.round(+e.target.value) || 100, 10, 2000); anRestart(s); anDraw(); } });
    el.addEventListener('dragover', (e) => { e.preventDefault(); });
    el.addEventListener('drop', (e) => { e.preventDefault(); const f = e.dataTransfer.files[0]; if (f) anOpen(s, f); });
  }
  async function anOpen(s, f) {
    anSay('Reading ' + f.name + '…');
    try { anSet(s, await anDecode(f), f.name); anSay(`${f.name}: ${an[s].n} frame${an[s].n > 1 ? 's' : ''} at ${an[s].d} ms on the keyboard.`, 'ok'); }
    catch (e) { anSay(`${f.name} couldn't be read: ${e.message}`, 'bad'); }
  }
  $('anfile').onchange = () => { const f = $('anfile').files[0]; if (f) anOpen(anPick, f); };

  // ---- AI: the reply is JavaScript; it runs in a worker inside a sandboxed frame (anRun)
  const AN_EXAMPLE = `const FRAMES = 36;
const FRAME_MS = 70;
function draw(ctx, f, n, t) {
  const g = ctx.createLinearGradient(0, 0, 0, 135);
  g.addColorStop(0, '#12002a'); g.addColorStop(1, '#000000');
  ctx.fillStyle = g; ctx.fillRect(0, 0, 240, 135);
  ctx.strokeStyle = '#3a1a6a'; ctx.lineWidth = 2;
  for (let x = -((t * 240) % 24); x < 240; x += 24) { ctx.beginPath(); ctx.moveTo(x, 80); ctx.lineTo(x + (x - 120) * 0.8, 135); ctx.stroke(); }
  ctx.lineWidth = 3; ctx.strokeStyle = '#00f0ff'; ctx.beginPath();
  for (let x = 0; x <= 240; x += 4) { const y = 60 + 18 * Math.sin((x / 240) * 4 * Math.PI - t * 2 * Math.PI); x ? ctx.lineTo(x, y) : ctx.moveTo(x, y); }
  ctx.stroke();
  const s = 1 + 0.08 * Math.sin(t * 2 * Math.PI);
  ctx.save(); ctx.translate(120, 60); ctx.scale(s, s);
  ctx.font = 'bold 42px sans-serif'; ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
  ctx.shadowColor = '#ff2bd6'; ctx.shadowBlur = 12; ctx.fillStyle = '#ffffff'; ctx.fillText('MASH', 0, 0);
  ctx.restore();
}`;
  // once: the boot animation, played one time at plug-in. A looping GIF or loop-style code there ends on a picture
  // like its first one (the logo shrinks back), so the prompt asks for a build-up that ends on its final picture.
  function anPrompt(want, once) {
    const C = '  //';     // the page build drops lines starting with "//" (tools/embed_ui.py), also inside this text
    return (once
      ? `You write a short start-up animation for a small colour screen on a keyboard: 240 x 135 pixels, about 3 cm wide, 16-bit colour (65,536 colours). It plays ONCE when the keyboard is plugged in, then the screen switches to a status page.`
      : `You write short looping animations for a small colour screen on a keyboard: 240 x 135 pixels, about 3 cm wide, 16-bit colour (65,536 colours).`) + `
Reply with ONLY JavaScript (no explanation, no markdown fences) in exactly this form:
const FRAMES = 40;      // number of frames, ${once ? '1-50 (the boot animation has 50 frames of its own; 25-45 is typical)' : '1-69 (the keyboard holds 69 frames for its two animations together; 20-40 is typical)'}
const FRAME_MS = 80;    // time per frame in ms, 50-2000 (the screen manages about 20 frames a second at most)
const LOOP = ${once ? 'false' : 'true'};${once ? '      // plays once: t runs from 0 to exactly 1 (the last frame)' : '       // loops: t runs from 0 up to just under 1'}
function draw(ctx, f, n, t) {
${C}  ctx: the CanvasRenderingContext2D of a 240 x 135 canvas, cleared to black before every frame
${C}  f: frame number 0 .. n-1, n = FRAMES, ${once ? 't = f / (n - 1): 0 on the first frame, exactly 1 on the last' : 't = f / n (0 up to just under 1)'}
}
Rules:
${once
  ? `- It plays once and must NOT loop: build up (things fly in, draw themselves, fade or zoom in) to one final picture, and end on that final picture at t = 1. Never return to the starting picture, never shrink or undo the finished picture at the end (e.g. a logo must not fold back into its first shape).
- Let the build-up finish by about t = 0.8 and hold the finished picture still for the remaining frames, so it is clearly the end.
- Every frame is drawn from f / t alone (no state kept between frames); ease in and out (e.g. 1 - (1 - x) ** 3) rather than move at a constant speed.`
  : `- Every frame is drawn from f / t alone, and frame n would equal frame 0, so the loop is seamless (use whole turns of sin / cos over t, or positions that wrap).`}
- Standard Canvas 2D only: paths, rectangles, arcs, gradients, shadows, text (e.g. 'bold 40px sans-serif'). No images, no fetch, no DOM, no Date, no timers.
- If you need randomness, write a small seeded random function (same result every time); don't use Math.random.
- The screen is tiny: bold shapes, lines at least 2 px, text at least 14 px, strong contrast; avoid fine detail and very subtle colour steps.
Example of the format:
${AN_EXAMPLE}
Everything you need is above. If you can open web pages: the keyboard and this settings page are described at ${REPO} (webui/README.md, "Animations").
What I want: ${want || '(describe it here)'}`;
  }
  $('anwant').value = K.store.get('animWant', '');
  $('anwant').addEventListener('input', () => K.store.set('animWant', $('anwant').value));
  $('ancode').value = K.store.get('animCode', '');
  $('ancode').addEventListener('input', () => K.store.set('animCode', $('ancode').value));
  $('anex').onclick = () => { $('ancode').value = AN_EXAMPLE; K.store.set('animCode', AN_EXAMPLE); anPreview(); };
  const anKind = () => (K.store.get('animKind', 'loop') === 'once' ? 'once' : 'loop');
  const anKindDraw = () => $('ankind').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.v === anKind()));
  $('ankind').onclick = (e) => { const b = e.target.closest('button'); if (b) { K.store.set('animKind', b.dataset.v); anKindDraw(); } };
  anKindDraw();
  $('anai').onclick = async () => {
    const want = $('anwant').value.trim(), text = anPrompt(want, anKind() === 'once');
    try { await navigator.clipboard.writeText(text); anSay(want ? 'Copied: paste it into your AI, then paste its reply into the code box.' : 'Copied, but "What do you want?" is empty: describe it in the AI after pasting, or fill it in and copy again.', want ? 'ok' : 'warn'); }
    catch (e) { $('ancode').value = text; anSay('Clipboard not available: the prompt is in the code box; copy it from there.', 'warn'); }
  };
  function anRun(code) {                                // -> source { frames, start, total } or an Error
    code = code.replace(/^\s*```[a-z]*\s*\n?/i, '').replace(/\n?```\s*$/, '');
    const harness = `
;(() => {
  const W = 240, H = 135;
  if (typeof draw !== 'function') { postMessage({ err: 'there is no function draw(ctx, f, n, t)' }); return; }
  const n = Math.max(1, Math.min(69, Math.round(typeof FRAMES === 'number' ? FRAMES : 30)));
  const once = typeof LOOP !== 'undefined' && LOOP === false;   // plays once: the last frame gets t = 1
  const ms = Math.max(10, Math.min(2000, Math.round(typeof FRAME_MS === 'number' ? FRAME_MS : 80)));
  const c = new OffscreenCanvas(W, H), x = c.getContext('2d', { willReadFrequently: true });
  postMessage({ n, ms, once });
  for (let f = 0; f < n; f++) {
    x.save(); x.setTransform(1, 0, 0, 1, 0, 0); x.globalAlpha = 1; x.globalCompositeOperation = 'source-over';
    x.shadowBlur = 0; x.fillStyle = '#000'; x.fillRect(0, 0, W, H);
    try { draw(x, f, n, once ? (n > 1 ? f / (n - 1) : 1) : f / n); } catch (e) { postMessage({ err: 'frame ' + f + ': ' + e.message }); return; }
    x.restore();
    const d = x.getImageData(0, 0, W, H);
    postMessage({ f, data: d.data.buffer }, [d.data.buffer]);
  }
  postMessage({ done: true });
})();`;
    // The worker runs inside a sandboxed iframe: an opaque origin, so no WebHID (a worker of this page itself would
    // have navigator.hid), no access to the page; the frame's own CSP: no network, no other scripts.
    const js = JSON.stringify(code + '\n' + harness).replace(/</g, '\\u003c');
    const doc = '<!doctype html><meta http-equiv="Content-Security-Policy" content="default-src \'none\'; script-src \'unsafe-inline\' blob:; worker-src blob:">'
      + '<script>const w = new Worker(URL.createObjectURL(new Blob([' + js + '], { type: "text/javascript" })));'
      + 'w.onmessage = (e) => parent.postMessage(e.data, "*", e.data && e.data.data ? [e.data.data] : []);'
      + 'w.onerror = (e) => { e.preventDefault(); parent.postMessage({ err: e.message || "the code has an error" }, "*"); };<\/script>';
    return new Promise((ok, fail) => {
      const fr = document.createElement('iframe'), frames = [];
      let n = 0, ms = 80, once = false;
      fr.sandbox = 'allow-scripts'; fr.hidden = true; fr.srcdoc = doc;
      const stop = (e, v) => { clearTimeout(timer); removeEventListener('message', onMsg); fr.remove(); e ? fail(e) : ok(v); };
      const timer = setTimeout(() => stop(new Error('it took longer than 20 s (an endless loop?)')), 20000);
      const onMsg = async (ev) => {
        if (ev.source !== fr.contentWindow) return;
        const m = ev.data || {};
        if (m.err) return stop(new Error(String(m.err)));
        if (m.n) { n = clampN(m.n | 0, 1, AMAX); ms = clampN(m.ms | 0, 10, 2000); once = m.once === true; return; }
        if (m.data) {
          if (!(m.data instanceof ArrayBuffer) || m.data.byteLength !== AW * AH * 4 || frames.length >= n) return stop(new Error('unexpected output'));
          frames.push(createImageBitmap(new ImageData(new Uint8ClampedArray(m.data), AW, AH)));
          return;
        }
        if (m.done) {
          const bm = await Promise.all(frames);
          if (!n || bm.length !== n) return stop(new Error('unexpected output'));
          stop(null, { frames: bm, start: bm.map((_, i) => i * ms), total: n * ms, once });
        }
      };
      addEventListener('message', onMsg);
      document.body.appendChild(fr);
    });
  }
  // the preview under the code box: no slot involved; "Use as" takes the frames it already drew
  const aiSay = (t, cls) => { $('anaimsg').textContent = t || ''; $('anaimsg').className = 'msg' + (cls ? ' ' + cls : ''); };
  let aiCode = null, aiTry = 0;                          // the code the preview shows; the latest try
  // what an AI needs to mend its own answer, also in a new chat: the error, its answer, and the whole format again
  const fixText = (what, err, got, prompt) => `The ${what} you wrote doesn't work on the keyboard's settings page.\nThe error: ${err}\n\nFix it, check the rest for the same kind of mistake, and reply with the complete corrected ${what} only.\n\nWhat you wrote:\n${got}\n\nThe instructions it has to follow:\n${prompt}`;
  async function copyFix(text, tell) {
    try { await navigator.clipboard.writeText(text); tell('Copied: paste it into your AI, then paste its new reply here.', 'ok'); }
    catch (e) { tell('The browser didn\u2019t allow copying. Click the page once and try again.', 'warn'); }
  }
  let aiErr = null;                                      // {code, err}: the last code that didn't run
  $('anfix').onclick = () => { if (aiErr) copyFix(fixText('animation code', aiErr.err, aiErr.code, anPrompt($('anwant').value.trim(), /\bLOOP\s*=\s*false\b/.test(aiErr.code) || anKind() === 'once')), aiSay); };
  async function anPreview() {                           // -> the drawn source, or null
    const code = $('ancode').value.trim(), a = an[3], my = ++aiTry;
    if (!code) { aiSay('Paste the code from your AI first (or press Example).', 'warn'); return null; }
    if (code === aiCode && a.src) { anRestart(3); return a.src; }
    aiSay('Drawing the frames…'); $('anfix').hidden = true;
    try {
      const src = await anRun(code);
      if (my !== aiTry) return null;                     // newer code is being drawn
      a.src = src; a.key = ''; a.n = a.end = src.frames.length; a.d = anSpeed(a); a.shown = '';
      aiCode = code; anRestart(3); $('an3').hidden = false;
      aiSay(`${a.n} frame${a.n > 1 ? 's' : ''} at ${a.d} ms, ${src.once ? 'plays once' : 'loops'}. Only a preview so far: Use as\u2026 puts it in a slot.`, 'ok');
      return src;
    } catch (e) { if (my === aiTry) { aiErr = { code, err: e.message }; $('anfix').hidden = false; aiSay('The code didn\u2019t run: ' + e.message + (a.src ? '. The preview still shows the last code that did.' : ''), 'bad'); } return null; }
  }
  $('anprev').onclick = anPreview;
  $('ancode').addEventListener('paste', () => setTimeout(anPreview, 0));
  $('an3').querySelector('[data-a=play]').onclick = () => { if (!an[3].src) return;
    if (anPaused[3] && an[3].src.once && anPos[3] >= (an[3].n - 1) * an[3].d) anRestart(3); else anPaused[3] = !anPaused[3]; };
  $('an3').querySelector('[data-a=restart]').onclick = () => anRestart(3);
  for (const s of [0, 1, 2]) $('anrun' + s).onclick = async () => {
    const src = await anPreview();
    if (!src) return;
    anSet(s, src, 'AI code');
    aiSay(`${s === 2 ? 'Boot animation' : 'Animation ' + (s + 1)}: ${an[s].n} frame${an[s].n > 1 ? 's' : ''} at ${an[s].d} ms. Install on keyboard (above) sends it.`, 'ok');
  };

  // ---- installing: erase + write each block, check its CRC on the keyboard, then the header (counts and speeds)
  const anWait = (ms) => new Promise((r) => setTimeout(r, ms));
  async function anCmd(c, p, what, ms) {                // retries while the flash is busy (status 5)
    const until = Date.now() + 20000;
    for (;;) {
      const r = await dev.cmd(c, p, ms || TIMEOUT);
      if (r[0] !== 5) { if (r[0] !== 0) throw new Error(`${what}: status ${r[0]}`); return r; }
      if (Date.now() > until) throw new Error(what + ': the keyboard stayed busy');
      await anWait(c === 0x33 ? 20 : 2);
    }
  }
  async function anWrite(frames, first, end) {          // end: the 0x37 payload
    const total = frames.length;
    job.set(0);
    await anCmd(0x32, [total], 'start');                // the keyboard shows "ANIMATION k/total" meanwhile
    try {
      for (let i = 0; i < total; i++) {
        const blk = first + i, a = blk * ABLK, fr = frames[i];
        for (let attempt = 0; ; attempt++) {
          anSay(`Writing frame ${i + 1} of ${total}…`);
          await anCmd(0x33, [blk], `erasing block ${blk.toString(16)}`);
          for (const until = Date.now() + 5000; (await dev.cmd(0x35))[1] && Date.now() < until;) await anWait(5);   // erase done

          for (let off = 0; off < fr.length;) {
            const n = Math.min(56, 256 - ((a + off) & 255), fr.length - off), part = fr.subarray(off, off + n);
            if (part.some((v) => v !== 0xFF)) {           // erased bytes are 0xFF already
              const x = a + off, body = [x & 255, (x >> 8) & 255, x >> 16, n, ...part];
              if (attempt) await anCmd(0x34, body, 'writing');    // a second try: each write answered
              else await dev.send(0x38, body);                     // streamed at the USB pace; the CRC checks it
            }
            off += n;
            job.set((i + off / fr.length) / total);
          }
          const r = await anCmd(0x36, [a & 255, (a >> 8) & 255, a >> 16, fr.length & 255, (fr.length >> 8) & 255, fr.length >> 16], 'checking');
          if (u32(r, 1) === crc32(fr)) break;
          if (attempt) throw new Error(`frame ${i + 1} doesn't read back right`);
        }
      }
      return await anCmd(0x37, end, 'finishing');
    } catch (e) {
      try { await dev.cmd(0x37, [0, 0, 100, 0, 100, 0, 0]); } catch (e2) { /* the keyboard goes back by itself after 15 s */ }
      throw e;
    }
  }
  // ---- installing one slot; the keyboard keeps the other two. Animation 2 sits right after animation 1's frames
  // (lcd_core.c: block 0x3B + n1), so a new animation 1 with another frame count moves animation 2: it is read back
  // first and written again after it. A new animation 2 goes right after the keyboard's animation 1.
  const mins = (sec) => (sec < 90 ? `about ${Math.max(10, Math.round(sec / 10) * 10)} s` : `about ${Math.round(sec / 60)} min`);
  async function anInstall(s) {
    if (!anOk() || anBusy || !an[s].src) return;
    const fr = anFrames(s).map((x) => x.raw), d = Math.round(an[s].d);
    let inf;
    try { inf = await dev.cmd(0x39); } catch (e) { anSay('The keyboard didn\u2019t answer: ' + e.message, 'bad'); return; }
    const n1 = inf[1], n2 = inf[2], d1 = u16(inf, 3), d2 = u16(inf, 5);
    let first = BBASE, end = [fr.length, 0, d & 255, d >> 8, 0, 0, 3], move = 0;
    if (s < 2) {
      const other = s ? n1 : n2;
      if (fr.length + other > AMAX) {
        anSay(`Too many frames: animation ${2 - s} on the keyboard has ${other}, and the two share ${AMAX}. `
          + `Set Frames to ${AMAX - other} or fewer${other ? `, or install a shorter animation ${2 - s} first` : ''}.`, 'bad');
        return;
      }
      first = s ? ABASE + n1 : ABASE;
      move = s === 0 && fr.length !== n1 ? n2 : 0;      // animation 2 has to move
      end = s ? [n1, fr.length, d1 & 255, d1 >> 8, d & 255, d >> 8, 1] : [fr.length, n2, d & 255, d >> 8, d2 & 255, d2 >> 8, 1];
    }
    if (!(await bkBeforeInstall())) return;
    const sec = (fr.length + move) * 1.7 + move * 1.3;
    if (!confirm(`Install ${AN_NAME[s].toLowerCase()} on the keyboard (${fr.length} frames at ${d} ms, ${mins(sec)})? It replaces what the keyboard has there`
      + (s < 2 ? `; animation ${2 - s} stays as it is` + (move ? ` (it moves: its ${move} frames are read back and written again)` : '') : '')
      + '. Keep the keyboard plugged in; the originals can be put back from your backup.')) return;
    anBusy = true; anDraw();
    try {
      const frames = [...fr];
      if (move) {
        for (let i = 0; i < move; i++) {
          anSay(`Keeping animation 2: reading frame ${i + 1} of ${move}…`);
          frames.push(await dev.readExt((ABASE + n1 + i) * ABLK, AFRAME));
          job.set((i + 1) / move);
        }
      }
      const r = await anWrite(frames, first, end);
      const dl = work ? u16(work, DL_OFF) : 0;
      anSay(`Installed ${AN_NAME[s].toLowerCase()}: ` + (s === 2
        ? `${fr.length} frames (it just played once; it plays at every plug-in unless Boot animation is Off)`
        : `animation 1 has ${r[1]} frames, animation 2 ${r[2]} (Fn+End / Fn+Home)`) + '.'
        + (dl && s < 2 ? ` Note: Frame delay in the Screen card is ${dl} ms and overrides their own speeds; set it to 0 to use them.` : ''), 'ok');
    } catch (e) { anSay('Not installed: ' + e.message + '.', 'bad'); }
    anBusy = false; anDraw();
  }
  // ---- memory backups: read-only (dump.h 0x11 / 0x12), USB only, our firmware only (stock has no read-back).
  // Screen memory = what "Factory animations…" reads (backups/external_1.bin); keyboard memory = the keyboard's own
  // 1 MB, with stock's keymaps / config and the calibration and Bluetooth address unique to it (docs/BACKUPS.md).
  const MEM = {
    screen: { read: 'readExt', size: 0x800000, name: 'screen memory', file: 'm87-screen-memory', key: 'screenSaved', sec: 150,
      why: 'the maker\u2019s animations, which "Factory animations\u2026" can put back from this file' },
    keyboard: { read: 'readInt', size: 0x100000, name: 'keyboard memory', file: 'm87-keyboard-memory', key: 'kbSaved', sec: 20,
      why: 'the original firmware\u2019s settings, and the calibration and Bluetooth address unique to this keyboard' },
  };
  let bkBusy = false, bkSkip = null;                    // bkSkip: "install without a backup" chosen this visit
  // The file is saved by a click of its own: minutes after the first click browsers may hold back a download the page
  // starts, silently. With the save dialog the page knows it was written; without one (fallback) it can't tell.
  // Remembered per keyboard (kbId: a checksum of its own Bluetooth address, which never leaves this browser), so a second M87 gets
  // its own offer. Stock has no read-back, so right after the first install is the first moment this can run.
  const bkKey = (kind, id = kbId) => MEM[kind].key + (id ? '.' + id : '');
  const bkLast = (kind) => K.store.get(bkKey(kind), '');
  const bkWant = () => ['keyboard', 'screen'].filter((k) => !bkLast(k) && !(bkHeld[k] && bkHeld[k].id === kbId));
  function drawOffer() {
    const want = bkOk() && kbId ? bkWant() : [];
    $('offercard').hidden = !want.length || fwRun || setupRun || !!(fpState && !fpState.ok) || !!K.store.get('bkLater.' + kbId, '')
      || (DEMO && !/[?&]stock\b/.test(location.search));
    if ($('offercard').hidden) return;
    const mb = want.reduce((t, k) => t + (MEM[k].size >> 20), 0), sec = want.reduce((t, k) => t + MEM[k].sec, 0);
    $('offert').textContent = (want.includes('screen') ? 'The screen memory holds the default animations: once you install your own, only this backup can bring them back. ' : '')
      + (want.includes('keyboard') ? 'The keyboard memory holds the calibration and Bluetooth address unique to this keyboard. ' : '') + `${mb} MB, ${mins(sec)}.`;
    $('offerb').disabled = $('offerno').disabled = busy || bkBusy || anBusy;
  }
  $('offerb').onclick = () => job.run($('offerb'), async () => {
    for (const k of bkWant()) if (!(await memBackup(k, bkSay, false))) return;
    $('savecard').scrollIntoView({ block: 'nearest' });
  });
  $('offerno').onclick = () => { K.store.set('bkLater.' + kbId, true); drawOffer(); };
  const bkHeld = {};
  const bkWaits = (k) => !!bkHeld[k] && !bkHeld[k].saved;
  function drawSave() {
    const ks = Object.keys(bkHeld), open = ks.filter((k) => !bkHeld[k].saved);
    $('savecard').hidden = !ks.length; $('saveok').hidden = !ks.length || !!open.length;
    $('savecard').querySelector('.note').hidden = !open.length;
    $('saveh').textContent = open.length ? (open.length > 1 ? 'Backups ready: save both files' : 'Backup ready: save the file') : 'Backup saved';
    $('saverows').replaceChildren(...ks.map((k) => {
      const h = bkHeld[k], row = document.createElement('div'), b = document.createElement('button'), t = document.createElement('span');
      row.className = 'bar'; b.type = 'button'; b.className = h.saved ? 'o' : ''; b.textContent = h.saved ? 'Save again\u2026' : 'Save file\u2026';
      b.dataset.save = k; b.disabled = !!h.busy; b.onclick = () => saveHeld(k);
      t.className = 'needt'; const n = document.createElement('b'); n.textContent = k === 'screen' ? 'Screen memory (animations)' : 'Keyboard memory';
      t.append(n, ` ${h.msg || h.file + ', ' + (h.blob.size >> 20) + ' MB'}`); row.append(t, b); return row;
    }));
  }
  async function saveHeld(k) {
    const h = bkHeld[k]; if (h.busy) return;
    h.busy = true; drawSave();
    let how = '';
    try {
      if (window.showSaveFilePicker) {
        const f = await showSaveFilePicker({ suggestedName: h.file, types: [{ description: 'M87 memory backup', accept: { 'application/octet-stream': ['.bin'] } }] });
        try { const w = await f.createWritable(); await w.write(h.blob); await w.close(); how = 'saved as ' + f.name + '. Keep it somewhere safe.'; }
        catch (e) { h.msg = 'was not saved (' + e.message + '). Try again, or pick another folder.'; }
      } else how = 'dl';
    } catch (e) { if (e.name === 'AbortError') h.msg = h.saved ? h.msg : 'not saved yet.'; else how = 'dl'; }   // no dialog here (policy, frame)
    if (how === 'dl') { K.save(h.file, h.blob); how = 'sent to your browser\u2019s downloads as ' + h.file + '. Check that it\u2019s there; if not, press Save again.'; }
    if (how) { h.saved = true; h.msg = how; K.store.set(bkKey(k, h.id), new Date().toISOString().slice(0, 10)); }
    h.busy = false; drawSave(); bkDraw();
    if (h.saved && !job.live) { job.clear(); bkSay(`The ${MEM[k].name} was ${h.msg}`, 'ok'); }
  }
  $('saveclose').onclick = () => { for (const k of Object.keys(bkHeld)) delete bkHeld[k]; drawSave(); bkDraw(); };
  addEventListener('beforeunload', (e) => { if (Object.values(bkHeld).some((h) => !h.saved)) { e.preventDefault(); e.returnValue = ''; } });
  bkReady = true;
  const bkOk = () => !!(dev && info && !dev.viaBt && !dev.viaRf && typeof dev.readInt === 'function');
  async function memBackup(kind, tell, ask = true) {    // -> true once it's read and waits for its Save button
    const m = MEM[kind];
    if (!bkOk() || bkBusy || anBusy) return false;
    if (ask && !confirm(`Save a backup of the ${m.name} (${m.size >> 20} MB, ${mins(m.sec)})? It holds ${m.why}.\n\n`
      + 'It only reads. Keys don\u2019t type while each part is read; keep the cable in.')) return false;
    bkBusy = anBusy = true; anDraw();
    const out = new Uint8Array(m.size), part = 0x10000, id = kbId;
    try {
      for (let a = 0; a < m.size; a += part) {
        tell(`Backing up the ${m.name}\u2026`); job.set(a / m.size);
        out.set(await dev[m.read](a, part), a);
      }
      bkHeld[kind] = { id, file: `${m.file}-${id ? id + '-' : ''}${K.fileStamp()}.bin`, blob: new Blob([out], { type: 'application/octet-stream' }), saved: false, msg: '' };
      tell(`The ${m.name} is read and checked. Now press Save file to keep it (also at the top of the page).`, 'warn');
      drawSave();
      return true;
    } catch (e) { tell(`The ${m.name} backup stopped: ${e.message}. Nothing was changed on the keyboard; try again.`, 'bad'); return false; }
    finally { bkBusy = anBusy = false; anDraw(); }
  }
  const bkSay = (t, cls) => { if (job.live) return job.say(t, cls); $('bkmsg').textContent = t || ''; $('bkmsg').className = 'msg' + (cls ? ' ' + cls : ''); };
  $('bkkb').onclick = () => bkWaits('keyboard') ? saveHeld('keyboard') : job.run($('bkkb'), () => memBackup('keyboard', bkSay));
  $('bkscr').onclick = () => bkWaits('screen') ? saveHeld('screen') : job.run($('bkscr'), () => memBackup('screen', bkSay));
  $('anbk').onclick = () => bkWaits('screen') ? saveHeld('screen') : job.run($('anbk'), () => memBackup('screen', anSay));
  function bkDraw() {
    drawOffer();
    const why = !dev ? 'Connect the keyboard first' : !bkOk() ? 'USB only: connect with the cable (switch on USB)' : '';
    for (const [id, kind] of [['bkkb', 'keyboard'], ['bkscr', 'screen'], ['anbk', 'screen']]) {
      const b = $(id), m = MEM[kind], last = bkLast(kind);
      b.dataset.t = b.dataset.t || b.textContent;          // read and waiting: the same button saves the file
      b.textContent = bkWaits(kind) ? 'Save file\u2026' : b.dataset.t; b.classList.toggle('o', !bkWaits(kind));
      b.disabled = !bkWaits(kind) && (!bkOk() || bkBusy || anBusy);
      b.title = bkWaits(kind) ? 'Save the ' + m.name + ' that was just read' : why || `Save the ${m.name} to a file (${m.size >> 20} MB, ${mins(m.sec)}, read-only): ${m.why}`
        + (last ? `. Last saved from this browser ${last}.` : '. Not saved from this browser yet.');
    }
  }
  // before the first animation install: the factory animations are only recoverable from a screen backup
  async function bkBeforeInstall() {
    if (bkLast('screen') || bkSkip === kbId) return true;
    if (bkWaits('screen')) { anSay('Save the backup first (Save file, at the top of the page), then Install on keyboard again.', 'warn'); $('savecard').scrollIntoView({ block: 'nearest' }); return false; }
    if (confirm('This browser hasn\u2019t saved a backup of this keyboard\u2019s screen memory yet. Installing replaces frames there, and the maker\u2019s '
      + 'animations can only be put back ("Factory animations\u2026") from such a backup. (If animations were installed before, it holds what is there now.)\n\n'
      + `OK: back it up first (8 MB, ${mins(MEM.screen.sec)}), then install.\nCancel: install without a backup.`)) {
      if (await memBackup('screen', anSay, false)) anSay('The default animations are read. Press Save file at the top of the page, then Install on keyboard again.', 'warn');
      return false;                                      // nothing is replaced before the file is saved
    }
    bkSkip = kbId;
    return true;
  }
  let anFacBoot = false;                                 // which factory set the backup file is for
  // ---- what the keyboard has: counts and speeds (INFO), then every frame through the read-only dump
  const rgb565ToImage = (raw) => { const im = new ImageData(AW, AH); for (let i = 0, o = 0; i < AW * AH; i++, o += 4) {
    const v = (raw[2 * i] << 8) | raw[2 * i + 1]; im.data[o] = ((v >> 11) * 255 / 31) | 0; im.data[o + 1] = (((v >> 5) & 63) * 255 / 63) | 0;
    im.data[o + 2] = ((v & 31) * 255 / 31) | 0; im.data[o + 3] = 255; } return im; };
  const AN_NAME = ['Animation 1', 'Animation 2', 'The boot animation'];
  async function anLoad(s) {                             // one slot: what the keyboard has there now
    if (!anOk() || anBusy) return;
    let inf;
    try { inf = await dev.cmd(0x39); } catch (e) { anSay('The keyboard didn\u2019t answer: ' + e.message, 'bad'); return; }
    const [first, n, d] = [[ABASE, inf[1], u16(inf, 3)], [ABASE + inf[1], inf[2], u16(inf, 5)], [BBASE, inf[7], u16(inf, 8)]][s];
    if (!n) { anSay(`${AN_NAME[s]} on the keyboard is empty.`, 'warn'); return; }
    if (an[s].src && !confirm(`Read ${AN_NAME[s].toLowerCase()} from the keyboard (${n} frames, about ${Math.max(1, Math.round(n * 1.3))} s; `
      + `keys don't type while a frame is read)? What this slot has now (${an[s].name}) is replaced.`)) return;
    anBusy = true; anDraw();
    try {
      const frames = [], raw = new Map();
      for (let i = 0; i < n; i++) {
        anSay(`Reading ${AN_NAME[s].toLowerCase()}: frame ${i + 1} of ${n}…`);
        const r = await dev.readExt((first + i) * ABLK, AFRAME);
        const bmp = await createImageBitmap(rgb565ToImage(r));
        raw.set(bmp, r); frames.push(bmp);
        job.set((i + 1) / n);
      }
      an[s].src = { frames, start: frames.map((_, i) => i * d), total: n * d, exact: true, raw };
      an[s].name = 'on the keyboard'; an[s].n = n; an[s].d = d; an[s].key = ''; an[s].end = n; anRestart(s);
      anSay(`${AN_NAME[s]}: loaded from the keyboard, ${n} frames at ${d} ms.`, 'ok');
    } catch (e) { anSay('Not loaded: ' + e.message + '.', 'bad'); }
    anBusy = false; anDraw();
  }
  $('anfac').onclick = () => { if (anOk() && !anBusy) { anFacBoot = false; $('anbak').value = ''; $('anbak').click(); } };
  $('anfacb').onclick = () => { if (anOk() && !anBusy) { anFacBoot = true; $('anbak').value = ''; $('anbak').click(); } };
  $('anbak').onchange = () => { const f = $('anbak').files[0]; if (f) job.run($(anFacBoot ? 'anfacb' : 'anfac'), () => anFactory(f)); };
  async function anFactory(f) {
    if (f.size !== 0x800000) { anSay(`${f.name} isn't a backup of the screen memory (that is 8 MB: backups/external_1.bin).`, 'bad'); return; }
    const all = new Uint8Array(await f.arrayBuffer()), frames = [], first = anFacBoot ? BBASE : ABASE, count = anFacBoot ? BMAX : AMAX;
    for (let i = 0; i < count; i++) frames.push(all.subarray((first + i) * ABLK, (first + i) * ABLK + AFRAME));
    const what = anFacBoot ? 'original boot animation' : 'factory animations';
    if (frames.every((x) => x.every((v) => v === 0xFF))) { anSay(`That file has no ${what} in it.`, 'bad'); return; }
    if (!confirm(`Write the ${what} (${count} frames from ${f.name}) back (about ${Math.max(1, Math.round(count * 1.7 / 60))} min)?`)) return;
    anBusy = true; anDraw();
    try { await anWrite(frames, first, [0xFF, 0, 0, 0, 0, 0, anFacBoot ? 3 : 1]); anSay(`The ${what} ${anFacBoot ? 'is' : 'are'} back${anFacBoot ? ' (it just played once)' : ''}.`, 'ok'); }
    catch (e) { anSay('Not finished: ' + e.message + '.', 'bad'); }
    anBusy = false; anDraw();
  }
  anDraw();

  // ------------------------------------------------------------------ RGB card (firmware v0.8, settings protocol 5)
  const rgbOk = () => !!work && rgbLive() && work.length >= 1024;
  const RG = { on: [1, 1], effect: [2, 255], hue: [3, 255], sat: [4, 255], bright: [5, 255], speed: [6, 255], power: [7, 255] };
  const rgbSet = (k, v) => { if (!rgbOk() || busy) return; const [i, m] = RG[k];
    work[RGB_OFF + i] = (work[RGB_OFF + i] & ~m) | (v & m); if (!work[RGB_OFF]) work[RGB_OFF] = 1; rgbEdited(); draw(); };
  const rgbGet = (b, k) => b[RGB_OFF + RG[k][0]] & RG[k][1];
  const rgbMoves = () => rgbGet(work, 'effect') !== 0 || [0, 1, 2].some((z) => work[ZONE_OFF + 3 * z] === 2 || work[ZONE_OFF + 3 * z] === 4);
  for (const k of ['on', 'effect', 'speed', 'power']) {
    $('r' + k).onclick = (e) => { const b = e.target.closest('button'); if (b) rgbSet(k, +b.dataset.v); };
  }
  for (const k of ['hue', 'sat', 'bright']) $('r' + k).addEventListener('input', (e) => rgbSet(k, +e.target.value));
  function rgbCss(h, s, v) {                          // the same colour wheel as rgb_core.c, for the swatch
    const reg = Math.floor(h * 6 / 256), rem = h * 6 - reg * 256;
    const p = Math.floor(v * (255 - s) / 255), q = Math.floor(v * (255 - Math.floor(s * rem / 255)) / 255),
      u = Math.floor(v * (255 - Math.floor(s * (255 - rem) / 255)) / 255);
    const t = [[v, u, p], [q, v, p], [p, v, u], [p, q, v], [u, p, v], [v, p, q]][Math.min(reg, 5)];
    return `rgb(${t[0]},${t[1]},${t[2]})`;
  }
  // zones: the 20 non-key LEDs (84-103) placed on the left edge, the right edge or the middle strip
  const ZN = ['Left edge', 'Right edge', 'Middle strip'];
  const zoneOf = (b, led) => (b[MAP_OFF + ((led - 84) >> 2)] >> (((led - 84) & 3) * 2)) & 3;
  const setZoneOf = (b, led, z) => { const i = MAP_OFF + ((led - 84) >> 2), sh = ((led - 84) & 3) * 2; b[i] = (b[i] & ~(3 << sh)) | (z << sh); };
  $('rzones').innerHTML = ZN.map((n, z) => `<div class="crow"><span>${n}</span><span class="seg wrap z5" id="rz${z}">`
    + ['Keys', 'Colour', 'Breathe', 'Off', 'Chase'].map((t, v) => `<button type="button" data-v="${v}">${t}</button>`).join('') + `</span></div>`
    + `<div class="zcol" id="rzc${z}"><input type="range" class="rr hue" id="rzh${z}" min="0" max="255" title="${n}: colour">`
    + `<input type="range" class="rr sat" id="rzs${z}" min="0" max="255" title="${n}: saturation (left = white)"></div>`
    // own brightness / speed / chase direction (second block 1032-1040, protocol 16); 0 = the keys' setting
    + `<div class="zx" id="rzx${z}"><span>Brightness</span><input type="range" id="rzb${z}" min="0" max="255" title="${n}: brightness; all the way left = the same as the keys"><small id="rzbv${z}" class="mut"></small>`
    + `<span id="rzpl${z}">Speed</span><span class="seg" id="rzp${z}" style="grid-column:span 2">`
    + ['Keys', '1', '2', '3', '4', '5'].map((t, v) => `<button type="button" data-v="${v}" title="${v ? 'Speed ' + v + ' (1 slow, 5 fast)' : 'The same speed as the keys'}">${t}</button>`).join('') + `</span>`
    + `<span id="rzdl${z}">Direction</span><span class="seg" id="rzd${z}" style="grid-column:span 2"><button type="button" data-v="0">Forward</button><button type="button" data-v="1">Reverse</button></span></div>`).join('');
  const ZX_OFF = R2 + 8;                                 // per zone [bright, speed, flags]
  const p16 = () => !!(info && info.proto >= 16 && work && work.length >= 1088);
  for (let z = 0; z < 3; z++) {
    $('rz' + z).onclick = (e) => { const b = e.target.closest('button'); if (!b || !rgbOk() || busy) return; work[ZONE_OFF + 3 * z] = +b.dataset.v;
      if (+b.dataset.v === 1 || +b.dataset.v === 2 || +b.dataset.v === 4) { if (!work[ZONE_OFF + 3 * z + 2] && !work[ZONE_OFF + 3 * z + 1]) work[ZONE_OFF + 3 * z + 2] = 255; }
      rgbEdited(); draw(); };
    for (const [id, o] of [['rzh', 1], ['rzs', 2]]) $(id + z).addEventListener('input', (e) => { if (!rgbOk() || busy) return; work[ZONE_OFF + 3 * z + o] = +e.target.value; rgbEdited(); draw(); });
    $('rzb' + z).addEventListener('input', (e) => { if (!rgbOk() || busy || !p16()) return; work[ZX_OFF + 3 * z] = +e.target.value; rgbEdited(); draw(); });
    $('rzp' + z).onclick = (e) => { const b = e.target.closest('button'); if (!b || !rgbOk() || busy || !p16()) return; work[ZX_OFF + 3 * z + 1] = +b.dataset.v; rgbEdited(); draw(); };
    $('rzd' + z).onclick = (e) => { const b = e.target.closest('button'); if (!b || !rgbOk() || busy || !p16()) return;
      work[ZX_OFF + 3 * z + 2] = (work[ZX_OFF + 3 * z + 2] & ~1) | +b.dataset.v; rgbEdited(); draw(); };
  }
  // second block controls (protocol 8)
  for (const [id, off] of [['rrange', RANGE_OFF], ['rbgh', BGH_OFF], ['rbgs', BGS_OFF], ['rbgb', BGB_OFF], ['rdist', DIST_OFF], ['rfade', FADE_OFF]]) {
    $(id).addEventListener('input', (e) => { if (!rgbOk() || busy || !p8()) return; work[off] = Math.max(off === DIST_OFF ? 8 : 0, +e.target.value); rgbEdited(); draw(); });
  }
  // what each control does depends on the effect: its row shows only when it matters, its tooltip says what it does
  const FX = ['Solid', 'Breathe', 'Wave', 'Spiral', 'Reactive', 'Ripple', 'Stars', 'Custom'];
  const TIPS = {
    rhue: (f) => [
      'The colour of the whole board.', 'The colour that breathes.',
      'Where the colours start; with Colour range below 255 the centre of the colour band.',
      'Where the colours start; with Colour range below 255 the centre of the colour band.',
      'The colour a pressed key flashes.', 'The colour of the rings.',
      'The stars\' colour; with Colour range above 0 they vary around it.',
      'Custom scene: each layer has its own colour; this one shows only if the scene is empty.'][f],
    rsat: (f) => 'How strong the colour is: 0 = white, 255 = the pure colour' + (f >= 4 ? ' (the flashes / rings / stars; the background has its own).' : '.'),
    rbright: (f) => (f === 7 ? 'Dims the whole custom scene (each layer has its own brightness on top).' : f >= 4 ? 'How bright a flash / ring / star is at its peak (the background has its own brightness).' : 'How bright the lights are.') + ' Fn+\u2191 / Fn+\u2193 on the keyboard.',
    rspeed: (f) => ['Speed: used by the zones\' Breathe and Chase.', 'How long one breath takes: 6 s (1) to 1.2 s (5).',
      'How fast the colours sweep across: 9 s (1) to 1.6 s (5) for a full turn.', 'How fast the colours turn round: 9 s (1) to 1.6 s (5) for a full turn.',
      'Speed: used by the zones\' Breathe and Chase (a flash fades by Fade).', 'How fast a ring travels: 4.5 (1) to 17.5 (5) keys per second.',
      'How many stars appear: 3 (1) to 18 (5) per second.', 'Custom scene: each layer has its own speed.'][f],
    rrange: (f) => f === 6 ? 'How different the stars\' colours are: 0 = all the chosen colour, 255 = any colour.'
      : 'How much of the colour wheel is used: 255 = the whole rainbow turning, smaller = a band around the chosen colour that sways back and forth, 0 = the chosen colour only.',
    rbgh: () => 'The colour of the resting board under the flashes / rings / stars.',
    rbgs: () => 'How strong the background colour is: 0 = white.',
    rbgb: () => 'How bright the resting board is: 0 = dark between the flashes.',
    rdist: () => 'How far a ring spreads before it is gone, in quarter keys: 20 = about 5 keys, 100 = 25 keys, 255 = right across the board.',
    rfade: () => 'How long a flash takes to fade: 0 = 0.15 s, 71 = about 1 s, 255 = 3.2 s' + '.',
  };
  const SHOW = { rrange: [2, 3, 6], rbgh: [4, 5, 6], rbgs: [4, 5, 6], rbgb: [4, 5, 6], rdist: [5], rfade: [4, 5, 6] };
  function rgbRows(f) {
    $('rzh').hidden = $('rzones').hidden = f === 7;      // a scene draws the edges itself (its own layers)
    $('rspeed').closest('.crow, label').hidden = f === 7;
    for (const [id, tip] of Object.entries(TIPS)) {
      const el = $(id), row = el.closest('label, .crow'), t = tip(f) + ' (' + FX[f] + ')';
      if (row) { row.title = t; if (SHOW[id]) row.hidden = !(p8() && SHOW[id].includes(f)); }
      el.title = t;
      const n = el.parentNode.querySelector('.rv'); if (n) n.title = t;
    }
  }

  // colour balance: how much to take off red / green / blue (the LEDs' white is bluish)
  for (let j = 0; j < 3; j++) {
    $('rwb' + j).addEventListener('input', (e) => { if (!rgbOk() || busy || info.proto < 6) return; work[WB_OFF + j] = 255 - +e.target.value; rgbEdited(); draw(); });
  }
  // a 0-255 number box beside every slider in the card; typing a number moves the slider (and the LEDs)
  const rgbNums = [];
  for (const sl of document.querySelectorAll('#rgbcard input.rr')) {
    const w = document.createElement('span'); w.className = 'rrw';
    sl.parentNode.insertBefore(w, sl); w.appendChild(sl);
    const n = document.createElement('input'); n.type = 'number'; n.min = 0; n.max = 255; n.step = 1; n.className = 'rv';
    n.setAttribute('aria-label', (sl.title || sl.closest('label, .crow')?.firstChild?.textContent || 'value') + ' (0-255)');
    w.appendChild(n);
    const put = () => { if (n.value === '') return; const v = Math.max(0, Math.min(255, Math.round(+n.value)));
      if (+sl.value !== v) { sl.value = v; sl.dispatchEvent(new Event('input')); } };
    n.addEventListener('input', put);
    n.addEventListener('change', () => { put(); n.value = sl.value; });
    rgbNums.push([sl, n]);
  }
  const syncNums = () => { for (const [sl, n] of rgbNums) { n.disabled = sl.disabled; if (document.activeElement !== n) n.value = sl.value; } };

  // presets: the look of the lights (on/off, effect, colour, brightness, speed, zones, colour balance); the current
  // cap and the LED places belong to the keyboard. Firmware with protocol 7 keeps 8 of them on the keyboard (0x28 /
  // 0x29; Fn+PgUp / Fn+PgDn step through them there); older firmware: kept by this page in this browser.
  const PRESET_IDX = [1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 15, 16, 22, 23, 24];
  const PRESET2 = [RANGE_OFF, BGH_OFF, BGS_OFF, BGB_OFF, DIST_OFF, FADE_OFF];   // protocol 8: 6 more bytes per preset
  const p8 = () => !!(info && info.proto >= 8);
  const p10 = () => !!(info && info.proto >= 10);      // protocol 10: + the custom scene (41 bytes; 255 = none stored)
  const lookNow = () => [...PRESET_IDX.map((i) => work[RGB_OFF + i]), ...(p8() ? PRESET2.map((i) => work[i]) : []),
    ...(p10() ? [work[R2 + 7]] : [])];
  const sceneOfLook = (l) => (l.length >= 25 ? l[24] : 255);
  // an 18-byte look (older presets): the second block as the keyboard would fill it in (background = colour at 1/8)
  const look2Of = (l) => (l.length >= 24 ? l.slice(18, 24) : [255, l[2], l[3], l[4] >> 3, 100, 71]);
  const kbPre = () => !!(dev && info && info.proto >= 7 && info.mode);
  let kbSlots = null;                                   // [{name, look}] or null per slot, as read from the keyboard
  const enc = new TextEncoder(), dec = new TextDecoder();
  const nameBytes = (n) => { let b = enc.encode(n); while (b.length > 15) { n = n.slice(0, -1); b = enc.encode(n); } return b; };
  async function readPresets() {
    const out = [];
    for (let k = 0; k < 8; k++) {
      const r = await dev.cmd(0x28, [k]);
      if (r[0] !== 0) throw new Error('preset read refused');
      const b = r.slice(2, p10() ? 43 : p8() ? 42 : 36);
      out.push(b[0] ? { name: dec.decode(b.slice(1, 16)).replace(/\0+$/, ''), look: [...b.slice(16, p10() ? 41 : p8() ? 40 : 34)] } : null);
    }
    kbSlots = out;
  }
  async function writePreset(k, name, look) {
    const b = new Uint8Array(p10() ? 41 : p8() ? 40 : 34);
    if (look) { b[0] = 1; b.set(nameBytes(name), 1); b.set(look.slice(0, 18), 16); if (p8()) b.set(look2Of(look), 34); if (p10()) b[40] = sceneOfLook(look); }
    const r = await dev.cmd(0x29, [k, ...b], SAVE_TIMEOUT);
    if (r[0] !== 0) throw new Error(r[0] === 4 ? 'flash write failed' : r[0] === 3 ? 'the keyboard refused the preset' : 'status ' + r[0]);
    kbSlots[k] = look ? { name: dec.decode(nameBytes(name)), look: [...look] } : null;
  }
  const browserPresets = () => K.store.get('rgbPresets', {});
  function presetList() {                               // [[name, look, slot]]
    if (kbPre() && kbSlots) return kbSlots.map((p, k) => p && [p.name || 'Preset ' + (k + 1), p.look, k]).filter(Boolean);
    return Object.entries(browserPresets()).map(([n, l]) => [n, l, -1]).sort((a, b) => a[0].localeCompare(b[0]));
  }
  function drawPresets() {
    const ps = presetList(), cur = $('rpsel').value;
    const html = ps.length ? ps.map(([n, , k]) => `<option value="${K.esc(n)}">${K.esc(n)}${k >= 0 ? ' (' + (k + 1) + ')' : ''}</option>`).join('') : '<option value="">No presets yet</option>';
    if ($('rpsel').dataset.html !== html) { $('rpsel').innerHTML = html; $('rpsel').dataset.html = html; if (ps.some((p) => p[0] === cur)) $('rpsel').value = cur; }
    const on = rgbOk() && !busy;
    $('rpsel').disabled = !ps.length;
    $('rpload').disabled = !on || !ps.length;
    $('rpdel').disabled = !ps.length || busy;
    $('rpsave').disabled = !rgbOk() || busy || (kbPre() && !kbSlots);
    $('rpwhere').textContent = kbPre() ? 'on the keyboard (8; Fn+PgUp / Fn+PgDn)' : 'in this browser';
  }
  const rgbNote = (t, cls) => { const m = $('rf').nextElementSibling.querySelector('.smsg'); m.textContent = t; m.className = 'smsg ' + (cls || 'mut'); };
  $('rpsave').onclick = async () => {
    if (!rgbOk() || busy) return;
    const ps = presetList(), def = $('rpsel').value || 'Preset ' + (ps.length + 1);
    let n = (prompt('Name for this preset:', def) || '').trim();
    if (!n) return;
    const look = lookNow();
    if (kbPre()) {
      n = dec.decode(nameBytes(n));
      let k = kbSlots.findIndex((p) => p && p.name === n);
      if (k >= 0 && !confirm(`Replace the preset "${n}"?`)) return;
      if (k < 0) k = kbSlots.findIndex((p) => !p);
      if (k < 0) { rgbNote('All 8 preset places are used: delete one first.', 'bad'); return; }
      try { await writePreset(k, n, look); rgbNote(`Preset "${n}" saved on the keyboard (place ${k + 1}).`, 'ok'); }
      catch (e) { rgbNote('Preset not saved: ' + e.message + '.', 'bad'); }
    } else {
      n = n.slice(0, 40);
      const bp = browserPresets();
      if (bp[n] && !confirm(`Replace the preset "${n}"?`)) return;
      bp[n] = look; K.store.set('rgbPresets', bp); rgbNote(`Preset "${n}" kept in this browser.`, 'ok');
    }
    drawPresets(); $('rpsel').value = n;
  };
  $('rpload').onclick = () => {
    const n = $('rpsel').value, p = presetList().find((x) => x[0] === n);
    if (!p || !rgbOk() || busy) return;
    PRESET_IDX.forEach((i, k) => { if (i < 22 || info.proto >= 6) work[RGB_OFF + i] = p[1][k]; });
    if (p8()) look2Of(p[1]).forEach((v, k) => { work[PRESET2[k]] = v; });
    const sc = sceneOfLook(p[1]), scMoved = info.proto >= 9 && sc < 4 && work[R2 + 7] !== sc;
    if (scMoved) work[R2 + 7] = sc;                     // the preset's own scene (none stored: the selected one stays)
    if (info.proto < 7) {                                 // older firmware: no effects 2-6, no chase
      if (work[RGB_OFF + 2] > 1) work[RGB_OFF + 2] = 0;
      for (let z = 0; z < 3; z++) if (work[ZONE_OFF + 3 * z] > 3) work[ZONE_OFF + 3 * z] = 1;
    }
    rgbEdited(); draw(); if (scMoved && sceneOk()) sceneLoad();
    rgbNote(`"${n}" is on the keyboard now; Save keeps it.`);
  };
  $('rpdel').onclick = async () => {
    const n = $('rpsel').value, p = presetList().find((x) => x[0] === n);
    if (!p || !confirm(`Delete the preset "${n}"?`)) return;
    if (p[2] >= 0) {
      try { await writePreset(p[2], '', null); } catch (e) { rgbNote('Not deleted: ' + e.message + '.', 'bad'); return; }
    } else { const bp = browserPresets(); delete bp[n]; K.store.set('rgbPresets', bp); }
    drawPresets(); rgbNote(`Preset "${n}" deleted.`);
  };
  // after connecting: the keyboard's presets; browser presets from before are offered to the keyboard once
  async function presetsOnConnect() {
    kbSlots = null;
    if (!kbPre()) return;
    try { await readPresets(); } catch (e) { rgbNote('Presets not read: ' + e.message + '.', 'bad'); return; }
    const bp = Object.entries(browserPresets()), free = kbSlots.filter((p) => !p).length;
    if (bp.length && !K.store.get('rgbPresetsCopied', false) && free &&
        confirm(`Copy the ${bp.length} RGB preset(s) kept in this browser to the keyboard (${free} free place(s))?`)) {
      for (const [n, look] of bp.slice(0, free)) {
        const k = kbSlots.findIndex((p) => !p);
        try { await writePreset(k, n, look); } catch (e) { rgbNote('Copy stopped: ' + e.message + '.', 'bad'); break; }
      }
      K.store.set('rgbPresetsCopied', true);
    }
    draw();
  }

  function drawRgb() {
    const ok = rgbOk(), on = ok && !busy, old = !!(work && info && info.proto < 5);
    const wbOk = !!(info && info.proto >= 6);          // colour balance: firmware 0xC773722B on (protocol 6)
    $('rwb0').closest('.crow').title = wbOk ? $('rwb0').closest('.crow').dataset.t : 'Needs a newer firmware build (settings protocol 6)';
    for (let j = 0; j < 3; j++) { const e = $('rwb' + j); e.disabled = !on || !wbOk;
      if (ok) { if (document.activeElement !== e) e.value = 255 - work[WB_OFF + j];
        if (rgbBase && work[WB_OFF + j] !== rgbBase[WB_OFF + j]) e.dataset.edited = '1'; else delete e.dataset.edited; } }
    for (let z = 0; z < 3; z++) {
      const m = ok ? work[ZONE_OFF + 3 * z] : 0;
      $('rz' + z).querySelectorAll('button').forEach((b) => { b.disabled = !on || (+b.dataset.v === 4 && info.proto < 7); b.classList.toggle('on', ok && +b.dataset.v === m); });
      $('rz' + z).classList.toggle('edt', !!(ok && rgbBase && m !== rgbRef()[ZONE_OFF + 3 * z]));
      $('rzc' + z).hidden = !(ok && (m === 1 || m === 2 || m === 4));
      for (const [id, o] of [['rzh', 1], ['rzs', 2]]) { const e = $(id + z); e.disabled = !on;
        if (ok) { if (document.activeElement !== e) e.value = work[ZONE_OFF + 3 * z + o];
          if (rgbBase && work[ZONE_OFF + 3 * z + o] !== rgbRef()[ZONE_OFF + 3 * z + o]) e.dataset.edited = '1'; else delete e.dataset.edited; } }
      if (ok) $('rzs' + z).style.setProperty('--to', rgbCss(work[ZONE_OFF + 3 * z + 1], 255, 255));
      const zx = ok && p16() && (m === 1 || m === 2 || m === 4), ref = ok && rgbBase ? rgbRef() : null;
      $('rzx' + z).hidden = !zx;
      if (zx) {
        const o = ZX_OFF + 3 * z, br = work[o], spd = work[o + 1], rev = work[o + 2] & 1, eb = $('rzb' + z);
        eb.disabled = !on;
        if (document.activeElement !== eb) eb.value = br;
        $('rzbv' + z).textContent = br ? Math.round(br / 2.55) + ' %' : 'as keys';
        if (ref && br !== ref[o]) eb.dataset.edited = '1'; else delete eb.dataset.edited;
        $('rzpl' + z).hidden = $('rzp' + z).hidden = m === 1;             // speed: Breathe and Chase only
        $('rzdl' + z).hidden = $('rzd' + z).hidden = m !== 4;             // direction: Chase only
        $('rzp' + z).querySelectorAll('button').forEach((b) => { b.disabled = !on; b.classList.toggle('on', +b.dataset.v === spd); });
        $('rzd' + z).querySelectorAll('button').forEach((b) => { b.disabled = !on; b.classList.toggle('on', +b.dataset.v === rev); });
        $('rzp' + z).classList.toggle('edt', !!(ref && spd !== ref[o + 1]));
        $('rzd' + z).classList.toggle('edt', !!(ref && rev !== (ref[o + 2] & 1)));
      }
    }
    if (ok) {
      const n = [0, 0, 0, 0]; for (let k = 0; k < 20; k++) n[zoneOf(work, 84 + k)]++;
      const mapEdited = !!(rgbBase && [0, 1, 2, 3, 4].some((i) => work[MAP_OFF + i] !== rgbRef()[MAP_OFF + i]));
      $('rmap').textContent = n[0] === 20 ? 'None placed: every edge and strip LED follows the keys.'
        : `${n[1]} left, ${n[2]} right, ${n[3]} in the middle strip` + (n[0] ? `, ${n[0]} not placed (they follow the keys)` : '') + (mapEdited ? ' (not saved yet)' : '') + '.';
    } else $('rmap').textContent = '';
    for (const k of ['on', 'effect', 'speed', 'power']) {
      $('r' + k).querySelectorAll('button').forEach((b) => { b.disabled = !on || (k === 'speed' && !rgbMoves()) || (k === 'effect' && +b.dataset.v > 1 && info.proto < (+b.dataset.v === 7 ? 9 : 7));
        b.classList.toggle('on', ok && +b.dataset.v === rgbGet(work, k)); });
      $('r' + k).classList.toggle('edt', !!(ok && rgbBase && rgbGet(work, k) !== rgbGet(rgbRef(), k)));
    }
    for (const k of ['hue', 'sat', 'bright']) {
      const e = $('r' + k); e.disabled = !on;
      if (ok) { if (document.activeElement !== e) e.value = rgbGet(work, k);
        if (rgbBase && rgbGet(work, k) !== rgbGet(rgbRef(), k)) e.dataset.edited = '1'; else delete e.dataset.edited; }
    }
    if (ok) {
      const h = rgbGet(work, 'hue'), s = rgbGet(work, 'sat');
      $('rsw').style.background = rgbCss(h, s, 255);
      $('rsat').style.setProperty('--to', rgbCss(h, 255, 255));
      $('rsw').classList.toggle('off', !rgbGet(work, 'on'));
    }
    if (ok) {
      rgbRows(rgbGet(work, 'effect'));
      if (p8()) for (const [id, off] of [['rrange', RANGE_OFF], ['rbgh', BGH_OFF], ['rbgs', BGS_OFF], ['rbgb', BGB_OFF], ['rdist', DIST_OFF], ['rfade', FADE_OFF]]) {
        const e = $(id); e.disabled = !on;
        if (document.activeElement !== e) e.value = work[off];
        if (rgbBase && work[off] !== rgbBase[off]) e.dataset.edited = '1'; else delete e.dataset.edited;
      }
      if (p8()) $('rbgs').style.setProperty('--to', rgbCss(work[BGH_OFF], 255, 255));
    } else rgbRows(0);
    syncNums(); drawPresets(); drawScene(); drawIntro();
    $('rgbNote').classList.toggle('bad', old);
    $('rgbNote').textContent = old ? 'RGB lighting needs firmware v0.8 or later; this keyboard runs an older build.'
      : 'Changes show on the keyboard right away; Save keeps them, Cancel puts back what it showed before. On the keyboard: Fn+Bksp lights on/off, Fn+Ins next effect, Fn+Del colour, '
        + 'Fn+\u2191 / Fn+\u2193 brightness, Fn+\u2190 / Fn+\u2192 speed, Fn+PgUp / Fn+PgDn presets; the keyboard remembers them about 10 s after the last press. '
        + 'The current cap dims the whole board when the LEDs would draw more than the chosen amount (an estimate: the exact LED part is unknown).';
  }

  // ------------------------------------------------------------------ per-card Save / Cancel, live state
  // Each card saves only its own bytes, on top of what the keyboard runs at that moment (read just before), so a
  // change made on the keyboard (Fn+Bksp, Fn+End, ...) is never overwritten by an older copy on this page.
  const SEC = { keys: [[0, 480]], knob: [[480, 482]], screen: [[482, 486], [514, 515]], nkro: [[486, 487]], rgb: [[487, 512], [1024, 1088]],
    builder: [[512, 514], [515, 1024]] };   // 514 (screen brightness) belongs to the Screen card
  const inSec = (names, i) => names.some((n) => SEC[n].some(([a, b]) => i >= a && i < b));
  function secDirty(n) {
    if (!work || !saved) return false;
    if (n === 'rgb') return rgbPending();
    if (n === 'screen' && scrBase && [...work.slice(PG_OFF, PG_OFF + 4), work[BR_OFF]].some((v, i) => v !== scrBase[i])) return true;
    return SEC[n].some(([a, b]) => { for (let i = a; i < Math.min(b, work.length); i++) if (work[i] !== saved[i]) return true; return false; });
  }
  function rgbRef() { const b = saved.slice(); if (rgbBase) rgbCopy(b, rgbBase); return b; }   // rgbBase: a whole record
  function rgbPending() { return !!(rgbBase && work && work.length >= 512 && !rgbSame(rgbBase, work)) || !!(rgbBase && rgbLiveOnly); }
  let rgbLiveOnly = false;                 // the keyboard shows a preview that isn't saved in its flash
  // what the keyboard runs now: bytes the page hasn't edited follow it
  function merge(live) {
    if (!work || !saved || same(live, saved)) return false;
    for (let i = 0; i < Math.min(work.length, live.length); i++) if (work[i] === saved[i]) work[i] = live[i];
    saved = live; return true;
  }
  let refreshing = false;
  async function refreshLive() {
    if (!dev || !saved || busy || refreshing || rgbBusy || !info || SIZE < 1024) return;
    refreshing = true;
    try { const live = await readSettings(0); if (!busy && !rgbBusy && merge(live)) draw(); } catch (e) { /* next time */ }
    refreshing = false;
  }
  setInterval(() => { if (!document.hidden && !(dev && dev.viaRf)) refreshLive(); }, 3000);   // dongle: on focus only
  addEventListener('focus', () => refreshLive());
  async function saveSec(names) {
    if (!dev || !work || busy) return false;
    while (rgbBusy || refreshing) await new Promise((r) => setTimeout(r, 15));
    let live;
    try { live = await readSettings(0); } catch (e) { say('Not saved: ' + e.message + '.', 'bad'); return false; }
    merge(live);
    const buf = saved.slice();
    for (let i = 0; i < buf.length; i++) if (inSec(names, i)) buf[i] = work[i];
    const ok = await apply(true, buf);
    if (ok) {
      if (names.includes('rgb') || rgbBase) { rgbBase = null; rgbLiveOnly = false; }   // the flash now has the RGB shown
      if (names.includes('screen')) scrBase = null;
      if (names.includes('builder')) { sbShown = false; sbBase = null; }
      draw();
    }
    return ok;
  }
  function cancelSec(names) {
    if (!work || !saved) return;
    for (let i = 0; i < work.length; i++) if (inSec(names, i)) work[i] = saved[i];
    if (names.includes('keys')) ked.clear();
  }
  // RGB: every change goes to the keyboard at once (not saved): 25 bytes into its staging copy, then APPLY without
  // saving; the CRC covers the whole record, so if the keyboard changed meanwhile it refuses and the page re-reads
  let rgbBusy = false, rgbAgain = false;
  const rgbSay = (t) => { const m = $('rf').nextElementSibling.querySelector('.smsg'); m.textContent = t; m.className = 'smsg bad'; say(t, 'bad'); };
  function rgbEdited() { if (!rgbBase && saved) rgbBase = saved.slice(); rgbPush(); }
  async function rgbPush() {
    if (!dev || !saved || !work || !rgbLive() || busy) return;
    if (rgbBusy) { rgbAgain = true; return; }
    rgbBusy = true;
    try {
      for (let tries = 0; tries < 2; tries++) {
        const buf = saved.slice(); rgbCopy(buf, work);
        if (tries) for (let off = 0; off < SIZE; off += 56) {        // second try: the whole staging copy
          const n = Math.min(56, SIZE - off); await dev.cmd(0x22, [off & 255, off >> 8, n, ...buf.slice(off, off + n)]);
        } else for (const [x, y] of RGB_RANGES()) for (let off = x; off < y; off += 56) {
          const n = Math.min(56, y - off); await dev.cmd(0x22, [off & 255, off >> 8, n, ...buf.slice(off, off + n)]);
        }
        const crc = crc32(buf), r = await dev.cmd(0x23, [crc & 255, (crc >> 8) & 255, (crc >> 16) & 255, crc >>> 24, 0]);
        if (r[0] === 0) { saved = buf; rgbLiveOnly = true; break; }
        if (r[0] !== 2) { rgbSay('Not shown on the keyboard: it refused the setting (status ' + r[0] + ').'); break; }
        merge(await readSettings(0));                             // the keyboard changed: take its state, try again
      }
    } catch (e) { rgbSay('Not shown on the keyboard: ' + e.message + '.'); }
    rgbBusy = false;
    if (rgbAgain) { rgbAgain = false; rgbPush(); }
  }
  // the Save / Cancel bar of a card
  const secBars = [];
  function secBar(anchor, names, cancel, where = 'afterend') {
    anchor.insertAdjacentHTML(where, '<div class="bar acts sbar"><button type="button">Save</button><button type="button" class="d">Cancel</button><span class="smsg mut"></span></div>');
    const bar = where === 'afterend' ? anchor.nextElementSibling : anchor.lastElementChild;
    const [sv, cn] = bar.querySelectorAll('button'), m = bar.querySelector('.smsg');
    const note = (t, cls) => { m.textContent = t; m.className = 'smsg ' + (cls || 'mut'); };
    sv.onclick = async () => { note('Saving…'); const ok = await saveSec(names); note(ok ? 'Saved.' : $('msg').textContent, ok ? 'ok' : 'bad'); };
    cn.onclick = async () => { await cancel(); note('Changes undone.'); draw(); };
    secBars.push({ draw: () => { const d = names.some(secDirty); sv.disabled = !dev || busy || !d; cn.disabled = busy || !d; if (d && m.classList.contains('ok')) note(''); } });
  }
  secBar($('kf'), ['knob'], () => { cancelSec(['knob']); ked.clear(); });
  secBar($('sf'), ['screen'], async () => {
    if (!scrBase) { cancelSec(['screen']); return; }
    for (let i = 0; i < 4; i++) work[PG_OFF + i] = scrBase[i];
    if (brOk()) work[BR_OFF] = scrBase[4];
    await scrPush(); scrBase = null;                     // the keyboard shows the saved page again
  });
  secBar($('winlock').closest('.crow'), ['nkro'], () => cancelSec(['nkro']));   // under the three key-test settings (kb_flags)
  secBar($('rf'), ['rgb'], async () => {
    if (!rgbBase || !work) return;
    rgbCopy(work, rgbBase); rgbBase = null;
    if (rgbLiveOnly) { await rgbPush(); rgbLiveOnly = false; }
  });

  // ------------------------------------------------------------------ custom scenes (effect 7, firmware protocol 9)
  // A scene is up to 8 layers, drawn bottom to top; each paints a set of LEDs with its own effect. Written as JSON with
  // key names and areas (so people can have their own AI write one), compiled here into the keyboard's 224 bytes.
  const KEYLED = /*KEYLED*/[];                           // key index -> LED (stock's table), 255 = no LED
  const SCENE_OFF = R2 + 7;                              // rgb2.scene
  const LFX = ['solid', 'breathe', 'wave', 'spiral', 'reactive', 'ripple', 'stars', 'scanner', 'chase', 'heatmap', 'wpm'];
  const norm = (t) => String(t).toLowerCase().replace(/[\s_]+/g, '');
  // names: every lit key under its stock name (and short name), plus the edge LEDs
  const LEDNAME = {}, NAMES = {}, KEYPOS = {};
  for (const k of LAY) { const led = KEYLED[k.idx]; if (led !== undefined && led !== 255) KEYPOS[led] = k; }
  for (let idx = 0; idx < 90; idx++) {
    const led = KEYLED[idx]; if (led === undefined || led === 255) continue;
    const c = DEFAULTS[idx];
    const nm = HID[c] || ('Key ' + idx);
    LEDNAME[led] = nm;
    for (const a of [nm, SHORT[c]]) if (a) NAMES[norm(a)] = [led];
  }
  for (let k = 0; k < 7; k++) { LEDNAME[96 + k] = 'left' + (k + 1); NAMES['left' + (k + 1)] = [96 + k]; }        // top to bottom
  for (let k = 0; k < 7; k++) { LEDNAME[95 - k] = 'right' + (k + 1); NAMES['right' + (k + 1)] = [95 - k]; }      // top to bottom
  for (let k = 0; k < 5; k++) { LEDNAME[84 + k] = 'strip' + (k + 1); NAMES['strip' + (k + 1)] = [84 + k]; }     // left to right
  for (let x = 0; x < 104; x++) NAMES['led' + x] = [x];                                     // any LED by its number
  const ALIAS = { escape: 'esc', bksp: 'backspace', return: 'enter', caps: 'capslock', lshift: 'leftshift', rshift: 'rightshift',
    shift: 'leftshift', lctrl: 'leftctrl', rctrl: 'rightctrl', ctrl: 'leftctrl', control: 'leftctrl', win: 'leftwin', lwin: 'leftwin',
    super: 'leftwin', cmd: 'leftwin', lalt: 'leftalt', ralt: 'rightalt', alt: 'leftalt', altgr: 'rightalt', ins: 'insert', del: 'delete',
    pgup: 'pageup', pgdn: 'pagedown', pagedn: 'pagedown', spacebar: 'space', grave: '`', backtick: '`', tilde: '`', minus: '-', dash: '-',
    equals: '=', equal: '=', plus: '=', lbracket: '[', rbracket: ']', backslash: '\\', semicolon: ';', quote: "'", apostrophe: "'",
    comma: ',', period: '.', dot: '.', slash: '/', uparrow: 'up', downarrow: 'down', leftarrow: 'left', rightarrow: 'right',
    arrowup: 'up', arrowdown: 'down', arrowleft: 'left', arrowright: 'right' };
  const named = (t) => { const n = norm(t); return NAMES[n] || NAMES[ALIAS[n]] || null; };
  const ledsOf = (list) => list.map((n) => named(n)).filter(Boolean).flat();
  const LETTERS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ'.split(''), DIGITS = '1234567890'.split(''), FKEYS = Array.from({ length: 12 }, (_, i) => 'F' + (i + 1));
  const rowOf = (y) => LAY.filter((k) => Math.abs(k.y - y) < 0.1 && KEYLED[k.idx] !== 255).map((k) => KEYLED[k.idx]);
  const AREAS = {
    all: [...Array(103).keys()], everything: [...Array(103).keys()], keys: [...Array(84).keys()],
    letters: ledsOf(LETTERS), alphas: ledsOf(LETTERS), numbers: ledsOf(DIGITS), digits: ledsOf(DIGITS),
    frow: ledsOf(FKEYS), fkeys: ledsOf(FKEYS), functionkeys: ledsOf(FKEYS),
    symbols: ledsOf(['`', '-', '=', '[', ']', '\\', ';', "'", ',', '.', '/']),
    typing: ledsOf([...LETTERS, ...DIGITS, '`', '-', '=', '[', ']', '\\', ';', "'", ',', '.', '/', 'Space']),
    mods: ledsOf(['Left Shift', 'Right Shift', 'Left Ctrl', 'Right Ctrl', 'Left Alt', 'Right Alt', 'Left Win', 'Fn', 'Menu', 'Caps Lock', 'Tab', 'Enter', 'Backspace', 'Esc']),
    nav: ledsOf(['Insert', 'Delete', 'Home', 'End', 'Page Up', 'Page Down']), arrows: ledsOf(['Up', 'Down', 'Left', 'Right']),
    row0: rowOf(0), row1: rowOf(1.25), row2: rowOf(2.25), row3: rowOf(3.25), row4: rowOf(4.25), row5: rowOf(5.25),
    left: [96, 97, 98, 99, 100, 101, 102], leftedge: [96, 97, 98, 99, 100, 101, 102],
    right: [89, 90, 91, 92, 93, 94, 95], rightedge: [89, 90, 91, 92, 93, 94, 95],
    strip: [84, 85, 86, 87, 88], middlestrip: [84, 85, 86, 87, 88],
    edges: [89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102], sides: [89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102],
  };
  const AREA_HELP = { all: 'every LED', keys: 'all 84 keys', letters: 'A-Z', numbers: '1-0', frow: 'F1-F12', symbols: '` - = [ ] \\ ; \' , . /',
    typing: 'letters, numbers, symbols, Space', mods: 'Shift, Ctrl, Alt, Win, Fn, Menu, Caps Lock, Tab, Enter, Backspace, Esc',
    nav: 'Insert, Delete, Home, End, Page Up, Page Down', arrows: 'the four arrows', row0: 'Esc and F-row', row1: 'number row',
    row2: 'Tab row', row3: 'Caps Lock row', row4: 'Shift row', row5: 'bottom row', left: 'left edge light (7)', right: 'right edge light (7)',
    strip: 'the strip between Ins/Del block and arrows (5)', edges: 'left and right edge' };
  // "F1-F4", "1-5", "A-F" (alphabetical; Q-P and the like: along the row)
  function keyRange(t) {
    const m = /^(.+?)\s*-\s*(.+)$/.exec(t); if (!m) return null;
    for (const seq of [FKEYS, DIGITS, LETTERS]) {
      const a = seq.findIndex((x) => norm(x) === norm(m[1])), b = seq.findIndex((x) => norm(x) === norm(m[2]));
      if (a >= 0 && b >= 0 && a <= b) return ledsOf(seq.slice(a, b + 1));
    }
    const la = named(m[1]), lb = named(m[2]);                                  // along one row, left to right
    if (la && lb && KEYPOS[la[0]] && KEYPOS[lb[0]] && Math.abs(KEYPOS[la[0]].y - KEYPOS[lb[0]].y) < 0.1) {
      const y = KEYPOS[la[0]].y, x0 = Math.min(KEYPOS[la[0]].x, KEYPOS[lb[0]].x), x1 = Math.max(KEYPOS[la[0]].x, KEYPOS[lb[0]].x);
      return LAY.filter((k) => Math.abs(k.y - y) < 0.1 && k.x >= x0 && k.x <= x1 && KEYLED[k.idx] !== 255).map((k) => KEYLED[k.idx]);
    }
    return null;
  }
  const COLOURS = { red: '#ff0000', orange: '#ff6000', amber: '#ffa000', yellow: '#ffe000', lime: '#80ff00', green: '#00ff00', teal: '#00ff90',
    cyan: '#00ffff', sky: '#0090ff', blue: '#0000ff', indigo: '#4000ff', purple: '#8000ff', violet: '#a000ff', magenta: '#ff00ff', pink: '#ff40a0',
    white: '#ffffff', warmwhite: '#ffc080', black: '#000000', off: '#000000' };
  function hueSat(c, what) {                             // colour -> [hue 0-255, sat 0-255, value 0-255]
    if (c && typeof c === 'object') return [Math.round((+c.hue || 0) / 360 * 256) & 255, Math.round(Math.max(0, Math.min(100, c.saturation ?? 100)) * 2.55), 255];
    let h = String(c || '').trim(); const k = norm(h); if (COLOURS[k]) h = COLOURS[k];
    const hv = /^hsv\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*\)$/i.exec(h);                      // exact: hue and saturation 0-255
    if (hv && +hv[1] < 256 && +hv[2] < 256) return [+hv[1], +hv[2], 255];
    const m = /^#?([0-9a-f]{6})$/i.exec(h); if (!m) throw new Error(`${what}: "${c}" isn't a colour (use #rrggbb or a name like red, blue, warm white)`);
    const v = parseInt(m[1], 16), r = v >> 16, g = (v >> 8) & 255, b = v & 255, mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
    let hue = 0;
    if (d) hue = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
    return [Math.round((hue < 0 ? hue + 6 : hue) / 6 * 256) & 255, mx ? Math.round(d / mx * 255) : 0, mx];
  }
  const hexOfHs = (h, sa) => { const t = rgbCss(h, sa, 255).match(/\d+/g).map((x) => (+x).toString(16).padStart(2, '0')); return '#' + t.join(''); };
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  const num = (v, what, a, b, def) => { if (v === undefined || v === null) return def; const n = +v; if (!isFinite(n)) throw new Error(`${what}: "${v}" isn't a number`); return clamp(n, a, b); };
  // ---- scenes: 224 bytes = name (15), layer count, 8 x 26-byte layers (protocol 18; 216 / 25-byte layers before, no phase)
  // layer: mask[13] effect hue sat bright speed range bg_hue bg_sat bg_bright dist fade flags phase (rgb_core.h)
  const SCENE_N = 224, LAYER_N = 26;
  const LF = { CLEAR: 1, FIXED: 8, FIXED_BG: 16, RING: 32, REVERSE: 64, GLOW: 128 };
  // the built-in settings as a scene: a copy of rgb_core.c rgb_builtin_scene (M87sceneCheck compares it with the C one)
  function builtinScene(r, r2) {                         // r: kb_rgb_t (25 bytes), r2: kb_rgb2_t (64) -> 224 bytes
    const out = new Uint8Array(SCENE_N), fx = r[2] === 7 ? 0 : r[2], sp = r[6] < 5 ? r[6] : 2;
    out.set(enc.encode('Built-in'), 0);
    let n = 0;
    const lay = (i) => out.subarray(16 + i * LAYER_N, 16 + (i + 1) * LAYER_N);
    let L = lay(n++);
    L.fill(0xFF, 0, 13);
    L.set([fx, r[3], r[4], 255, sp, r2[1], r2[2], r2[3], r2[4], r2[5], r2[6], LF.FIXED_BG], 13);
    if (fx === 6) {                                      // stars land on LEDs 0-102 only: 103 shows the background
      L[12] &= 0x7F;
      const N2 = lay(n++); N2.set(L); N2.fill(0, 0, 13); N2[12] = 0x80; N2[13] = 4;
    }
    for (let z = 0; z < 3; z++) {
      const m = r[8 + 3 * z], zb = r2[8 + 3 * z], zs = r2[9 + 3 * z];
      if (!m) continue;
      L = lay(n);
      let any = false;
      for (let i = 84; i < 104; i++) {
        const k = i - 84;
        if (((r[17 + (k >> 2)] >> ((k & 3) * 2)) & 3) === z + 1) { L[i >> 3] |= 1 << (i & 7); any = true; }
      }
      if (!any) continue;
      n++;
      L.set([m === 2 ? 1 : m === 4 ? 8 : 0, r[9 + 3 * z], r[10 + 3 * z], m === 3 ? 0 : zb || 255, zs && zs <= 5 ? zs - 1 : sp,
        0, 0, 0, 0, r2[5], r2[6], (m === 3 || zb ? LF.FIXED : 0) | (m === 4 ? LF.RING | (r2[10 + 3 * z] & 1 ? LF.REVERSE : 0) : 0)], 13);
    }
    out[15] = n;
    return out;
  }
  const pct = (b) => Math.round(b / 2.55 * 100) / 100;                // byte -> 0-100 that compiles back to the same byte
  function exactColour(h, sa) {                          // "#rrggbb" when it compiles back to the same hue / saturation
    const x = hexOfHs(h, sa), [h2, s2] = hueSat(x, '');
    return h2 === h && s2 === sa ? x : `hsv(${h}, ${sa})`;
  }
  // JSON (object or text) -> 224 bytes; throws an Error with a readable message
  function compileScene(src) {
    if (typeof src === 'string') src = src.replace(/^\s*```[a-z]*\s*\n?/i, '').replace(/\n?```\s*$/, '');   // an AI's code fences
    const j = typeof src === 'string' ? (() => { try { return JSON.parse(src); } catch (e) { throw new Error('not valid JSON: ' + e.message); } })() : src;
    const layers = Array.isArray(j) ? j : j && j.layers;
    if (!Array.isArray(layers)) throw new Error('expected {"name": ..., "layers": [...]}');
    if (layers.length > 8) throw new Error(`${layers.length} layers: at most 8`);
    const out = new Uint8Array(SCENE_N);
    out.set(nameBytes(String((j && j.name) || 'Scene')), 0); out[15] = layers.length;
    layers.forEach((L, li) => {
      const at = `layer ${li + 1}`, o = 16 + li * LAYER_N;
      const mask = new Set();
      const add = (list, kind) => (Array.isArray(list) ? list : [list]).forEach((t) => {
        const leds = kind === 'area' ? AREAS[norm(t)] : (named(t) || keyRange(String(t)) || AREAS[norm(t)]);
        if (!leds) throw new Error(`${at}: unknown ${kind} "${t}"` + (kind === 'area' ? ` (areas: ${Object.keys(AREA_HELP).join(', ')})` : ' (see the key names list)'));
        leds.forEach((x) => mask.add(x));
      });
      for (const k of ['area', 'areas', 'zone', 'zones']) if (L[k] !== undefined) add(L[k], 'area');
      if (L.keys !== undefined) add(L.keys, 'key');
      if (L.leds !== undefined) add(L.leds, 'key');
      if (L.except !== undefined) (Array.isArray(L.except) ? L.except : [L.except]).forEach((t) => (named(t) || keyRange(String(t)) || AREAS[norm(t)] || []).forEach((x) => mask.delete(x)));
      if (!mask.size) throw new Error(`${at}: no keys or areas (give "keys": [...] or "area": "...")`);
      for (const x of mask) out[o + (x >> 3)] |= 1 << (x & 7);
      const fx = LFX.indexOf(norm(L.effect || 'solid').replace('knightrider', 'scanner').replace('larson', 'scanner').replace('twinkle', 'stars').replace('starlight', 'stars').replace(/^heat$/, 'heatmap').replace(/^(typingspeed|wordsperminute|speedometer)$/, 'wpm'));
      if (fx < 0) throw new Error(`${at}: unknown effect "${L.effect}" (${LFX.join(', ')})`);
      const [h, sa] = hueSat(L.colour ?? L.color ?? 'white', at + ' colour');
      const bgc = L.background ?? L.background_colour ?? L.background_color ?? '#000000';
      const [bh, bs, bv] = hueSat(bgc, at + ' background');
      const bgb = L.background_brightness !== undefined ? num(L.background_brightness, at + ' background_brightness', 0, 100) * 2.55 : (bv ? 26 : 0);
      out[o + 13] = fx; out[o + 14] = h; out[o + 15] = sa;
      out[o + 16] = Math.round(num(L.brightness, at + ' brightness', 0, 100, 100) * 2.55);
      out[o + 17] = Math.round(num(L.speed, at + ' speed', 1, 5, 3)) - 1;
      out[o + 18] = Math.round(num(L.colour_range ?? L.color_range, at + ' colour_range', 0, 100, fx === 6 || fx === 10 ? 0 : 100) * 2.55);
      out[o + 19] = bh; out[o + 20] = bs; out[o + 21] = Math.round(bgb);
      out[o + 22] = fx === 10 ? Math.round(num(L.max_wpm, at + ' max_wpm', 10, 250, 100))
        : clamp(Math.round(num(L.distance, at + ' distance', 2, 64, 25) * 4), 8, 255);
      if (fx !== 10 && L.fill !== undefined) throw new Error(`${at}: "fill" is for the wpm effect`);
      const fill = ['bar', 'centre', 'glow'].indexOf(norm(L.fill || 'bar').replace(/^(center|middle)$/, 'centre').replace(/^(colour|color)$/, 'glow'));
      if (fill < 0) throw new Error(`${at}: fill "${L.fill}" (bar, centre, glow)`);
      out[o + 23] = clamp(Math.round((num(L.fade, at + ' fade', 0.15, 3.21, 1) * 1000 - 150) / 12), 0, 255);
      const dir = ['auto', 'across', 'down', 'chain'].indexOf(norm(L.direction || 'auto').replace('horizontal', 'across').replace('vertical', 'down'));
      if (dir < 0) throw new Error(`${at}: direction "${L.direction}" (auto, across, down, chain)`);
      const path = ['loop', 'ring'].indexOf(norm(L.path || 'loop'));
      if (path < 0) throw new Error(`${at}: path "${L.path}" (loop, ring)`);
      out[o + 24] = (L.see_through || L.transparent ? LF.CLEAR : 0) | (dir << 1) | (L.fixed_brightness ? LF.FIXED : 0)
        | (L.fixed_background ? LF.FIXED_BG : 0) | (path || fill === 1 ? LF.RING : 0) | (L.reverse ? LF.REVERSE : 0) | (fill === 2 ? LF.GLOW : 0);
      out[o + 25] = Math.round(num(L.phase, at + ' phase', 0, 1, 0) * 256) & 255;
    });
    return out;
  }
  // 224 bytes -> JSON that compiles back to the same bytes (fields at their defaults left out)
  function ledList(leds) { return leds.map((x) => { const n = LEDNAME[x]; return n && same(named(n), [x]) ? n : 'led' + x; }); }
  function whereOf(leds) {
    const set = new Set(leds), names = Object.keys(AREA_HELP);
    const exact = names.find((a) => AREAS[a].length === leds.length && AREAS[a].every((x) => set.has(x)));
    if (exact) return { area: exact };
    const inside = names.filter((a) => AREAS[a].every((x) => set.has(x))).sort((a, b) => AREAS[b].length - AREAS[a].length)[0];
    if (inside && AREAS[inside].length >= 4) return { area: inside, keys: ledList(leds.filter((x) => !AREAS[inside].includes(x))) };
    const around = names.filter((a) => leds.every((x) => AREAS[a].includes(x))).sort((a, b) => AREAS[a].length - AREAS[b].length)[0];
    if (around && AREAS[around].length - leds.length <= leds.length / 2) return { area: around, except: ledList(AREAS[around].filter((x) => !set.has(x))) };
    return { keys: ledList(leds) };
  }
  function decompileScene(b) {
    const name = dec.decode(b.slice(0, 15)).replace(/\0+$/, ''), layers = [];
    for (let li = 0; li < Math.min(8, b[15]); li++) {
      const o = 16 + li * LAYER_N, leds = [], fx = b[o + 13], fl = b[o + 24];
      for (let x = 0; x < 104; x++) if (b[o + (x >> 3)] >> (x & 7) & 1) leds.push(x);
      const L = whereOf(leds);
      L.effect = LFX[fx] || 'solid'; L.colour = exactColour(b[o + 14], b[o + 15]);
      if (b[o + 16] !== 255) L.brightness = pct(b[o + 16]);
      if (b[o + 17] !== 2) L.speed = b[o + 17] + 1;
      if (b[o + 18] !== (fx === 6 || fx === 10 ? 0 : 255)) L.colour_range = pct(b[o + 18]);
      if (b[o + 19] || b[o + 20] || b[o + 21]) { L.background = exactColour(b[o + 19], b[o + 20]); L.background_brightness = pct(b[o + 21]); }
      if (b[o + 22] !== 100) { if (fx === 10) L.max_wpm = b[o + 22]; else L.distance = b[o + 22] / 4; }
      if (b[o + 23] !== 71) L.fade = (150 + 12 * b[o + 23]) / 1000;
      if (fl & LF.CLEAR) L.see_through = true;
      if ((fl >> 1) & 3) L.direction = ['auto', 'across', 'down', 'chain'][(fl >> 1) & 3];
      if (fl & LF.FIXED) L.fixed_brightness = true;
      if (fl & LF.FIXED_BG) L.fixed_background = true;
      if (fl & LF.RING) { if (fx === 10) L.fill = 'centre'; else L.path = 'ring'; }
      if (fl & LF.GLOW) L.fill = 'glow';
      if (fl & LF.REVERSE) L.reverse = true;
      if (b[o + 25]) L.phase = Math.round(b[o + 25] / 256 * 10000) / 10000;
      layers.push(L);
    }
    return { name, layers };
  }
  // the keyboard's own layout before protocol 18: 216 bytes, 25-byte layers (no phase)
  function sceneToWire(b) {
    if (info && info.proto >= 18) return b;
    const o = new Uint8Array(216); o.set(b.subarray(0, 16));
    for (let l = 0; l < 8; l++) {
      const L = b.subarray(16 + l * 26, 16 + l * 26 + 26);
      if (l < b[15] && (L[25] || (L[24] & ~7))) throw new Error(`layer ${l + 1}: phase, fixed brightness, path and reverse need firmware v0.12 (settings protocol 18)`);
      o.set(L.subarray(0, 25), 16 + l * 25);
    }
    return o;
  }
  function sceneFromWire(w) {
    if (w.length === SCENE_N) return w;
    const b = new Uint8Array(SCENE_N); b.set(w.subarray(0, 16));
    for (let l = 0; l < 8; l++) b.set(w.subarray(16 + l * 25, 16 + l * 25 + 25), 16 + l * 26);
    return b;
  }
  // ready-made scenes: every scenes/*.m87scene.json of the repo, put in by webui/build.py (sorted by file name)
  const SCENE_LIBRARY = /*SCENES*/[];
  const SCENE_FILES = /*SCENEFILES*/[];               // the same scenes' file names in scenes/
  const SCENE_EXAMPLE = { name: 'Example', layers: [
    { area: 'typing', effect: 'ripple', colour: '#40a0ff', background: '#000814', background_brightness: 15, distance: 15, fade: 0.8 },
    { keys: ['Esc'], effect: 'solid', colour: 'red' },
    { keys: ['F1-F4'], effect: 'solid', colour: 'orange' },
    { area: 'left', effect: 'scanner', colour: 'red', speed: 4, fade: 0.5 },
    { area: 'right', effect: 'chase', colour: 'cyan' },
    { area: 'strip', effect: 'breathe', colour: 'purple' } ] };
  function aiPrompt(want) {
    const keyNames = [...new Set(Object.values(LEDNAME))].join(', ');
    return `You write lighting scenes for an M87 keyboard (75% ANSI, 84 RGB keys, a 7-LED light on each side edge and a 5-LED strip between the Insert/Delete block and the arrow keys).
Reply with ONLY a JSON object, no explanation, in this format:
{"name": "...", "layers": [ { ...layer... }, ... ]}   (at most 8 layers; later layers are drawn on top of earlier ones)

A layer:
- where: "keys": [key names, ranges like "F1-F4", "1-5", "A-F" (alphabetical), "Q-P" (along a row)] and/or "area": one or a list of: ${Object.entries(AREA_HELP).map(([a, d]) => a + ' (' + d + ')').join('; ')}. "except": [...] removes keys.
- "effect": solid | breathe | wave (colours sweeping across) | spiral (colours turning round the centre) | reactive (pressed keys flash) | heatmap (keys coloured by how often they are pressed) | wpm (a typing-speed meter) | ripple (rings spread from pressed keys) | stars (random twinkles) | scanner (a light bouncing end to end with a fading trail, "Knight Rider") | chase (a light running round in a loop)
- "colour": "#rrggbb" or a name (red, orange, amber, yellow, lime, green, teal, cyan, sky, blue, indigo, purple, violet, magenta, pink, white, warm white)
- "brightness": 0-100 (default 100); "speed": 1-5 (default 3)
- wave / spiral / stars: "colour_range": 0-100 (100 = the whole rainbow / any colour, smaller = colours near "colour"; stars default 0)
- reactive / ripple / stars / scanner / chase: "background": colour, "background_brightness": 0-100 (default 0 = dark), "fade": seconds 0.15-3.2, "see_through": true to show the layers below instead of the background
- ripple: "distance": how far the rings spread, in keys (2-64)
- scanner / chase: "direction": auto | across | down | chain; chase "path": "ring" runs round the whole edge ring (as the built-in edge Chase), "reverse": true the other way
- heatmap: each key coloured by how often it was pressed lately: "background" (+ "background_brightness") = never pressed, "colour" = the most pressed key, in between in a straight line of hue / saturation / brightness (blue hsv(170, 255) to red hsv(0, 255) goes through green and yellow); "speed" = how long it remembers: 1 = 60 min, 2 = 20 min, 3 = 5 min, 4 = 1 min, 5 = 15 s (half-life)
- wpm: typing speed (words per minute, 5 key presses = 1 word) as a meter, "max_wpm": full scale (10-250, default 100), "speed" = how quickly it follows the typing (averaged over 1 = 10 s, 2 = 5 s, 3 = 3 s, 4 = 2 s, 5 = 1 s). "fill": "bar" (default: lights the layer's LEDs in order like a bar graph, "direction" as scanner, "reverse": true from the other end; the edges' LEDs go top to bottom, so "reverse" fills them from the bottom up), "centre" (from the middle out to both ends) or "glow" (every LED one colour, "background" when idle to "colour" at full speed, in a straight line as heatmap). Bar / centre: lit LEDs are "colour" with the hue running down across the full bar by "colour_range" (default 0; green with 33 ends red), the rest "background"
- "phase": 0-1, shifts the effect's cycle (breathe, wave, spiral, scanner, chase): two layers with phase 0 and 0.5 take turns
- "fixed_brightness": true keeps the brightness as given (otherwise the keyboard's brightness setting scales it); "fixed_background": the same for the background
- exact colours: "hsv(h, s)" with hue and saturation 0-255
Key names: ${keyNames}.
Example: ${JSON.stringify(SCENE_EXAMPLE)}

Everything you need is above. If you can open web pages, these have more detail and finished scenes in exactly this format (their "format" and "version" lines aren't needed in your reply):
- the whole format, with notes on each effect: ${REPO_RAW}docs/SCENES.md
${SCENE_FILES.map((f) => '- ' + REPO_RAW + 'scenes/' + f).join('\n')}

What I want:
${want || '(describe the lighting here)'}`;
  }

  // the editor (shown with the Custom effect)
  const sceneOk = () => !!(dev && info && info.proto >= 9 && info.mode);
  const sceneSay = (t, cls) => { $('rscmsg').textContent = t; $('rscmsg').className = 'msg' + (cls ? ' ' + cls : ''); };
  const sceneKey = (k) => 'scene' + k;
  async function sceneRead(k) {                         // always 224 bytes here (older firmware's 216 widened)
    const len = info.proto >= 18 ? SCENE_N : 216, w = new Uint8Array(len);
    for (let off = 0; off < len; off += 56) { const n = Math.min(56, len - off), r = await dev.cmd(0x2A, [k, off, n]);
      if (r[0] !== 0) throw new Error('read refused'); w.set(r.slice(4, 4 + n), off); }
    return sceneFromWire(w);
  }
  async function sceneSend(k, sc, save) {
    const b = sceneToWire(sc);
    for (let off = 0; off < b.length; off += 56) { const n = Math.min(56, b.length - off), r = await dev.cmd(0x2B, [k, off, n, ...b.slice(off, off + n)]);
      if (r[0] !== 0) throw new Error('write refused'); }
    const crc = crc32(b), r = await dev.cmd(0x2C, [k, crc & 255, (crc >> 8) & 255, (crc >> 16) & 255, crc >>> 24, save ? 1 : 0], SAVE_TIMEOUT);
    if (r[0] !== 0) throw new Error(r[0] === 3 ? 'the keyboard refused it (byte ' + r[2] + ')' : r[0] === 4 ? 'flash write failed' : 'status ' + r[0]);
  }
  async function sceneLoad() {
    if (!sceneOk() || !work) return;
    const k = work[SCENE_OFF] & 3;
    try {
      const b = await sceneRead(k), kept = K.store.get(sceneKey(k), null);
      let text = b[15] ? JSON.stringify(decompileScene(b), null, 1) : '';
      if (kept) { try { if (same(compileScene(kept), b)) text = kept; } catch (e) { /* the kept text no longer matches */ } }
      $('rsctext').value = text || JSON.stringify(SCENE_EXAMPLE, null, 1);
      sceneSay(b[15] ? `Scene ${k + 1} as the keyboard has it.` : `Scene ${k + 1} is empty; here is an example to start from.`);
    } catch (e) { sceneSay('Not read: ' + e.message + '.', 'bad'); }
  }
  async function sceneApply(save) {
    if (!sceneOk() || !work) return;
    const k = work[SCENE_OFF] & 3;
    let b;
    try { b = compileScene($('rsctext').value); } catch (e) { sceneSay(e.message + '.', 'bad'); return; }
    try {
      await sceneSend(k, b, save);
      K.store.set(sceneKey(k), $('rsctext').value);
      if (rgbGet(work, 'effect') !== 7) rgbSet('effect', 7);
      sceneSay(save ? `Scene ${k + 1} saved on the keyboard.` : `Scene ${k + 1} is on the keyboard now (not saved: Save scene keeps it).`, 'ok');
    } catch (e) { sceneSay('Not sent: ' + e.message + '.', 'bad'); }
  }
  $('rscshow').onclick = () => sceneApply(false);
  $('rscsave').onclick = () => sceneApply(true);
  $('rscload').onclick = () => sceneLoad();
  $('rscex').onclick = () => { $('rsctext').value = JSON.stringify(SCENE_EXAMPLE, null, 1); sceneSay('Example scene: press Show on keyboard to try it.'); };
  // scene files: {"format": "m87-scene", "version": 1, "name", "layers"} (docs/SCENES.md "Sharing scenes"); plain
  // {name, layers} JSON is taken too. The page checks a file with the same compiler that sends scenes.
  const SCENE_FILE = { format: 'm87-scene', version: 1 };
  $('rscexp').onclick = () => {
    let b;
    try { b = compileScene($('rsctext').value); } catch (e) { sceneSay('Not exported: ' + e.message + '.', 'bad'); return; }
    const sc = decompileScene(b), file = (sc.name || 'scene').replace(/[^A-Za-z0-9 _-]+/g, '').trim().replace(/\s+/g, '-').toLowerCase() || 'scene';
    saveM87(file, 'scene', sc.name, { layers: sc.layers });
    sceneSay(`Exported "${sc.name}" as ${file}.m87.json: anyone can import it on their M87 (settings page, Import).`, 'ok');
  };
  $('rscimp').onclick = () => $('rscfile').click();
  $('rscfile').onchange = () => { const f = $('rscfile').files[0]; $('rscfile').value = ''; if (f) importM87(f, sceneSay); };
  // ------------------------------------------------------------------ M87 files: one format for everything the page exports
  // {"format": "m87", "version": 1, "kind": "scene" | "startup" | "settings", "name": ..., ...} (docs/SCENES.md "Files").
  // Every Import button reads any of them (and the older m87-scene / m87-settings files, and plain {name, layers}),
  // says what the file holds and what will happen, and only then uses it.
  const M87_FILE = { format: 'm87', version: 1 };
  const b64 = (u8) => btoa(String.fromCharCode(...u8));
  const unb64 = (s, n, what) => { let u; try { u = Uint8Array.from(atob(String(s)), (c) => c.charCodeAt(0)); } catch (e) { u = null; }
    if (!u || u.length !== n) throw new Error(what + ' is not valid'); return u; };
  const fileBase = (name, dflt) => String(name || '').replace(/[^A-Za-z0-9 _-]+/g, '').trim().replace(/\s+/g, '-').toLowerCase() || dflt;
  function saveM87(file, kind, name, body) {
    K.save(file + '.m87.json', new Blob([JSON.stringify({ ...M87_FILE, kind, name, ...body }, null, 1) + '\n'], { type: 'application/json' }));
  }
  const INTRO_OFF = R2 + 17;                             // rgb2 1041-1043: what plays, length (0.1 s, 0 = the screen's), flags
  const INTRO_KINDS = ['nothing', 'scene', 'scene', 'scene', 'scene', 'wipe', 'ripple', 'rainbow', 'chase'];
  const INTRO_NAME = ['Nothing', 'Scene 1', 'Scene 2', 'Scene 3', 'Scene 4', 'Wipe across', 'Ripple from Space', 'Rainbow fill', 'Edges chase in'];
  const p19 = () => !!(info && info.proto >= 19 && work && work.length >= 1088);
  const introLen = (v) => v ? `${v / 10} s` : 'as long as the screen\'s boot animation';
  // what a file is: { kind, body } or an Error saying why not
  function m87Kind(j) {
    if (Array.isArray(j)) return { kind: 'scene', body: { name: 'Scene', layers: j } };
    if (!j || typeof j !== 'object') throw new Error('it isn\'t an M87 file');
    const newer = (v) => new Error(`it is format version ${v}, newer than this page knows (1): get the newer page`);
    if (j.format === 'm87') {
      if (j.version > 1) throw newer(j.version);
      if (!['scene', 'startup', 'settings'].includes(j.kind)) throw new Error(`it holds "${j.kind}", which this page doesn't know: get the newer page`);
      return { kind: j.kind, body: j };
    }
    if (j.format === 'm87-scene') { if (j.version > 1) throw newer(j.version); return { kind: 'scene', body: j }; }
    if (j.format === 'm87-settings') { if (j.version !== 1) throw newer(j.version); return { kind: 'settings', body: j }; }
    if (j.format) throw new Error(`it is a "${j.format}" file, not an M87 one`);
    if (Array.isArray(j.layers)) return { kind: 'scene', body: j };
    throw new Error('it isn\'t an M87 file (no "format")');
  }
  const sceneSummary = (sc) => {
    const fx = [...new Set(sc.layers.map((L) => String(L.effect || 'solid')))];
    return `"${sc.name || 'Scene'}", ${sc.layers.length} layer${sc.layers.length === 1 ? '' : 's'} (${fx.join(', ')})`;
  };
  function startupOf(j) {                               // a start-up file -> its three bytes and its scene, checked
    const kind = INTRO_KINDS.indexOf(String(j.plays || 'nothing').toLowerCase()), len = j.length === 'screen' || j.length == null ? 0 : Math.round(Number(j.length) * 10);
    if (kind < 0) throw new Error(`it plays "${j.plays}" (nothing, wipe, ripple, rainbow, chase, scene)`);
    if (!(len === 0 || (len >= 5 && len <= 100))) throw new Error(`its length ${j.length} s is outside 0.5-10 s`);
    let sc = null;
    if (kind === 1) {
      if (!j.scene || !Array.isArray(j.scene.layers)) throw new Error('it plays a scene but holds none');
      sc = { name: j.scene.name || j.name || 'Start-up', layers: j.scene.layers };
      compileScene(sc);
    }
    return { kind, len, flags: j.skip_after_wake ? 1 : 0, sc };
  }
  function settingsParts(j) {
    const p = ['every key and the Fn layer', 'the knob'];
    if ('screen_page' in j) p.push('the screen settings');
    if ('screen_layout' in j) p.push('the screen pages');
    if ('kb_flags' in j) p.push('NKRO / Mac mode / Win lock');
    if (j.lighting) p.push('the lighting' + (j.lighting.rgb2 && unb64(j.lighting.rgb2, 64, 'its lighting')[17] ? ' (with a start-up lighting)' : ''));
    return p;
  }
  // the lighting of a settings file into b (this keyboard's LED places stay); false when the keyboard can't take it
  function lightingInto(b, L) {
    const r = unb64(L.rgb, 25, 'its lighting');
    for (let i = 0; i < 25; i++) if (i < 17 || i > 21) b[RGB_OFF + i] = r[i];   // 504-508: where this keyboard's LEDs are
    if (L.rgb2 && info.proto >= 8 && b.length >= 1088) {
      const r2 = unb64(L.rgb2, 64, 'its lighting');
      b.set(r2, R2);
      if (info.proto < 16) b.fill(0, R2 + 8, R2 + 17);   // what older firmware doesn't know stays off
      if (info.proto < 19) b.fill(0, R2 + 17, R2 + 20);
    }
    return true;
  }
  // read a file, say what it is, ask, use it; tell: where messages go (the card's own line)
  async function importM87(f, tell) {
    let j, it;
    try { j = JSON.parse(await f.text()); } catch (e) { tell(`Not imported: "${f.name}" isn't valid JSON.`, 'bad'); return; }
    try {
      it = m87Kind(j);
      if (it.kind === 'scene') {
        const sc = { name: it.body.name || 'Scene', layers: it.body.layers };
        compileScene(sc);                                 // throws with the reason if anything is off
        if (!sceneOk()) {                                 // no keyboard (or one without scenes): the editor only
          $('rsctext').value = JSON.stringify(sc, null, 1);
          tell(`Lighting scene ${sceneSummary(sc)} is in the scene editor (RGB lighting, Custom).`, 'ok'); return;
        }
        const k = work[SCENE_OFF] & 3;
        if (!confirm(`${f.name}: lighting scene ${sceneSummary(sc)}.\n\nPut it into the scene editor for scene ${k + 1} (RGB lighting, Custom)? Nothing is sent until you press Show on keyboard or Save scene.`)) return;
        $('rsctext').value = JSON.stringify(sc, null, 1);
        sceneShownFor = k;                                // the editor keeps this text when it opens
        if (rgbGet(work, 'effect') !== 7) rgbSet('effect', 7);
        draw();
        sceneSay(`Imported ${sceneSummary(sc)} from ${f.name}: Show on keyboard to try it, Save scene to keep it in scene ${k + 1}.`, 'ok');
        if (tell !== sceneSay) tell(`Imported the scene ${sceneSummary(sc)}: it is in the scene editor (RGB lighting, Custom).`, 'ok');
      } else if (it.kind === 'startup') {
        const s = startupOf(it.body);
        if (!p19()) throw new Error('start-up lighting needs firmware v0.12 with settings protocol 19 (connect the keyboard first)');
        const what = s.sc ? `the scene ${sceneSummary(s.sc)}` : INTRO_NAME[s.kind];
        let slot = -1;
        if (s.sc) {
          const a = prompt(`${f.name}: start-up lighting, ${what}, ${introLen(s.len)}${s.flags ? ', not after waking from sleep' : ''}.\n\nIts scene needs one of the keyboard's 4 scene places; what that place has now is replaced and saved. Which one (1-4)?`, '4');
          if (a === null) return;
          slot = Number(a) - 1;
          if (!(slot >= 0 && slot <= 3 && Number.isInteger(slot))) throw new Error(`"${a}" is not a scene place 1-4`);
          await sceneSend(slot, compileScene(s.sc), true);
          K.store.set(sceneKey(slot), JSON.stringify(s.sc, null, 1));
          if ((work[SCENE_OFF] & 3) === slot) sceneShownFor = -1;   // the editor shows the new scene
        } else if (!confirm(`${f.name}: start-up lighting, ${what}, ${introLen(s.len)}${s.flags ? ', not after waking from sleep' : ''}.\n\nUse it? It shows in the RGB card; Save there keeps it on the keyboard.`)) return;
        work[INTRO_OFF] = s.sc ? slot + 1 : s.kind; work[INTRO_OFF + 1] = s.len; work[INTRO_OFF + 2] = s.flags;
        rgbEdited(); draw();
        tell(`Start-up lighting from ${f.name}: ${s.sc ? `scene ${slot + 1} (saved)` : what}. Preview plays it; the RGB card's Save keeps it.`, 'ok');
        if (tell !== introSay) introSay(`Imported from ${f.name}: Preview plays it, Save keeps it.`, 'ok');
      } else {
        if (!work) throw new Error('connect the keyboard first (a settings backup is loaded into what it has)');
        const parts = settingsParts(it.body);
        if (!confirm(`${f.name}: settings backup with ${parts.join(', ')}.\n\nLoad it into this page? Nothing is saved on the keyboard until you press Save (each card) or Save everything.`)) return;
        loadSettings(it.body, f.name);
        if (tell !== say) tell(`Settings backup from ${f.name} loaded: Save everything (Backup) sends it.`, 'ok');
      }
    } catch (e) { tell('Not imported: ' + e.message + '.', 'bad'); }
  }
  // ------------------------------------------------------------------ the RGB card's "At start-up" (protocol 19)
  const introSay = (t, cls) => { $('rsumsg').textContent = t; $('rsumsg').className = 'msg' + (cls ? ' ' + cls : ''); };
  function drawIntro() {
    const ok = !!(rgbOk() && p19()), on = ok && !busy;
    $('rsu').hidden = $('rsuh').hidden = !(work && rgbOk());
    for (const id of ['rsukind', 'rsulen', 'rsuplay', 'rsuexp']) $(id).disabled = !on;
    $('rsuwake').querySelectorAll('button').forEach((b) => { b.disabled = !on || !(work && work[INTRO_OFF]);
      b.classList.toggle('on', ok && +b.dataset.v === (work[INTRO_OFF + 2] & 1)); });
    $('rsuimp').disabled = busy;
    if (!ok) { if (work && rgbOk()) introSay('Start-up lighting needs firmware with settings protocol 19 (v0.12, December 2026 or later).'); return; }
    const l = work[INTRO_OFF + 1], ls = $('rsulen');
    if (![...ls.options].some((o) => +o.value === l)) ls.add(new Option(`${l / 10} s`, String(l)));
    $('rsukind').value = String(work[INTRO_OFF]); ls.value = String(l);
    $('rsulen').disabled = !on || !work[INTRO_OFF];
    $('rsuplay').disabled = !on || !work[INTRO_OFF];
    const ref = rgbRef(), ed = rgbBase && [0, 1, 2].some((i) => work[INTRO_OFF + i] !== ref[INTRO_OFF + i]);
    $('rsukind').classList.toggle('edt', !!ed);
  }
  $('rsukind').onchange = (e) => { if (!p19() || busy) return; work[INTRO_OFF] = +e.target.value; rgbEdited(); draw();
    introSay(+e.target.value ? 'Preview plays it on the keyboard; Save keeps it.' : ''); };
  $('rsulen').onchange = (e) => { if (!p19() || busy) return; work[INTRO_OFF + 1] = +e.target.value; rgbEdited(); draw(); };
  $('rsuwake').onclick = (e) => { const b = e.target.closest('button'); if (!b || !p19() || busy) return;
    work[INTRO_OFF + 2] = (work[INTRO_OFF + 2] & ~1) | +b.dataset.v; rgbEdited(); draw(); };
  $('rsuplay').onclick = async () => {
    if (!dev || !p19()) return;
    for (let i = 0; i < 60 && (rgbBusy || rgbAgain); i++) await new Promise((r) => setTimeout(r, 50));   // the setting first
    try {
      const r = await dev.cmd(0x2E);
      if (r[0] === 0) lightIntro(u16(r, 1));
      introSay(r[0] === 0 ? `Playing on the keyboard (${(u16(r, 1) / 1000).toFixed(1)} s).`
        : r[0] === 2 ? 'Nothing to play: choose what plays, and turn the lights on.' : 'Not in safe mode.', r[0] ? 'bad' : 'ok');
    } catch (e) { introSay('Not played: ' + e.message + '.', 'bad'); }
  };
  $('rsuimp').onclick = () => $('rscfile').click();
  $('rsuexp').onclick = async () => {
    if (!p19()) return;
    const kind = work[INTRO_OFF], len = work[INTRO_OFF + 1];
    const body = { plays: INTRO_KINDS[kind], length: len ? len / 10 : 'screen', skip_after_wake: !!(work[INTRO_OFF + 2] & 1) };
    let name = INTRO_NAME[kind];
    if (kind >= 1 && kind <= 4) {                       // the scene goes in the file: it plays on any M87
      try { const sc = decompileScene(await sceneRead(kind - 1)); if (!sc.layers.length) throw new Error(`scene ${kind} is empty`);
        body.scene = { name: sc.name, layers: sc.layers }; name = sc.name; } catch (e) { introSay('Not exported: ' + e.message + '.', 'bad'); return; }
    }
    saveM87(fileBase('startup ' + name, 'startup'), 'startup', 'Start-up: ' + name, body);
    introSay(`Exported as ${fileBase('startup ' + name, 'startup')}.m87.json: Import on any M87 page uses it.`, 'ok');
  };

  SCENE_LIBRARY.forEach((sc, i) => $('rsclib').add(new Option(sc.name, String(i))));
  $('rsclib').onchange = (e) => {                      // a ready-made scene into the editor
    const v = e.target.value; e.target.value = '';
    if (v === '') return;
    const { format, version, ...sc } = SCENE_LIBRARY[+v];
    $('rsctext').value = JSON.stringify(sc, null, 1);
    sceneSay(`${SCENE_LIBRARY[+v].name}: Show on keyboard to try it, Save scene to keep it in this slot.`);
  };
  $('rscfrom').onchange = (e) => {                     // a built-in effect as a scene, from this card's settings
    const v = e.target.value; e.target.value = '';
    if (v === '') return;
    const [r, r2] = lightBytes(), names = ['Solid', 'Breathe', 'Wave', 'Spiral', 'Reactive', 'Ripple', 'Stars'];
    r[2] = +v;
    const sc = decompileScene(builtinScene(r, r2));
    sc.name = names[+v] + ' built-in';
    $('rsctext').value = JSON.stringify(sc, null, 1);
    sceneSay(`${names[+v]} with this card's colours and zones, as a scene: it looks exactly like the built-in effect. Change anything, then Show on keyboard.`);
  };
  $('rscwant').value = K.store.get('sceneWant', '');
  $('rscwant').addEventListener('input', () => K.store.set('sceneWant', $('rscwant').value));
  $('rscai').onclick = async () => {
    const want = $('rscwant').value.trim(), text = aiPrompt(want);
    try {
      await navigator.clipboard.writeText(text);
      sceneSay(want ? 'Copied: paste it into your AI, then paste its JSON reply into the box below and press Show on keyboard.'
        : 'Copied, but "What do you want?" is empty: say what you want in the AI after pasting, or fill it in and copy again.', want ? 'ok' : 'warn');
    } catch (e) { $('rsctext').value = text; sceneSay('Clipboard not available: the prompt is in the box below; copy it from there.', 'warn'); }
  };
  $('rscnum').onclick = (e) => { const b = e.target.closest('button'); if (!b || !rgbOk() || busy) return; work[SCENE_OFF] = +b.dataset.v; rgbEdited(); draw(); sceneLoad(); };
  $('rscnames').innerHTML = '<b>Areas:</b> ' + Object.entries(AREA_HELP).map(([a, d]) => `<code>${a}</code> (${K.esc(d)})`).join(', ')
    + '<br><b>Keys:</b> ' + [...new Set(Object.values(LEDNAME))].map((n) => `<code>${K.esc(n)}</code>`).join(' ')
    + '<br>Ranges: <code>F1-F4</code>, <code>1-5</code>, <code>A-F</code> (alphabetical), <code>Q-P</code> (along a row).';
  let sceneShownFor = -1;
  function drawScene() {
    const on = !!(work && rgbOk() && rgbGet(work, 'effect') === 7 && info && info.proto >= 9), off = !work;
    $('rscene').hidden = !on && !off;                    // no keyboard: the editor and the preview work anyway
    if (off && !$('rsctext').value) $('rsctext').value = JSON.stringify(SCENE_EXAMPLE, null, 1);
    for (const id of ['rscshow', 'rscsave', 'rscload']) $(id).disabled = busy || !sceneOk();
    $('rscnum').querySelectorAll('button').forEach((b) => { b.disabled = !on || busy; });
    if (!on) { sceneShownFor = -1; return; }
    const k = work[SCENE_OFF] & 3;
    $('rscnum').querySelectorAll('button').forEach((b) => { b.classList.toggle('on', +b.dataset.v === k); });
    if (sceneShownFor !== k && sceneOk()) { sceneShownFor = k; sceneLoad(); }
  }

  // ------------------------------------------------------------------ lighting preview
  // The keyboard's own lighting code (firmware/src/rgb_core.c built to ui/rgb.wasm, webui/rgb/) draws the card's
  // settings; with Custom, the scene in the editor, before it is sent anywhere. Colour balance is left out: it corrects
  // the LEDs' bluish white, not a monitor's. LED levels are linear, the screen's aren't, hence the gamma.
  const RGBWASM_B64 = /*RGBWASM*/'';
  const EDIT_SCENE = 4;                                  // rgb_wasm.c: scenes 0-3 the keyboard's, 4 the editor's
  let lp = null, lpText = null, lpSim = false, lpNext = 0, lpSeen = false, lpLast = 0;
  function lightBytes() {                                // [kb_rgb_t, kb_rgb2_t] as the card shows them, or the defaults
    const r = Uint8Array.from(RGB_DEF), r2 = new Uint8Array(64); r2.set(R2_DEF);
    if (rgbOk()) { r.set(work.subarray(RGB_OFF, RGB_OFF + 25)); if (work.length >= R2 + 64) r2.set(work.subarray(R2, R2 + 64)); }
    return [r, r2];
  }
  const lpNote = (t, cls) => { const m = $('lpmsg'); if (m.textContent !== t) m.textContent = m.title = t; m.className = 'mut small' + (cls ? ' ' + cls : ''); };
  function lpScene(idx, b) { lp.mem(lp.x.lp_scene(), 224).set(b); return lp.x.lp_scene_set(idx) < 0; }
  async function lightIntro(ms) {                        // the start-up lighting, together with the keyboard
    if (!lp) return;
    const kind = work[INTRO_OFF];
    try { if (kind >= 1 && kind <= 4) lpScene(kind - 1, await sceneRead(kind - 1)); } catch (e) { return; }
    lp.x.lp_intro(performance.now() >>> 0, ms);
  }
  const GAMMA = Uint8Array.from({ length: 256 }, (_, v) => Math.round(255 * Math.pow(v / 255, 1 / 2.2)));
  const lpX = (u) => u + 0.6, LPW = KW + 1.2, LPH = KH + 0.3;                                   // key units: room for the edge lights
  function lpDraw() {
    const cv = $('lpcv'), w = Math.round(cv.clientWidth * devicePixelRatio), h = Math.round(w * LPH / LPW);
    if (!w) return;
    if (cv.width !== w || cv.height !== h) { cv.width = w; cv.height = h; }
    const c = cv.getContext('2d'), u = w / LPW, px = lp.mem(lp.x.lp_px(), 312), xs = lp.mem(lp.x.lp_x(), 104), ys = lp.mem(lp.x.lp_y(), 104);
    const col = (i) => [GAMMA[px[3 * i]], GAMMA[px[3 * i + 1]], GAMMA[px[3 * i + 2]]];
    const box = (x, y, bw, bh, rad, fill) => { c.fillStyle = fill; c.beginPath(); c.roundRect(x * u, y * u, bw * u, bh * u, rad * u); c.fill(); };
    c.clearRect(0, 0, w, h);
    box(0, 0, LPW, LPH, 0.25, '#0b0c0f');
    box(lpX(15.25), 0.15, 2.05, 0.95, 0.1, '#1a1c21');                                         // the screen
    c.textAlign = 'center'; c.textBaseline = 'middle';
    for (const k of LAY) {
      const led = KEYLED[k.idx]; if (led === undefined || led === 255) continue;
      const [r, g, b] = col(led), code = DEFAULTS[k.idx], name = SHORT[code] || HID[code] || (led in LEDNAME ? LEDNAME[led] : '');
      box(lpX(k.x) + 0.04, k.y + 0.19, k.w - 0.08, 0.92, 0.12, `rgb(${Math.max(r, 24)},${Math.max(g, 26)},${Math.max(b, 31)})`);
      c.fillStyle = 0.3 * r + 0.59 * g + 0.11 * b > 125 ? '#000b' : '#fffb';
      c.font = `${u * (name.length > 3 ? 0.24 : 0.34)}px sans-serif`;
      c.fillText(name, (lpX(k.x) + k.w / 2) * u, (k.y + 0.66) * u, (k.w - 0.16) * u);
    }
    for (let i = 84; i < 103; i++) {                     // edge lights and the middle strip
      const [r, g, b] = col(i), strip = i < 89, x = xs[i] / 4 - 0.5, y = ys[i] / 4 + 0.15;
      box(strip ? lpX(x) - 0.2 : x < 1 ? 0.12 : LPW - 0.36, strip ? y - 0.12 : y - 0.36, strip ? 0.4 : 0.24, strip ? 0.24 : 0.72, 0.1,
        `rgb(${Math.max(r, 24)},${Math.max(g, 26)},${Math.max(b, 31)})`);
    }
  }
  function lpTick(t) {
    requestAnimationFrame(lpTick);
    if (!lpSeen || t - lpLast < 30) return;
    lpLast = t;
    const [r, r2] = lightBytes(), offline = !rgbOk(), text = $('rsctext').value;
    if (offline) r[2] = 7;
    r.fill(0, 22, 25);
    if (r[2] === 7) {
      r2[7] = EDIT_SCENE;
      if (text !== lpText) {
        lpText = text; let err = '';
        try { lpScene(EDIT_SCENE, compileScene(text)); lpNote(`The scene in the editor${offline ? '' : ', not sent to the keyboard until you press Show or Save'}.`); }
        catch (e) { err = e.message; lpNote(`Still the last scene that worked: ${err}.`, 'bad'); }
        lpFix(text.trim() ? err : '');
      }
    } else { if (lpText !== null) lpFix(''); lpText = null; lpNote('This card\u2019s settings.'); }
    if (!(r[1] & 1)) lpNote('The lights are off.');
    lp.mem(lp.x.lp_rgb(), 25).set(r); lp.mem(lp.x.lp_rgb2(), 64).set(r2);
    const now = performance.now() >>> 0;
    if (lpSim && t > lpNext) { lpNext = t + 70 + Math.random() * 150; lpPress(AREAS.typing[Math.floor(Math.random() * AREAS.typing.length)]); }
    lp.x.lp_frame(now); lpDraw();
  }
  let lpErr = '';                                        // the editor's error: the button takes Simulate typing's place
  function lpFix(err) { lpErr = err; $('lpfix').hidden = !err; $('lpsim').hidden = !!err; }
  $('lpfix').onclick = () => copyFix(fixText('JSON', lpErr, $('rsctext').value.trim(), aiPrompt($('rscwant').value.trim())), lpNote);
  const lpPress = (led) => { if (lp && KEYPOS[led]) lp.x.lp_press(KEYPOS[led].idx, performance.now() >>> 0); };
  $('lpsim').onclick = () => { lpSim = !lpSim; $('lpsim').textContent = lpSim ? 'Stop typing' : 'Simulate typing'; };
  $('lpcv').onpointerdown = (e) => {
    const b = $('lpcv').getBoundingClientRect(), x = (e.clientX - b.left) / b.width * LPW - 0.6, y = (e.clientY - b.top) / b.height * LPH - 0.15;
    const k = LAY.find((q) => x >= q.x && x < q.x + q.w && y >= q.y && y < q.y + 1);
    if (k) lpPress(KEYLED[k.idx]);
  };
  $('lpcv').onkeydown = (e) => {                         // typing while the picture is selected
    if (e.key === 'Tab' || e.repeat || e.ctrlKey || e.metaKey) return;
    const n = e.code.replace(/^(Key|Digit)/, '').replace(/^(Shift|Control|Alt|Meta)(Left|Right)$/, (_, m, s) => s + ({ Control: 'ctrl', Meta: 'win' }[m] || m))
      .replace(/^Bracket(Left|Right)$/, (_, s) => (s === 'Left' ? '[' : ']')).replace(/^Backquote$/, '`');
    const led = named(n); if (led) { lpPress(led[0]); e.preventDefault(); }
  };
  (async () => {
    try {
      const bin = Uint8Array.from(atob(RGBWASM_B64), (c) => c.charCodeAt(0));
      const { instance } = await WebAssembly.instantiate(bin, {}), x = instance.exports;
      if (x._initialize) x._initialize();
      lp = { x, mem: (p, n) => new Uint8Array(x.memory.buffer, p, n) };
      new IntersectionObserver((e) => { lpSeen = e[e.length - 1].isIntersecting; }).observe($('lpcv'));
      requestAnimationFrame(lpTick);
    } catch (e) { $('lpv').hidden = true; console.error('lighting preview:', e); }
  })();

  // ------------------------------------------------------------------ Fn shortcut table
  function drawFn() {
    if (!work) return;
    const rows = [];
    const order = LAY.map((k) => k.idx).concat([14, 105, 106]);
    for (const i of order) {
      const c = code(work, 1, i);
      if (!c || c === code(work, 0, i)) continue;
      const k = KNOB[i] || name(code(defs || work, 0, i));
      rows.push(`<tr><td>Fn + ${K.esc(k)}</td><td class="${inactive(c) ? 'mut' : ''}">${K.esc(name(c))}${inactive(c) ? ' (not active)' : ''}</td></tr>`);
    }
    $('fnt').tBodies[0].innerHTML = rows.join('') || '<tr><td class="mut">No Fn shortcuts.</td></tr>';
  }

  // ------------------------------------------------------------------ header, buttons, diagnostics
  function drawState() {
    const d = dirty(), dk = secDirty('keys');
    $('apply').disabled = !work || !dev || busy || !dk;
    $('undo').disabled = !work || busy || !dk;
    $('saveall').disabled = !work || !dev || busy || !d;
    for (const b of secBars) b.draw();
    $('reset').disabled = !dev || busy;
    $('exp').disabled = !work; $('imp').disabled = !work || busy;
    $('conn').textContent = dev ? 'Disconnect' : 'Connect';
    $('pick').disabled = !dev || !info || !info.mode;
    if (!dev) K.pill('link', 'Not connected');
    else K.pill('link', info && !info.mode ? 'Safe mode' : 'Connected', info && !info.mode ? 'warn' : 'ok');
    if (needs().length) K.pill('st', needs()[0] === 'font' ? 'Screen fonts missing' : 'Clock not set', 'bad');
    else if (!work) K.pill('st', 'No settings');
    else if (d) K.pill('st', 'Changes not saved', 'warn');
    else if (defs && same(work, defs)) K.pill('st', 'Stock settings', 'ok');
    else K.pill('st', 'Saved on keyboard', 'ok');
    const diag = [];
    if (dev) {
      diag.push(['Device', dev.viaBt ? 'M87 over Bluetooth' : dev.product], ['Firmware build', ver == null ? '—' : 'CRC 0x' + ver.toString(16).toUpperCase().padStart(8, '0')]);
      if (info) diag.push(['Mode', info.mode ? 'keyboard' : 'safe mode (no typing)'], ['Settings', info.source ? `saved record #${info.seq} (sector ${info.source === 1 ? 'A, 0xE0000' : 'B, 0xE1000'})` : 'built-in stock defaults (nothing saved yet)'],
        ['Protocol', 'v' + info.proto + ', ' + info.size + ' bytes, ' + info.keys + ' keys × ' + info.layers + ' layers']);
    }
    $('diag').tBodies[0].innerHTML = diag.map(([a, b]) => `<tr><th>${K.esc(a)}</th><td>${K.esc(b)}</td></tr>`).join('') || '<tr><td class="mut">Not connected.</td></tr>';
  }

  // ------------------------------------------------------------------ device I/O
  async function readSettings(which) {
    const b = new Uint8Array(SIZE);
    for (let off = 0; off < SIZE; off += 56) {
      const n = Math.min(56, SIZE - off), r = await dev.cmd(0x21, [off & 255, off >> 8, n, which]);
      if (r[0] !== 0 || u16(r, 1) !== off || r[3] !== n) throw new Error('read refused at ' + off);
      b.set(r.slice(4, 4 + n), off);
    }
    return b;
  }
  async function readInfo() {
    const r = await dev.cmd(0x20);
    info = { proto: r[0], mode: r[1], size: u16(r, 2), keys: r[4], layers: r[5], knobMax: r[6], source: r[7], seq: u32(r, 8), unsaved: r[12] };
    if (![1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20].includes(info.proto) || info.size !== (info.proto >= 8 ? 1088 : info.proto >= 4 ? 1024 : 512)) throw new Error('unknown settings format (protocol ' + info.proto + ')');
    SIZE = info.size;
  }
  async function connect(d) {
    // Over USB our firmware calls itself "M87 safe shell …". Over Bluetooth Chrome on Windows gets no name at all
    // ("Unknown Device (320F:5055)"), so there the keyboard has to prove itself: our version command (0x01) answers.
    // Through the 2.4 GHz dongle (ViaDev) likewise: stock firmware ignores our VIA id 0xF5.
    if (d.viaRf || (d.product !== undefined && !d.product.startsWith('M87 safe shell'))) {
      let ours = false, stock = false;
      if (d.viaRf) { say('Looking for the keyboard through the dongle…'); draw(); }
      try { const v = await d.cmd(0x01, [], d.viaRf ? 3000 : 1500); ours = true; stock = !d.viaRf && u32(v, 4) === M87OTA.STOCK_CRC; } catch (e) { /* not answering */ }
      if (stock) {                                 // the original firmware: answers the updater's version, nothing else
        if (!fwUsb(d)) { say('This keyboard runs its original firmware. To install ours, plug it in by cable with the switch on USB.', 'warn'); await d.close(); return; }
        fwStock = d; say('This keyboard runs its original firmware: see Install the M87 firmware at the top.', 'warn');
        fwSay(fwPending != null ? 'The keyboard still runs its original firmware: the install didn\u2019t take. Try again.' : '', 'bad'); fwPending = null; draw();
        $('fwcard').scrollIntoView({ block: 'nearest' }); return;
      }
      if (!ours) {
        say(d.viaRf ? 'No answer through the dongle. Is the keyboard on 2.4G, awake (press a key) and running our firmware v0.12.1 or later?'
          : "The keyboard didn't answer. Unplug it and plug it back in (cable, switch on USB), then Connect again.", 'warn');
        await d.close(); return;
      }
      if (!d.viaRf) d.viaBt = true;
    }
    let finish = false;                          // an install to finish: fonts, backup offer
    dev = d; manualOff = false; busy = true; say('Reading settings…'); draw();
    if (DEMO) window.M87demo = d;                // the simulated keyboard, for trying keyboard-side changes from the console
    try {
      try { const v = await dev.cmd(0x01); ver = u32(v, 4); } catch (e) { ver = null; }
      if (fwPending != null) {                     // an install whose restart the page lost sight of
        fwSay(ver === fwPending ? `Firmware ${FW.version} installed and checked: it runs, and its updater answers.` : 'The keyboard still runs its previous firmware: the install didn\u2019t take. Try again.', ver === fwPending ? 'ok' : 'bad');
        $('fwcard').hidden = false; finish = ver === fwPending; fwPending = null;
      }
      await readInfo();
      defs = await readSettings(1);
      saved = await readSettings(0);
      const keep = work && !same(work, saved) && confirm('Keep the changes made on this page (not saved to the keyboard yet)?\n\nCancel shows what the keyboard has.');
      if (!keep) work = saved.slice();
      if (info.proto >= 4 && info.mode) {
        try { if ($('sbauto').checked) await clockSet(); else await clockGet(); } catch (e) { await clockGet(); }
      }
      await presetsOnConnect();
      await fpCheck();
      try { const a = bkOk() ? await dev.readInt(0xFF000, 6) : null; kbId = a && a.some((v) => v !== 0xFF) ? hex8(crc32(a)).slice(2) : ''; } catch (e) { kbId = ''; }
      $('sub').textContent = (dev.viaBt ? 'M87 over Bluetooth' : dev.product) + (info.mode ? '' : ' · safe mode: typing is off, settings can still be changed');
      say(info.mode ? '' : 'Safe mode (Esc held at plug-in). Fix the settings here, then unplug and replug.', info.mode ? '' : 'warn');
    } catch (e) {
      say('The keyboard did not answer the settings commands (' + e.message + '). Is it running our firmware v0.4 or later? (The installer only goes onto the original firmware v1.0.0.7.)', 'bad');
      await dev.close(); dev = null; info = null; finish = false;
    }
    busy = false; setupRun = finish; draw(); syncPick(); ktSync();
    if (finish) return job.run($('fwinst'), fwFinish);
    if (needs().length && !fwRun) $('needcard').scrollIntoView({ block: 'nearest' });
  }
  async function disconnect(msg, keepOpen) {
    stopPick(); ktStop(); if (dev && !keepOpen) await dev.close(); dev = null; info = null; ver = null; kbClock = null; fpState = null; kbId = ''; needFixed = false; kbLive = null; sbShown = false; sbBase = null; rgbBase = null; kbSlots = null;
    $('sub').textContent = 'Not connected'; say(msg || ''); draw();
  }
  // send `buf` (normally the page's working copy) and keep it (saveIt) or only run it until unplugged; true if it worked
  async function apply(saveIt = true, buf = work) {
    if (!dev || !buf || busy) return false;
    while (rgbBusy) await new Promise((r) => setTimeout(r, 15));
    if (SIZE >= 1024 && M87S.check(buf.subarray(512, 1024)) >= 0) { say('Not sent: the screen layout has an invalid entry (byte ' + M87S.check(buf.subarray(512, 1024)) + ').', 'bad'); return false; }
    let ok = false;
    busy = true; draw(); say(saveIt ? 'Sending…' : 'Sending (not saving)…');
    try {
      for (let off = 0; off < SIZE; off += 56) {
        const n = Math.min(56, SIZE - off), r = await dev.cmd(0x22, [off & 255, off >> 8, n, ...buf.slice(off, off + n)]);
        if (r[0] !== 0) throw new Error('write refused at ' + off);
      }
      const crc = crc32(buf), r = await dev.cmd(0x23, [crc & 255, (crc >> 8) & 255, (crc >> 16) & 255, crc >>> 24, saveIt ? 1 : 0], SAVE_TIMEOUT);
      if (r[0] === 3) { const bad = u16(r, 5); throw new Error(bad >= 512 ? 'screen layout: byte ' + (bad - 512) + ' is not valid' : bad < 240 ? `key ${bad % 120} on the ${bad < 120 ? 'base' : 'Fn'} layer has a code the firmware doesn't know` : bad === 246 ? 'rollover setting out of range' : bad >= 243 ? 'screen setting out of range' : bad === 242 ? 'this firmware has no screen settings (needs v0.5)' : 'knob setting out of range'); }
      if (r[0] === 2) throw new Error('the data arrived damaged (CRC); nothing was changed');
      if (r[0] === 4) throw new Error('flash write failed; the keyboard keeps its previous settings');
      if (r[0] !== 0) throw new Error('refused (status ' + r[0] + ')');
      await readInfo();
      const back = await readSettings(0);
      if (!same(back, buf)) throw new Error('read-back differs from what was sent');
      if (saveIt) { saved = back; sbShown = false; say(`Saved (record #${info.seq}). Takes effect immediately.`, 'ok'); }
      else say('Showing on the keyboard now, not saved: Save keeps it; unplugging goes back to the saved settings.', 'ok');
      ok = true;
    } catch (e) { say((saveIt ? 'Not saved: ' : 'Not sent: ') + e.message + '.', 'bad'); }
    busy = false; draw();
    return ok;
  }
  async function resetAll() {
    if (!dev || busy) return;
    if (!confirm('Put every key, the Fn layer and the knob back to the stock settings, and save that on the keyboard?')) return;
    busy = true; draw(); say('Resetting…');
    try {
      const r = await dev.cmd(0x24, [1], SAVE_TIMEOUT);
      if (r[0] !== 0) throw new Error(r[0] === 4 ? 'flash write failed' : 'status ' + r[0]);
      await readInfo(); saved = await readSettings(0); work = saved.slice();
      say('Back to stock settings (saved).', 'ok');
    } catch (e) { say('Reset failed: ' + e.message + '.', 'bad'); }
    busy = false; draw();
  }

  // select by pressing (on by default, remembered): poll the debounced key state while connected in keyboard
  // mode and the page is visible, and select the newest key that went down. Keys still type as usual.
  $('pick').checked = K.store.get('pick', true);
  $('pick').onchange = () => { K.store.set('pick', $('pick').checked); syncPick(); };
  function stopPick() { clearInterval(pickTimer); pickTimer = null; Object.values(keyEls).forEach((e) => e.classList.remove('dn')); }
  function syncPick() {
    const want = $('pick').checked && dev && info && info.mode;
    if (!want) return stopPick();
    if (pickTimer) return;
    lastDown = new Set();
    pickTimer = setInterval(async () => {
      if (!dev || busy || document.hidden) return;
      let r; try { r = await dev.cmd(0x25); } catch (e) { return; }
      const down = new Set(); for (let i = 0; i < 105; i++) if (r[1 + (i >> 3)] >> (i & 7) & 1) down.add(i);
      for (const [i, e] of Object.entries(keyEls)) e.classList.toggle('dn', down.has(+i));
      const fresh = [...down].filter((i) => !lastDown.has(i) && keyEls[i]);
      if (fresh.length) select(fresh[fresh.length - 1]);
      lastDown = down;
    }, 120);
  };

  // ------------------------------------------------------------------ key test
  // Polls the keyboard's own debounced key state (0x25, the same command as "select by pressing") every 30 ms
  // while the card is on screen, and counts what reaches the page as keydown events in the test box. The two
  // differ by design: the boot-keyboard report has 6 slots for normal keys plus 8 modifier bits (kb_core keeps
  // the six pressed first), Fn and the knob stay in the keyboard, media keys go out as consumer codes.
  const ktkb = $('ktkb'), ktEls = {}, pcDown = new Set();
  let ktTimer = null, ktSeen = false, ktMax = 0, ktMaxSet = new Set(), ktLast = '';
  for (const k of LAY) {
    const e = document.createElement('div'); e.className = 'k'; e.style.cssText = `--x:${k.x};--y:${k.y};--w:${k.w}`;
    ktkb.appendChild(e); ktEls[k.idx] = e;
  }
  { const s = document.createElement('div'); s.className = 'scr'; s.textContent = 'screen'; s.style.cssText = '--x:15.25;--y:0;--w:1.85'; ktkb.appendChild(s);
    const n = document.createElement('div'); n.className = 'k knob'; n.textContent = '◉'; n.style.cssText = '--x:17.25;--y:0;--w:1'; ktkb.appendChild(n); ktEls[14] = n; }
  if (DEMO) {                                  // demo: click keys in this picture to hold / release them
    for (const [i, e] of Object.entries(ktEls)) { e.style.cursor = 'pointer'; e.onclick = () => { if (dev && dev.down) { dev.down.has(+i) ? dev.down.delete(+i) : dev.down.add(+i); } }; }
  }
  // every message the note can show; ktGhosts() lays them all out invisibly (CSS .ktn) to fix the note's height
  const KT_MSG = {
    idle: () => 'The picture and the first two numbers come from the keyboard itself (every key it reads as pressed, after debouncing), so they work without the box. "Computer got" counts what reached this page.',
    nkro: (n) => `NKRO is on, so the computer gets all ${n} keys too (a BIOS still gets 6).`,
    six: (n, hasNkro) => `The keyboard reads all ${n} keys. The computer gets at most 6 normal keys at once, plus Shift / Ctrl / Alt / Win: ${hasNkro ? 'NKRO is switched off above (6 keys)' : 'this firmware has no NKRO yet (v0.6 adds it)'}, and the firmware keeps the 6 pressed first.`,
    other: () => 'Fn, the knob and media keys don’t arrive as typed keys, so the computer count leaves them out.',
    conn: () => 'Connect to see which keys the keyboard reads.',
    safe: () => 'Safe mode: the keyboard doesn’t scan keys. Unplug and replug without holding Esc.',
  };
  for (const g of [KT_MSG.idle(), KT_MSG.nkro(88), KT_MSG.six(88, true), KT_MSG.six(88, false), KT_MSG.other(), KT_MSG.conn(), KT_MSG.safe()]) {
    const s = document.createElement('span'); s.className = 'ghost'; s.setAttribute('aria-hidden', 'true'); s.textContent = g; $('ktNoteW').appendChild(s);
  }
  const ktName = (i) => i === 14 ? 'Knob' : work ? name(code(work, 0, i)) : 'key ' + i;
  function ktLabels() { for (const [i, e] of Object.entries(ktEls)) if (+i !== 14) { e.textContent = work ? short(code(work, 0, +i)) || '' : ''; e.classList.toggle('longk', e.textContent.length > 3); } nkDraw(); }
  function ktShow(down) {
    for (const [i, e] of Object.entries(ktEls)) { e.classList.toggle('dn', down.has(+i)); e.classList.toggle('mx', ktMaxSet.has(+i) && !down.has(+i)); }
    $('ktNow').textContent = dev ? down.size : '—';
    $('ktMax').textContent = dev || ktMax ? ktMax : '—';
    $('ktMaxS').textContent = ktMax ? [...ktMaxSet].map(ktName).join(' · ') : 'since Reset';
    $('ktMaxS').title = $('ktMaxS').textContent;
    const focused = document.activeElement === $('ktBox');
    $('ktPc').textContent = focused ? pcDown.size : '—';
    $('ktPcS').textContent = focused ? [...pcDown].map((c) => c.replace(/^(Key|Digit)(?=.)/, '')).join(' · ') || 'nothing yet' : 'click the box below';
    // why the computer may get fewer
    let normal = 0, mods = 0, other = 0;
    for (const i of down) { const c = i === 14 || !work ? 0 : code(work, 0, i); if (c >= 0x04 && c <= 0xA4) normal++; else if (c >= 0xE0 && c <= 0xE7) mods++; else other++; }
    const nkroOn = !!(saved && info && info.proto >= 3 && !(saved[KF_OFF] & 1));   // what the keyboard runs now
    let t = KT_MSG.idle(), warn = false;
    if (normal > 6 && nkroOn) t = KT_MSG.nkro(normal + mods);
    else if (normal > 6) { t = KT_MSG.six(down.size, info && info.proto >= 3); warn = true; }
    else if (focused && down.size > pcDown.size && other) t = KT_MSG.other();
    if (!dev) t = KT_MSG.conn();
    else if (!info || !info.mode) t = KT_MSG.safe();
    if (t !== ktLast) { ktLast = t; $('ktNote').textContent = t; $('ktNote').classList.toggle('warn', warn); }
  }
  const nkOk = () => !!work && !!info && info.proto >= 3;
  const p13 = () => !!(info && info.proto >= 13);      // v0.10: Connection + Win / Mac widgets, Mac mode (kb_flags bit1)
  const p14 = () => !!(info && info.proto >= 14);      // v0.11: Battery widget, "2.4G" in the Connection widget
  const p17 = () => !!(info && info.proto >= 17);      // v0.12: Signal widget, RSSI in the live status
  const p20 = () => !!(info && info.proto >= 20);      // v0.12: Win key lock (kb_flags bit2), battery key
  $('nkro').onclick = (e) => { const b = e.target.closest('button'); if (!b || !nkOk() || busy) return; work[KF_OFF] = (work[KF_OFF] & ~1) | +b.dataset.v; draw(); };
  $('osmode').onclick = (e) => { const b = e.target.closest('button'); if (!b || !p13() || busy) return; work[KF_OFF] = (work[KF_OFF] & ~2) | (+b.dataset.v << 1); draw(); };
  $('winlock').onclick = (e) => { const b = e.target.closest('button'); if (!b || !p20() || busy) return; work[KF_OFF] = (work[KF_OFF] & ~4) | (+b.dataset.v << 2); draw(); };
  function nkDraw() {
    const on = nkOk() && !busy;
    $('nkro').querySelectorAll('button').forEach((b) => { b.disabled = !on; b.classList.toggle('on', nkOk() && +b.dataset.v === (work[KF_OFF] & 1)); });
    $('nkro').classList.toggle('edt', !!(nkOk() && saved && (work[KF_OFF] & 1) !== (saved[KF_OFF] & 1)));
    $('nkro').title = info && info.proto < 3 ? 'Needs firmware v0.6 or later' : '';
    const mac = (work ? work[KF_OFF] >> 1 : 0) & 1, macSaved = (saved ? saved[KF_OFF] >> 1 : 0) & 1;
    $('osmode').querySelectorAll('button').forEach((b) => { b.disabled = !(p13() && !busy); b.classList.toggle('on', p13() && +b.dataset.v === mac); });
    $('osmode').classList.toggle('edt', !!(p13() && saved && mac !== macSaved));
    $('osmode').title = info && !p13() ? 'Needs firmware v0.10 or later' : '';
    const wl = (work ? work[KF_OFF] >> 2 : 0) & 1, wlSaved = (saved ? saved[KF_OFF] >> 2 : 0) & 1;
    $('winlock').querySelectorAll('button').forEach((b) => { b.disabled = !(p20() && !busy); b.classList.toggle('on', p20() && +b.dataset.v === wl); });
    $('winlock').classList.toggle('edt', !!(p20() && saved && wl !== wlSaved));
    $('winlock').title = info && !p20() ? 'Needs firmware 0.12.2 or later' : mac ? 'Only in Windows mode: on a Mac the key is Cmd' : '';
  }
  function ktStop() { clearInterval(ktTimer); ktTimer = null; ktShow(new Set()); }
  function ktSync() {
    const want = dev && info && info.mode && ktSeen && !document.hidden;
    if (!want) return ktStop();
    if (ktTimer) return;
    let inflight = false;
    ktTimer = setInterval(async () => {
      if (!dev || busy || inflight) return;
      inflight = true;
      let r; try { r = await dev.cmd(0x25); } catch (e) { inflight = false; return; }
      inflight = false;
      const down = new Set(); for (let i = 0; i < 105; i++) if (r[1 + (i >> 3)] >> (i & 7) & 1 && ktEls[i]) down.add(i);
      if (down.size > ktMax) { ktMax = down.size; ktMaxSet = new Set(down); }
      ktShow(down);
    }, 30);
  }
  new IntersectionObserver((es) => { ktSeen = es.some((e) => e.isIntersecting); ktSync(); }).observe($('ktcard'));
  document.addEventListener('visibilitychange', ktSync);
  $('ktReset').onclick = () => { ktMax = 0; ktMaxSet = new Set(); ktShow(new Set()); };
  const ktBox = $('ktBox');
  ktBox.addEventListener('keydown', (e) => { e.preventDefault(); if (!e.repeat) pcDown.add(e.code || e.key); });
  ktBox.addEventListener('keyup', (e) => { e.preventDefault(); pcDown.delete(e.code || e.key); });
  ktBox.addEventListener('focus', () => ktShow(new Set()));
  ktBox.addEventListener('blur', () => { pcDown.clear(); ktShow(new Set()); });   // a key released elsewhere is never seen
  ktHook = ktLabels; ktLabels(); ktShow(new Set());

  // ------------------------------------------------------------------ screen builder (firmware v0.7, settings protocol 4)
  // The layout lives in work[512..1023] (firmware/src/lcd_screen.h); the preview is screen.js, the keyboard's own
  // renderer copied line by line, so what is drawn here is what the keyboard shows.
  const S = M87S, WT = S.T;
  const WTYPES = [   // type, name, default size, minimum size, colour slot, opt, arg
    { t: WT.CLOCK, name: 'Clock', def: [8, 3], min: [3, 2], color: S.C.TEXT, opt: 0, arg: S.C.ACCENT },
    { t: WT.DATE, name: 'Date', def: [6, 1], min: [2, 1], color: S.C.MUTED, opt: 0, arg: 0 },
    { t: WT.RING, name: 'Seconds ring', def: [3, 3], min: [1, 1], color: S.C.ACCENT, opt: 1, arg: 0 },
    { t: WT.LOCKS, name: 'Lock lights', def: [7, 2], min: [2, 1], color: S.C.ACCENT, opt: 7, arg: 0 },
    { t: WT.WPM, name: 'WPM', def: [5, 2], min: [2, 1], color: S.C.ACCENT2, opt: 0, arg: 0 },
    { t: WT.KEYS, name: 'Keys today', def: [6, 1], min: [2, 1], color: S.C.MUTED, opt: 0, arg: 0 },
    { t: WT.GRAPH, name: 'WPM graph', def: [12, 2], min: [3, 1], color: S.C.ACCENT, opt: 0, arg: 0 },
    { t: WT.TEXT, name: 'Text', def: [6, 1], min: [1, 1], color: S.C.TEXT, opt: 0, arg: 0 },
    { t: WT.PANEL, name: 'Panel', def: [6, 3], min: [1, 1], color: S.C.PANEL, opt: 0, arg: 0 },
    { t: WT.LINE, name: 'Line', def: [12, 1], min: [1, 1], color: S.C.DIM, opt: 0, arg: 0 },
    { t: WT.LINK, name: 'Connection', def: [6, 1], min: [2, 1], color: S.C.ACCENT, opt: 1, arg: 0 },   // protocol 13
    { t: WT.OS, name: 'Win / Mac', def: [3, 1], min: [2, 1], color: S.C.ACCENT2, opt: 0, arg: 0 },     // protocol 13
    { t: WT.BATT, name: 'Battery', def: [5, 1], min: [2, 1], color: S.C.ACCENT, opt: 1, arg: 0 },     // protocol 14
    { t: WT.SIG, name: 'Signal', def: [3, 1], min: [1, 1], color: S.C.ACCENT, opt: 1, arg: 0 },       // protocol 17
  ];
  const WMETA = Object.fromEntries(WTYPES.map((m) => [m.t, m]));
  const FONTS = ['Rounded', 'Seven-segment', 'IBM VGA', 'Jost', 'Nixie'];
  const SLOTS = ['Background top', 'Background bottom', 'Text', 'Muted', 'Dim', 'Accent', 'Accent 2', 'Panel'];
  const DATEF = ['FRI 27 NOV', '27 NOV', 'FRI', '27.11.2026', '2026-11-27'];
  const PRESETS = {   // 8 colours each, in palette-slot order
    Midnight: ['0a0f1e', '1c1838', 'f1f4ff', '8c94ba', '4c557c', '5eead4', 'f5a3c7', '1d2342'],
    Amber: ['120a00', '1e1200', 'ffc46b', 'b88a40', '6a4d20', 'ffb000', 'ff7a00', '2a1a05'],
    Phosphor: ['001006', '00180a', 'b8ffcf', '4fbf74', '2a6a3e', '33ff77', 'c8ff4f', '06301a'],
    Paper: ['f4f1ea', 'e6e0d2', '1d1d1f', '5c5a55', 'a29d92', 'd9480f', '2f6fbf', 'd8d1c0'],
    Ocean: ['031a2e', '06304a', 'e8f6ff', '86aac4', '41647e', '3ac0ff', 'ffd166', '0c3a58'],
    Sunset: ['1a0b24', '3a1030', 'fff0e6', 'd49aa6', '7a4a62', 'ff8a5b', 'ffd23f', '35183e'],
  };
  const PAGE_TEMPLATE = [[WT.CLOCK, 0, 0, 12, 4, 0, S.C.TEXT, S.C.ACCENT], [WT.DATE, 0, 4, 12, 2, 0, S.C.MUTED, 0]];
  let sbPage = 0, sbSel = -1, sbDrag = null, kbClock = null, sbTimer = null, kbLive = null;
  let sbShown = false;   // "Show on keyboard" put a layout on the keyboard that isn't saved
  const sbDirty = () => !!(work && saved && work.length >= 1024 && !same(lay(), (sbShown && sbBase ? sbBase : saved).subarray(512, 1024)));
  const sbOk = () => !!work && !!info && info.proto >= 4 && work.length >= 1024;
  const lay = () => work.subarray(512, 1024);
  const WO = (p, i) => S.OFF.w + (p * S.WIDGETS + i) * 8;
  function wlist(p) {
    const s = lay(), out = [];
    for (let i = 0; i < S.WIDGETS; i++) {
      const o = WO(p, i);
      if (s[o]) out.push({ type: s[o], x: s[o + 1], y: s[o + 2], w: s[o + 3], h: s[o + 4], opt: s[o + 5], color: s[o + 6], arg: s[o + 7] });
    }
    return out;
  }
  function wstore(p, list) {
    const s = lay();
    for (let i = 0; i < S.WIDGETS; i++) {
      const w = list[i], o = WO(p, i);
      s.set(w ? [w.type, w.x, w.y, w.w, w.h, w.opt, w.color, w.arg] : [0, 0, 0, 0, 0, 0, 0, 0], o);
    }
  }
  const overlaps = (a, b) => a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
  const layered = (w) => w.type === WT.PANEL || w.type === WT.LINE;          // may sit under / over other widgets
  function placeOk(list, w, skip) {
    const m = WMETA[w.type];
    if (w.x < 0 || w.y < 0 || w.x + w.w > S.COLS || w.y + w.h > S.ROWS || w.w < m.min[0] || w.h < m.min[1]) return false;
    if (layered(w)) return true;
    return list.every((o, i) => i === skip || layered(o) || !overlaps(o, w));
  }
  function freeSpot(list, type) {
    const m = WMETA[type];
    for (const [w, h] of [m.def, m.min]) {
      for (let y = 0; y + h <= S.ROWS; y++) for (let x = 0; x + w <= S.COLS; x++) {
        const c = { type, x, y, w, h };
        if (placeOk(list, c, -1)) return c;
      }
    }
    return null;
  }
  function addWidget(type, at) {
    if (!sbOk() || busy) return;
    const list = wlist(sbPage), m = WMETA[type];
    if ((type === WT.LINK || type === WT.OS) && !p13()) return sbSay('The ' + m.name + ' widget needs firmware v0.10 or later (settings protocol 13).', 'warn');
    if (type === WT.BATT && !p14()) return sbSay('The Battery widget needs firmware v0.11 or later (settings protocol 14).', 'warn');
    if (type === WT.SIG && !p17()) return sbSay('The Signal widget needs firmware v0.12 or later (settings protocol 17).', 'warn');
    if (list.length >= S.WIDGETS) return sbSay('A page holds at most 12 widgets.', 'warn');
    const spot = at || freeSpot(list, type);
    if (!spot) return sbSay('No free place for a ' + m.name.toLowerCase() + ' on this page; make room first.', 'warn');
    const w = { type, x: spot.x, y: spot.y, w: spot.w, h: spot.h, opt: m.opt, color: m.color, arg: m.arg };
    if (type === WT.PANEL) { list.unshift(w); sbSel = 0; } else { list.push(w); sbSel = list.length - 1; }
    wstore(sbPage, list); sbSay(''); draw();
  }
  const sbSay = (t, cls) => { const n = $('sbnote'); n.textContent = t || 'Drag widgets from the strip onto the screen; drag them to move, drag their right or bottom edge to resize. Fn+End / Fn+Home on the keyboard step through the pages and the animations.'; n.className = 'note' + (cls ? ' ' + cls : ''); };

  // strip: drag a widget onto the preview, or click to place it
  for (const m of WTYPES) {
    const b = document.createElement('button');
    b.type = 'button'; b.textContent = m.name; b.dataset.t = m.t;
    b.addEventListener('pointerdown', (e) => stripDown(e, m));
    $('sbstrip').appendChild(b);
  }
  function cellAt(e) {
    const r = $('sbov').getBoundingClientRect();
    return { x: Math.floor((e.clientX - r.left) / r.width * S.COLS), y: Math.floor((e.clientY - r.top) / r.height * S.ROWS), r };
  }
  function stripDown(e, m) {
    if (!sbOk() || busy) return;
    e.preventDefault();
    const sx = e.clientX, sy = e.clientY;
    let ghost = null, spot = null;
    const move = (ev) => {
      if (!ghost && Math.hypot(ev.clientX - sx, ev.clientY - sy) < 6) return;
      const c = cellAt(ev), cw = c.r.width / S.COLS, ch = c.r.height / S.ROWS;
      if (!ghost) { ghost = document.createElement('div'); ghost.className = 'sbghost'; document.body.appendChild(ghost); }
      const inside = c.x >= 0 && c.y >= 0 && c.x < S.COLS && c.y < S.ROWS;
      const w = Math.min(m.def[0], S.COLS), h = Math.min(m.def[1], S.ROWS);
      spot = inside ? { type: m.t, x: Math.min(c.x, S.COLS - w), y: Math.min(c.y, S.ROWS - h), w, h } : null;
      if (spot) {
        ghost.style.cssText = `left:${c.r.left + spot.x * cw}px;top:${c.r.top + spot.y * ch}px;width:${w * cw}px;height:${h * ch}px`;
        ghost.classList.toggle('bad', !placeOk(wlist(sbPage), spot, -1));
      } else {
        ghost.style.cssText = `left:${ev.clientX - 20}px;top:${ev.clientY - 12}px;width:40px;height:24px`;
        ghost.classList.add('bad');
      }
    };
    const up = () => {
      removeEventListener('pointermove', move); removeEventListener('pointerup', up);
      if (!ghost) return addWidget(m.t);                                // a click
      ghost.remove();
      if (spot && placeOk(wlist(sbPage), spot, -1)) addWidget(m.t, spot);
      else if (spot) sbSay("That place is taken (or too small); widgets other than panels and lines can't overlap.", 'warn');
    };
    addEventListener('pointermove', move); addEventListener('pointerup', up);
  }

  // overlay: select, move, resize
  function overlay() {
    const ov = $('sbov');
    ov.textContent = '';
    if (!sbOk()) return;
    wlist(sbPage).forEach((w, i) => {
      const d = document.createElement('div');
      d.className = 'sbi' + (i === sbSel ? ' sel' : '');
      d.style.cssText = `left:${w.x / S.COLS * 100}%;top:${w.y / S.ROWS * 100}%;width:${w.w / S.COLS * 100}%;height:${w.h / S.ROWS * 100}%`;
      d.innerHTML = `<span class="tag">${K.esc(WMETA[w.type].name)}</span>` + (i === sbSel ? '<i class="h r"></i><i class="h b"></i><i class="h rb"></i>' : '');
      d.addEventListener('pointerdown', (e) => itemDown(e, i, d));
      ov.appendChild(d);
    });
  }
  function itemDown(e, i, el) {
    if (!sbOk() || busy) return;
    e.preventDefault(); e.stopPropagation();
    const mode = e.target.classList.contains('r') ? 'r' : e.target.classList.contains('b') ? 'b' : e.target.classList.contains('rb') ? 'rb' : 'm';
    if (sbSel !== i) { sbSel = i; draw(); return; }
    const list = wlist(sbPage), start = { ...list[i] }, r = $('sbov').getBoundingClientRect();
    const cw = r.width / S.COLS, ch = r.height / S.ROWS, sx = e.clientX, sy = e.clientY;
    let last = start;
    sbDrag = true;
    const move = (ev) => {
      const dx = Math.round((ev.clientX - sx) / cw), dy = Math.round((ev.clientY - sy) / ch);
      const c = { ...start };
      if (mode === 'm') { c.x = Math.max(0, Math.min(S.COLS - c.w, start.x + dx)); c.y = Math.max(0, Math.min(S.ROWS - c.h, start.y + dy)); }
      if (mode === 'r' || mode === 'rb') c.w = Math.max(1, Math.min(S.COLS - c.x, start.w + dx));
      if (mode === 'b' || mode === 'rb') c.h = Math.max(1, Math.min(S.ROWS - c.y, start.h + dy));
      const ok = placeOk(list, c, i);
      const node = $('sbov').children[i];
      if (node) {
        node.style.cssText = `left:${c.x / S.COLS * 100}%;top:${c.y / S.ROWS * 100}%;width:${c.w / S.COLS * 100}%;height:${c.h / S.ROWS * 100}%`;
        node.classList.toggle('bad', !ok);
      }
      if (ok && (c.x !== last.x || c.y !== last.y || c.w !== last.w || c.h !== last.h)) {
        last = c; list[i] = c; wstore(sbPage, list); preview();
      }
    };
    const up = () => {
      removeEventListener('pointermove', move); removeEventListener('pointerup', up);
      sbDrag = null; draw();
    };
    addEventListener('pointermove', move); addEventListener('pointerup', up);
  }
  $('sbov').addEventListener('pointerdown', (e) => { if (e.target === $('sbov') && sbSel !== -1) { sbSel = -1; draw(); } });
  addEventListener('keydown', (e) => {
    if ((e.key === 'Delete' || e.key === 'Backspace') && sbSel >= 0 && sbOk() && !busy &&
        !['INPUT', 'SELECT', 'TEXTAREA'].includes(document.activeElement.tagName) && document.activeElement !== $('ktBox')) {
      e.preventDefault(); delWidget();
    }
  });
  function delWidget() { const l = wlist(sbPage); l.splice(sbSel, 1); wstore(sbPage, l); sbSel = -1; draw(); }

  // inspector for the selected widget
  function setW(fn) { const l = wlist(sbPage); fn(l[sbSel]); wstore(sbPage, l); draw(); }
  const hexOf = (slot) => '#' + Array.from(lay().subarray(S.OFF.colors + slot * 3, S.OFF.colors + slot * 3 + 3), (v) => v.toString(16).padStart(2, '0')).join('');
  const slotSel = (id, v) => `<select id="${id}">${SLOTS.map((n, i) => `<option value="${i}"${i === v ? ' selected' : ''}>${n}</option>`).join('')}</select><span class="sw2" style="background:${hexOf(v)}"></span>`;
  function inspector() {
    const box = $('sbinsp');
    const l = sbOk() ? wlist(sbPage) : [];
    if (!sbOk() || sbSel < 0 || sbSel >= l.length) {
      if (sbSel >= l.length) sbSel = -1;
      // same two rows as with a widget selected, so the card below never moves
      box.innerHTML = `<div class="row"><b class="mut">No widget selected</b><span class="sp"></span>
        <button type="button" disabled>To back</button><button type="button" disabled>To front</button><button type="button" class="d" disabled>Delete</button></div>
        <div class="row opts mut">${sbOk() ? 'Click a widget on the screen to change it, or add one from the strip above.' : (work && info ? 'The screen builder needs firmware v0.7 or later on the keyboard.' : 'Connect to design the screen (or open the demo).')}</div>`;
      return;
    }
    const w = l[sbSel], m = WMETA[w.type], fam = (w.color >> 4) & 7, slot = w.color & 7;
    let h = `<div class="row"><b>${K.esc(m.name)}</b><span class="mut">${w.w} × ${w.h} cells</span><span class="sp"></span>
      <button type="button" id="sbback" title="Draw it first (behind the others)">To back</button><button type="button" id="sbfront" title="Draw it last (on top)">To front</button>
      <button type="button" id="sbrm" class="d">Delete</button></div><div class="row opts">`;
    // lock lights, word dates and custom text are letters: digit-only families (no text fonts) would change nothing.
    // The all-digit dates (27.11.2026, 2026-11-27) are drawn in those families' own digits.
    const textOnly = [WT.LOCKS, WT.TEXT, WT.LINK, WT.OS, WT.BATT, WT.SIG].includes(w.type) || (w.type === WT.DATE && w.opt < 3);
    const fonts = FONTS.map((n, i) => [n, i]).filter(([, i]) => i === fam || !textOnly || M87F.families[i].text.length);
    if (![WT.PANEL, WT.LINE, WT.GRAPH].includes(w.type)) h += `<label>Font <select id="sbfont">${fonts.map(([n, i]) => `<option value="${i}"${i === fam ? ' selected' : ''}>${n}</option>`).join('')}</select></label>`;
    h += `<label>Colour ${slotSel('sbslot', slot)}</label>`;
    if (w.type === WT.CLOCK) h += `<label><input type="checkbox" id="sb12"${w.opt & 1 ? ' checked' : ''}> 12-hour</label>
      <label><input type="checkbox" id="sbsec"${w.opt & 2 ? ' checked' : ''}> Seconds</label><label>Colon ${slotSel('sbcolon', w.arg)}</label>`;
    if (w.type === WT.DATE) h += `<label>Format <select id="sbdate">${DATEF.map((n, i) => `<option value="${i}"${i === w.opt ? ' selected' : ''}>${n}</option>`).join('')}</select></label>`;
    if (w.type === WT.RING) h += `<label><input type="checkbox" id="sbnum"${w.opt & 1 ? ' checked' : ''}> Number inside</label>`;
    if (w.type === WT.LINK) h += `<label><input type="checkbox" id="sbstate"${w.opt & 1 ? ' checked' : ''}> State (ON / PAIRING / WAITING)</label>`;
    if (w.type === WT.BATT) h += `<label><input type="checkbox" id="sbstate"${w.opt & 1 ? ' checked' : ''}> Percentage</label>`;
    if (w.type === WT.SIG) h += `<label><input type="checkbox" id="sbstate"${w.opt & 1 ? ' checked' : ''}> dBm</label>`;
    if (w.type === WT.LOCKS) h += ['Caps', 'Num', 'Scroll'].map((n, i) => `<label><input type="checkbox" data-lock="${i}"${(w.opt >> i) & 1 ? ' checked' : ''}> ${n}</label>`).join('');
    if (w.type === WT.TEXT) {
      const t = textOf(w.arg);
      h += `<label>Text <select id="sbslotT">${[0, 1, 2, 3].map((i) => `<option value="${i}"${i === w.arg ? ' selected' : ''}>${i + 1}</option>`).join('')}</select>
        <input type="text" id="sbtext" maxlength="16" value="${K.esc(t)}" placeholder="A-Z 0-9 . , - / : %"></label>
        <span class="seg" id="sbalign">${['Left', 'Centre', 'Right'].map((n, i) => `<button type="button" data-v="${i}" class="${i === w.opt ? 'on' : ''}">${n}</button>`).join('')}</span>`;
    }
    box.innerHTML = h + '</div>';
    const on = (id, ev, fn) => { const e = $(id); if (e) e.addEventListener(ev, fn); };
    on('sbrm', 'click', delWidget);
    on('sbback', 'click', () => { const l2 = wlist(sbPage); const [x] = l2.splice(sbSel, 1); l2.unshift(x); sbSel = 0; wstore(sbPage, l2); draw(); });
    on('sbfront', 'click', () => { const l2 = wlist(sbPage); const [x] = l2.splice(sbSel, 1); l2.push(x); sbSel = l2.length - 1; wstore(sbPage, l2); draw(); });
    on('sbfont', 'change', (e) => setW((x) => { x.color = (x.color & 7) | (+e.target.value << 4); }));
    on('sbslot', 'change', (e) => setW((x) => { x.color = (x.color & 0x70) | +e.target.value; }));   // keep the font (bits 4-6)
    on('sb12', 'change', (e) => setW((x) => { x.opt = (x.opt & ~1) | (e.target.checked ? 1 : 0); }));
    on('sbstate', 'change', (e) => setW((x) => { x.opt = e.target.checked ? 1 : 0; }));
    on('sbsec', 'change', (e) => setW((x) => { x.opt = (x.opt & ~2) | (e.target.checked ? 2 : 0); }));
    on('sbcolon', 'change', (e) => setW((x) => { x.arg = +e.target.value; }));
    on('sbdate', 'change', (e) => setW((x) => { x.opt = +e.target.value; }));
    on('sbnum', 'change', (e) => setW((x) => { x.opt = e.target.checked ? 1 : 0; }));
    box.querySelectorAll('[data-lock]').forEach((c) => c.addEventListener('change', () => {
      const v = [...box.querySelectorAll('[data-lock]')].reduce((a, cb, i) => a | (cb.checked ? 1 << i : 0), 0);
      if (!v) { c.checked = true; return sbSay('Keep at least one lock light.', 'warn'); }
      setW((x) => { x.opt = v; });
    }));
    on('sbslotT', 'change', (e) => setW((x) => { x.arg = +e.target.value; }));
    on('sbtext', 'input', (e) => {
      const t = e.target.value.toUpperCase().split('').filter(S.textCharOk).join('').slice(0, S.TEXTLEN);
      if (t !== e.target.value) { const p = e.target.selectionStart; e.target.value = t; e.target.setSelectionRange(p, p); }
      const slotT = wlist(sbPage)[sbSel].arg, s = lay(), o = S.OFF.text + slotT * S.TEXTLEN;
      s.fill(0, o, o + S.TEXTLEN);
      for (let i = 0; i < t.length; i++) s[o + i] = t.charCodeAt(i);
      preview(); drawState();
    });
    on('sbalign', 'click', (e) => { const b = e.target.closest('button'); if (b) setW((x) => { x.opt = +b.dataset.v; }); });
  }
  const textOf = (t) => { let o = ''; const s = lay(); for (let i = 0; i < S.TEXTLEN; i++) { const c = s[S.OFF.text + t * S.TEXTLEN + i]; if (!c) break; o += String.fromCharCode(c); } return o; };

  // theme: presets and the 8 colours
  for (const name of Object.keys(PRESETS)) {
    const b = document.createElement('button'); b.type = 'button'; b.textContent = name;
    b.onclick = () => { if (!sbOk() || busy) return; PRESETS[name].forEach((h, i) => setColor(i, h)); draw(); };
    $('sbpre').appendChild(b);
  }
  SLOTS.forEach((n, i) => {
    const l = document.createElement('label');
    l.innerHTML = `<input type="color" data-slot="${i}"> ${n}`;
    l.querySelector('input').addEventListener('input', (e) => { if (!sbOk() || busy) return; setColor(i, e.target.value.slice(1)); preview(); drawState(); inspectorSwatches(); });
    $('sbcols').appendChild(l);
  });
  function setColor(i, hex) { lay().set([0, 2, 4].map((k) => parseInt(hex.slice(k, k + 2), 16)), S.OFF.colors + i * 3); }
  function inspectorSwatches() { document.querySelectorAll('#sbinsp select').forEach((s) => { const sw = s.nextElementSibling; if (sw && sw.classList.contains('sw2')) sw.style.background = hexOf(+s.value); }); }

  // pages
  $('sbpages').onclick = (e) => { const b = e.target.closest('button'); if (!b) return; sbPage = +b.dataset.v; sbSel = -1; draw(); };
  $('sbadd').onclick = () => {
    if (!sbOk() || busy || lay()[1] >= S.PAGES) return;
    const n = lay()[1];
    lay()[1] = n + 1;
    wstore(n, PAGE_TEMPLATE.map(([type, x, y, w, h, opt, color, arg]) => ({ type, x, y, w, h, opt, color, arg })));
    sbPage = n; sbSel = -1; draw();
  };
  $('sbdel').onclick = () => {
    const n = sbOk() ? lay()[1] : 0;
    if (n <= 1 || busy || !confirm(`Delete page ${sbPage + 1} and its widgets?`)) return;
    for (let p = sbPage; p < n - 1; p++) wstore(p, wlist(p + 1));
    wstore(n - 1, []);
    lay()[1] = n - 1;
    if (work[PG_OFF] < 4 && work[PG_OFF] >= n - 1) work[PG_OFF] = 0;
    sbPage = Math.min(sbPage, n - 2); sbSel = -1; draw();
  };
  $('sbdefault').onclick = () => {
    if (!sbOk() || busy) return;
    const d = S.defaults();
    wstore(sbPage, []);
    lay().set(d.subarray(S.OFF.w, S.OFF.w + 96), S.OFF.w + sbPage * 96);
    // older firmware rejects layouts with widgets it doesn't know: leave those out
    wstore(sbPage, wlist(sbPage).filter((x) => !(x.type === WT.BATT && !p14()) && !(x.type === WT.SIG && !p17()) && !([WT.LINK, WT.OS].includes(x.type) && !p13())));
    sbSel = -1; draw();
  };
  const echo = () => { const m = $('msg'); sbSay(m.textContent, m.classList.contains('bad') ? 'bad' : m.classList.contains('ok') ? 'ok' : ''); };
  $('sbsave').onclick = async () => { if (await saveSec(['builder', 'screen'])) { sbShown = false; sbBase = null; } echo(); draw(); };
  $('sbshow').onclick = async () => { if (!sbOk() || busy) return; const base = sbShown ? sbBase : saved.slice(); work[PG_OFF] = sbPage;
    const buf = saved.slice(); buf.set(work.subarray(512, 1024), 512); buf[PG_OFF] = work[PG_OFF];
    if (await apply(false, buf)) { sbShown = true; sbBase = base; saved = buf; } echo(); draw(); };
  // Cancel: the screen layout back to the saved one; if a Show put an unsaved layout on the keyboard, the saved
  // settings go back on it too (other unsaved edits on the page stay on the page)
  $('sbcancel').onclick = async () => {
    if (!sbOk() || busy || !saved) return;
    const base = sbShown && sbBase ? sbBase : saved;
    work.set(base.subarray(512, 1024), 512);
    sbPage = Math.min(sbPage, Math.max(0, lay()[1] - 1)); sbSel = -1;
    if (sbShown) {
      work[PG_OFF] = base[PG_OFF];
      const buf = saved.slice(); buf.set(base.subarray(512, 1024), 512); buf[PG_OFF] = base[PG_OFF];
      if (dev && await apply(false, buf)) { sbShown = false; sbBase = null; saved = buf; say('Screen changes undone; the keyboard shows the saved screen again.', 'ok'); }
    } else say('Screen changes undone.', 'ok');
    echo(); draw();
  };

  // the keyboard's clock (0x26 / 0x27)
  $('sbauto').checked = K.store.get('clockAuto', true);
  $('sbauto').onchange = () => K.store.set('clockAuto', $('sbauto').checked);
  async function clockGet() {
    if (!dev || !info || info.proto < 4 || !info.mode) { kbClock = null; return; }
    try {
      const r = await dev.cmd(0x26);
      kbClock = r[0] === 0 ? { t: Date.UTC(2000 + r[7], r[6] - 1, r[4], r[3], r[2], r[1]), wday: r[5], at: Date.now() } : { status: r[0] };
    } catch (e) { kbClock = null; }
  }
  async function clockSet() {
    if (!dev || !info || info.proto < 4 || !info.mode) return;
    const d = new Date(), d2 = new Date(d.getTime() + (1000 - d.getMilliseconds()));   // the next full second
    await new Promise((r) => setTimeout(r, d2 - d));
    const r = await dev.cmd(0x27, [d2.getSeconds(), d2.getMinutes(), d2.getHours(), d2.getDate(), d2.getDay(), d2.getMonth() + 1, d2.getFullYear() % 100]);
    if (r[0] !== 0) throw new Error(r[0] === 1 ? 'the clock chip does not answer' : 'status ' + r[0]);
    await clockGet();
  }
  $('sbset').onclick = async () => {
    try { await clockSet(); sbSay('Keyboard clock set to this computer\'s time.', 'ok'); } catch (e) { sbSay('Could not set the clock: ' + e.message + '.', 'bad'); }
    drawClock();
  };
  // the keyboard's live status (0x2D, protocol 15): host LEDs, connection, battery, WPM for the preview
  let stAsking = false;
  async function statusGet() {
    if (!dev || !info || info.proto < 15 || !info.mode || busy || stAsking) { if (!dev) kbLive = null; return; }
    stAsking = true;
    try {
      const r = await dev.cmd(0x2D);
      kbLive = r[0] === 0 ? { leds: r[1], link: r[2], link_st: r[3], mac: r[4], bat: r[5], wpm: r[6] | (r[7] << 8), keys_today: u32(r, 8), rssi: r.length > 12 ? (r[12] << 24) >> 24 : 0 } : null;
    } catch (e) { kbLive = null; }
    stAsking = false;
  }
  function kbNow() {   // the keyboard's time as a model, ticking locally between reads
    if (!kbClock || kbClock.t == null) return null;
    const d = new Date(kbClock.t + (Date.now() - kbClock.at));
    return { time_ok: 1, hour: d.getUTCHours(), min: d.getUTCMinutes(), sec: d.getUTCSeconds(), wday: d.getUTCDay(), day: d.getUTCDate(), month: d.getUTCMonth() + 1, year: d.getUTCFullYear() % 100 };
  }
  function drawClock() {
    const k = kbNow();
    $('sbtime').textContent = k ? `${String(k.hour).padStart(2, '0')}:${String(k.min).padStart(2, '0')}:${String(k.sec).padStart(2, '0')}  ${['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'][k.wday]} ${k.day}.${k.month}.20${String(k.year).padStart(2, '0')}`
      : kbClock && kbClock.status === 2 ? 'not set' : kbClock && kbClock.status === 1 ? 'no clock chip answers' : '—';
    const on = !!dev && !!info && info.proto >= 4 && info.mode && !busy;
    $('sbset').disabled = !on;
  }

  // preview: the keyboard's renderer on demo data (the keyboard's clock if known, else this computer's)
  const HISTDEMO = [0, 0, 12, 30, 45, 52, 61, 40, 0, 0, 22, 48, 66, 71, 58, 63, 70, 55, 41, 0, 0, 35, 62, 68, 74, 60, 52, 66, 70, 62];
  function previewModel() {
    const k = kbNow();
    const d = new Date();
    const t = k || { time_ok: 1, hour: d.getHours(), min: d.getMinutes(), sec: d.getSeconds(), wday: d.getDay(), day: d.getDate(), month: d.getMonth() + 1, year: d.getFullYear() % 100 };
    const demo = { leds: 0x02, wpm: 62, keys_today: 12345, link: 1, link_st: 3, bat: 72, rssi: -62 };
    // connected (protocol 15): the keyboard's own lights, connection, battery and WPM; the OS chip follows the Mac
    // setting being edited. Otherwise demo values (Bluetooth host 1 connected, Caps on).
    return { ...t, ...(kbLive || demo), hist: HISTDEMO, blink: 0, mac: !work ? 0 : (work[KF_OFF] & 2) ? 1 : (work[KF_OFF] & 4) ? 2 : 0 };   // bit1: the Win key lock
  }
  const ctx = $('sbc').getContext('2d'), img = ctx.createImageData(240, 135);
  function preview() {
    if (!sbOk()) { ctx.fillStyle = '#000'; ctx.fillRect(0, 0, 240, 135); return; }
    const f = S.render(previewModel(), lay(), sbPage), p = img.data;
    for (let i = 0; i < f.length; i++) {
      const v = f[i];
      p[i * 4] = ((v >> 11) * 255 / 31) | 0; p[i * 4 + 1] = (((v >> 5) & 63) * 255 / 63) | 0; p[i * 4 + 2] = ((v & 31) * 255 / 31) | 0; p[i * 4 + 3] = 255;
    }
    ctx.putImageData(img, 0, 0);
  }
  function drawBuilder() {
    const ok = sbOk();
    const n = ok ? lay()[1] : 0;
    if (sbPage >= Math.max(1, n)) sbPage = 0;
    $('sbpages').innerHTML = ok ? Array.from({ length: n }, (_, i) => `<button type="button" data-v="${i}" class="${i === sbPage ? 'on' : ''}">Page ${i + 1}</button>`).join('') : '';
    $('sbadd').disabled = !ok || busy || n >= S.PAGES;
    $('sbdel').disabled = !ok || busy || n <= 1;
    $('sbdefault').disabled = !ok || busy;
    $('sbshow').disabled = !ok || busy || !dev;
    $('sbcancel').disabled = !ok || busy || !(sbDirty() || sbShown);
    $('sbsave').disabled = !work || !dev || busy || !(sbDirty() || sbShown || secDirty('screen'));
    $('sbstrip').querySelectorAll('button').forEach((b) => { b.disabled = !ok || busy; });
    $('sbpre').querySelectorAll('button').forEach((b) => { b.disabled = !ok || busy; });
    document.querySelectorAll('#sbcols input').forEach((c) => { c.disabled = !ok || busy; if (ok) c.value = hexOf(+c.dataset.slot); });
    $('sbov').classList.toggle('nogrid', !ok);
    if (!sbDrag) { overlay(); inspector(); }
    preview(); drawClock();
    if (!sbTimer) sbTimer = setInterval(async () => { if (!document.hidden) { await statusGet(); preview(); drawClock(); } }, 1000);
  }

  // the installer against the Python flasher (firmware/host/check_ota_js.py writes ota_cases.json next to the page)
  window.M87otaCheck = async () => {
    const cases = await (await fetch('ota_cases.json')).json(), failed = [];
    for (const c of cases) {
      const img = Uint8Array.from(atob(c.img), (x) => x.charCodeAt(0)), r = M87OTA.selfTest(img);
      if (r.n !== c.n || r.crc !== c.crc) failed.push({ name: c.name, what: 'reports', n: r.n, want: c.n });
      if ((r.problems.length === 0) !== c.ok) failed.push({ name: c.name, what: 'checks', problems: r.problems });
      if (r.imageCrc !== c.imageCrc) failed.push({ name: c.name, what: 'image CRC' });
    }
    return { cases: cases.length, failed };
  };
  // parity check against the C renderer (firmware/host/check_parity.py writes parity.json next to the page)
  window.M87parity = async () => {
    const cases = await (await fetch('parity.json')).json(), failed = [];
    cases.forEach((c, n) => {
      const s = Uint8Array.from(atob(c.screen), (ch) => ch.charCodeAt(0)), want = Uint8Array.from(atob(c.frame), (ch) => ch.charCodeAt(0));
      const got = S.render(c.model, s, c.page);
      let bad = 0, first = -1;
      for (let i = 0; i < got.length; i++) if (got[i] !== ((want[2 * i] << 8) | want[2 * i + 1])) { bad++; if (first < 0) first = i; }
      if (bad) failed.push({ n, bad, first: first < 0 ? null : [first % 240, (first / 240) | 0] });
      if (S.check(s) >= 0) failed.push({ n, check: S.check(s) });   // the C check accepted every case
    });
    return { cases: cases.length, failed };
  };

  // scene check against the C converter (firmware/host/test_rgb_scene.py --vectors writes scene_vectors.json):
  // the built-ins as scenes byte for byte, and every scene's JSON compiling back to the same bytes
  window.M87scene = { compile: compileScene, decompile: decompileScene };   // for tools and the console
  window.M87sceneCheck = async () => {
    const hex = (h) => Uint8Array.from(h.match(/../g), (x) => parseInt(x, 16)), failed = [];
    const cases = await (await fetch('scene_vectors.json')).json();
    cases.forEach((c, n) => {
      const want = hex(c.scene), got = builtinScene(hex(c.r), hex(c.r2));
      if (!same(got, want)) failed.push({ n, what: 'builtin', at: got.findIndex((v, i) => v !== want[i]) });
      const back = compileScene(JSON.stringify(decompileScene(want)));
      if (!same(back, want)) failed.push({ n, what: 'json', at: back.findIndex((v, i) => v !== want[i]), json: decompileScene(want) });
    });
    for (let b = 0; b < 256; b++) {                       // every byte value through the JSON numbers
      const sc = new Uint8Array(SCENE_N); sc.set(enc.encode('T')); sc[15] = 1; sc[16] = 1;
      sc.set([b % 9, b, 255 - b, b, b % 5, b, (b * 7) & 255, (b * 13) & 255, b, Math.max(8, b), b, b & 0x7F, b], 16 + 13);
      const back = compileScene(JSON.stringify(decompileScene(sc)));
      if (!same(back, sc)) failed.push({ b, what: 'bytes', at: back.findIndex((v, i) => v !== sc[i]) });
    }
    SCENE_LIBRARY.forEach((sc) => {                      // every scene file of the repo: valid, and its JSON as written
      try { const b = compileScene(sc), back = compileScene(JSON.stringify(decompileScene(b)));
        if (!same(b, back)) failed.push({ what: 'library', name: sc.name }); } catch (e) { failed.push({ what: 'library', name: sc.name, e: e.message }); }
    });
    return { cases: cases.length, failed: failed.slice(0, 10), nfailed: failed.length };
  };

  // ------------------------------------------------------------------ buttons
  $('apply').onclick = () => saveSec(['keys']);
  $('reset').onclick = resetAll;
  $('undo').onclick = () => { if (saved) { cancelSec(['keys']); say('Key changes undone.'); draw(); } };
  $('saveall').onclick = () => saveSec(Object.keys(SEC));
  // the keyboard (USB / Bluetooth: report 5 on usage page 0xFFEF). Never the 2.4 GHz dongle: its VIA tunnel doesn't
  // accept our firmware's replies and then types stray keys (docs/DONGLE_PROTOCOL.md, 2026-12-18), so it's parked.
  const VIA_TEST = new URLSearchParams(location.search).has('via');
  const HID_FILTERS = [{ vendorId: 0x320F, productId: 0x5055, usagePage: 0xFFEF },
    ...(VIA_TEST ? [{ vendorId: 0x320F, productId: 0x5055, usagePage: 0xFF60 }] : [])];
  const isVia = (d) => VIA_TEST && d.vendorId === 0x320F && d.productId === 0x5055 && d.collections.some((c) => c.usagePage === 0xFF60);
  $('conn').onclick = async () => {
    if (fwRun) return;
    if (dev) { manualOff = true; return disconnect('Disconnected. Auto-connect waits for the next plug-in or page load.'); }
    if (fwStock) { fwStock.close(); fwStock = null; }
    if (DEMO) return connect((fwPending != null && fwFind.demo) || new DemoDev());
    if (!navigator.hid) return noHid();
    let ds;
    try { ds = await navigator.hid.requestDevice({ filters: HID_FILTERS }); }
    catch (e) { return e.name === 'SecurityError' ? noHid(true) : say('No keyboard chosen.'); }
    const d = ds.find((x) => x.collections.some((c) => c.usagePage === 0xFFEF)) || ds.find(isVia);
    if (!d) return say('No keyboard chosen.');
    try { if (!d.opened) await d.open(); } catch (e) { return openHelp(d, e); }
    $('openhelp').hidden = true;
    connect(isVia(d) ? new ViaDev(d) : new HidDev(d));
  };
  // The browser listed the keyboard but the system wouldn't open it: say why, for this system. ChromeOS refuses a USB
  // interface that also carries keyboard or mouse input (the original firmware's; Bluetooth's); Linux keeps /dev/hidraw*
  // to root until a udev rule says otherwise.
  const UDEV = 'printf \'%s\\n\' \'KERNEL=="hidraw*", ATTRS{idVendor}=="320f", ATTRS{idProduct}=="5055", TAG+="uaccess"\' '
    + '\'KERNEL=="hidraw*", KERNELS=="0005:320F:5055.*", TAG+="uaccess"\' | sudo tee /etc/udev/rules.d/70-m87.rules '
    + '&& sudo udevadm control --reload-rules && sudo udevadm trigger';
  function openHelp(d, e) {
    const ua = navigator.userAgent, cros = /\bCrOS\b/.test(ua), linux = !cros && /Linux/.test(ua) && !/Android/.test(ua);
    const ours = (d.productName || '').startsWith('M87 safe shell');
    $('openhelpP').textContent = cros
      ? (ours ? 'ChromeOS didn\u2019t let the page open the keyboard. Unplug it, plug it back in by cable (switch on USB) and connect again. On a school or work Chromebook, an administrator may have blocked it.'
        : 'ChromeOS blocks web pages from the original firmware\u2019s update channel, because it shares a USB connection with the keys. Install the M87 firmware once from a Windows PC, a Mac or Linux; after that this page should work here over the cable. (Over Bluetooth, ChromeOS probably blocks it too.)')
      : linux ? 'Linux usually keeps web pages away from keyboards until you allow it. Run this once in a terminal, then unplug the keyboard, plug it back in and connect again. It lets programs you run talk to this keyboard directly, which includes reading its keys.'
      : 'Another tab or program is probably using it: close other tabs with this page, and the maker\u2019s tools. Then unplug the keyboard, plug it back in and connect again.';
    $('openhelpCmd').hidden = !linux; $('openhelpCode').textContent = UDEV;
    $('openhelpE').textContent = 'The browser said: ' + e.message;
    $('openhelp').hidden = false; $('openhelp').scrollIntoView({ block: 'nearest' });
    say('The keyboard couldn\u2019t be opened: see the top of the page.', 'bad');
  }
  $('openhelpCopy').onclick = async () => {
    try { await navigator.clipboard.writeText(UDEV); $('openhelpCopy').textContent = 'Copied'; setTimeout(() => { $('openhelpCopy').textContent = 'Copy'; }, 2000); }
    catch (e) { getSelection().selectAllChildren($('openhelpCode')); }
  };
  $('exp').onclick = () => {
    if (!work) return;
    const km = [0, 1].map((l) => Array.from({ length: 120 }, (_, i) => code(work, l, i)));
    saveM87('m87-settings-' + K.fileStamp(), 'settings', 'M87 settings', {
      base: km[0], fn: km[1], knob_presses: work[P_OFF], knob_reverse: work[R_OFF],
      screen_page: work[PG_OFF], screen_flags: work[FL_OFF], screen_delay_ms: u16(work, DL_OFF), kb_flags: work[KF_OFF],
      ...(work.length >= 1024 ? { screen_layout: b64(work.subarray(512, 1024)) } : {}),
      ...(rgbOk() ? { lighting: { rgb: b64(work.subarray(RGB_OFF, RGB_OFF + 25)), ...(work.length >= 1088 ? { rgb2: b64(work.subarray(R2, R2 + 64)) } : {}) } } : {}) });
  };
  $('imp').onclick = () => $('impf').click();
  $('impf').onchange = () => { const f = $('impf').files[0]; $('impf').value = ''; if (f && work) importM87(f, say); };
  // a settings backup (m87 kind "settings", or an m87-settings v1 file) into the page: nothing is sent until Save
  function loadSettings(j, fname) {
    {
      const b = work.slice();
      for (const [l, arr] of [[0, j.base], [1, j.fn]]) {
        if (!Array.isArray(arr) || arr.length !== 120) throw new Error('keymap must have 120 entries');
        arr.forEach((c, i) => { if (!Number.isInteger(c) || !known(c)) throw new Error(`unknown code ${c} at key ${i}`); setCode(b, l, i, c); });
      }
      if (!(j.knob_presses >= 1 && j.knob_presses <= 8) || ![0, 1].includes(j.knob_reverse)) throw new Error('knob settings out of range');
      b[P_OFF] = j.knob_presses; b[R_OFF] = j.knob_reverse;
      if ('screen_page' in j && info && info.proto >= 2) {           // v0.5 files; older files keep the current screen settings
        if ('screen_layout' in j !== info.proto >= 4) j.screen_page = 0;  // page numbers changed in v0.7: start on page 1
        if (!(j.screen_page >= 0 && j.screen_page <= (info.proto >= 4 ? 5 : 2)) || ![0, 1].includes(j.screen_flags) || !delayOk(j.screen_delay_ms)) throw new Error('screen settings out of range');
        b[PG_OFF] = j.screen_page; b[FL_OFF] = j.screen_flags; b[DL_OFF] = j.screen_delay_ms & 255; b[DL_OFF + 1] = j.screen_delay_ms >> 8;
      }
      if ('kb_flags' in j && info && info.proto >= 3) {             // v0.6 files; older files keep the current rollover
        if (!Number.isInteger(j.kb_flags) || j.kb_flags < 0 || j.kb_flags > (info.proto >= 20 ? 7 : info.proto >= 13 ? 3 : 1)) throw new Error('rollover / Mac / Win lock setting out of range');
        b[KF_OFF] = j.kb_flags;
      }
      if ('screen_layout' in j && b.length >= 1024) {                // v0.7 files; older files keep the current layout
        const l = Uint8Array.from(atob(j.screen_layout), (c) => c.charCodeAt(0));
        if (l.length !== 512 || M87S.check(l) >= 0) throw new Error('screen layout not valid');
        b.set(l, 512);
      }
      const lit = j.lighting && rgbOk() ? lightingInto(b, j.lighting) : false;
      work = b; if (lit) rgbEdited();
      say('Loaded ' + fname + '. Press "Save everything" (Backup) or each card\'s Save to send it.' + (lit ? ' The lighting shows on the keyboard already (the RGB card\'s Cancel puts back what it showed).' : '')); draw();
    }
  }
  addEventListener('beforeunload', (e) => { if (dirty() || fwRun) { e.preventDefault(); e.returnValue = ''; } });

  // no WebHID (Firefox, Safari, phones) or blocked by policy: a banner that can't be missed, Connect off
  function noHid(policy) {
    $('nohid').hidden = false;
    document.querySelector('main').style.setProperty('--rows', 4);
    if (policy) { $('nohidT').textContent = 'USB access is blocked in this browser';
      $('nohidP').textContent = "This Chrome / Edge has WebHID turned off (usually a company policy), so the page can't reach the keyboard. Use another computer, or ask IT to allow WebHID for this page."; }
    $('conn').disabled = true; $('auto').disabled = true;
    say('');
  }

  // auto-connect (on by default, remembered): a keyboard this page was allowed before; follows plug / unplug
  $('auto').checked = K.store.get('auto', true);
  $('auto').onchange = () => { K.store.set('auto', $('auto').checked); if ($('auto').checked) tryAuto(); };
  async function tryAuto() {
    if (dev || fwStock || fwRun || manualOff || !$('auto').checked || !navigator.hid) return;
    const all = await navigator.hid.getDevices();
    const kb = all.find((x) => x.vendorId === 0x320F && x.productId === 0x5055 && x.collections.some((c) => c.usagePage === 0xFFEF));
    const d = kb;                                         // never the dongle (parked tunnel)
    if (!d) return;
    try { if (!d.opened) await d.open(); } catch (e) { return; }
    $('openhelp').hidden = true;
    connect(new HidDev(d));
  }
  if (DEMO) { $('name').textContent = 'M87 keyboard (demo)'; $('auto').disabled = true; }
  else if (navigator.hid) {
    navigator.hid.addEventListener('connect', () => { manualOff = false; setTimeout(tryAuto, 300); });
    navigator.hid.addEventListener('disconnect', (e) => {
      if (fwStock && fwStock.d === e.device && !fwRun) { fwStock = null; say('Keyboard unplugged.'); draw(); }
      if (dev && dev.d === e.device) disconnect('Keyboard unplugged.');
    });
    tryAuto();
  } else noHid();
  draw();
})();
