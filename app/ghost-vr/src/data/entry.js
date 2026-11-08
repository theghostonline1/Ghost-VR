// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's Home tile starts: the entry.ini the shell title reads at run time. Everything one
// game does differently from another is data in here, built from the class defaults below (one per
// VR method, COMPAT.md "Per-title data profiles") and the few per-game lines in gamedata.json.
import GAME_DATA from './gamedata.json';
import {liveFix} from './fixes.js';

/* Wine's own lines in every PC game's log: errors, the DLLs it loads, and each dialog's caption and
 * text (+dialog, and a message box's text: +msgbox). A game that stops at a small window of its own (Borderlands 2 VR 258x108, PAYDAY 2
 * 318x114, reports 37, 42, 50) is at a dialog nobody can press, and the log didn't say which. */
export const WINEDEBUG = 'err+all,+loaddll,+dialog,+msgbox';
export const OLD_WINEDEBUG = ['err+all,+loaddll'];

// vulkan-1 from Wine, never a copy beside the game: an old Windows Vulkan loader there was picked first
// (the program's folder) and can't reach the console's driver; SUPERHOT VR's 2017 one crashed at its
// +0xb1e1 when DXVK asked for Vulkan (report 100).
const OVERRIDES = 'd3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;vulkan-1=b';
export const OVERRIDES_ADDED = ['vulkan-1=b'];

// REFramework: its VR in RE2/RE3 is made for its first-person mode (user, 11-08: on by default; RE2 in
// third person lost Leon's body in REFramework's normal stereo mode, 11-02). RE7/RE8 are first person
// already and ignore the key.
export const REFW_SETTINGS = ['re2_fw_config.txt VR_ForceAntiAliasing=false', 're2_fw_config.txt FirstPerson_Enabled=true'];
/** Class settings added since a tile was made: put in its [settings] once, unless it names that key. */
export const SETTINGS_ADDED = {refw: ['re2_fw_config.txt FirstPerson_Enabled=true']};

export const CLASS = {
  openvr: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
  openxr: {overrides: '', env: [], settings: []},
  uevr: {overrides: 'version=n,b', env: [], settings: []},
  refw: {overrides: 'dinput8=n,b;mfreadwrite=n', env: [], settings: REFW_SETTINGS},
  realvr: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
  mod: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
};

const COMMON_ENV = ['MESA_VK_WSI_HEADLESS_SWAPCHAIN=true', 'DXVK_CONFIG=dxvk.allowMemoryOvercommit=True'];

// prospero-win's two Wine builds; a method that hasn't run on the newer one stays on its first.
export const RUNTIME = {refw: 'pw020', default: 'kit012'};

export const gameData = key => liveFix('gamedata', key) || GAME_DATA[key] || {};

/** One game's entry from what the install found: dir, exe, method, source, tile. */
export function makeEntry(game, found) {
  const data = gameData(game.k);
  const klass = CLASS[found.method];
  const overrides = [OVERRIDES, klass.overrides, found.overrides, data.overrides].filter(Boolean).join(';');
  const entry = {
    id: found.tile,
    profile: data.profile || found.tile.toLowerCase(),
    name: game.n,
    dir: found.dir,
    exe: data.exe || found.exe,
    launcher: data.launcher || '',
    method: found.method,
    runtime: data.runtime || RUNTIME[found.method] || RUNTIME.default,
    overrides,
    args: data.args || found.args || '',
    graphics: data.graphics || found.graphics || '',
    winedebug: WINEDEBUG,
    steam_appid: game.i?.steam ? String(game.i.steam) : '',
    steam_dir: data.steam_dir || found.steam_dir || '',
    dlc_prefix: data.dlc_prefix || '',
    env: [...COMMON_ENV, ...klass.env, ...(data.env || [])],
    settings: [...klass.settings, ...(data.settings || [])],
    addon: data.addon || null,
  };
  return entry;
}

const clean = value => String(value ?? '').replace(/[\r\n]+/g, ' ').trim();

/** The ini text; the shell's reader takes one "key = value" per line, in sections. */
export function entryIni(entry) {
  const lines = ['[game]'];
  for (const key of ['id', 'profile', 'name', 'dir', 'exe', 'launcher', 'method', 'runtime', 'overrides', 'args',
    'graphics', 'winedebug', 'steam_appid', 'steam_dir', 'dlc_prefix']) {
    lines.push(`${key} = ${clean(entry[key])}`);
  }
  lines.push('', '[env]', ...entry.env.map(clean));
  lines.push('', '[settings]', ...entry.settings.map(clean));
  if (entry.addon) {
    lines.push('', '[addon]');
    for (const key of ['dir', 'mark', 'name', 'kit']) lines.push(`${key} = ${clean(entry.addon[key])}`);
  }
  return `${lines.join('\n')}\n`;
}

/** The tile's param.json, from prospero-win's as PS5XR's titles need it (attribute values taken from
 * a PS VR2 game: without them Hmd2 reports the headset as not worn). */
export function paramJson(game, id) {
  const label = id.slice(4);
  const content = `UP9000-${id}_00-${(`GHOSTVR${label}${'0'.repeat(16)}`).slice(0, 16)}`;
  return `${JSON.stringify({
    ageLevel: {default: 0},
    applicationCategoryType: 0,
    applicationDrmType: 'free',
    attribute: 0x62000000,
    attribute2: 0,
    attribute3: 0x4080c40,
    conceptId: label,
    contentBadgeType: 1,
    contentId: content,
    contentVersion: '01.000.000',
    downloadDataSize: 256,
    gameIntent: {permittedIntents: [{intentType: 'launchActivity'}]},
    localizedParameters: {defaultLanguage: 'en-US', 'en-US': {titleName: game.n}},
    masterVersion: '01.00',
    pubtools: {creationDate: '2026-09-08 00:00:00', toolVersion: '2.00'},
    requiredSystemSoftwareVersion: '0x0000000000000000',
    sdkVersion: '0x0000000000000000',
    titleId: id,
    versionFileUri: '',
  }, null, 2)}\n`;
}
