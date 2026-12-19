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
import {feedFix, liveFix} from './fixes.js';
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

/* With AI upscaling in (upscaling.js) the game's own upscaler goes on by itself, drawing two thirds of each side: Unreal's
 * plugins are switched by these, and a game without one ignores its line. */
const UPSCALER_ON = {DLSS: ['r.NGX.Enable 1', 'r.NGX.DLSS.Enable 1'], FSR: ['r.FidelityFX.FSR2.Enabled 1', 'r.FidelityFX.FSR3.Enabled 1'], XeSS: ['r.XeSS.Enabled 1']};
const topBlock = (upscaler, inTurns, own, graphics = []) => {
  const on = UPSCALER_ON[upscaler], lines = UEVR_TOP_SETTINGS.slice(0, -1);
  if (own) return [lines[0], ...graphics, UEVR_TOP_SETTINGS.at(-1)];
  return [...(on ? lines.flatMap(line => (line === 'r.ScreenPercentage 100' ? ['r.ScreenPercentage 67', 'r.TemporalAA.Upsampling 1'] : [line])) : lines),
    ...(on || (inTurns ? UEVR_IN_TURNS : [])), ...graphics, UEVR_TOP_SETTINGS.at(-1)];
};

/* One eye a tick (eyes.js): the two would share one temporal history, which doubles every edge. FXAA in its place: the first
 * is Unreal 4's, the second Unreal 5's. With an AI upscaler in, which is temporal itself, they stay out. */
export const UEVR_IN_TURNS = ['r.PostProcessAAQuality 2', 'r.AntiAliasingMethod 1'];

/** A user_script.txt with no block of ours: the game keeps the graphics settings the player picks in it. */
export function withoutTopSettings(own) {
  const first = UEVR_TOP_SETTINGS[0], last = UEVR_TOP_SETTINGS.at(-1), text = own || '';
  const end = text.indexOf(last);
  return text.startsWith(first) && end >= 0 ? text.slice(end + last.length).replace(/^\r?\n/, '') : text;
}

/** A user_script.txt with our block first (an earlier block of ours replaced) and the profile's own lines after. `upscaler`: the
 * game's own one to switch on ('DLSS', 'FSR', 'XeSS'). `inTurns`: UEVR draws one eye at a time. `graphics`: the player's own
 * lines from the game's page (graphics.js), after ours; with `alone` those only, everything else as it is set in the game. */
export const withTopSettings = (own, upscaler, inTurns, graphics, alone) => [...topBlock(upscaler, inTurns, alone, graphics), withoutTopSettings(own)].join('\n');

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

// --- UEVR's own options ---------------------------------------------------------------------------
// UEVR writes every option it has to config.txt, so what its player changed is what differs from the profile that came
// with the game, or from UEVR's default (src/mods/VR.hpp, UObjectHook.hpp, vr/OverlayComponent.hpp, runtimes/OpenXR.hpp,
// master of 12-2026). Only what decides how a game plays is here: menu keys, overlays, the snap turn and the like are the
// player's own taste.
export const UEVR_DEFAULTS = {
  VR_RenderingMethod: 0, VR_SyncedSequentialMethod: 1, VR_ExtremeCompatibilityMode: false, VR_UncapFramerate: true, VR_DisableBlurWidgets: true,
  VR_DisableHDRCompositing: true, VR_DisableHZBOcclusion: true, VR_DisableInstanceCulling: true, VR_DesktopRecordingFix_V2: true, VR_EnableGUI: true,
  VR_PassDepthToRuntime: false, VR_DecoupledPitch: false, VR_DecoupledPitchUIAdjust: true, VR_LoadBlueprintCode: false, VR_2DScreenMode: false,
  VR_RoomscaleMovement: false, VR_RoomscaleMovementSweep: true, VR_SwapControllerInputs: false, VR_HorizontalProjectionOverride: 0, VR_VerticalProjectionOverride: 0,
  VR_GrowRectangleForProjectionCropping: false, VR_SynchronizationMode: 2, VR_ControllerPitchOffset: 0, VR_AimMethod: 0, VR_MovementOrientation: 0,
  VR_AimUsePawnControlRotation: false, VR_AimModifyPlayerControlRotation: false, VR_AimMPSupport: false, VR_AimInterp: true, VR_AimSpeed: 15, VR_DPadShifting: true,
  VR_DPadShiftingMethod: 4, VR_JoystickDeadzone: 0.2,   // 4: the one Ghost VR sets (tiles.js UEVR_DPAD), UEVR's own is 0
  VR_CameraForwardOffset: 0, VR_CameraRightOffset: 0, VR_CameraUpOffset: 0, VR_CameraFOVDistanceMultiplier: 0, VR_WorldScale: 1, VR_DepthScale: 1,
  VR_GhostingFix: false, VR_NativeStereoFix: false, VR_NativeStereoFixSamePass: true, VR_CustomZNear: 0.01, VR_EnableCustomZNear: false,
  VR_Compatibility_SplitScreen: false, VR_SplitscreenViewIndex: 0, VR_Compatibility_SceneView: false, VR_Compatibility_SkipPostInitProperties: false,
  VR_Compatibility_SkipUObjectArrayInit: false, VR_Compatibility_AHUD: false, VR_LerpCameraPitch: false, VR_LerpCameraYaw: false, VR_LerpCameraRoll: false,
  VR_LerpCameraSpeed: 1, VR_ControllersAllowed: true, UI_OverlayType: 0, UI_Distance: 2, UI_X_Offset: 0, UI_Y_Offset: 0, UI_Size: 2, UI_Cylinder_Angle: 90,
  UI_FollowView: false, UI_InvertAlpha: false, UObjectHook_EnabledAtStartup: false, UObjectHook_AttachLerpEnabled: true, UObjectHook_AttachLerpSpeed: 15,
};
/** UEVR writes 1.000000 where a profile says 1. */
export const sameValue = (a, b) => String(a) === String(b) || (String(a).trim() !== '' && Number(a) === Number(b));

