// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// UEVR's parts for a game, as data (tools/catalog/flat2vr_import.py writes uevrpacks.json). Most games
// take the newest official nightly, which most profiles are made for, and a profile from
// uevr-profiles.com or a GitHub release. A profile can name the UEVR build it needs.
import PACKS from './uevrpacks.json';
import {liveFix} from './fixes.js';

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

export const uevrPack = game => liveFix('uevrpacks', game.k) || PACKS[game.k] || null;
export const profileUrl = archive => `https://firebasestorage.googleapis.com/v0/b/uevrprofiles.appspot.com/o/${encodeURIComponent(`profiles/${archive}`)}?alt=media`;
/** The top of a UEVR profile has its settings or its scripts. */
export const isUevrProfile = names => names.some(name => /^(config\.txt|cameras\.txt|scripts)$/i.test(name));
