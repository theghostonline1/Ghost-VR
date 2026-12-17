// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A mod as a wide card, all picture until it has focus: the maker's own banner, else the game's landscape art. On focus
// it lifts, takes a ring in its game's colour with the light running round it, and says what it is and whose. `on` is the
// icon for one that's on this console (community.js iconHere). And a maker as a round picture with their name.
import {memo, useCallback, useState} from 'react';
import {View, Text, Image, motion, transitions} from '@ps5-react/core';
import {cachedHero, wideOf} from '../art.js';
import {typeOf} from '../theme.js';
import {FocusLight} from '../../ui.jsx';
import {px} from './kit.jsx';
import {GlassIcon} from './badges.jsx';
import {byOf, titleOf} from '../data/community.js';

export const LAND_W = 250, LAND_H = 141;
const RADIUS = 12;

export const ModCard = memo(function ModCard({mod, on, width = LAND_W, height = LAND_H, focusKey, autoFocus, onFocus, onPress, dormant, nextFocusUp}) {
  const [focused, setFocused] = useState(false);
  const [broken, setBroken] = useState(0);   // how many of the pictures failed for good
  const [retry, setRetry] = useState(0);
  const type = typeOf(mod.game);
  const pictures = [mod.card || mod.banner, wideOf(mod.game), cachedHero(mod.game)?.hero].filter(Boolean);
  const uri = pictures[broken];
  const failed = useCallback(event => {
    // A full image table is no fault of the picture: try again once others have gone.
    if (String(event?.nativeEvent?.error).includes('registry is full')) setTimeout(() => setRetry(n => n + 1), 800);
    else setBroken(n => n + 1);
  }, []);
  const title = titleOf(mod);
  return (
    <motion.View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress} nextFocusUp={nextFocusUp}
      onFocus={() => { setFocused(true); onFocus?.(mod); }} onBlur={() => setFocused(false)}
      whileFocus={{y: -8}} transition={transitions.focus}
      className="rounded-xl bg-gradient-to-br from-lifted to-panel overflow-hidden" style={{width: px(width), height: px(height)}}>
      {uri ? dormant ? null : (
        <Image key={`${broken}-${retry}`} source={{uri}} resizeMode="cover" onError={failed}
          style={{position: 'absolute', left: 0, top: 0, width: px(width), height: px(height), backgroundColor: '#18213c', borderRadius: px(RADIUS)}} />
      ) : (
        <View className="absolute inset-0 items-center justify-center px-[16px]"
          style={{backgroundGradient: {type: 'linear', angle: 160, stops: [{color: `${type.color}66`}, {color: '#0e1428ff'}]}}}>
          <Text numberOfLines={2} className="font-heavy text-[17px] leading-[21px] text-snow text-center">{mod.game.n}</Text>
        </View>
      )}
      {on ? <View className="absolute right-[8px] top-[8px] rounded-full bg-ink/55"><GlassIcon icon={on} size="sm" /></View> : null}
      {mod.kind === 'settings' ? <View className="absolute left-[8px] top-[8px] rounded-full bg-ink/55"><GlassIcon icon="sliders" size="sm" /></View> : null}
      {focused ? (
        <>
          <View className="absolute left-0 right-0 bottom-0 h-[72px] px-[12px] pb-[10px] justify-end bg-gradient-to-t from-ink via-ink/80 to-transparent">
            <Text numberOfLines={1} className="font-semi text-[13px] text-snow">{title === mod.game.n ? `UEVR by ${mod.by}` : `${title} by ${byOf(mod)}`}</Text>
          </View>
          <View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: type.color}} />
          <FocusLight color="#ffffffd0" radius={px(RADIUS)} width={3} />
        </>
      ) : null}
    </motion.View>
  );
});

/** A maker's round picture, or their first letter on glass. */
export function MakerFace({maker, size, dormant}) {
  const [broken, setBroken] = useState(false);
  const color = typeOf(maker.mods[0].game).color;
  return (
    <View className="rounded-full items-center justify-center overflow-hidden border border-white/25"
      style={{width: px(size), height: px(size), backgroundColor: `${color}26`}}>
      {maker.avatar && !broken ? dormant ? null
        : <Image source={{uri: maker.avatar}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(size), height: px(size), borderRadius: px(size / 2)}} />
        : <Text className="font-heavy text-snow" style={{fontSize: px(size * 0.4)}}>{([...maker.name.replace(/^[^\p{L}\p{N}]+/u, '')][0] || '?').toUpperCase()}</Text>}
    </View>
  );
}

export const MakerCard = memo(function MakerCard({maker, width = 124, height = LAND_H, focusKey, onFocus, onPress, dormant}) {
  const [focused, setFocused] = useState(false);
  return (
    <motion.View focusKey={focusKey} onPress={onPress} onFocus={() => { setFocused(true); onFocus?.(maker.mods[0]); }} onBlur={() => setFocused(false)}
      whileFocus={{y: -8}} transition={transitions.focus}
      className="items-center justify-center gap-[10px] rounded-xl" style={{width: px(width), height: px(height)}}>
      <View>
        <MakerFace maker={maker} size={88} dormant={dormant} />
        {focused ? <View className="absolute inset-0 rounded-full border-[3px] border-snow" /> : null}
        {focused ? <FocusLight color="#ffffffd0" radius={px(44)} width={3} /> : null}
      </View>
      <Text numberOfLines={1} className={focused ? 'font-semi text-[13px] text-snow' : 'font-semi text-[13px] text-muted'}>{maker.name}</Text>
    </motion.View>
  );
});
