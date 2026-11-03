// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Everything behind the screens, lit by whatever game has focus, the way the PS5's own Home shows a
// game's art behind it: the game's hero art across the whole screen, darkened toward the text, then
// two glows (the most vivid colour of its art top right, its VR type's colour bottom left, the house
// purple low in the middle) and a VR room's grid floor in the type colour. The glows glide a little
// when the game changes and stay still otherwise: a moving full-screen layer would repaint the whole
// frame on the PS5's software renderer. The controller's light bar follows the type colour.
import {memo, useEffect, useSyncExternalStore} from 'react';
import {View, Image, Controller, motion} from '@ps5-react/core';
import gridFloor from '../../assets/grid-floor.png';
import {coverOf, loadHero} from '../art.js';
import {typeOf} from '../theme.js';
import {prefs} from '../data/state.js';
import {px} from './kit.jsx';

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { value = next; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

/** {game, color, hero, step}: the game the light comes from, its art colour, its hero art, and a
 * counter for the glide. */
export const ambient = createStore({game: null, color: null, hero: null, step: 0});

const colors = new Map();
let pending = null;

/** Lights the backdrop for a game (call when focus settles on it). */
export function lightFor(game) {
  const current = ambient.get();
  if (current.game?.k === game?.k) return;
  const known = game ? colors.get(game.k) : null;
  ambient.set({game, color: known ?? null, hero: null, step: current.step + 1});
  if (game) {
    loadHero(game).then(art => {
      if (ambient.get().game?.k === game.k) ambient.set({...ambient.get(), hero: art?.hero || null});
    });
  }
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

const glow = (hex, strength) => ({type: 'radial', stops: [
  {color: `${hex}${Math.round(strength * 255).toString(16).padStart(2, '0')}`, offset: 0},
  {color: `${hex}${Math.round(strength * 0.45 * 255).toString(16).padStart(2, '0')}`, offset: 0.33},
  {color: `${hex}00`, offset: 0.7},
]});

const box = (left, top, size) => ({position: 'absolute', left: px(left), top: px(top), width: px(size), height: px(size)});
const GLIDE = {type: 'spring', stiffness: 60, damping: 18};

export const Backdrop = memo(function Backdrop() {
  const {game, color, hero, step} = useSyncExternalStore(ambient.subscribe, ambient.get);
  const type = typeOf(game);
  const art = color || type.color;
  const nudge = step % 2 ? 1 : -1;
  useEffect(() => () => { try { Controller.resetLightBar(); } catch { /* a nicety */ } }, []);
  return (
    <View className="absolute inset-0 bg-ink overflow-hidden" pointerEvents="none">
      {hero ? (
        <View className="absolute inset-0">
          <Image key={hero} source={{uri: hero}} resizeMode="cover" className="absolute inset-0 opacity-60" />
          <View className="absolute inset-0 bg-gradient-to-r from-ink from-10% via-ink/60 via-45% to-transparent" />
          <View className="absolute left-0 right-0 bottom-0 h-[460px] bg-gradient-to-t from-ink from-30% to-transparent" />
        </View>
      ) : null}
      <motion.View style={{...box(500, -560, 1200), backgroundGradient: glow(art, game ? 0.55 : 0.25)}}
        initial={false} animate={{x: prefs.motion ? nudge * 18 : 0, y: prefs.motion ? -nudge * 10 : 0}} transition={GLIDE} />
      <motion.View style={{...box(-460, 220, 1100), backgroundGradient: glow(game ? type.color : '#8466ff', game ? 0.4 : 0.2)}}
        initial={false} animate={{x: prefs.motion ? -nudge * 16 : 0, y: prefs.motion ? nudge * 12 : 0}} transition={GLIDE} />
      <View style={{...box(300, 300, 700), backgroundGradient: glow('#8466ff', 0.14)}} />
      <Image source={gridFloor} style={{position: 'absolute', left: 0, bottom: 0, width: 1920, height: 460,
        tintColor: game ? type.color : '#8466ff', opacity: 0.3}} />
      <View className="absolute left-0 right-0 bottom-0 h-[120px] bg-gradient-to-t from-ink/70 to-transparent" />
    </View>
  );
});
