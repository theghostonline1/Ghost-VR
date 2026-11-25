// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A report's evidence (app/ghost-vr/src/data/evidence.js): the player's words count as the server counts them
// (tools/compat_server.py, NOTE_MIN letters and digits), the picker takes up to 4 screenshots and one clip that
// fits the showcase's limits (a second clip replaces the first, a press again takes one out), and sendEvidence
// posts each picked screenshot as gv-tool's base64 JPEG to /reports/<id>/screenshot with the console, then sends
// the clip through the showcase's upload filed under the report.
import {readFileSync, writeFileSync, mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, dirname} from 'node:path';
import {fileURLToPath} from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const source = join(here, '../../app/ghost-vr/src/data');
const temp = mkdtempSync(join(tmpdir(), 'gv-evidence-'));
const files = new Map();
const posts = [], tools = [], clips = [];
globalThis.__gv = {
  FileSystem: {exists: p => files.has(p), readFile: p => { if (!files.has(p)) throw new Error('none'); return files.get(p); },
    writeFile: (p, t) => files.set(p, t), remove: p => files.delete(p), mkdir: () => {}},
  Http: {request: async (url, opts) => { posts.push({url, body: JSON.parse(opts.body)}); return {ok: true, status: 200, json: async () => ({ok: true, name: 'shot-1.jpg'})}; }},
  tool: async (verb, args) => { tools.push({verb, args}); if (verb === 'shot') files.set(args.out, 'BASE64JPEG'); return {}; },
  sendClip: async (game, clip, onProgress, job, report) => { clips.push({clip: clip.name, report}); onProgress(0.5); },
};
writeFileSync(join(temp, 'evidence.mjs'), readFileSync(join(source, 'evidence.js'), 'utf8')
  .replace("import {FileSystem, Http} from '@ps5-react/core';", 'const {FileSystem, Http} = globalThis.__gv;')
  .replace("import {DATA_DIR, note} from './state.js';", "const DATA_DIR = '/data/ghostvr', note = () => {};")
  .replace("import {ON_CONSOLE} from './console.js';", 'const ON_CONSOLE = true;')
  .replace("import {tool} from './engine.js';", 'const tool = (...a) => globalThis.__gv.tool(...a);')
  .replace("import {consoleId} from './works.js';", "const consoleId = () => 'c'.repeat(32);")
  .replace("import {MAX_BYTES, MAX_SECONDS, listClips, sendClip, titlesOf} from './showcase.js';",
    "const MAX_BYTES = 600 * 1024 * 1024, MAX_SECONDS = 900, listClips = async () => [], titlesOf = () => ['CUSA12392'];\n" +
    'const sendClip = (...a) => globalThis.__gv.sendClip(...a);'));
const m = await import(join(temp, 'evidence.mjs'));

let failed = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) failed += 1; };
expect('"it froze" is not enough', !m.noteEnough('it froze'));
expect('spaces and dots don\'t count', !m.noteEnough('. . . . . . . . . . . . a'));
expect('a sentence is', m.noteEnough('The picture freezes after the countdown'));
expect('other alphabets count too', m.noteEnough('画面がカウントダウンの後に止まる'));
const shot = n => ({kind: 'shot', path: `/user/av_contents/photo/NPXS40087/CUSA12392/04e/2026112${n}_101010_00000001.jxr`, name: `2026112${n}_101010_00000001.jxr`});
const clip = (n, seconds = 30, bytes = 1e6) => ({kind: 'clip', path: `/v/${n}.webm`, name: `2026112${n}_101010_00000001.webm`, seconds, bytes});
let picked = [];
for (let i = 0; i < 6; i++) picked = m.pick(picked, shot(i));
expect('up to 4 screenshots', picked.length === 4);
picked = m.pick(picked, clip(1));
picked = m.pick(picked, clip(2));
expect('one clip: a second one replaces the first', picked.filter(p => p.kind === 'clip').length === 1 && picked.some(p => p.path === '/v/2.webm'));
expect('a clip over 15 minutes isn\'t taken', m.pick([], clip(3, 1000)).length === 0);
picked = m.pick(picked, shot(0));
expect('pressing a picked one takes it out', !picked.some(p => p.path === shot(0).path) && picked.length === 4);
let progress = [];
const sent = await m.sendEvidence({k: 'ps4:CUSA12392', n: 'ASTRO BOT'}, 418, [shot(1), shot(2), clip(5)], f => progress.push(f));
await new Promise(r => setTimeout(r, 10));
expect('each screenshot made a JPEG by gv-tool shot, under the game\'s titles',
  tools.filter(t => t.verb === 'shot').length === 2 && tools.every(t => t.args.titles === 'CUSA12392'));
expect('each one posted to /reports/418/screenshot with the console, as gv-tool wrote it',
  posts.length === 2 && posts.every(p => p.url.endsWith('/reports/418/screenshot?console=' + 'c'.repeat(32)) && p.body.data === 'BASE64JPEG'));
expect('the base64 file is removed after', !files.has('/data/ghostvr/cache/clips/send.b64'));
expect('the clip goes through the showcase upload filed under report 418', clips.length === 1 && clips[0].report === 418);
expect('its progress and its end are told', progress.includes(0.5) && progress.includes(1) && sent.shots === 2 && sent.clip);
console.log(failed ? `test_evidence: ${failed} FAILED` : 'test_evidence: all ok');
process.exit(failed ? 1 : 0);
