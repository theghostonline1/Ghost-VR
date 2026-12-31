// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A Quest game's own data folders. Ports and emulators ask the player to copy files to the headset's storage
// (Download/vcop.zip for Port0r's Virtua Cop 647, Doom3Quest/base, JKXR/base, Android/data/<package>/files);
// players put the same folders beside the APK. Venture keeps the headset's storage in the tile's Wine prefix,
// so the game never saw them ("epr-17166b.12 NOT FOUND (tried in vcop)").
//
// Each of those folders gets a link in that storage. A PS5 title can't make symbolic links: prospero-win's Wine
// keeps them in a file, .pw-symlinks, in the directory the link is in (wine/ps5/pw_wine_cwd.h: NAME, a tab, the
// target, one a line), and reads it the first time a name isn't found there. Nothing is copied, files added to a
// linked folder later are seen at once, and what the game saves there is in the player's folder.
import {FileSystem} from '@ps5-react/core';
import {DATA_DIR, note} from './state.js';

export const LINK_TABLE = '.pw-symlinks';
// Wine keeps 64 links in all, and the prefix has its own (dosdevices, the user's folders).
export const MAX_LINKS = 24;
// It reads 4096 bytes of a table and no more.
const MAX_TABLE = 4000;
const bytesOf = value => encodeURIComponent(value).replace(/%../g, '%').length;
const ACCOUNTS = 'drive_c/users/prospero/AppData/Local/Venture/data/users';

// A game's expansion and asset files (Android/obb). Venture publishes each in <install>/.obb/<account>: a hard link
// where it can make one, else a copy. A PS5 title can't, so the first start of The Thrill of the Fight 2 copied 2.1 GB
// behind a black screen at 4 MB a second (671: closed after 4 minutes, and the next start begins again), and Batman:
// Arkham Shadow had 17 GB to copy (634: it never got there). With a link to the file in place, Venture finds that the
// two are the same file and copies nothing. The few links Wine keeps go to the biggest; the rest are soon copied.
// A copy Venture finished gives way to a link too: Puzzling Places' (757) were copied again at a start a day later
// (Venture keeps a copy only while its record of both files still matches), 9.9 GB in 38 files behind a black screen.
// FILE_LINKS is the files' share; the links the game's data folders don't take (of MAX_LINKS) are theirs as well, so the
// two together never hold more than they did (Puzzling Places: 38 files, no data folders, all linked).
export const FILE_LINKS = 30;
export const SMALL_FILE = 4 * 1024 * 1024;
const PUBLISHED = '.obb';
const LEFT_COPY = /^\.obb-[0-9a-f]{12}$/;

const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const text = path => { try { return FileSystem.readFile(path); } catch { return ''; } };
const plain = name => !!name && !name.startsWith('.') && !/[\t\r\n/]/.test(name);
const folders = path => list(path).filter(entry => entry.isDirectory && plain(entry.name)).map(entry => entry.name);
/** A folder holding no file at any depth. One that can't be read isn't taken for empty: an empty one is removed. */
const hollow = (path, depth = 8) => {
  if (depth <= 0) return false;
  try {
    return (FileSystem.readDir(path) || []).every(entry => entry.isDirectory && hollow(`${path}/${entry.name}`, depth - 1));
  } catch {
    return false;
  }
};

/** The folders to show: {from: the player's folder, to: its place under the package's Venture data}. `homes` are the
 * folders the player's files are in (the APK's, and the game's top when the APK is below it). */
export function questFolders(homes, pkg) {
  const found = new Map();
  const add = (from, to) => { if (!found.has(to)) found.set(to, {from, to}); };
  for (const home of homes) {
    for (const name of folders(home)) {
      const path = `${home}/${name}`;
      // the package's own folder holds its expansion files (install.js questDataDir), and the APK may be in it
      if (name === pkg || homes.some(other => other === path || other.startsWith(`${path}/`))) continue;
      if (name.toLowerCase() === 'android') {
        // Venture keeps Android/data/<package> in a folder of its own and makes Android/obb itself
        for (const part of folders(path)) {
          if (part.toLowerCase() === 'obb') continue;
          for (const child of folders(`${path}/${part}`)) {
            const at = `${path}/${part}/${child}`;
            if (part.toLowerCase() === 'data' && child === pkg) folders(at).forEach(dir => add(`${at}/${dir}`, `external-data/${dir}`));
            else add(at, `external/Android/${part.toLowerCase()}/${child}`);
          }
        }
        continue;
      }
      // Android's storage doesn't mind the case of a name, a link does
      add(path, `external/${/^downloads?$/i.test(name) ? 'Download' : name}`);
    }
  }
  return [...found.values()].slice(0, MAX_LINKS);
}

/** What each directory's link table should say: a folder the game already filled keeps its files, and the links go
 * beside them, for what it lacks. Returns Map(directory -> [[name, target]]). */
