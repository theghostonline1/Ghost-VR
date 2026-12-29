// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Everything behind the screens: night seen through a great coated lens (app/tools/night.py draws it), lit by
// whatever game has focus. Two lights run over the lens: low left in the game's VR type colour, high right in the
// most vivid colour of its art. Home, Mods and the game and mod pages show the game's art too, clear at the top
// right and melting into the night on the left and below (bg-veil is the night with that corner cut away). With no
// game in focus the lens has its own colours. The night and the art are layers the graphics chip draws under the rest,
// so new art fades in over the old without repainting a pixel of what is over it; nothing else here moves. The
// controller's light bar follows the type colour.
import {memo, useEffect, useRef, useState, useSyncExternalStore} from 'react';
import {View, Image, Controller, motion} from '@ps5-react/core';
import night from '../../assets/bg-night.png';
import black from '../../assets/bg-black.png';
import coat from '../../assets/bg-coat.png';
import near from '../../assets/bg-near.png';
import far from '../../assets/bg-far.png';
import veil from '../../assets/bg-veil.png';
import {coverOf, loadHero} from '../art.js';
import {typeOf} from '../theme.js';
import {prefs} from '../data/state.js';
import {theme} from './look.js';
import {WIDTH, HEIGHT, fromHD} from './resolution.js';
import {useLoft, windowSelected} from './loft.js';
import {createStore, useStore} from './store.js';

/** {game, color, hero, banner, bright}: the game the light comes from, its art colour, its hero art (or a mod's own
 * banner), and whether the screen shows the art itself or only its light. */
export const ambient = createStore({game: null, color: null, hero: null, banner: '', bright: false});

const colors = new Map();
let pending = null;

const broken = new Set();   // banners that didn't load
function gameArt(game, banner) {
  loadHero(game).then(art => {
    const now = ambient.get();
    if (now.game?.k === game.k && now.banner === banner) ambient.set({...now, hero: art?.hero || null});
  });
}
/** A picture that didn't load: a mod's own banner gives way to its game's art. */
function failedHero() {
  const {game, hero, banner} = ambient.get();
  if (!banner || hero !== banner) return;
  broken.add(banner);
  gameArt(game, banner);
}

/** Lights the backdrop for a game (call when focus settles on it); `banner` is a mod's own picture in place of the
 * game's, `bright` shows the art itself, not only its light. */
export function lightFor(game, {banner = '', bright = false} = {}) {
  const current = ambient.get();
  if (current.game?.k === game?.k && current.bright === bright && current.banner === banner) return;
  const known = game ? colors.get(game.k) : null;
  const own = broken.has(banner) ? '' : banner;
  ambient.set({game, color: known ?? null, hero: own || null, banner, bright});
  if (game && !own && bright) gameArt(game, banner);
  if (prefs.lightBar && game) {
    const [r, g, b] = typeOf(game).rgb;
    try { Controller.setLightBar({r, g, b}); } catch { /* a nicety */ }
  }
  const cover = coverOf(game);
  if (!game || known !== undefined || !cover || !Image.getColor) return;
  pending = game.k;
  Image.getColor(cover.uri).then(color => {
    colors.set(game.k, color);
    if (pending === game.k && ambient.get().game?.k === game.k) ambient.set({...ambient.get(), color});
  }, () => colors.set(game.k, null));
}

const FULL = {position: 'absolute', left: 0, top: 0, width: WIDTH, height: HEIGHT};
const ART = {position: 'absolute', right: 0, top: 0, width: fromHD(1500), height: fromHD(850)};   // clear of what bg-veil covers
const FADE = {type: 'tween', duration: 0.3, ease: 'easeOut'};

/** The night with the game's art over it: the next picture fades in over the last once it's there, then the last one goes.
 * Each picture is a layer (PS5 React docs/IMAGES.md): it fades on its own only right over another one, so all of them are
 * children of one view, the night first. */
