// SPDX-License-Identifier: GPL-3.0-or-later
// app/ghost-vr/src/data/launchfile.js: a shortcut or batch file a player picks in Add from a folder (Discord suggestion
// 1572174627155873842, impurfect): the program and arguments read out of it and mapped into the game's folder. The
// shortcut goes through the real gv-tool (engine/out/gv-tool, built by tests/run.sh's tool tests).
import {mkdtempSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {spawnSync} from 'node:child_process';

const repo = join(dirname(fileURLToPath(import.meta.url)), '../..');
const temp = mkdtempSync(join(tmpdir(), 'gv-launchfile-'));
let fails = 0;
const expect = (what, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`); if (!ok) fails++; };

const gvTool = join(repo, 'engine/out/gv-tool');
globalThis.__lf = {
  read: path => readFileSync(path, 'utf8'),
  tool: async (name, args) => {
    const request = `GVT1\n${name}\n${Object.entries(args).map(([k, v]) => `${k}=${v}`).join('\n')}\n\n`;
    const out = spawnSync(gvTool, {input: request}).stdout.toString().trim();
    if (!out.startsWith('ok ')) throw new Error(out.replace(/^fail /, ''));
    return JSON.parse(out.slice(3));
  },
};
const source = readFileSync(join(repo, 'app/ghost-vr/src/data/launchfile.js'), 'utf8')
  .replace("import {FileSystem} from '@ps5-react/core';", 'const FileSystem = {readFile: path => globalThis.__lf.read(path)};')
  .replace("import {tool} from './engine.js';", 'const tool = (name, args) => globalThis.__lf.tool(name, args);');
writeFileSync(join(temp, 'launchfile.mjs'), source);
const {parseBat, resolveProgram, readLaunchFile, cleanArgs, LAUNCH_FILE} = await import(pathToFileURL(join(temp, 'launchfile.mjs')).href);

// batch files as players write them
const bat = text => parseBat(text);
expect('plain: program and arguments', JSON.stringify(bat('Game.exe -vr -force-d3d11')) === JSON.stringify({program: 'Game.exe', args: '-vr -force-d3d11'}));
expect('@echo off, cd /d "%~dp0", then a quoted program', JSON.stringify(bat('@echo off\r\ncd /d "%~dp0"\r\n"%~dp0Binaries\\Win64\\Game.exe" -vr\r\n')) ===
  JSON.stringify({program: 'Binaries\\Win64\\Game.exe', args: '-vr'}));
expect('start with a title and /d', JSON.stringify(bat('start "" /d "%~dp0" /high "Game.exe" -dx11 -vr')) === JSON.stringify({program: 'Game.exe', args: '-dx11 -vr'}));
expect('start without a title', bat('start Game.exe -vr')?.program === 'Game.exe');
expect('rem, ::, set and pause lines skipped', bat('rem start it\n:: in VR\nset X=1\nGame -vr\npause')?.program === 'Game.exe');
expect('quoted arguments kept as written', bat('Game.exe "-ini:Engine:[Core]:A=1" -vr')?.args === '"-ini:Engine:[Core]:A=1" -vr');
expect('a batch file that starts no program', bat('@echo off\npause\n') === null);
expect('a line that opens a document is passed over', bat('notes.txt\nGame.exe -vr')?.program === 'Game.exe');

// into the folder
const exes = ['Kayak.exe', 'Kayak_VR/Binaries/Win64/Kayak_VR-Win64-Shipping.exe', 'Tools/Setup.exe', 'Engine/Game.exe', 'Other/Game.exe'];
expect('relative from the file\'s folder', resolveProgram('Kayak_VR\\Binaries\\Win64\\Kayak_VR-Win64-Shipping.exe', 'start.bat', exes) === 'Kayak_VR/Binaries/Win64/Kayak_VR-Win64-Shipping.exe');
expect('relative with ..', resolveProgram('..\\Kayak.exe', 'Tools/run.bat', exes) === 'Kayak.exe');
expect('absolute PC path: its end that is a program here', resolveProgram('C:\\Games\\Kayak VR\\Kayak_VR\\Binaries\\Win64\\Kayak_VR-Win64-Shipping.exe', 'Kayak.lnk', exes) === 'Kayak_VR/Binaries/Win64/Kayak_VR-Win64-Shipping.exe');
expect('any case', resolveProgram('c:\\x\\KAYAK.EXE', 'a.lnk', exes) === 'Kayak.exe');
expect('by name when only one program has it', resolveProgram('D:\\elsewhere\\Setup.exe', 'a.lnk', exes) === 'Tools/Setup.exe');
expect('two programs of that name: none guessed', resolveProgram('D:\\elsewhere\\Game.exe', 'a.lnk', exes) === null);
expect('.. above the folder: none', resolveProgram('..\\..\\Kayak.exe', 'run.bat', exes) === null);
expect('the picker lists shortcuts and batch files', ['a.lnk', 'b.BAT', 'c.cmd'].every(n => LAUNCH_FILE.test(n)) && !LAUNCH_FILE.test('d.exe'));
expect('argument text: one line, single spaces', cleanArgs(' -vr\r\n  -dx11\t') === '-vr -dx11');

// whole files: a batch file and a shortcut Explorer made (ANSI link info, Unicode strings), through gv-tool
const root = join(temp, 'Kayak VR');
mkdirSync(join(root, 'Kayak_VR/Binaries/Win64'), {recursive: true});
writeFileSync(join(root, 'VR.bat'), '@echo off\r\nstart "" "%~dp0Kayak_VR\\Binaries\\Win64\\Kayak_VR-Win64-Shipping.exe" -vr -force-d3d11\r\n');
const u16 = text => Buffer.from(text, 'utf16le');
const str = text => Buffer.concat([Buffer.from([text.length & 0xff, text.length >> 8]), u16(text)]);
const base = Buffer.from('C:\\Games\\Kayak VR\\Kayak_VR\\Binaries\\Win64\\Kayak_VR-Win64-Shipping.exe\0', 'latin1');
const volume = Buffer.from([0x11, 0, 0, 0, 3, 0, 0, 0, 0x34, 0x12, 0, 0, 0x10, 0, 0, 0, 0]);
const info = Buffer.alloc(0x1c);
const infoSize = 0x1c + volume.length + base.length + 1;
[infoSize, 0x1c, 1, 0x1c, 0x1c + volume.length, 0, 0x1c + volume.length + base.length].forEach((v, i) => info.writeUInt32LE(v, i * 4));
const header = Buffer.alloc(0x4c);
header.writeUInt32LE(0x4c, 0);
Buffer.from([0x01, 0x14, 0x02, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46]).copy(header, 4);
header.writeUInt32LE(0x2 | 0x8 | 0x10 | 0x20 | 0x80, 0x14);
writeFileSync(join(root, 'Kayak VR.lnk'), Buffer.concat([header, info, volume, base, Buffer.from([0]),
  str('.\\Kayak_VR\\Binaries\\Win64\\Kayak_VR-Win64-Shipping.exe'), str('C:\\Games\\Kayak VR'), str('-vr  -windowed')]));
const found = ['Kayak_VR/Binaries/Win64/Kayak_VR-Win64-Shipping.exe'];
const fromBat = await readLaunchFile(root, 'VR.bat', found);
expect('a .bat: program and arguments', fromBat.exe === found[0] && fromBat.args === '-vr -force-d3d11');
const fromLnk = await readLaunchFile(root, 'Kayak VR.lnk', found);
expect(`a shortcut through gv-tool: program and arguments (${JSON.stringify(fromLnk)})`, fromLnk.exe === found[0] && fromLnk.args === '-vr -windowed');
writeFileSync(join(root, 'Broken.lnk'), Buffer.from('MZ not a shortcut'));
const broken = await readLaunchFile(root, 'Broken.lnk', found);
expect('a file that isn\'t a shortcut: a sentence, no program', !broken.exe && /couldn’t be read/.test(broken.error || ''));
writeFileSync(join(root, 'Elsewhere.bat'), 'D:\\Other\\Thing.exe -vr\r\n');
const elsewhere = await readLaunchFile(root, 'Elsewhere.bat', found);
expect('a program not in the folder: says so', !elsewhere.exe && /isn’t in this folder/.test(elsewhere.error || ''));

console.log(fails ? `${fails} FAILED` : 'launchfile: all passed');
process.exit(fails ? 1 : 0);
