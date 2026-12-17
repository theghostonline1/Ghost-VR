// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A QR code for a web address, made here: a mod maker's Discord, donation page or repository, to open on a phone
// (ISO/IEC 18004: bytes, error correction M, versions 1 to 12, which holds 287 characters). gv-tool draws the Steam
// sign-in's; this one needs no console helper, so the preview shows it too.
// Per version: correction bytes a block, then [blocks, data bytes] groups.
const BLOCKS = [null, [10, [1, 16]], [16, [1, 28]], [26, [1, 44]], [18, [2, 32]], [24, [2, 43]], [16, [4, 27]], [18, [4, 31]],
  [22, [2, 38], [2, 39]], [22, [3, 36], [2, 37]], [26, [4, 43], [1, 44]], [30, [1, 50], [4, 51]], [22, [6, 36], [2, 37]]];
const ALIGN = [null, [], [6, 18], [6, 22], [6, 26], [6, 30], [6, 34], [6, 22, 38], [6, 24, 42], [6, 26, 46], [6, 28, 50], [6, 30, 54], [6, 32, 58]];

const EXP = new Array(512).fill(0), LOG = new Array(256).fill(0);   // the app's engine has no typed arrays
for (let i = 0, x = 1; i < 255; i++) { EXP[i] = EXP[i + 255] = x; LOG[x] = i; x = (x << 1) ^ (x & 128 ? 0x11d : 0); }
const mul = (a, b) => (a && b ? EXP[LOG[a] + LOG[b]] : 0);

function correction(data, count) {
  let poly = [1];
  for (let i = 0; i < count; i++) {
    const next = new Array(poly.length + 1).fill(0);
    poly.forEach((c, j) => { next[j] ^= c; next[j + 1] ^= mul(c, EXP[i]); });
    poly = next;
  }
  const rest = [...data, ...new Array(count).fill(0)];
  for (let i = 0; i < data.length; i++) {
    const lead = rest[i];
    if (lead) poly.forEach((c, j) => { rest[i + j] ^= mul(c, lead); });
  }
  return rest.slice(data.length);
}

function utf8(text) {
  const escaped = encodeURIComponent(text);
  const out = [];
  for (let i = 0; i < escaped.length; i++) {
    if (escaped[i] === '%') { out.push(parseInt(escaped.slice(i + 1, i + 3), 16)); i += 2; } else out.push(escaped.charCodeAt(i));
  }
  return out;
}

const MASKS = [(x, y) => (x + y) % 2, (x, y) => y % 2, x => x % 3, (x, y) => (x + y) % 3,
  (x, y) => ((y >> 1) + Math.floor(x / 3)) % 2, (x, y) => ((x * y) % 2) + ((x * y) % 3),
  (x, y) => (((x * y) % 2) + ((x * y) % 3)) % 2, (x, y) => (((x + y) % 2) + ((x * y) % 3)) % 2];

/** How hard a pattern is to read: long runs, 2x2 blocks, finder look-alikes and an uneven share of dark. */
function penalty(grid, size) {
  let score = 0, dark = 0;
  for (const flip of [false, true]) {
    for (let a = 0; a < size; a++) {
      let run = 0, last = -1, line = '';
      for (let b = 0; b < size; b++) {
        const cell = flip ? grid[b][a] : grid[a][b];
        line += cell;
        if (cell === last) { run += 1; if (run === 5) score += 3; else if (run > 5) score += 1; } else { run = 1; last = cell; }
      }
      for (const look of ['10111010000', '00001011101']) for (let at = line.indexOf(look); at >= 0; at = line.indexOf(look, at + 1)) score += 40;
    }
  }
  for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
    dark += grid[y][x];
    if (x && y && grid[y][x] === grid[y - 1][x] && grid[y][x] === grid[y][x - 1] && grid[y][x] === grid[y - 1][x - 1]) score += 3;
  }
  return score + 10 * Math.floor(Math.abs((dark * 100) / (size * size) - 50) / 5);
}

