/* Test of the QR generator (websrc/web/qr.js): node tools/qr_test.js <web dir>.
 * The reader below shares nothing with the generator: its tables are the ones of the standard
 * (ISO/IEC 18004, level M), it starts from the drawn SVG and checks every Reed-Solomon block. */
'use strict';
const assert = require('assert'), fs = require('fs'), path = require('path'), vm = require('vm');

/* check bytes per block, then [blocks, data bytes per block] */
const BLOCKS = [[10, [1, 16]], [16, [1, 28]], [26, [1, 44]], [18, [2, 32]], [24, [2, 43]], [16, [4, 27]], [18, [4, 31]],
  [22, [2, 38], [2, 39]], [22, [3, 36], [2, 37]], [26, [4, 43], [1, 44]], [30, [1, 50], [4, 51]], [22, [6, 36], [2, 37]],
  [22, [8, 37], [1, 38]], [24, [4, 40], [5, 41]], [24, [5, 41], [5, 42]]];
const ALIGN = [[], [6, 18], [6, 22], [6, 26], [6, 30], [6, 34], [6, 22, 38], [6, 24, 42], [6, 26, 46], [6, 28, 50], [6, 30, 54], [6, 32, 58], [6, 34, 62], [6, 26, 46, 66], [6, 26, 48, 70]];
const FORMAT_M = ['101010000010010', '101000100100101', '101111001111100', '101101101001011', '100010111111001', '100000011001110', '100111110010111', '100101010100000'];
const VERSION_INFO = [0x07c94, 0x085bc, 0x09a99, 0x0a4d3, 0x0bbf6, 0x0c762, 0x0d847, 0x0e60d, 0x0f928]; /* versions 7-15 */
const CAPACITY = [14, 26, 42, 62, 84, 106, 122, 152, 180, 213, 251, 287, 331, 362, 412]; /* bytes in byte mode */

const EXP = [], LOG = [];
for (let i = 0, x = 1; i < 255; i++) { EXP[i] = x; LOG[x] = i; x <<= 1; if (x & 256) x ^= 0x11d; }
function syndromesZero(word, n) {
  for (let i = 0; i < n; i++) {
    let s = 0;
    for (const c of word) s = (s ? EXP[(LOG[s] + i) % 255] : 0) ^ c;
    if (s) return false;
  }
  return true;
}
const MASK = [(r, c) => (r + c) % 2 === 0, r => r % 2 === 0, (r, c) => c % 3 === 0, (r, c) => (r + c) % 3 === 0,
  (r, c) => (Math.floor(r / 2) + Math.floor(c / 3)) % 2 === 0, (r, c) => (r * c) % 2 + (r * c) % 3 === 0,
  (r, c) => ((r * c) % 2 + (r * c) % 3) % 2 === 0, (r, c) => ((r + c) % 2 + (r * c) % 3) % 2 === 0];

