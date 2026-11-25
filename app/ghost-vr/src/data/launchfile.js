// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A player's own launch arguments for a PC game (Discord suggestion 1572174627155873842, impurfect): some games need
// -vr or -force-d3d11 to start in VR, which PC players keep in a shortcut or a .bat. Add from a folder > Pick the
// .exe also lists .lnk, .bat and .cmd files: Ghost VR reads the program and its arguments out of the file and starts
// those itself (a tile runs one program, never a shortcut or a batch file). The game page's Launch arguments sets
// them by hand. Either way they're the record's custom_args, kept through a reinstall like the picked program, and
// go on the tile's args line after Ghost VR's own (entry.js makeEntry, tiles.js setCustomArgs).
import {FileSystem} from '@ps5-react/core';
import {tool} from './engine.js';

export const LAUNCH_FILE = /\.(lnk|bat|cmd)$/i;

/** Argument text fit for the tile's args line: one line, no control characters, single spaces, 500 at most. */
export function cleanArgs(text) {
  return String(text ?? '').replace(/[\u0000-\u001f\u007f]+/g, ' ').replace(/ {2,}/g, ' ').trim().slice(0, 500);
}

/** The tokens of a command line, as Windows splits these: spaces between, "..." holds spaces. Each token keeps its
 * text without quotes and where it ends in the line. */
export function splitCommand(line) {
  const tokens = [];
  let i = 0;
  while (i < line.length) {
    while (i < line.length && /\s/.test(line[i])) i++;
    if (i >= line.length) break;
    let text = '';
    let quoted = false;
    const start = i;
    while (i < line.length && (quoted || !/\s/.test(line[i]))) {
      if (line[i] === '"') quoted = !quoted;
      else text += line[i];
      i++;
    }
    tokens.push({text, start, end: i, quoted: line[start] === '"'});
  }
  return tokens;
}

const SKIP = /^(rem\b|::|:|echo\b|cd\b|chdir\b|pushd\b|popd\b|set\b|setlocal\b|endlocal\b|title\b|pause\b|exit\b|cls\b|goto\b|if\b|for\b|call\b|timeout\b|choice\b|color\b|mode\b|chcp\b)/i;
const HERE = /%~dp0\\?|%cd%\\?/gi;

/** The program a batch file starts and the arguments after it: the first line that runs something, `start` and its
 * window title and switches taken off. {program, args} or null. */
export function parseBat(text) {
  for (const raw of String(text || '').split(/\r?\n/)) {
    let line = raw.trim().replace(/^@/, '').trim();
    if (!line || SKIP.test(line)) continue;
    line = line.replace(HERE, '');
    const tokens = splitCommand(line);
    let at = 0;
    if (tokens[0]?.text.toLowerCase() === 'start') {
      at = 1;
      // a quoted first word with something after it is the window's title
      if (tokens[at]?.quoted && tokens.length > at + 1) at++;
      while (tokens[at]?.text.startsWith('/')) at += /^\/d$/i.test(tokens[at].text) ? 2 : 1;
    }
    const program = tokens[at];
    if (!program) continue;
    const name = program.text.replace(/\//g, '\\');
    if (!/\.exe$/i.test(name) && /\.[a-z0-9]{2,4}$/i.test(name)) continue;  // another script, a document
    return {program: /\.exe$/i.test(name) ? name : `${name}.exe`, args: line.slice(program.end).trim()};
  }
  return null;
}

const lower = path => path.toLowerCase();

/** `path` (Windows, as the file names it) as one of `exes` (the folder's programs, relative with '/'), or null: a
 * relative path from the file's own folder; an absolute one by its longest end that is a program here (C:\Games\
 * Kayak VR\Kayak_VR\Binaries\Win64\Kayak_VR-Win64-Shipping.exe -> Kayak_VR/Binaries/Win64/...); then a program of
 * that name, if it's the only one. */
export function resolveProgram(path, fileRel, exes) {
  if (!path) return null;
  const byLower = new Map(exes.map(exe => [lower(exe), exe]));
  const parts = path.replace(/\//g, '\\').split('\\').filter(Boolean);
  const absolute = /^[a-z]:/i.test(parts[0] || '') || /^\\\\/.test(path);
  if (!absolute) {
    const stack = fileRel.split('/').slice(0, -1);
    for (const part of parts) {
      if (part === '.') continue;
      if (part === '..') { if (!stack.length) return null; stack.pop(); continue; }
      stack.push(part);
    }
    const found = byLower.get(lower(stack.join('/')));
    if (found) return found;
  } else {
    for (let i = 1; i < parts.length; i++) {
      const found = byLower.get(lower(parts.slice(i).join('/')));
      if (found) return found;
    }
  }
  const name = lower(parts[parts.length - 1] || '');
  const same = exes.filter(exe => lower(exe.split('/').pop()) === name);
  return same.length === 1 ? same[0] : null;
}

/** The program and arguments in a shortcut or batch file at `root`/`rel` (a folder's program list in `exes`):
 * {exe, args} or {error} with a sentence for the player. */
export async function readLaunchFile(root, rel, exes) {
  const name = rel.split('/').pop();
  let tries = [];
  let args = '';
  if (/\.lnk$/i.test(rel)) {
    let info;
    try { info = await tool('lnk', {path: `${root}/${rel}`}); } catch (error) { return {error: `${name} couldn’t be read: ${error.message}`}; }
    tries = [info?.relative, info?.target].filter(Boolean);
    args = info?.args || '';
  } else {
    let text;
    try { text = FileSystem.readFile(`${root}/${rel}`); } catch { return {error: `${name} couldn’t be read`}; }
    const parsed = parseBat(text);
    if (!parsed) return {error: `${name} doesn’t start a program Ghost VR can find`};
    tries = [parsed.program];
    args = parsed.args;
  }
  for (const path of tries) {
    const exe = resolveProgram(path, rel, exes);
    if (exe) return {exe, args: cleanArgs(args)};
  }
  return {error: `${name} starts ${tries[tries.length - 1] || 'nothing'}, which isn’t in this folder`};
}
