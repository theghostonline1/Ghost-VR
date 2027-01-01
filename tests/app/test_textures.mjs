// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Texture filtering per PC game (app/ghost-vr/src/data/textures.js): how a game drew, from lines of real runs; DXVK's
// file for DirectX 9 and 11, the driver's switch for the rest; a pick that crashed taken out again; a hand-set line kept.
//   GVR_RUNS=<folder of saved session.log files>: also says what each of them drew with
import {existsSync, readFileSync, readdirSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-textures-'));
const files = new Map();
globalThis.__gv = {FileSystem: {exists: p => files.has(p), readFile: p => files.get(p), writeFile: (p, t) => files.set(p, t), chmod: () => {}}, notes: [], facts: {}};
const cut = (name, from, to) => { const text = readFileSync(join(source, name), 'utf8'); const at = text.indexOf(from); return text.slice(at, text.indexOf(to, at) + to.length); };
const entry = readFileSync(join(source, 'entry.js'), 'utf8');
writeFileSync(join(temp, 'textures.mjs'), readFileSync(join(source, 'textures.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const {FileSystem} = globalThis.__gv;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = t => globalThis.__gv.notes.push(t);")
  .replace("import {envWith} from './remote.js';", cut('remote.js', 'export function envWith(', '\n}\n'))
  .replace("import {DXVK_CONF, DXVK_ENV} from './entry.js';", ['DXVK_CONF', 'DXVK_ENV'].map(n => new RegExp(`^export const ${n} = .*$`, 'm').exec(entry)[0].replace('export ', '')).join('\n'))
  .replace("import {lastRunFacts} from './reports.js';", 'const lastRunFacts = title => globalThis.__gv.facts[title] || null;'));
const {TEXTURES, graphicsOf, nextTextures, refreshTextures, textureWords, texturesOf, texturesWay, withPlayersTextures} = await import(join(temp, 'textures.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
const T = 'FAKE79012', ini = `/data/ghostvr/games/${T}/entry.ini`, conf = `/data/ghostvr/games/${T}/dxvk.conf`;
const start = method => `[game]\nid = ${T}\nmethod = ${method}\n\n[env]\nMESA_VK_WSI_HEADLESS_SWAPCHAIN=true\nDXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf\nDXVK_NO_VR=1\n\n[settings]\n`;
const fresh = method => { files.clear(); globalThis.__gv.facts = {}; files.set(ini, start(method)); };

/* how a game drew: the lines that tell, from real runs (Bloodstained 455, Ghostrunner 461, RE2 446, Ancient Dungeon 453) */
const D11 = 'REC seq=350 t=7940.0 WINE info:  D3D11InternalCreateDevice: Using feature level D3D_FEATURE_LEVEL_11_0\n';
const SHOWN = 'REC seq=900 t=7950.0 WINE info:  Presenter: Actual swapchain properties:\n';
const D12 = 'REC seq=283 t=389.8 WINE 389.810:0020:0024:info:vkd3d-proton:vkd3d_instance_init: vkd3d-proton - build: 0d66699b1b1e250.\n';
const VK = 'REC seq=90 t=80.1 WINE 0024:trace:loaddll:build_module Loaded L"C:\\\\windows\\\\system32\\\\vulkan-1.dll" at 0000: builtin\n';
expect('DirectX 11 by its device', graphicsOf(D11) === 'dxvk');
expect('DirectX 11 under UEVR, which starts DirectX 12 once: still DirectX 11', graphicsOf(D11 + D12 + SHOWN) === 'dxvk');
expect('DirectX 12 with a DirectX 11 device beside it', graphicsOf(D11 + D12) === 'driver');
expect('Vulkan by itself', graphicsOf(VK) === 'driver');
expect('DXVK loaded, stopped before it drew (Borderlands 2 VR 443): nothing', graphicsOf(VK + 'REC seq=91 t=80.2 WINE 0024:trace:loaddll:build_module Loaded L"C:\\\\windows\\\\system32\\\\d3d9.dll" at 00000001: native\n') === '');
expect('a run that ended before it drew says nothing', graphicsOf('REC seq=1 t=1.0 BOOT\n') === '' && graphicsOf(null) === '');

fresh('openvr');
const before = files.get(ini);
expect('as it is at first', textureWords(texturesOf(T)) === 'as it is' && texturesWay(T) === 'dxvk');
nextTextures(T);
const text = files.get(ini);
expect('16x: the game gets its own dxvk.conf, the same number of lines', text.includes(`\nDXVK_CONFIG_FILE=Z:${conf}\n`) &&
  !text.includes('/data/ghostvr/dxvk.conf') && text.split('\n').length === before.split('\n').length && !text.includes('RADV_TEX_ANISO'));
expect('the file: the shared lines and 16x for both', /^dxvk\.allowMemoryOvercommit = True\ndxgi\.maxDeviceMemory = 4096\nd3d9\.samplerAnisotropy = 16\nd3d11\.samplerAnisotropy = 16\n$/.test(files.get(conf)));
nextTextures(T);
expect('16x, sharper', textureWords(texturesOf(T)) === '16x, sharper' && files.get(conf).includes('d3d11.samplerLodBias = -0.5\n') && files.get(conf).includes('d3d9.samplerLodBias = -0.5\n'));
nextTextures(T);
expect('8x, no bias left', texturesOf(T).aniso === 8 && files.get(conf).includes('d3d11.samplerAnisotropy = 8') && !files.get(conf).includes('Bias'));
nextTextures(T); nextTextures(T);
expect('around to as it is: the start file as before', files.get(ini) === before && texturesOf(T).aniso === 0);
nextTextures(T, -1);
expect('back one: 4x', texturesOf(T).aniso === 4);

fresh('refw');
nextTextures(T);
expect('RE Engine before its first run: the driver', files.get(ini).includes('\nRADV_TEX_ANISO=16\n') && files.get(ini).includes('DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf') && !files.has(conf));
nextTextures(T);
expect('no sharper pick through the driver', texturesOf(T).aniso === 8 && !texturesOf(T).sharper && files.get(ini).includes('RADV_TEX_ANISO=8'));
globalThis.__gv.facts[T] = {text: D11 + SHOWN, end: 'clean', mark: '50.1'};
refreshTextures([T]);
expect('RE2 on its DirectX 11 branch: moves to DXVK after its run', texturesOf(T).way === 'dxvk' && files.get(ini).includes(confEnv()) && !files.get(ini).includes('RADV_TEX_ANISO'));
function confEnv() { return `DXVK_CONFIG_FILE=Z:${conf}`; }

fresh('uevr');
nextTextures(T); nextTextures(T);
globalThis.__gv.facts[T] = {text: D12, end: 'clean', mark: '77.0'};
refreshTextures([T]);
expect('an Unreal game that turns out to draw with DirectX 12: the driver, without the bias', texturesOf(T).way === 'driver' && !texturesOf(T).sharper &&
  files.get(ini).includes('RADV_TEX_ANISO=16') && files.get(ini).includes('DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf'));
globalThis.__gv.facts = {};
refreshTextures([T]);
expect('its log gone: the way is remembered', texturesOf(T).way === 'driver');

fresh('quest');
nextTextures(T);
expect('a Quest game: the driver', files.get(ini).includes('RADV_TEX_ANISO=16'));

/* off after a crash */
fresh('openvr');
globalThis.__gv.facts[T] = {text: D11, end: 'unhandled', mark: '10.0'};
nextTextures(T);
refreshTextures([T]);
expect('a crash from before the pick says nothing about it', texturesOf(T).aniso === 16);
globalThis.__gv.facts[T] = {text: D11, end: null, mark: '20.0'};
refreshTextures([T]);
expect('nor does a run that is still going', texturesOf(T).aniso === 16 && texturesOf(T).trial === '10.0');
globalThis.__gv.facts[T] = {text: D11, end: 'unhandled', mark: '20.0'};
refreshTextures([T]);
expect('the first run with it crashes: out again, and the page says so', texturesOf(T).aniso === 0 && textureWords(texturesOf(T)) === 'off after a crash' && files.get(ini) === start('openvr'));
nextTextures(T);
globalThis.__gv.facts[T] = {text: D11, end: 'clean', mark: '30.0'};
refreshTextures([T]);
globalThis.__gv.facts[T] = {text: D11, end: 'unhandled', mark: '40.0'};
refreshTextures([T]);
expect('picked again and run well once: a later crash is not its doing', texturesOf(T).aniso === 16);
expect('nothing changes by itself after that', refreshTextures([T]).length === 0);
// before 1.5.6 no run had a mark, so every pick was still on trial, 'none' its mark: it stays
const kept = [...files.entries()].find(([, body]) => /^aniso = 16\n[\s\S]*^trial = $/m.test(body));
files.set(kept[0], kept[1].replace(/^trial = $/m, 'trial = none'));
refreshTextures([T]);
expect('a pick from before runs had marks stays', texturesOf(T).aniso === 16 && texturesOf(T).trial === '');

expect('a tile made again keeps it', withPlayersTextures(start('openvr'), T).includes(confEnv()));
expect('one that never had it is left alone', withPlayersTextures(start('openvr'), 'FAKE79099') === start('openvr'));

fresh('openvr');
files.set(ini, start('openvr').replace('DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf', 'DXVK_CONFIG=dxgi.maxFrameRate=60'));
nextTextures(T);
expect('a hand-set DXVK line stays, the driver does it', files.get(ini).includes('DXVK_CONFIG=dxgi.maxFrameRate=60') && files.get(ini).includes('RADV_TEX_ANISO=16'));
fresh('quest');
files.set(ini, start('quest').replace('DXVK_NO_VR=1\n', Array.from({length: 10}, (_, i) => `A${i}=1\n`).join('')));
let said = '';
try { nextTextures(T); } catch (error) { said = error.message; }
expect('no room for another line (12): says so, nothing changed', /full/.test(said) && !files.get(ini).includes('RADV_TEX_ANISO') && texturesOf(T).aniso === 0);
said = '';
try { nextTextures('FAKE79098'); } catch (error) { said = error.message; }
expect('no tile yet: says so', /start file/.test(said));
expect('5 choices', TEXTURES.length === 5);

if (process.env.GVR_RUNS && existsSync(process.env.GVR_RUNS)) {
  for (const name of readdirSync(process.env.GVR_RUNS)) {
    const path = join(process.env.GVR_RUNS, name, 'session.log');
    if (existsSync(path)) { const run = readFileSync(path, 'utf8'); console.log(`     ${name} ${/exe=([^\n]*?)(?: launcher|\n)/.exec(run)?.[1]?.split('/').pop() || ''}: ${graphicsOf(run) || '-'}`); }
  }
}
console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
