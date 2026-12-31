// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Games that ask their publisher for the licence, set up by Playden. An EA game (the Steam copy too) starts only when
// the EA app answers it. Playden signs the player in to EA, downloads their game and puts its own EA component beside
// the program; the game's tile here then runs as Playden's user, so that component can read the sign-in it left there
// (pc/vrtitle/patches/0026). Nothing of Playden's is copied, changed or taken along: Ghost VR reads the list of what it
// placed and adds the DLL overrides those files need. grinard0 worked this out for Titanfall 2 VR (Ghost-VR issue 27).
import {FileSystem} from '@ps5-react/core';

/** What Playden writes beside the program: {"version":1,"placed":{"<file>":"<sha256>"},"credential":"<file>"}. */
export const PLAYDEN_MARK = '.playden-publisher-stage';

/** Where Playden installs games, on the console's drive, an M.2 and USB drives. */
export const PLAYDEN_ROOTS = ['/data/playden-games', ...['ext0', 'ext1', ...Array.from({length: 8}, (_, i) => `usb${i}`)].map(drive => `/mnt/${drive}/playden/games`)];

/** The files Playden placed in the folder of a game's program, or null when it isn't one of these games. */
export function publisherFiles(root) {
  try {
    const record = JSON.parse(FileSystem.readFile(`${root}/${PLAYDEN_MARK}`));
    return record?.placed && typeof record.placed === 'object' ? Object.keys(record.placed) : null;
  } catch {
    return null;
  }
}

/** The DLL overrides that load them: EA's 64-bit games reach the component through wintrust.dll, 32-bit ones through
 * winhttp.dll. `taken`: overrides the game has already, whose names aren't said twice. */
export function publisherOverrides(files, taken = '') {
  const named = new Set(String(taken).split(';').flatMap(one => one.split('=')[0].split(',')).map(name => name.trim().toLowerCase()));
  const placed = new Set((files || []).map(file => file.slice(file.lastIndexOf('/') + 1).toLowerCase()));
  return ['wintrust', 'winhttp'].filter(name => placed.has(`${name}.dll`) && !named.has(name)).map(name => `${name}=n,b`).join(';');
}

/** The copy of a game Playden has set up: the folder with its program and Playden's list in it, or null. */
export function playdenCopy(exe, roots = PLAYDEN_ROOTS) {
  for (const root of roots) {
    let names = [];
    try { names = FileSystem.readDir(root).filter(entry => entry.isDirectory && !entry.name.startsWith('.')).map(entry => entry.name); } catch { continue; }
    for (const name of names.sort()) {
      const path = `${root}/${name}`;
      if (FileSystem.exists(`${path}/${exe}`) && publisherFiles(path)) return path;
    }
  }
  return null;
}

/** The language of a Titanfall 2 copy, as EA's installer writes it to Locale: its archives' lists are named after it
 * (vpk/frenchclient_frontend.bsp.pak000_dir.vpk). English is there beside another language, never the other way round. */
const LOCALES = {english: 'en_US', french: 'fr_FR', german: 'de_DE', italian: 'it_IT', spanish: 'es_ES', mspanish: 'es_MX', polish: 'pl_PL',
  portuguese: 'pt_BR', russian: 'ru_RU', japanese: 'ja_JP', tchinese: 'zh_TW'};
export function archiveLocale(root) {
  let names = [];
  try { names = FileSystem.readDir(`${root}/vpk`).map(entry => /^([a-z]+)client_frontend\.bsp\.pak000_dir\.vpk$/.exec(entry.name)?.[1]); } catch { return null; }
  const found = names.filter(name => LOCALES[name]);
  return LOCALES[found.find(name => name !== 'english') || found[0]] || null;
}
