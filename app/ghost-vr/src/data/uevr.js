// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// UEVR's parts for a game, as data (tools/catalog/flat2vr_import.py writes uevrpacks.json). Most games
// take the newest official nightly, which most profiles are made for, and a profile from
// uevr-profiles.com or a GitHub release. A profile can name the UEVR build it needs. A game that needs more
// than a profile says so in its pack too (Ace Combat 7's first person, 12-16):
//   rev, says   the setup's version (ending in a number that only goes up) and what it does, for the game page: an older install is offered it
//   parts       files of other releases that go into the profile, as a mod recipe's parts (mods.js)
//   kit         our own scripts for the game, a folder of the app's uevr-scripts.zip (pc/uevr)
//   own         a mod its maker publishes where the app can't fetch it: the player puts the download in
//               <data>/mods or on a USB drive, and everything its installation asks for is done from it
import PACKS from './uevrpacks.json';
import {liveFix} from './fixes.js';
import {DATA_DIR} from './state.js';

export const UEVR_BUILD = {repo: 'praydog/UEVR-nightly', asset: 'uevr.zip'};
// Beside the game's program, until the shell copies it to %APPDATA%\UnrealVRMod\<program>.
export const UEVR_PROFILE = 'uevr-profile';

/* Every Unreal game at its highest settings: console commands UEVR runs from the profile's
 * user_script.txt as the game starts (UEVR CVarManager::execute_console_script). Scalability
 * groups at Epic (3), full screen percentage, and the flat-screen camera effects off (they read
 * as blur and noise in the lenses). Ours go first, so a profile's own lines still win. */
export const UEVR_TOP_SETTINGS = [
  '# Ghost VR: highest settings',
  'sg.ViewDistanceQuality 3', 'sg.AntiAliasingQuality 3', 'sg.ShadowQuality 3', 'sg.GlobalIlluminationQuality 3',
  'sg.ReflectionQuality 3', 'sg.PostProcessQuality 3', 'sg.TextureQuality 3', 'sg.EffectsQuality 3',
  'sg.FoliageQuality 3', 'sg.ShadingQuality 3', 'r.ScreenPercentage 100', 'r.MotionBlurQuality 0',
  'r.SceneColorFringeQuality 0', 'r.DepthOfFieldQuality 0', 'r.FilmGrain 0',
  '# Ghost VR: end',
];

/** A user_script.txt with no block of ours: the game keeps the graphics settings the player picks in it. */
export const withoutTopSettings = own => withTopSettings(own).split('\n').slice(UEVR_TOP_SETTINGS.length).join('\n');

/** A user_script.txt with our block first (an earlier block of ours replaced) and the profile's own lines after. */
export function withTopSettings(own) {
  const first = UEVR_TOP_SETTINGS[0], last = UEVR_TOP_SETTINGS.at(-1);
  let rest = own || '';
  const end = rest.indexOf(last);
  if (rest.startsWith(first) && end >= 0) rest = rest.slice(end + last.length).replace(/^\r?\n/, '');
  return [...UEVR_TOP_SETTINGS, rest].join('\n');
}

// Which profile a folder holds: our mark in it, 'base' for the pack's own, else the player's mod's name.
export const UEVR_WHOSE = '.ghostvr-profile';
export const UEVR_BASE = 'base';

const plain = text => String(text).toLowerCase().replace(/[ _-]+/g, ' ').trim();
/** Whether a file or folder name is a download of the pack's own mod ("UEVR Compatibility Mod-2387-release-1-2c-1783439063.7z"). */
export const isOwnDownload = (own, name) => plain(name).startsWith(plain(own.archive));
/** The newest of several downloads: Nexus puts the time a file was uploaded in its name, as seconds at the end or,
 * since 2026, as a date ("UEVR Compatibility Mod 2387 release-1.2c 2026-07-07T15-44Z QejIcGIPc.zip"). */
export function uploadedAt(name) {
  const date = /(\d{4}-\d\d-\d\d)T(\d\d)-(\d\d)Z/.exec(name);
  return date ? Date.parse(`${date[1]}T${date[2]}:${date[3]}:00Z`) / 1000 : Number(/(\d{9,})(?:\.\w+)?$/.exec(name)?.[1] || 0);
}

/** An ini with each "Key = Value" of `set` in it: the line there gets the value, a missing one is left out. */
export const withIni = (text, set) => set.reduce((out, pair) => {
  const [key, value] = pair.split('=').map(part => part.trim());
  return out.replace(new RegExp(`^([ \\t]*${key}[ \\t]*=[ \\t]*)[^\\r\\n]*`, 'm'), (_, start) => start + value);
}, text);

/** An installed game whose pack has a newer setup than the one it was installed with. */
export const uevrSetupBehind = (pack, info) => Boolean(pack?.rev && info && info.method === 'uevr' && info.uevr?.rev !== pack.rev);

/** What the game page says about a pack's own setup on this console: [text, tone] as its other mod lines. */
export function uevrSetupLines(pack, info) {
  if (!pack?.rev || info?.method !== 'uevr') return [];
  if (uevrSetupBehind(pack, info)) return [[`New for this game: ${pack.says} Press Update VR to get it.`, 'lit']];
  const {own} = pack;
  const lines = [];
  const {missing = [], own: has, own_error: error} = info.uevr;
  if (missing.length) lines.push([`Not all of it downloaded (${missing.join(', ')}). Press Reinstall VR to try again.`, 'warn']);
  if (error) lines.push([`${own.name}: ${error}.`, 'warn']);
  lines.push([pack.says, 'soft']);
  if (own && has) lines.push([`${own.name} by ${own.by} is in: ${own.gives}.`, 'lit']);
  else if (own) lines.push([`For ${own.gives}, download ${own.name} by ${own.by} from Nexus Mods, put the file in ${DATA_DIR}/mods or on a USB drive, then press Reinstall VR.`, 'soft']);
  return lines;
}

const setupNumber = pack => Number(/(\d+)$/.exec(pack?.rev || '')?.[1] || 0);
/** The live fixes' entry, unless the app carries a newer setup: the last good copy of the live fixes can be from
 * before this version (the first start after an update, or no internet). */
export function uevrPack(game) {
  const live = liveFix('uevrpacks', game.k), bundled = PACKS[game.k] || null;
  return live && setupNumber(live) >= setupNumber(bundled) ? live : bundled || live || null;
}
export const profileUrl = archive => `https://firebasestorage.googleapis.com/v0/b/uevrprofiles.appspot.com/o/${encodeURIComponent(`profiles/${archive}`)}?alt=media`;
/** The top of a UEVR profile has its settings or its scripts. */
export const isUevrProfile = names => names.some(name => /^(config\.txt|cameras\.txt|scripts)$/i.test(name));
