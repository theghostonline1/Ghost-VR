// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Everything behind the screens: night seen through a great coated lens (app/tools/night.py draws it), lit by
// whatever game has focus. Two lights run over the lens: low left in the game's VR type colour, high right in the
// most vivid colour of its art. Home, Mods and the game and mod pages show the game's art too, clear at the top
// right and melting into the night on the left and below (bg-veil is the night with that corner cut away). With no
// game in focus the lens has its own colours. New art fades in over the old; nothing else here moves: a moving
// full-screen layer would repaint the whole frame on the PS5's software renderer. The controller's light bar
// follows the type colour.
import {memo, useEffect, useRef, useState, useSyncExternalStore} from 'react';
import {View, Image, Controller, motion} from '@ps5-react/core';
import night from '../../assets/bg-night.png';
import coat from '../../assets/bg-coat.png';
import near from '../../assets/bg-near.png';
import far from '../../assets/bg-far.png';
import veil from '../../assets/bg-veil.png';
import {coverOf, loadHero} from '../art.js';
import {typeOf} from '../theme.js';
import {prefs} from '../data/state.js';

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { value = next; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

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

const FULL = {position: 'absolute', left: 0, top: 0, width: 1920, height: 1080};
const ART = {position: 'absolute', right: 0, top: 0, width: 1500, height: 850};   // clear of what bg-veil covers
const FADE = {type: 'tween', duration: 0.3, ease: 'easeOut'};

/** The game's art: the next picture fades in over the last once it's there, then the last one goes. */
function Art({uri}) {
  const id = useRef(0);
  const [layers, setLayers] = useState([]);   // [{id, uri, ready}], at most the last one and the next
  useEffect(() => {
    setLayers(now => (now[now.length - 1]?.uri === uri ? now
      : [...now.filter(layer => layer.ready).slice(-1), {id: ++id.current, uri, ready: false}]));
  }, [uri]);
  const ready = done => setLayers(now => now.map(layer => (layer.id === done ? {...layer, ready: true} : layer)));
  const settled = done => setLayers(now => (now.length > 1 && now[now.length - 1].id === done ? now.slice(-1) : now));
  return (
    <View style={ART} className="overflow-hidden">
      {layers.map(layer => (
        <motion.View key={layer.id} className="absolute inset-0" initial={{opacity: 0}} animate={{opacity: layer.ready ? 1 : 0}}
          transition={prefs.motion ? FADE : {duration: 0}} onAnimationComplete={() => { if (layer.ready) settled(layer.id); }}>
          <Image source={{uri: layer.uri}} resizeMode="cover" onLoad={() => ready(layer.id)} onError={failedHero}
            style={{position: 'absolute', left: 0, top: 0, width: ART.width, height: ART.height}} />
        </motion.View>
      ))}
    </View>
  );
}

export const Backdrop = memo(function Backdrop() {
  const {game, color, hero, bright} = useSyncExternalStore(ambient.subscribe, ambient.get);
  const type = typeOf(game);
  useEffect(() => () => { try { Controller.resetLightBar(); } catch { /* a nicety */ } }, []);
  return (
    <View className="absolute inset-0 bg-ink overflow-hidden" pointerEvents="none">
      <Image source={night} style={FULL} />
      {hero && bright ? <><Art uri={hero} /><Image source={veil} style={FULL} /></> : null}
      {game ? (
        <>
          <Image source={near} style={{...FULL, tintColor: type.color, opacity: (hero && bright ? 0.75 : 1) * (type.color === '#ffffff' ? 0.5 : 1)}} />
          {hero && bright ? null : <Image source={far} style={{...FULL, tintColor: color || type.color}} />}
        </>
      ) : <Image source={coat} style={FULL} />}
    </View>
  );
});