/** {size, modules: '1' for dark, row by row} for a text, or null when it's too long. */
export function qrOf(text) {
  const bytes = utf8(text);
  const room = v => BLOCKS[v].slice(1).reduce((sum, [count, length]) => sum + count * length, 0);
  let version = 1;
  while (version <= 12 && 4 + (version > 9 ? 16 : 8) + bytes.length * 8 > room(version) * 8) version += 1;
  if (version > 12) return null;
  // the data: mode, length, bytes, end, padding
  let bits = `0100${bytes.length.toString(2).padStart(version > 9 ? 16 : 8, '0')}${bytes.map(b => b.toString(2).padStart(8, '0')).join('')}`;
  bits += '0'.repeat(Math.min(4, room(version) * 8 - bits.length));
  bits += '0'.repeat((8 - (bits.length % 8)) % 8);
  const data = bits.match(/.{8}/g).map(b => parseInt(b, 2));
  for (let i = 0; data.length < room(version); i++) data.push(i % 2 ? 0x11 : 0xec);
  // blocks, each with its correction, then interleaved
  const [ecc, ...groups] = BLOCKS[version];
  const blocks = [];
  let at = 0;
  for (const [count, length] of groups) for (let i = 0; i < count; i++) { blocks.push(data.slice(at, at + length)); at += length; }
  const checks = blocks.map(block => correction(block, ecc));
  const stream = [];
  for (let i = 0; i < Math.max(...blocks.map(b => b.length)); i++) for (const block of blocks) if (i < block.length) stream.push(block[i]);
  for (let i = 0; i < ecc; i++) for (const check of checks) stream.push(check[i]);

  const size = 17 + 4 * version;
  const grid = Array.from({length: size}, () => new Array(size).fill(0));
  const fixed = Array.from({length: size}, () => new Array(size).fill(false));
  const set = (x, y, on) => { if (x >= 0 && y >= 0 && x < size && y < size) { grid[y][x] = on ? 1 : 0; fixed[y][x] = true; } };
  for (let i = 0; i < size; i++) { set(6, i, i % 2 === 0); set(i, 6, i % 2 === 0); }
  for (const [cx, cy] of [[3, 3], [size - 4, 3], [3, size - 4]]) {
    for (let dy = -4; dy <= 4; dy++) for (let dx = -4; dx <= 4; dx++) { const d = Math.max(Math.abs(dx), Math.abs(dy)); set(cx + dx, cy + dy, d !== 2 && d !== 4); }
  }
  const spots = ALIGN[version], last = spots[spots.length - 1];
  for (const cx of spots) for (const cy of spots) {
    if ((cx === 6 && cy === 6) || (cx === 6 && cy === last) || (cx === last && cy === 6)) continue;
    for (let dy = -2; dy <= 2; dy++) for (let dx = -2; dx <= 2; dx++) set(cx + dx, cy + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1);
  }
  const format = mask => {
    let rest = mask;   // correction level M is 00, so the five bits are the mask's alone
    for (let i = 0; i < 10; i++) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
    const code = ((mask << 10) | rest) ^ 0x5412;
    const bit = i => (code >> i) & 1;
    for (let i = 0; i <= 5; i++) set(8, i, bit(i));
    set(8, 7, bit(6)); set(8, 8, bit(7)); set(7, 8, bit(8));
    for (let i = 9; i < 15; i++) set(14 - i, 8, bit(i));
    for (let i = 0; i < 8; i++) set(size - 1 - i, 8, bit(i));
    for (let i = 8; i < 15; i++) set(8, size - 15 + i, bit(i));
    set(8, size - 8, 1);
  };
  format(0);
  if (version >= 7) {
    let rest = version;
    for (let i = 0; i < 12; i++) rest = (rest << 1) ^ ((rest >> 11) * 0x1f25);
    const code = (version << 12) | rest;
    for (let i = 0; i < 18; i++) { const on = (code >> i) & 1, a = size - 11 + (i % 3), b = Math.floor(i / 3); set(a, b, on); set(b, a, on); }
  }
  // the bits, up and down in pairs of columns from the right
  let next = 0;
  for (let right = size - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5;
    for (let step = 0; step < size; step++) for (let j = 0; j < 2; j++) {
      const x = right - j, y = ((right + 1) & 2) === 0 ? size - 1 - step : step;
      if (!fixed[y][x] && next < stream.length * 8) { grid[y][x] = (stream[next >> 3] >> (7 - (next & 7))) & 1; next += 1; }
    }
  }
  const flip = mask => { for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) if (!fixed[y][x] && MASKS[mask](x, y) === 0) grid[y][x] ^= 1; };
  let best = 0, low = Infinity;
  for (let mask = 0; mask < 8; mask++) {
    flip(mask); format(mask);
    const score = penalty(grid, size);
    if (score < low) { low = score; best = mask; }
    flip(mask);
  }
  flip(best); format(best);
  return {size, modules: grid.map(row => row.join('')).join('')};
}
