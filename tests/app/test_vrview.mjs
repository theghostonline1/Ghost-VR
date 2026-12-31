// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings > VR view is off until somebody picks a room (data/vrview.js), and with it off the interface is the TV's: the
// same size, the same letters, L2 and R2 with the list (ui/resolution.js, sizes.js, look.js, chips.jsx, grid.jsx).
import {existsSync, mkdtempSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const app = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr');
const read = name => readFileSync(join(app, name), 'utf8');
const temp = mkdtempSync(join(tmpdir(), 'gv-loft-'));
let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };

// --- the setting -------------------------------------------------------------------------------------------------
const store = {prefs: {}, notes: []};
globalThis.__loftTest = store;
const source = read('src/data/vrview.js').replace("import {note, prefs, setPref} from './state.js';",
  'const {prefs, notes} = globalThis.__loftTest, note = text => notes.push(text), setPref = (key, value) => { prefs[key] = value; };');
writeFileSync(join(temp, 'vrview.mjs'), source);
const {VR_VIEWS, roomRunning, setVrView, settleVrView, vrView, vrViewPossible, waitsForStart} = await import(join(temp, 'vrview.mjs'));

/** The console's side: what the file says ([tries, room], null without one), and the room this start is for. */
function start(file, {room = null, writes = true} = {}) {
  const side = {file, shown: null, later: null};
  globalThis.__ghostvr = {
    loftMode: pick => { if (pick === undefined) return side.file ? side.file[0] : -1; if (writes) side.file = pick ? [0, pick] : null; return writes; },
    ...(room ? {loftRoom: room, loft: on => { side.shown = on; }} : {}),
  };
  return side;
}
const settle = (side, {settleVrView: run} = {settleVrView}) => run(later => { side.later = later; });
const waits = side => side.file?.[0] === 0 && side.file[1];

const defaults = /vrView: '(\w+)', vrGaze: (\w+)\}/.exec(read('src/data/state.js'));
expect('off for everybody, new or updated', defaults?.[1] === 'off' && VR_VIEWS[0].value === 'off');
for (const {value, label, about} of VR_VIEWS.slice(1)) {
  expect(`${label}: its room, its picture and a word about it`, /^[a-z0-9-]{1,31}$/.test(value) && existsSync(join(app, `data/loft/${value}.bin`)) && existsSync(join(app, `assets/room-${value}.png`))
    && new RegExp(`ROOM_PICTURES = \\{[^}]*\\b${value}: room`).test(read('src/screens/settings.jsx')) && about.length > 10);
}
globalThis.__ghostvr = {};
expect('a build without the bridge: nothing to pick', !vrViewPossible() && !setVrView('twilight') && settleVrView() === 'off' && !store.prefs.vrView && !waitsForStart());
let side = start(null);
expect('never touched: off, no file', settle(side) === 'off' && side.file === null && vrView() === 'off' && !roomRunning());
expect('a room picked: kept, from the next start', setVrView('twilight') && store.prefs.vrView === 'twilight' && waits(side) === 'twilight' && waitsForStart());
side = start([1, 'twilight'], {room: 'twilight'});
expect('the start for it: running', settle(side) === 'on' && roomRunning() === 'twilight' && side.file[0] === 1 && !waitsForStart());
side.later();
expect('the menu is up: the count is back at 0', waits(side) === 'twilight');
expect('off while it runs: at once, and no file', setVrView('off') && side.shown === false && side.file === null && store.prefs.vrView === 'off' && !waitsForStart());
expect('and on again: at once too', setVrView('twilight') && side.shown === true && waits(side) === 'twilight' && !waitsForStart());
side = start([1, 'twilight'], {room: 'twilight'}); store.prefs.vrView = 'twilight'; settle(side); store.prefs.vrView = 'off'; side.file = null; side.later();
expect('off within its first seconds: stays off', side.file === null);
store.prefs.vrView = 'twilight'; side = start([2, 'twilight']);
expect('two starts that never got to the menu: off again', settle(side) === 'failed' && store.prefs.vrView === 'off' && side.file === null && store.notes.length === 1);
store.prefs.vrView = 'twilight'; side = start([0, 'twilight']);
expect('no memory for it: off again', settle(side) === 'failed' && store.prefs.vrView === 'off' && side.file === null);
store.prefs.vrView = 'twilight'; side = start(null);
expect('the app’s storage was emptied: on from the next start', settle(side) === 'waiting' && vrView() === 'twilight' && waits(side) === 'twilight');
store.prefs.vrView = 'off'; side = start([0, 'twilight']);
expect('the setting went back to off: the file goes', settle(side) === 'off' && side.file === null);
side = start(null, {writes: false});
expect('nothing could be written: it says so and stays off', !setVrView('twilight') && store.prefs.vrView === 'off');

// --- another room, as the next one will be added: a line in the list ------------------------------------------------
writeFileSync(join(temp, 'two.mjs'), source.replace(/(VR_VIEWS = \[[^\]]*)\]/, "$1  {value: 'stars', label: 'Under the stars', about: 'A second room.'},\n]"));
const two = await import(join(temp, 'two.mjs'));
store.prefs.vrView = 'twilight'; side = start([1, 'twilight'], {room: 'twilight'}); settle(side, two); side.later();
expect('a second room: listed, from the next start, and the headset keeps the first until then', two.VR_VIEWS.length === VR_VIEWS.length + 1 && two.setVrView('stars') && side.shown === true
  && waits(side) === 'stars' && two.waitsForStart());