export function questTables(base, wanted) {
  const tables = new Map();
  let count = 0;
  const place = (from, at, depth) => {
    const cut = at.lastIndexOf('/');
    if (FileSystem.exists(at)) {
      if (!hollow(at)) {
        const inside = list(at), own = new Set(inside.map(entry => entry.name));
        if (depth <= 0 || !inside.length) return;   // a file, or a folder that can't be read
        for (const entry of list(from)) {
          if (!plain(entry.name)) continue;
          if (entry.isDirectory || !own.has(entry.name)) place(`${from}/${entry.name}`, `${at}/${entry.name}`, depth - 1);
        }
        return;
      }
      FileSystem.removeTree(at);   // an empty one (Venture's external-data/files, or one the game made and found empty)
    }
    if (count >= MAX_LINKS) return;
    count += 1;
    const dir = at.slice(0, cut);
    if (!tables.has(dir)) tables.set(dir, []);
    tables.get(dir).push([at.slice(cut + 1), from]);
  };
  for (const {from, to} of wanted) place(from, `${base}/${to}`, 3);
  return tables;
}

/** Every link table there is under a package's Venture data (not inside what they link to: those are only names). */
function tablesUnder(path, depth = 6, found = []) {
  for (const entry of list(path)) {
    if (entry.name === LINK_TABLE && !entry.isDirectory) found.push(path);
    else if (entry.isDirectory && depth > 0) tablesUnder(`${path}/${entry.name}`, depth - 1, found);
  }
  return found;
}

function openDir(path, from) {
  FileSystem.mkdir(path, {recursive: true});
  // the game runs as another user than the app
  for (let dir = path; dir.length >= from.length; dir = dir.slice(0, dir.lastIndexOf('/'))) {
    try { FileSystem.chmod(dir, 0o777); } catch { /* not ours, so already the game's */ }
  }
}

/** Shows a Quest tile's data folders to its game, in `accounts`' storage (Venture keeps one for each Meta account and
 * one, "local", for nobody signed in). `prefix` is the tile's Wine prefix. Returns the folders' names. */
