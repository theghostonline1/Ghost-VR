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

export const uevrPack = game => liveFix('uevrpacks', game.k) || PACKS[game.k] || null;
export const profileUrl = archive => `https://firebasestorage.googleapis.com/v0/b/uevrprofiles.appspot.com/o/${encodeURIComponent(`profiles/${archive}`)}?alt=media`;
/** The top of a UEVR profile has its settings or its scripts. */
export const isUevrProfile = names => names.some(name => /^(config\.txt|cameras\.txt|scripts)$/i.test(name));
