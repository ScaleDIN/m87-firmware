/* ota.js - the firmware installer's protocol: a copy of flasher/m87flash.py (image checks, the vendor tool's OTA
   reports, the reply parser and its flow control) for the settings page. Keep it in step with the Python flasher:
   firmware/host/check_ota_js.py compares the two through the browser (M87OTA.selfTest).

   The keyboard has no separate bootloader: the updater lives in the running firmware, which writes the new image
   into the bank it is NOT running from and only flags it bootable after the last block checks out (RECOVERY.md).
   So this only ever sends an image that keeps that updater: the original firmware, or ours with the OTA interface
   descriptor and the M87-OTA-SAFE-v1 marker. */
const M87OTA = (() => {
  const REPORT_ID = 5, OUT_LEN = 63;                 // 63 data bytes after the report id (64 with it)
  const CMD_ID = 0x01, CMD_OTA = 0x02, OTA_START = 0x01, OTA_END = 0x02;
  const IMAGE_MAGIC_OFF = 0x20, IMAGE_SIZE_OFF = 0x18, MAX_IMAGE = 0x40000, BLOCK = 16, PER_REPORT = 3;
  const STOCK_CRC = 0xE8EEF457;                      // the original firmware v1.0.0.7 (the only one checked)
  const SELFTEST_FAILED = 0x80000000;                // our firmware: its boot-time flash-write self-test failed
  const OTA_DESC = [0x06, 0xEF, 0xFF, 0x09, 0x00, 0xA1, 0x01, 0x85, 0x05];
  const MARKER = Array.from('M87-OTA-SAFE-v1', (c) => c.charCodeAt(0));

  const T = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
  // Telink B91 image CRC: CRC-32 init 0xFFFFFFFF, reflected, no final XOR
  function telinkCrc(b) { let c = 0xFFFFFFFF; for (let i = 0; i < b.length; i++) c = T[(c ^ b[i]) & 255] ^ (c >>> 8); return c >>> 0; }
  function crc16(b) {                                // CRC-16/MODBUS
    let c = 0xFFFF;
    for (let i = 0; i < b.length; i++) { c ^= b[i]; for (let k = 0; k < 8; k++) c = c & 1 ? (c >>> 1) ^ 0xA001 : c >>> 1; }
    return c;
  }
  const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
  function has(b, sig) {
    outer: for (let i = 0; i + sig.length <= b.length; i++) { for (let k = 0; k < sig.length; k++) if (b[i + k] !== sig[k]) continue outer; return true; }
    return false;
  }

  // what m87flash.py's inspect_image + recovery_problems say about an image: [] = fine to send
  function problems(img) {
    if (img.length < 0x40) return ['too small to be a firmware image'];
    const p = [], size = u32(img, IMAGE_SIZE_OFF), n = size >= 8 ? Math.min(size, img.length) : img.length;
    const stored = u32(img, n - 4), calc = telinkCrc(img.subarray(0, n - 4));
    if (!(img[0x20] === 0x4B && img[0x21] === 0x4E && img[0x22] === 0x4C && img[0x23] === 0x54)) p.push("missing 'KNLT' magic at 0x20");
    if (size !== img.length) p.push('size field differs from the file size');
    if (size > MAX_IMAGE) p.push('larger than one firmware bank');
    if (stored === 0 || stored === 0xFFFFFFFF) p.push('no CRC trailer');
    if (stored !== calc) p.push('CRC trailer is wrong (damaged image)');
    if ((size - 4) % BLOCK) p.push('size-4 is not a multiple of 16 (the updater rejects it)');
    if (!has(img, OTA_DESC)) p.push('no updater interface in the image (it could not be updated again)');
    if (!has(img, MARKER)) p.push('no M87-OTA-SAFE-v1 marker (the image does not declare a bank-safe updater)');
    return p;
  }
  const imageCrc = (img) => u32(img, img.length - 4);

  // one report's data (after the report id), padded with 0xFF like the vendor tool
  function rep(payload) { const r = new Uint8Array(OUT_LEN).fill(0xFF); r.set(payload); return r; }
  // every host->device report of one update, in order (the same bytes as m87flash.py build_ota_reports)
  function reports(img) {
    const out = [rep([CMD_OTA, 2, 0, OTA_START, 0xFF])];
    const padded = new Uint8Array(Math.ceil(img.length / BLOCK) * BLOCK).fill(0xFF); padded.set(img);
    const nblocks = padded.length / BLOCK;
    if (nblocks > 0x10000) throw new Error('image too large');
    for (let first = 0; first < nblocks; first += PER_REPORT) {
      const body = [];
      for (let idx = first; idx < Math.min(first + PER_REPORT, nblocks); idx++) {
        const blk = [idx & 255, idx >> 8, ...padded.subarray(idx * BLOCK, (idx + 1) * BLOCK)], c = crc16(blk);
        body.push(...blk, c & 255, c >> 8);
      }
      out.push(rep([CMD_OTA, body.length, 0, ...body]));
    }
    const last = nblocks - 1, neg = (-last) & 0xFFFF;
    out.push(rep([CMD_OTA, 6, 0, OTA_END, 0xFF, last & 255, last >> 8, neg & 255, neg >> 8]));
    return out;
  }
  // an input report's data (after the report id)
  function parse(b) {
    if (b.length >= 11 && b[0] === CMD_ID && b[1] === 8 && b[2] === 0) return { kind: 'version', ver: u32(b, 3), crc: u32(b, 7) };
    if (b.length >= 6 && b[0] === CMD_OTA && b[1] === 3 && b[2] === 0 && b[3] === 6 && b[4] === 0xFF) return { kind: 'result', status: b[5] };
    return { kind: 'other' };
  }

  // The vendor tool's flow control: send a report, then wait for ANY input report before the next one.
  // d: an open HIDDevice on the update interface. Resolves with the device's status byte (0 = success).
  async function run(d, reps, { timeout = 3000, progress } = {}) {
    let waiter = null;
    const onIn = (e) => {
      if (e.reportId !== REPORT_ID || !waiter) return;
      const w = waiter; waiter = null; clearTimeout(w.t);
      w.ok(parse(new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength)));
    };
    const next = (what) => new Promise((ok, fail) => { waiter = { ok, t: setTimeout(() => { waiter = null; fail(new Error(what)); }, timeout) }; });
    d.addEventListener('inputreport', onIn);
    try {
      for (let i = 0; i < reps.length; i++) {
        const got = next(`no answer after report ${i + 1} of ${reps.length}`);
        await d.sendReport(REPORT_ID, reps[i]);
        const r = await got;
        if (progress) progress(i + 1, reps.length);
        if (r.kind === 'result' && (r.status !== 0 || i === reps.length - 1)) return r.status;
      }
      for (;;) {                                     // end report answered, the result may come separately
        const r = await next('no result after the last report');
        if (r.kind === 'result') return r.status;
      }
    } finally { waiter = null; d.removeEventListener('inputreport', onIn); }
  }
  // the running firmware's {ver, crc}, or null
  async function version(d, timeout = 1000) {
    let onIn;
    try {
      return await new Promise((ok, fail) => {
        const t = setTimeout(() => ok(null), timeout);
        onIn = (e) => { if (e.reportId !== REPORT_ID) return;
          const r = parse(new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength));
          if (r.kind === 'version') { clearTimeout(t); ok(r); } };
        d.addEventListener('inputreport', onIn);
        d.sendReport(REPORT_ID, rep([CMD_ID, 0, 0])).catch((e) => { clearTimeout(t); fail(e); });
      });
    } catch (e) { return null; } finally { d.removeEventListener('inputreport', onIn); }
  }

  // for check_ota_js.py: CRC-32 (standard) of all reports of `img` concatenated, and their count
  function selfTest(img) {
    const all = reports(img); let c = 0xFFFFFFFF;
    for (const r of all) for (let i = 0; i < r.length; i++) c = T[(c ^ r[i]) & 255] ^ (c >>> 8);
    return { n: all.length, crc: (c ^ 0xFFFFFFFF) >>> 0, problems: problems(img), imageCrc: imageCrc(img) };
  }
  return { STOCK_CRC, SELFTEST_FAILED, problems, imageCrc, reports, parse, run, version, selfTest, telinkCrc };
})();
