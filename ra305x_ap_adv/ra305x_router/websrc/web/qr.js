/* QR code of a Wi-Fi network (ISO/IEC 18004): byte mode, UTF-8, error correction M, versions
 * 1-15 (412 bytes; the longest network text is about 220). Loaded by network.js at the first
 * QR code asked for; nothing is sent anywhere. ES5 only. */
(function (glob) {
'use strict';
/* level M, versions 1-15: check bytes per block, number of blocks */
var ECC = [10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24];
var BLOCKS = [1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10];
var MASKS = [
  function (x, y) { return (x + y) % 2; }, function (x, y) { return y % 2; },
  function (x) { return x % 3; }, function (x, y) { return (x + y) % 3; },
  function (x, y) { return (Math.floor(x / 3) + Math.floor(y / 2)) % 2; },
  function (x, y) { return x * y % 2 + x * y % 3; },
  function (x, y) { return (x * y % 2 + x * y % 3) % 2; },
  function (x, y) { return ((x + y) % 2 + x * y % 3) % 2; }
];

/* codewords (data and check) a version holds: the modules left by the fixed patterns */
function total(v) {
  var bits = (16 * v + 128) * v + 64, a;
  if (v >= 2) { a = Math.floor(v / 7) + 2; bits -= (25 * a - 10) * a - 55; }
  if (v >= 7) bits -= 36;
  return Math.floor(bits / 8);
}
/* product in GF(256), polynomial x^8+x^4+x^3+x^2+1 */
function mul(a, b) {
  var p = 0, i;
  for (i = 7; i >= 0; i--) {
    p = (p << 1) ^ ((p >> 7) * 0x11d);
    p ^= ((b >> i) & 1) * a;
  }
  return p;
}
/* the n Reed-Solomon check bytes of data */
function ecc(data, n) {
  var gen = [], rem = [], root = 1, i, j, f;
  for (i = 0; i < n; i++) { gen.push(0); rem.push(0); }
  gen[n - 1] = 1;
  for (i = 0; i < n; i++) {
    for (j = 0; j < n; j++) gen[j] = mul(gen[j], root) ^ (j + 1 < n ? gen[j + 1] : 0);
    root = mul(root, 2);
  }
  for (i = 0; i < data.length; i++) {
    f = data[i] ^ rem.shift(); rem.push(0);
    for (j = 0; j < n; j++) rem[j] ^= mul(gen[j], f);
  }
  return rem;
}
/* the data bytes of version v: header, text, terminator, padding */
function payload(bytes, v) {
  var cap = total(v) - ECC[v - 1] * BLOCKS[v - 1], bits = [], out = [], i, b;
  function put(value, len) { for (var k = len - 1; k >= 0; k--) bits.push((value >>> k) & 1); }
  put(4, 4); put(bytes.length, v < 10 ? 8 : 16);
  for (i = 0; i < bytes.length; i++) put(bytes[i], 8);
  if (bits.length > cap * 8) return null;
  put(0, Math.min(4, cap * 8 - bits.length));
  while (bits.length % 8) bits.push(0);
  for (i = 0; i < bits.length; i += 8) {
    for (b = 0, out.push(0); b < 8; b++) out[out.length - 1] = out[out.length - 1] * 2 + bits[i + b];
  }
  for (i = 0; out.length < cap; i++) out.push(i % 2 ? 0x11 : 0xec);
  return out;
}
/* the blocks of data with their check bytes, interleaved as they are placed */
function interleave(data, v) {
  var count = BLOCKS[v - 1], n = ECC[v - 1], all = total(v), shorter = count - all % count,
      len = Math.floor(all / count) - n, blocks = [], checks = [], out = [], at = 0, i, j, size;
  for (i = 0; i < count; i++) {
    size = len + (i < shorter ? 0 : 1);
    blocks.push(data.slice(at, at + size)); at += size;
    checks.push(ecc(blocks[i], n));
  }
  for (j = 0; j <= len; j++) for (i = 0; i < count; i++) if (j < blocks[i].length) out.push(blocks[i][j]);
  for (j = 0; j < n; j++) for (i = 0; i < count; i++) out.push(checks[i][j]);
  return out;
}
/* format information: level M (00) and the mask, BCH(15,5) */
function formatBits(mask) {
  var rem = mask, i;
  for (i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >>> 9) * 0x537);
  return ((mask << 10) | rem) ^ 0x5412;
}
/* version information of versions 7 and up, BCH(18,6) */
function versionBits(v) {
  var rem = v, i;
  for (i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >>> 11) * 0x1f25);
  return (v << 12) | rem;
}
/* the symbol with its fixed patterns: m[y][x] 1 dark; fixed[y][x] 1 not for data */
function frame(v) {
  var size = 17 + 4 * v, m = [], fixed = [], pos = [], x, y, i, j, n, step, bits;
  for (y = 0; y < size; y++) {
    m.push([]); fixed.push([]);
    for (x = 0; x < size; x++) { m[y].push(0); fixed[y].push(0); }
  }
  function set(x, y, dark) {
    if (x < 0 || y < 0 || x >= size || y >= size) return;
    m[y][x] = dark ? 1 : 0; fixed[y][x] = 1;
  }
  /* rings around a centre: finder (with its separator) and alignment patterns */
  function rings(cx, cy, r, light) {
    for (var dy = -r; dy <= r; dy++) for (var dx = -r; dx <= r; dx++) {
      var d = Math.max(Math.abs(dx), Math.abs(dy));
      set(cx + dx, cy + dy, light.indexOf(d) < 0);
    }
  }
  for (i = 0; i < size; i++) { set(6, i, i % 2 === 0); set(i, 6, i % 2 === 0); }
  rings(3, 3, 4, [2, 4]); rings(size - 4, 3, 4, [2, 4]); rings(3, size - 4, 4, [2, 4]);
  if (v > 1) {
    n = Math.floor(v / 7) + 2;
    step = Math.ceil((v * 4 + 4) / (n * 2 - 2)) * 2;
    for (pos = [6], i = size - 7; pos.length < n; i -= step) pos.splice(1, 0, i);
    for (i = 0; i < n; i++) for (j = 0; j < n; j++)
      if (!((i === 0 && (j === 0 || j === n - 1)) || (i === n - 1 && j === 0))) rings(pos[i], pos[j], 2, [1]);
  }
  format(set, size, 0);
  if (v >= 7) {
    bits = versionBits(v);
    for (i = 0; i < 18; i++) {
      x = size - 11 + i % 3; y = Math.floor(i / 3);
      set(x, y, (bits >> i) & 1); set(y, x, (bits >> i) & 1);
    }
  }
  return {size: size, m: m, fixed: fixed, set: set};
}
/* the two copies of the format information, and the module that is always dark */
function format(set, size, mask) {
  var bits = formatBits(mask), i;
  function bit(k) { return (bits >> k) & 1; }
  for (i = 0; i <= 5; i++) set(8, i, bit(i));
  set(8, 7, bit(6)); set(8, 8, bit(7)); set(7, 8, bit(8));
  for (i = 9; i < 15; i++) set(14 - i, 8, bit(i));
  for (i = 0; i < 8; i++) set(size - 1 - i, 8, bit(i));
  for (i = 8; i < 15; i++) set(8, size - 15 + i, bit(i));
  set(8, size - 8, 1);
}
/* the codewords in two-module columns from the right, up and down in turn */
function place(f, words) {
  var i = 0, right, k, j, x, y;
  for (right = f.size - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5;
    for (k = 0; k < f.size; k++) {
      y = ((right + 1) & 2) ? k : f.size - 1 - k;
      for (j = 0; j < 2; j++) {
        x = right - j;
        if (f.fixed[y][x] || i >= words.length * 8) continue;
        f.m[y][x] = (words[i >> 3] >> (7 - (i & 7))) & 1;
        i++;
      }
    }
  }
}
function applyMask(f, mask) {
  var x, y, fn = MASKS[mask];
  for (y = 0; y < f.size; y++) for (x = 0; x < f.size; x++) if (!f.fixed[y][x] && fn(x, y) === 0) f.m[y][x] ^= 1;
}
/* the four penalty rules of the standard */
function penalty(m) {
  var size = m.length, score = 0, dark = 0, x, y, dir, i, run, line, at;
  for (dir = 0; dir < 2; dir++) {
    for (y = 0; y < size; y++) {
      line = '';
      for (x = 0; x < size; x++) line += dir ? m[x][y] : m[y][x];
      /* 1: five or more alike in a line */
      for (i = 1, run = 1; i <= size; i++) {
        if (i < size && line.charAt(i) === line.charAt(i - 1)) run++;
        else { if (run >= 5) score += run - 2; run = 1; }
      }
      /* 3: finder-like 1011101 with four light modules on one side (the margin is light) */
      line = '0000' + line + '0000';
      for (at = line.indexOf('1011101'); at >= 0; at = line.indexOf('1011101', at + 1))
        if (line.substr(at - 4, 4) === '0000' || line.substr(at + 7, 4) === '0000') score += 40;
    }
  }
  for (y = 0; y < size; y++) for (x = 0; x < size; x++) {
    dark += m[y][x];
    /* 2: 2x2 blocks of one colour */
    if (x && y && m[y][x] === m[y][x - 1] && m[y][x] === m[y - 1][x] && m[y][x] === m[y - 1][x - 1]) score += 3;
  }
  /* 4: each 5% away from half dark */
  return score + Math.floor(Math.abs(dark * 20 - size * size * 10) / (size * size)) * 10;
}
/* the symbol of text: {version, mask, size, modules[y][x]}. forced: a given mask (tests) */
function encode(text, forced) {
  var bytes = new TextEncoder().encode(text), v, data = null, f, mask, best = -1, low = 0, score;
  for (v = 1; v <= ECC.length; v++) if ((data = payload(bytes, v))) break;
  if (!data) throw new Error('Too long for a QR code.');
  f = frame(v);
  place(f, interleave(data, v));
  if (forced === undefined) {
    for (mask = 0; mask < 8; mask++) {
      applyMask(f, mask); format(f.set, f.size, mask);
      score = penalty(f.m);
      if (best < 0 || score < low) { best = mask; low = score; }
      applyMask(f, mask);
    }
  } else best = forced;
  applyMask(f, best); format(f.set, f.size, best);
  return {version: v, mask: best, size: f.size, modules: f.m};
}
/* black on white whatever the theme, with the margin of four modules; a module is one unit */
function svg(code) {
  var full = code.size + 8, d = '', x, y, run;
  for (y = 0; y < code.size; y++) for (x = 0; x < code.size; x += run) {
    for (run = 1; x + run < code.size && code.modules[y][x + run] === code.modules[y][x]; run++) {}
    if (code.modules[y][x]) d += 'M' + (x + 4) + ' ' + (y + 4) + 'h' + run + 'v1h-' + run + 'z';
  }
  return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ' + full + ' ' + full + '" shape-rendering="crispEdges" aria-hidden="true">' +
    '<rect width="' + full + '" height="' + full + '" fill="#fff"/><path fill="#000" d="' + d + '"/></svg>';
}
/* the text phones read: WIFI:T:WPA;S:name;P:password;H:true;; (password null: open network).
 * \ ; , : " are escaped; a value that could be read as hexadecimal is quoted, except a key of
 * 64 hex digits, which is the key itself and not a passphrase */
function field(s, raw) {
  var quote = !raw && /^([0-9A-Fa-f]{2})+$/.test(s);
  s = s.replace(/([\\;,":])/g, '\\$1');
  return quote ? '"' + s + '"' : s;
}
function wifiText(ssid, password, hidden) {
  var open = password === null || password === undefined;
  return 'WIFI:T:' + (open ? 'nopass' : 'WPA') + ';S:' + field(ssid) + ';' +
    (open ? '' : 'P:' + field(password, /^[0-9A-Fa-f]{64}$/.test(password)) + ';') + (hidden ? 'H:true;' : '') + ';';
}
glob.lvwrQr = {encode: encode, svg: svg, wifiText: wifiText, ecc: ecc, penalty: penalty, formatBits: formatBits, versionBits: versionBits};
}(typeof globalThis !== 'undefined' ? globalThis : window));