/* the modules drawn: rows of 0/1, without the margin, which must be four modules and empty */
function matrixOf(svg) {
  const box = /viewBox="0 0 (\d+) (\d+)"/.exec(svg);
  assert(box && box[1] === box[2], 'square viewBox');
  const full = +box[1], size = full - 8;
  assert(svg.includes('<rect width="' + full + '" height="' + full + '" fill="#fff"/>'), 'white ground under the whole symbol');
  const d = /<path fill="#000" d="([^"]*)"\/>/.exec(svg);
  assert(d, 'black modules');
  const m = Array.from({length: size}, () => new Array(size).fill(0));
  const rest = d[1].replace(/M(\d+) (\d+)h(\d+)v1h-(\d+)z/g, (all, x, y, w, back) => {
    assert.strictEqual(w, back);
    for (let i = 0; i < +w; i++) {
      const r = +y - 4, c = +x - 4 + i;
      assert(r >= 0 && r < size && c >= 0 && c < size, 'nothing in the margin');
      m[r][c] = 1;
    }
    return '';
  });
  assert.strictEqual(rest, '');
  return m;
}
/* {version, mask, text} of a drawn symbol; throws on anything a phone would not accept */
function decode(svg) {
  const m = matrixOf(svg), size = m.length, version = (size - 17) / 4;
  assert(Number.isInteger(version) && version >= 1 && version <= 15, 'size of a version: ' + size);
  const fixed = Array.from({length: size}, () => new Array(size).fill(false));
  const area = (r0, c0, h, w) => { for (let r = r0; r < r0 + h; r++) for (let c = c0; c < c0 + w; c++) fixed[r][c] = true; };
  area(0, 0, 9, 9); area(0, size - 8, 9, 8); area(size - 8, 0, 8, 9); area(6, 0, 1, size); area(0, 6, size, 1);
  for (const [r0, c0] of [[0, 0], [0, size - 7], [size - 7, 0]])
    for (let r = 0; r < 7; r++) for (let c = 0; c < 7; c++) {
      const ring = Math.max(Math.abs(r - 3), Math.abs(c - 3));
      assert.strictEqual(m[r0 + r][c0 + c], ring === 2 ? 0 : 1, 'finder pattern');
    }
  for (let i = 0; i < 8; i++) assert(!m[7][i] && !m[i][7] && !m[7][size - 1 - i] && !m[i][size - 8] && !m[size - 8][i] && !m[size - 1 - i][7], 'separators');
  for (let i = 8; i < size - 8; i++) assert(m[6][i] === (i % 2 ? 0 : 1) && m[i][6] === (i % 2 ? 0 : 1), 'timing pattern');
  const at = ALIGN[version - 1];
  for (const r of at) for (const c of at) {
    if ((r === 6 && (c === 6 || c === at[at.length - 1])) || (c === 6 && r === at[at.length - 1])) continue;
    area(r - 2, c - 2, 5, 5);
    for (let y = -2; y <= 2; y++) for (let x = -2; x <= 2; x++) assert.strictEqual(m[r + y][c + x], Math.max(Math.abs(x), Math.abs(y)) === 1 ? 0 : 1, 'alignment pattern');
  }
  if (version >= 7) {
    area(0, size - 11, 6, 3); area(size - 11, 0, 3, 6);
    let a = 0, b = 0;
    for (let i = 17; i >= 0; i--) {
      a = a * 2 + m[Math.floor(i / 3)][size - 11 + i % 3];
      b = b * 2 + m[size - 11 + i % 3][Math.floor(i / 3)];
    }
    assert(a === VERSION_INFO[version - 7] && b === a, 'version information');
  }
  /* format information, both copies, bit 14 first */
  const one = [[8, 0], [8, 1], [8, 2], [8, 3], [8, 4], [8, 5], [8, 7], [8, 8], [7, 8], [5, 8], [4, 8], [3, 8], [2, 8], [1, 8], [0, 8]];
  const first = one.map(([c, r]) => m[r][c]).reverse().join('');
  let second = '';
  for (let i = 14; i >= 0; i--) second += i < 8 ? m[8][size - 1 - i] : m[size - 15 + i][8];
  const mask = FORMAT_M.indexOf(first);
  assert(mask >= 0 && second === first, 'format information of level M: ' + first + ' ' + second);
  assert.strictEqual(m[size - 8][8], 1, 'dark module');
  /* the codewords: two columns at a time from the right, up then down */
  const bits = [];
  let up = true;
  for (let right = size - 1; right > 0; right -= 2) {
    if (right === 6) right--;
    for (let i = 0; i < size; i++) {
      const r = up ? size - 1 - i : i;
      for (const c of [right, right - 1]) if (!fixed[r][c]) bits.push(m[r][c] ^ (MASK[mask](r, c) ? 1 : 0));
    }
    up = !up;
  }
  const spec = BLOCKS[version - 1], ec = spec[0], lengths = [];
  for (const [count, len] of spec.slice(1)) for (let i = 0; i < count; i++) lengths.push(len);
  const total = lengths.reduce((a, b) => a + b + ec, 0);
  assert(bits.length - total * 8 >= 0 && bits.length - total * 8 < 8, 'data modules of the version');
  const words = [];
  for (let i = 0; i < total; i++) words.push(parseInt(bits.slice(i * 8, i * 8 + 8).join(''), 2));
  const blocks = lengths.map(() => []), checks = lengths.map(() => []);
  let k = 0;
  for (let j = 0; j < Math.max(...lengths); j++) lengths.forEach((len, i) => { if (j < len) blocks[i].push(words[k++]); });
  for (let j = 0; j < ec; j++) checks.forEach(c => c.push(words[k++]));
  blocks.forEach((b, i) => assert(syndromesZero(b.concat(checks[i]), ec), 'Reed-Solomon check of block ' + i));
  const data = [].concat(...blocks).map(w => (w + 256).toString(2).slice(1)).join('');
  assert.strictEqual(data.slice(0, 4), '0100', 'byte mode');
  const countBits = version < 10 ? 8 : 16, n = parseInt(data.slice(4, 4 + countBits), 2), bytes = [];
  let p = 4 + countBits;
  for (let i = 0; i < n; i++, p += 8) bytes.push(parseInt(data.slice(p, p + 8), 2));
  const end = Math.min(p + 4, data.length);
  assert(!data.slice(p, Math.ceil(end / 8) * 8).includes('1'), 'terminator');
  for (let i = Math.ceil(end / 8), pad = 236; i < data.length / 8; i++, pad ^= 236 ^ 17) assert.strictEqual(parseInt(data.slice(i * 8, i * 8 + 8), 2), pad, 'padding');
  return {version, mask, text: new TextDecoder('utf-8', {fatal: true}).decode(Uint8Array.from(bytes))};
}
/* the four penalty rules, written apart from the generator's */
function penaltyOf(m) {
  const size = m.length, lines = [];
  for (let i = 0; i < size; i++) lines.push(m[i].join(''), m.map(row => row[i]).join(''));
  let score = 0;
  for (const line of lines) {
    for (const run of line.match(/0+|1+/g)) if (run.length >= 5) score += 3 + run.length - 5;
    const wide = '0000' + line + '0000';
    for (let i = 4; i + 7 <= size + 4; i++)
      if (wide.substr(i, 7) === '1011101' && (wide.substr(i - 4, 4) === '0000' || wide.substr(i + 7, 4) === '0000')) score += 40;
  }
  let dark = 0;
  for (let r = 0; r < size; r++) for (let c = 0; c < size; c++) {
    dark += m[r][c];
    if (r + 1 < size && c + 1 < size && new Set([m[r][c], m[r][c + 1], m[r + 1][c], m[r + 1][c + 1]]).size === 1) score += 3;
  }
  return score + 10 * Math.floor(Math.abs(dark * 100 / (size * size) - 50) / 5);
}
module.exports = {decode, matrixOf};

