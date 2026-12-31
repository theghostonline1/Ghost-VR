// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The interface's letters at the loft's sizes, as one file the app reads on a start for the loft (engine/psvr2/fonts.h
// has the format). Same fonts, same letters and same rasterizer as the ones PS5 React bakes into the app.
//   node tools/loft/pack_fonts.mjs <PS5 React's embeddedReact> <out.bin>
import {renameSync, writeFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {LOFT_TEXT, LOFT_TITLES} from '../../app/ghost-vr/src/ui/sizes.js';
import config from '../../app/ghost-vr/assets.config.js';

const HEAD = 16, ENTRY = 64, GLYPH = 16, EXTRA = 20;
const [er, out] = process.argv.slice(2);
if (!out) throw new Error('usage: pack_fonts.mjs <embeddedReact> <out.bin>');
const {bakeFont} = await import(pathToFileURL(resolve(er, 'bridges/quickjs/js/assets/bake-font.mjs')).href);
const assets = resolve(fileURLToPath(import.meta.url), '../../../app/ghost-vr/assets');

const fonts = Object.entries(config.fonts).flatMap(([family, {glyphs, extraGlyphs}]) =>
  bakeFont({path: resolve(assets, `${family}.ttf`), family, sizes: family.startsWith('Outfit') ? LOFT_TITLES : LOFT_TEXT, bpp: 4, glyphs, extraGlyphs})
    .sizes.map(one => ({family, ...one})));

const aligned = n => (n + 3) & ~3;
let at = HEAD + fonts.length * ENTRY;
for (const font of fonts) {
  font.at = {glyphs: at};
  at += font.dense.length * GLYPH;
  font.at.extras = at;
  at += font.extras.length * EXTRA;
  font.at.bitmap = at;
  at = aligned(at + font.bitmap.length);
}
const file = Buffer.alloc(at);
const glyph = (to, g) => {
  file.writeUInt32LE(g.bitmapOffset, to);
  file.writeUInt16LE(g.width, to + 4); file.writeUInt16LE(g.height, to + 6);
  file.writeInt16LE(g.xOffset, to + 8); file.writeInt16LE(g.yOffset, to + 10);
  file.writeUInt16LE(g.advance, to + 12);
};
file.write('GVRFONT1', 0, 'latin1');
file.writeUInt32LE(fonts.length, 8);
fonts.forEach((font, i) => {
  const to = HEAD + i * ENTRY;
  if (Buffer.byteLength(font.family) > 31) throw new Error(`${font.family}: the engine takes 31 letters`);
  file.write(font.family, to, 'latin1');
  [font.at.bitmap, font.bitmap.length, font.at.glyphs, font.at.extras].forEach((n, k) => file.writeUInt32LE(n, to + 32 + 4 * k));
  [font.extras.length, font.first, font.last, font.pixelSize, font.lineHeight, font.baseline, font.bpp].forEach((n, k) => file.writeUInt16LE(n, to + 48 + 2 * k));
  font.dense.forEach((g, k) => glyph(font.at.glyphs + k * GLYPH, g));
  font.extras.forEach((e, k) => { file.writeUInt32LE(e.codepoint, font.at.extras + k * EXTRA); glyph(font.at.extras + k * EXTRA + 4, e.info); });
  Buffer.from(font.bitmap).copy(file, font.at.bitmap);
});
writeFileSync(`${out}.tmp`, file);
renameSync(`${out}.tmp`, out);
console.log(`${fonts.length} font sizes, ${(file.length / 1048576).toFixed(1)} MB -> ${out}`);