export function linkQuestStorage({prefix, homes, pkg, accounts}) {
  if (!/^[A-Za-z0-9._-]+$/.test(pkg || '')) return [];
  const wanted = questFolders(homes, pkg);
  for (const account of accounts) {
    const base = `${prefix}/${ACCOUNTS}/${account}/${pkg}`;
    const old = FileSystem.exists(base) ? tablesUnder(base) : [];
    if (!wanted.length && !old.length) continue;
    const tables = questTables(base, wanted);
    for (const dir of old) if (!tables.has(dir)) FileSystem.remove(`${dir}/${LINK_TABLE}`);
    for (const [dir, links] of tables) {
      let body = '', size = 0;
      for (const line of links.map(([name, target]) => `${name}\t${target}\n`)) {
        size += bytesOf(line);
        if (size > MAX_TABLE) break;
        body += line;
      }
      if (text(`${dir}/${LINK_TABLE}`) === body) continue;
      openDir(dir, `${prefix}/${ACCOUNTS}`);
      FileSystem.writeFile(`${dir}/${LINK_TABLE}`, body, {sync: true});
      try { FileSystem.chmod(`${dir}/${LINK_TABLE}`, 0o666); } catch { /* it can be read either way */ }
    }
  }
  return wanted.map(({to}) => to.replace(/^external\//, ''));
}

/** The links of a game's big files for one account: [[name, the file]], the biggest first, at most `room`. A copy the
 * game has written to (its <account>.copies.json says "written") stays; any other copy there gives way to the link. */
export function questFileLinks(home, account, files, room = FILE_LINKS) {
  const sizes = new Map(list(home).filter(entry => !entry.isDirectory).map(entry => [entry.name, entry.size || 0]));
  const there = new Map(list(`${home}/${PUBLISHED}/${account}`).map(entry => [entry.name, entry.isDirectory ? -1 : entry.size || 0]));
  let copies = {};
  try { copies = JSON.parse(text(`${home}/${PUBLISHED}/${account}.copies.json`)) || {}; } catch { /* none yet */ }
  const links = [];
  let size = 0;
  for (const name of files.filter(name => plain(name) && (sizes.get(name) || 0) >= SMALL_FILE).sort((a, b) => sizes.get(b) - sizes.get(a))) {
    if (there.get(name) === -1 || (there.has(name) && copies[name]?.written)) continue;
    const target = `../../${name}`;   // from the link's folder: a full path made the table too long for Batman's names
    size += bytesOf(`${name}\t${target}\n`);
    if (links.length >= room || size > MAX_TABLE) break;
    links.push([name, target]);
  }
  return {links, stale: links.map(([name]) => name).filter(name => there.has(name))};
}

/** The view another account made becomes this one's, as the Quest runtime's shim does at a start (jitmap.c meta_view):
 * signing in or out copies nothing again, and what the game keeps there stays with it. */
function moveView(home, account) {
  const views = `${home}/${PUBLISHED}`;
  if (FileSystem.exists(`${views}/${account}`)) return;
  const other = list(views).find(entry => entry.isDirectory && /^(local|[0-9a-f]{12})$/.test(entry.name))?.name;
  if (!other) return;
  FileSystem.rename(`${views}/${other}`, `${views}/${account}`);
  for (const record of ['copies.json', 'published.json']) {
    if (FileSystem.exists(`${views}/${account}.${record}`)) FileSystem.remove(`${views}/${account}.${record}`);
    if (FileSystem.exists(`${views}/${other}.${record}`)) FileSystem.rename(`${views}/${other}.${record}`, `${views}/${account}.${record}`);
  }
}

/** How many links the game's data folders have in its Venture data, every account's (linkQuestStorage's tables). */
export function dataLinks(prefix, pkg) {
  let count = 0;
  for (const account of folders(`${prefix}/${ACCOUNTS}`))
    for (const dir of tablesUnder(`${prefix}/${ACCOUNTS}/${account}/${pkg}`))
      count += text(`${dir}/${LINK_TABLE}`).split('\n').filter(Boolean).length;
  return count;
}

/** Lays those links for the account the game starts with, `room` at most. Returns how many there are. */
export function linkQuestFiles({home, files, account, room = FILE_LINKS}) {
  moveView(home, account);
  const dir = `${home}/${PUBLISHED}/${account}`, table = `${dir}/${LINK_TABLE}`;
  const {links, stale} = questFileLinks(home, account, files, room);
  if (!links.length) {
    if (FileSystem.exists(table)) FileSystem.remove(table);
    return 0;
  }
  for (const name of stale) FileSystem.remove(`${dir}/${name}`);   // a copy: half of one, an older version's, or a whole one
  const body = links.map(([name, target]) => `${name}\t${target}\n`).join('');
  if (text(table) === body) {
    // With the links there no big copy is started any more: one lying here is from a start that was closed
    for (const entry of list(`${home}/${PUBLISHED}`))
      if (!entry.isDirectory && LEFT_COPY.test(entry.name)) FileSystem.remove(`${home}/${PUBLISHED}/${entry.name}`);
  } else {
    openDir(dir, `${home}/${PUBLISHED}`);
    FileSystem.writeFile(table, body, {sync: true});
    try { FileSystem.chmod(table, 0o666); } catch { /* it can be read either way */ }
  }
  return links.length;
}

/** A Quest tile's package and the folders its player's files are in, from its entry (`--game "Z:\\..."`) and the
 * plan.json beside the APK; null for any other tile. */
export function questTile(title) {
  const ini = text(`${DATA_DIR}/games/${title}/entry.ini`);
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(ini)?.[1]?.trim() || '';
  if (value('method') !== 'quest') return null;
  const at = /--game "Z:([^"]+)"/i.exec(value('args'))?.[1];
  if (!at) return null;
  const home = at.replace(/\\/g, '/').replace(/\/+$/, '');
  const above = home.slice(0, home.lastIndexOf('/'));
  let pkg = '', files = [];
  try {
    const plan = JSON.parse(FileSystem.readFile(`${home}/plan.json`));
    pkg = plan.package || '';
    files = (plan.files || []).filter(file => file.kind === 'obb' || file.kind === 'asset').map(file => String(file.name));
  } catch {
    return null;
  }
  // install.js moves an APK into its <package> folder; the player's other folders are one up, beside ghostvr.json
  const homes = !FileSystem.exists(`${home}/ghostvr.json`) && FileSystem.exists(`${above}/ghostvr.json`) ? [above, home] : [home];
  return {pkg, homes, home, files, profile: value('profile') || title.toLowerCase()};
}

/** Every Quest tile's data folders, shown to its game (as the app starts, when a tile is made, at a Meta sign-in). */
export function refreshQuestStorage(titles, prefixes) {
  const key = text(`${DATA_DIR}/meta/account`).trim();
  const accounts = ['local', ...(/^[0-9a-f]{12}$/.test(key) ? [key] : [])];
  const shown = [];
  for (const title of titles) {
    const tile = questTile(title);
    if (!tile) continue;
    try {
      const prefix = `${prefixes}/${tile.profile}`;
      const names = linkQuestStorage({prefix, homes: tile.homes, pkg: tile.pkg, accounts});
      const room = FILE_LINKS + Math.max(0, MAX_LINKS - dataLinks(prefix, tile.pkg));
      const big = linkQuestFiles({home: tile.home, files: tile.files, account: accounts.at(-1), room});
      if (big) names.push(`${big} game file${big === 1 ? '' : 's'}`);
      if (names.length) shown.push(`${title} ${names.join(' ')}`);
    } catch (error) {
      note(`quest storage: ${title}: ${error?.message || error}`);
    }
  }
  if (shown.length) note(`quest storage: ${shown.join('; ')}`);
  return shown;
}
