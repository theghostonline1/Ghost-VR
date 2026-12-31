// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Where a game's pictures live. PS4 art comes from Sony's title metadata folder (the catalog holds
// its name), PS5 art from the PlayStation Store's image server (the catalog holds both paths, asked
// for at the size shown; PS4 games Sony's metadata lacks use it too), Steam art from Steam's CDN,
// Viveport art from Viveport's store (wide pictures only), Quest art from VRDB and Meta art from OculusDB,
// which keep it as WebP: wsrv.nl hands it over as a JPEG, the only kinds the image loader reads besides PNG. A Steam
// game's hero has a hashed name that only Steam's store API knows, so it is asked for when a game
// first gets focus and remembered.
import {Http} from '@ps5-react/core';
import {gameByKey, steamId} from './catalog/index.js';
import WIDE from './data/landscape.json';
import {roomRunning} from './data/vrview.js';

const cover = () => (Boolean(roomRunning()) ? 640 : 440);   // how wide a cover is asked for: the loft draws them half as big again

const SONY = 'http://gs2-sec.ww.prod.dl.playstation.net/gs2-sec/appkgo/prod/';
const STEAM = 'https://shared.cloudflare.steamstatic.com/store_item_assets/steam/apps/';
const PS_STORE = 'https://image.api.playstation.com/vulcan/';
const VIVE = 'https://www.viveport.com/media/catalog/product/cache/dd44ab9591c40efc99bce320df9a7888/';
const META_JPEG = 'https://wsrv.nl/?output=jpg&q=82&url=oculusdb.rui2015.me/cdn/images/';
const VRDB_JPEG = 'https://wsrv.nl/?output=jpg&q=82&url=static2.vrdb.app/images/';

/** Store art ("<cover>|<hero>", image server paths or full URLs) as [cover, hero, square] URLs at a
 * width; the cover is square when it starts with '#'. */