/** A config.txt's options: {key: value}. */
export function uevrOptions(text) {
  const out = {};
  for (const line of String(text || '').split(/\r?\n/)) {
    const at = line.indexOf('=');
    if (at > 0) out[line.slice(0, at).trim()] = line.slice(at + 1).trim();
  }
  return out;
}
/** The text with these options in it; null takes one out, every other line stays. */
export function withUevrOptions(text, options) {
  const left = new Map(Object.entries(options));
  const lines = String(text || '').split(/\r?\n/).filter((line, i, all) => line || i < all.length - 1).flatMap(line => {
    const key = line.slice(0, line.indexOf('=')).trim();
    if (!left.has(key)) return [line];
    const value = left.get(key);
    left.delete(key);
    return value === null ? [] : [`${key}=${value}`];
  });
  for (const [key, value] of left) if (value !== null) lines.push(`${key}=${value}`);
  return lines.length ? `${lines.join('\n')}\n` : '';
}
/** The config.txt UEVR keeps for a player (`mine`) after their profile's next version: what still says what the last one did
 * follows the new one, the player's own choices and the options in `keep` stay. */
export function nextConfig(mine, last, next, keep = []) {
  const have = uevrOptions(mine), had = uevrOptions(last), now = uevrOptions(next), set = {};
  for (const key of new Set([...Object.keys(had), ...Object.keys(now)])) {
    const to = now[key] ?? UEVR_DEFAULTS[key];
    if (to === undefined || keep.includes(key) || sameValue(have[key], to)) continue;
    if (have[key] === undefined || sameValue(have[key], had[key] ?? UEVR_DEFAULTS[key])) set[key] = to;
  }
  return Object.keys(set).length ? withUevrOptions(mine, set) : mine;
}

// --- a setup and its version ------------------------------------------------------------------------

/** What a maker's own recipe puts in and how, in one line an install keeps, so a newer version shows as one. Undefined for
 * the app's own recipes: they take the newest release as they install, and pin no file. */
export function setupOf(recipe) {
  const files = [...(recipe?.parts || []), recipe?.backend, recipe?.profile].filter(file => file?.sha256);
  return files.length ? [recipe.exe, recipe.args, recipe.overrides,
    ...files.flatMap(file => [file.sha256.slice(0, 16), file.from, ...(file.files || []), ...(file.keep || [])])].filter(Boolean).join('|') : undefined;
}

/** An installed game whose pack has a newer setup than the one it was installed with. */
export const uevrSetupBehind = (pack, info) => Boolean(pack?.rev && info && info.method === 'uevr' && info.uevr?.rev !== pack.rev);

/** What the game page says about a pack's own setup on this console: [text, tone] as its other mod lines. */
export function uevrSetupLines(pack, info) {
  if (!pack?.rev || info?.method !== 'uevr') return [];
  if (uevrSetupBehind(pack, info)) return [[`${pack.says ? `New for this game: ${pack.says}` : 'This game’s profile has a newer version.'} Press Update VR to get it.`, 'lit']];
  const {own} = pack;
  const lines = [];
  const {missing = [], own: has, own_error: error} = info.uevr;
  if (missing.length) lines.push([`Not all of it downloaded (${missing.join(', ')}). Press Reinstall VR to try again.`, 'warn']);
  if (error) lines.push([`${own.name}: ${error}.`, 'warn']);
  if (pack.says) lines.push([pack.says, 'soft']);
  if (own && has) lines.push([`${own.name} by ${own.by} is in: ${own.gives}.`, 'lit']);
  else if (own) lines.push([`For ${own.gives}: get ${own.name} by ${own.by} from Nexus Mods, put it in ${DATA_DIR}/mods or on a USB drive, then Reinstall VR.`, 'soft']);
  return lines;
}

const setupNumber = pack => Number(/(\d+)$/.exec(pack?.rev || '')?.[1] || 0);
/** The live fixes' entry, unless the app carries a newer setup: the last good copy of the live fixes can be from
 * before this version (the first start after an update, or no internet). */
export function uevrPack(game) {
  const picked = feedFix('uevrpacks', game.k), bundled = PACKS[game.k] || null;
  if (picked) {   // a maker's own: its files are its version, and its name in a profile folder is its repository, or the app's when it's the same one
    const home = homeOf(picked);
    return {...picked, rev: setupOf(picked) || home, whose: home === homeOf(bundled) ? UEVR_BASE : home};
  }
  const live = liveFix('uevrpacks', game.k);
  return live && setupNumber(live) >= setupNumber(bundled) ? live : bundled || live || null;
}
const homeOf = pack => pack?.profile?.repo || pack?.profile?.nexus || pack?.archive;
/** The community profile in use for a game, by its repository, or undefined for the app's own. */
export const uevrPicked = game => homeOf(feedFix('uevrpacks', game.k));
export const profileUrl = archive => `https://firebasestorage.googleapis.com/v0/b/uevrprofiles.appspot.com/o/${encodeURIComponent(`profiles/${archive}`)}?alt=media`;
/** The top of a UEVR profile has its settings or its scripts. */
export const isUevrProfile = names => names.some(name => /^(config\.txt|cameras\.txt|scripts)$/i.test(name));