if (require.main === module) {
  const context = {TextEncoder};
  vm.runInNewContext(fs.readFileSync(path.join(process.argv[2], 'qr.js'), 'utf8'), context);
  const qr = context.lvwrQr;
  /* the worked examples of the standard (01234567) and of the usual tutorial (HELLO WORLD), version 1-M */
  const ecc = (data, n) => Array.from(qr.ecc(data, n));
  assert.deepStrictEqual(ecc([0x10, 0x20, 0x0c, 0x56, 0x61, 0x80, 0xec, 0x11, 0xec, 0x11, 0xec, 0x11, 0xec, 0x11, 0xec, 0x11], 10), [0xa5, 0x24, 0xd4, 0xc1, 0xed, 0x36, 0xc7, 0x87, 0x2c, 0x55]);
  assert.deepStrictEqual(ecc([32, 91, 11, 120, 209, 114, 220, 77, 67, 64, 236, 17, 236, 17, 236, 17], 10), [196, 35, 39, 119, 235, 215, 231, 226, 93, 23]);
  FORMAT_M.forEach((bits, mask) => assert.strictEqual(qr.formatBits(mask), parseInt(bits, 2)));
  VERSION_INFO.forEach((bits, i) => assert.strictEqual(qr.versionBits(i + 7), bits));
  /* every version, at its first and last length; each one read back */
  const letters = n => { let s = ''; for (let i = 0; i < n; i++) s += String.fromCharCode(33 + (i * 7 + n) % 94); return s; };
  CAPACITY.forEach((cap, i) => {
    for (const n of [i ? CAPACITY[i - 1] + 1 : 1, cap]) {
      const text = letters(n), got = decode(qr.svg(qr.encode(text)));
      assert.strictEqual(got.version, i + 1, n + ' bytes: version ' + (i + 1));
      assert.strictEqual(got.text, text);
    }
  });
  assert.throws(() => qr.encode(letters(413)), /Too long/);
  /* the mask is the one of lowest penalty, and each of the eight reads back */
  for (const text of ['WIFI:T:nopass;S:x;;', 'WIFI:T:WPA;S:Extender;P:correct horse battery;;', letters(200)]) {
    const chosen = qr.encode(text), scores = [];
    for (let mask = 0; mask < 8; mask++) {
      const code = qr.encode(text, mask);
      assert.strictEqual(decode(qr.svg(code)).mask, mask);
      scores.push(penaltyOf(matrixOf(qr.svg(code))));
      assert.strictEqual(qr.penalty(code.modules), scores[mask], 'penalty of mask ' + mask);
    }
    assert.strictEqual(chosen.mask, scores.indexOf(Math.min(...scores)), 'lowest penalty');
  }
  /* the text of a network */
  assert.strictEqual(qr.wifiText('home', 'secret12', 0), 'WIFI:T:WPA;S:home;P:secret12;;');
  assert.strictEqual(qr.wifiText('a;b', 'p\\a;s,s:w"d', 1), 'WIFI:T:WPA;S:a\\;b;P:p\\\\a\\;s\\,s\\:w\\"d;H:true;;');
  assert.strictEqual(qr.wifiText('open net', null, false), 'WIFI:T:nopass;S:open net;;');
  /* what could be read as hexadecimal is quoted, a 64 digit key is not */
  assert.strictEqual(qr.wifiText('CAFE', 'deadbeef', 0), 'WIFI:T:WPA;S:"CAFE";P:"deadbeef";;');
  assert.strictEqual(qr.wifiText('CAF', 'deadbeefg', 0), 'WIFI:T:WPA;S:CAF;P:deadbeefg;;');
  const psk = '0123456789abcdef'.repeat(4);
  assert.strictEqual(qr.wifiText('n', psk, 0), 'WIFI:T:WPA;S:n;P:' + psk + ';;');
  /* the longest SSID and password, every character escaped, and UTF-8 */
  for (const [ssid, pw] of [[';'.repeat(32), '\\'.repeat(63)], ['\u00e8'.repeat(16), '"'.repeat(63)], ['Caff\u00e8 \u2615 \ud83d\ude00', 'x y~{|}']]) {
    const text = qr.wifiText(ssid, pw, 1);
    assert.strictEqual(decode(qr.svg(qr.encode(text))).text, text);
  }
  console.log('PASS: QR code generator (standard vectors, versions 1-15 read back by an independent reader, mask penalties, Wi-Fi text)');
}