function Art({uri, base}) {
  const id = useRef(0);
  const [layers, setLayers] = useState([]);   // [{id, uri, ready}], at most the last one and the next
  useEffect(() => {
    setLayers(now => (!uri ? (now.length ? [] : now) : now[now.length - 1]?.uri === uri ? now
      : [...now.filter(layer => layer.ready).slice(-1), {id: ++id.current, uri, ready: false}]));
  }, [uri]);
  const ready = done => setLayers(now => now.map(layer => (layer.id === done ? {...layer, ready: true} : layer)));
  const settled = done => setLayers(now => (now.length > 1 && now[now.length - 1].id === done ? now.slice(-1) : now));
  return (
    <View className="absolute inset-0">
      <Image layer source={base} resizeMode="stretch" style={FULL} />
      {layers.map(layer => (
        <motion.View key={layer.id} style={ART} initial={{opacity: 0}} animate={{opacity: layer.ready ? 1 : 0}}
          transition={prefs.motion ? FADE : {duration: 0}} onAnimationComplete={() => { if (layer.ready) settled(layer.id); }}>
          <Image layer source={{uri: layer.uri}} resizeMode="cover" onLoad={() => ready(layer.id)} onError={failedHero}
            style={{position: 'absolute', left: 0, top: 0, width: ART.width, height: ART.height}} />
        </motion.View>
      ))}
    </View>
  );
}

// A dedicated host layer keeps the window independent of menu geometry.
// Drop the previous selection immediately, including during an async load.
function LoftWindow({game, hero}) {
  const selected = useStore(windowSelected);
  const target = selected && prefs.art !== false && game?.k && !String(game.k).startsWith('type:') ? game : null;
  const [loaded, setLoaded] = useState(null);
  useEffect(() => {
    if (!target || hero) return undefined;
    let live = true;
    const timer = setTimeout(() => {
      loadHero(target).then(art => {
        if (live) setLoaded({key: target.k, uri: art?.hero});
      }, () => {});
    }, 90);
    return () => { live = false; clearTimeout(timer); };
  }, [target, hero]);
  if (!target) return null;
  const uri = hero || (loaded?.key === target.k && loaded.uri) || coverOf(target)?.uri;
  return uri ? <Image key={uri} layer source={{uri}} resizeMode="cover" onError={failedHero}
    style={{position: 'absolute', left: 0, top: 0, width: 640, height: 640}} /> : null;
}

export const Backdrop = memo(function Backdrop() {
  const {game, color, hero, bright} = useSyncExternalStore(ambient.subscribe, ambient.get);
  const type = typeOf(game), {night: starry, wash} = theme();
  const art = hero && bright && prefs.art !== false;
  const loft = useLoft();
  useEffect(() => () => { try { Controller.resetLightBar(); } catch { /* a nicety */ } }, []);
  if (loft) {
    // The pinned software renderer clears a cutout to premultiplied transparent
    // black. The native stereo compositor fills those pixels from the loft.
    return <View className="absolute inset-0" pointerEvents="none">
      <LoftWindow game={game} hero={hero} />
      <View className="absolute inset-0" style={{cutout: true}} />
    </View>;
  }
  return (
    <View className="absolute inset-0 bg-ink overflow-hidden" pointerEvents="none">
      <Art uri={art ? hero : null} base={starry ? night : black} />
      {art ? <Image source={veil} style={starry ? FULL : {...FULL, tintColor: '#000000'}} /> : null}
      {wash ? <View className="absolute inset-0" style={{backgroundColor: wash}} /> : null}
      {game ? (
        <>
          <Image source={near} style={{...FULL, tintColor: type.color, opacity: (art ? 0.75 : 1) * (type.color === '#ffffff' ? 0.5 : 1) * (starry ? 1 : 0.4)}} />
          {art ? null : <Image source={far} style={{...FULL, tintColor: color || type.color, opacity: starry ? 1 : 0.4}} />}
        </>
      ) : <Image source={coat} style={starry ? FULL : {...FULL, opacity: 0.3}} />}
    </View>
  );
});
