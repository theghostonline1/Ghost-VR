// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Community VR mods for flat games, as recipes (modrecipes.json): where each mod's release is, which
// of its files go beside the game, and what the game then needs to start (its program, arguments, DLL
// overrides). install.js follows a recipe; no game has code of its own. research/01j-flat2vr.md says
// how a recipe is checked before it goes in.
import RECIPES from './modrecipes.json';
import {liveFix} from './fixes.js';

export const modRecipe = game => (game && liveFix('modrecipes', game.k)) || RECIPES[game?.k] || null;

/** Archives the unpacker opens; any other asset is a single file placed as it is. */
export const isArchive = name => /\.(zip|7z|rar)$/i.test(name);

/** The asset a part wants from a release, by its pattern. */
export const pickAsset = (release, part) => {
  const pattern = new RegExp(part.asset, 'i');
  return (release.assets || []).find(asset => pattern.test(asset.name)) || null;
};

/** Where a part's files go: the part itself, or each of its `places`, when one archive has files for several folders
 * (Titanfall 2 VR). It is downloaded and unpacked once. */
export const placesOf = part => (part.places ? part.places.map(place => ({...part, places: null, ...place})) : [part]);

/** The folders a recipe's own files get inside the game's. */
export const partFolders = recipe => (recipe?.parts || []).flatMap(placesOf).map(place => place.to).filter(to => to && to.split('/')[0] !== 'bin');

const lower = text => String(text).toLowerCase();

/** Whether a file of a part (its path inside the part, '/'-separated) is taken: all of them when the
 * part names none, else the named files and everything under a named folder. */
export function takes(part, rel) {
  if (!part.files) return true;
  const path = lower(rel);
  return part.files.some(name => path === lower(name) || path.startsWith(`${lower(name)}/`));
}

export const keeps = (part, rel) => (part.keep || []).some(name => lower(rel) === lower(name));

/** The recipe's program among the ones in the folder: its name, or its path from the end. */
export function recipeExe(recipe, exes) {
  if (!recipe?.exe) return null;
  const want = lower(recipe.exe);
  return exes.find(({path}) => lower(path) === want || lower(path).endsWith(`/${want}`))?.path || null;
}