function storeArt(text, width) {
  const [cover = '', hero = ''] = text.split('|');
  const url = path => (path ? `${/^https?:/.test(path) ? path : PS_STORE + path}?w=${width}&thumb=false` : null);
  return [url(cover.replace(/^#/, '')), url(hero), cover.startsWith('#')];
}

/** A Viveport game's [cover, hero, square] from the picture suffixes the catalog holds; a square
 * cover (its app icon) starts with '#'. */
function viveArt(game) {
  const sku = game.i.vive;
  const [cover = '', hero = ''] = game.a.split('|');
  const url = part => (!part ? null : /^https?:/.test(part) ? part : `${VIVE}${sku[0]}/${sku[1]}/${sku}.${part}`);
  return [url(cover.replace(/^#/, '')), url(hero), cover.startsWith('#')];
}

/** A VRDB picture ("q:<portrait>|<hero>", '#' before a square cover) as a JPEG at a width. */
function vrdbArt(game, part, width) {
  const id = game.a.slice(2).split('|')[part].replace(/^#/, '');
  return id ? `${VRDB_JPEG}${id}.webp&w=${width}` : null;
}

// A PS4 tmdb folder: every PS4 game's own, and a community port of a PS4 game shows its Sony art too
// (DRIVECLUB through DriveClub Recomp, tools/catalog/community.json art_ps4).
const TMDB_FOLDER = /^[A-Z]{4}\d{5}_00\/\d+\/i_[0-9a-f]+$/;
const tmdb = game => Boolean(game.a) && !game.a.startsWith('~') && (game.t === 'psvr' || TMDB_FOLDER.test(game.a));
const storeText = game => (game.a || '').replace(/^~/, '');

/** The card picture: a PS4 icon0 or Meta cover (square), a PS5 or Steam portrait capsule, a Viveport
 * or Steam header picture (wide, with its aspect). */
export function coverOf(game) {
  if (!game) return null;
  if (game.a?.startsWith('=')) return coverOf(gameByKey(game.a.slice(1)));   // a better picture of another version
  if (tmdb(game)) return {uri: `${SONY}${game.a}/i/icon0.png`, square: true};
  if (game.t === 'psvr' || game.t === 'ps5vr') {
    const [uri, , square] = storeArt(storeText(game), cover());
    return uri ? {uri, square} : null;
  }
  const appid = steamId(game);
  if (appid) {
    if (game.a === '-') return null;
    if (game.a && game.a.startsWith('!')) return {uri: `${STEAM}${appid}/${game.a.slice(1)}`, aspect: 460 / 215};
    return {uri: `${STEAM}${appid}/${game.a || 'library_600x900.jpg'}`};
  }
  if (!game.a || game.a === '-') return null;
  if (game.a.startsWith('u:')) return {uri: game.a.slice(2)};
  if (game.i?.vive) {
    const [uri, , square] = viveArt(game);
    return uri ? (square ? {uri, square} : {uri, aspect: 16 / 9}) : null;
  }
  if (game.a.startsWith('q:')) {
    const uri = vrdbArt(game, 0, cover());
    return uri ? (game.a[2] === '#' ? {uri, square: true} : {uri}) : null;
  }
  const app = game.a.startsWith('o:') ? game.a.slice(2) : game.a === 'o' && (game.i?.meta || game.i?.quest);
  return app ? {uri: `${META_JPEG}${app}&w=${cover()}`, square: true} : null;
}

/** A game's landscape picture, small enough for a page of them: Steam's 616x353 capsule (landscape.json has the ones
 * whose name is hashed), else its hero art at a card's size, or null. */
export function wideOf(game) {
  if (!game) return null;
  if (game.a?.startsWith('=')) return wideOf(gameByKey(game.a.slice(1)));
  if (tmdb(game)) return `${SONY}${game.a}/i/pic0.png`;
  if (game.t === 'psvr' || game.t === 'ps5vr') return storeArt(storeText(game), 640)[1];
  const appid = steamId(game);
  if (appid) return `${STEAM}${appid}/${WIDE[appid] || 'capsule_616x353.jpg'}`;
  if (game.a?.startsWith('q:')) return vrdbArt(game, 1, 640);
  return game.i?.vive && game.a && game.a !== '-' ? viveArt(game)[1] : null;
}

const heroCache = new Map();
const waiting = new Map();

/** {hero} URL, or null when the game has none; cached after the first answer. */
export function cachedHero(game) {
  return game ? heroCache.get(game.k) : undefined;
}

export function loadHero(game) {
  if (!game) return Promise.resolve(null);
  if (heroCache.has(game.k)) return Promise.resolve(heroCache.get(game.k));
  if (game.a?.startsWith('=')) {
    const donor = gameByKey(game.a.slice(1));
    return loadHero(donor).then(art => { heroCache.set(game.k, art); return art; });
  }
  const known = hero => {
    heroCache.set(game.k, hero ? {hero} : null);
    return Promise.resolve(heroCache.get(game.k));
  };
  if (tmdb(game)) return known(`${SONY}${game.a}/i/pic0.png`);
  if (game.t === 'psvr' || game.t === 'ps5vr') return known(storeArt(storeText(game), 1920)[1]);
  const appid = steamId(game);
  if (game.a?.startsWith('q:')) return known(vrdbArt(game, 1, 1920));
  if (!appid) return known(game.i?.vive && game.a && game.a !== '-' ? viveArt(game)[1] : null);
  if (!waiting.has(appid)) waiting.set(appid, fetchSteamAssets(appid).then(art => {
    heroCache.set(game.k, art);
    waiting.delete(appid);
    return art;
  }));
  return waiting.get(appid);
}

async function fetchSteamAssets(appid) {
  const query = {ids: [{appid}], context: {language: 'english', country_code: 'US', steam_realm: 1},
    data_request: {include_assets: true}};
  try {
    const response = await Http.request(
      `https://api.steampowered.com/IStoreBrowseService/GetItems/v1/?input_json=${encodeURIComponent(JSON.stringify(query))}`);
    if (!response.ok) return null;
    const item = (await response.json())?.response?.store_items?.[0];
    const assets = item?.assets;
    if (!assets) return null;
    const hero = assets.library_hero || assets.page_background;
    return hero ? {hero: `${STEAM}${appid}/${hero}`} : null;
  } catch {
    return null;
  }
}