expect('back to the first: nothing to wait for', two.setVrView('twilight') && waits(side) === 'twilight' && !two.waitsForStart());
two.setVrView('stars'); side = start([1, 'stars'], {room: 'stars'});
expect('its own start: running', settle(side, two) === 'on' && two.roomRunning() === 'stars' && !two.waitsForStart());
side = start([0, 'stars']);
expect('an older version without that room: off, and the choice is kept for later', settle(side) === 'off' && side.file === null && vrView() === 'off' && store.prefs.vrView === 'stars');
side = start(null);
expect('updated again: from the next start', settle(side, two) === 'waiting' && waits(side) === 'stars');

// --- the two sizes -------------------------------------------------------------------------------------------------
const TITLES = [15, 17, 19, 21, 23, 25, 28, 31, 34, 38, 42, 46, 50, 55, 63, 72], TEXT = [15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 26, 28, 30, 33, 38, 44];
async function interfaceAt(width, uiSize) {
  const name = `${width}-${uiSize}`;
  if (width) globalThis.screen = {width, height: width * 9 / 16}; else delete globalThis.screen;
  writeFileSync(join(temp, `resolution-${name}.mjs`), read('src/ui/resolution.js'));
  writeFileSync(join(temp, `sizes-${name}.mjs`), read('src/ui/sizes.js').replace('./resolution.js', `./resolution-${name}.mjs`));
  writeFileSync(join(temp, `look-${name}.mjs`), read('src/ui/look.js').replace('./resolution.js', `./resolution-${name}.mjs`).replace('./sizes.js', `./sizes-${name}.mjs`)
    .replace("import {prefs, setPref} from '../data/state.js';", `const prefs = {uiSize: '${uiSize}'}, setPref = () => {};`));
  return {...await import(join(temp, `resolution-${name}.mjs`)), ...await import(join(temp, `sizes-${name}.mjs`)), ...await import(join(temp, `look-${name}.mjs`))};
}
const style = {width: 1920, height: 1080, paddingLeft: 33, borderWidth: 1, fontSize: 24, lineHeight: 36, fontFamily: 'Inter-Medium', borderRadius: 9999, letterSpacing: -0.5};
const config = JSON.parse(read('app.json'));
expect('built for 1920 × 1080', config.render.width === 1920 && config.render.height === 1080);
for (const width of [0, 1920]) {
  const tv = await interfaceAt(width, 'medium');
  expect(`${width ? 'the TV' : 'the build'}: 1920 × 1080 and its own letters`, !tv.LOFT && tv.WIDTH === 1920 && tv.HEIGHT === 1080 && tv.PER_UNIT === 1.5 && tv.fromHD(33) === 33
    && tv.fromHD(0.5) === 0.5 && String(tv.TITLE_SIZES) === String(TITLES) && String(tv.TEXT_SIZES) === String(TEXT));
}
const tv = await interfaceAt(1920, 'medium'), [flat] = tv.adapt([style]);
expect('the TV: lengths as in 1.5.3', JSON.stringify(flat) === JSON.stringify({width: 1920, height: 1080, paddingLeft: 29, borderWidth: 1, fontSize: 21, lineHeight: 32, fontFamily: 'Inter-Medium',
  borderRadius: 9999, letterSpacing: -0.44}) && tv.px(100) === 132);
for (const uiSize of ['small', 'medium', 'large']) {
  const [a, b] = [await interfaceAt(1920, uiSize), await interfaceAt(2880, uiSize)];
  const [small] = a.adapt([style]), [big] = b.adapt([style]);
  expect(`the loft at ${uiSize}: the same page, half as big again`, b.LOFT && big.width === 2880 && big.height === 1620 && big.borderRadius === 9999 && Math.abs(b.px(100) - 1.5 * a.px(100)) <= 1
    && Math.abs(big.paddingLeft - 1.5 * small.paddingLeft) <= 1 && Math.abs(big.fontSize - 1.5 * small.fontSize) <= 1.5 && b.view.w === a.view.w && b.TITLE_SIZES.includes(b.fontSize(48, 'Outfit')) && b.TEXT_SIZES.includes(big.fontSize));
}
const loft = await interfaceAt(2880, 'large');
expect('16 sizes a font, which is what the engine takes', [loft.LOFT_TITLES, loft.LOFT_TEXT, TITLES, TEXT].every(list => list.length === 16 && new Set(list).size === 16));

// --- what only the loft has ------------------------------------------------------------------------------------------
expect('L2 and R2 stay the list’s on the TV', /sectionKeys=\{loft && !heading\}/.test(read('src/screens/catalog.jsx')) && /sectionKeys=\{loft\}/.test(read('src/screens/library.jsx'))
  && ['catalog', 'library'].every(name => read(`src/screens/${name}.jsx`).includes('<SectionRow active={loft && !covered && !hide}')) && read('src/ui/lens.jsx').includes("onAction={loft ? undefined : action => (action === 'l2'"));
expect('every screen says what its buttons do on the TV', ['home', 'catalog', 'library', 'downloads', 'settings'].every(name => /\{(loft \? null : <HintBar|heading \|\| !loft \? <HintBar)/.test(read(`src/screens/${name}.jsx`))));

if (failed) process.exit(1);
console.log('VR view: off by default, its rooms and both sizes OK');
