// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's, a mod's and a maker's page are put together from: tiles with a fact each, rows across the screen,
// screenshots, and L1 and R1 going through the list the page was opened from.
import {WIDTH} from './resolution.js';
import {memo, useState} from 'react';
import {View, Text, Image, FocusScope, ScrollView, motion, transitions} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, SectionTitle, px, soft} from './kit.jsx';
import {cue} from '../../sounds.js';

const SHOT_W = 256, SHOT_H = 144, LIFT = 8;

/** What is known about something, on a small piece of glass: `title` over `line`. With `onPress` it takes focus and opens. */
export const Tile = memo(function Tile({icon, color, title, line, name, onPress}) {
  const [focused, setFocused] = useState(false);
  const inside = (
    <>
      <View className="w-[36px] h-[36px] rounded-xl items-center justify-center" style={{backgroundColor: `${color}2e`}}><Icon name={icon} size={18} color={color} /></View>
      <View>
        <Text numberOfLines={1} className="font-heavy text-[16px] leading-[20px] text-snow">{title}</Text>
        <Text numberOfLines={1} className="font-mid text-[12px] text-muted">{line}</Text>
      </View>
      {onPress ? <Icon name="chevron" size={14} color={focused ? COLOR.snow : COLOR.muted} /> : null}
    </>
  );
  const box = soft(focused);
  return onPress ? <View focusKey={name} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)} className="flex-row items-center h-[58px] pl-[10px] pr-[16px] gap-[11px] rounded-2xl border-2" style={box}>{inside}</View>
    : <View className="flex-row items-center h-[58px] pl-[10px] pr-[18px] gap-[11px] rounded-2xl border-2" style={box}>{inside}</View>;
});

/** A screenshot in a row; `shot` is {thumb, full}. One that won't load leaves the row. */
export const Shot = memo(function Shot({shot, index, color, onPress, dormant}) {
  const [focused, setFocused] = useState(false);
  const [gone, setGone] = useState(false);
  if (gone) return null;
  return (
    <motion.View focusKey={`shot:${index}`} onPress={() => onPress(index)} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)} whileFocus={{y: -5}} transition={transitions.focus}
      className="rounded-xl overflow-hidden bg-raised" style={{width: px(SHOT_W), height: px(SHOT_H)}}>
      {dormant ? null : <Image source={{uri: shot.thumb}} resizeMode="cover" onError={() => setGone(true)} style={{position: 'absolute', left: 0, top: 0, right: 0, bottom: 0, borderRadius: px(12)}} />}
      {focused ? <View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: color}} /> : null}
    </motion.View>
  );
});

/** A row across the whole screen on a page whose own edge is CONTENT_X. `name` is its focus scope. */
export const Row = memo(function Row({title, count, color, name, children}) {
  return (
    <FocusScope focusKey={name}>
      <View style={{marginLeft: px(-CONTENT_X), width: WIDTH}}>
        <View style={{marginLeft: px(CONTENT_X)}}><SectionTitle title={title} count={count} color={color} /></View>
        <ScrollView horizontal revealInsets={{left: CONTENT_X + 130, right: CONTENT_X + 130}} className="flex-row gap-[14px]" style={{width: WIDTH, paddingLeft: px(CONTENT_X), paddingRight: px(CONTENT_X), paddingTop: px(LIFT + 4), paddingBottom: px(LIFT)}}>{children}</ScrollView>
      </View>
    </FocusScope>
  );
});

const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
/** '2026-12-24' as "24 Dec". */
export const dayName = day => { const [, month, date] = day.split('-').map(Number); return `${date} ${MONTHS[month - 1]}`; };

/** Whether a page has others beside it: `params.from` lists what it was opened from, `field` says which one this is. */
export const hasBeside = (params, field) => Boolean(params.from?.length > 1 && params.from.includes(params[field]));
/** L1 and R1 to the one before and after. False when there's none that way, for the error sound. */
export function goBeside(nav, route, params, field, action) {
  if ((action !== 'l1' && action !== 'r1') || !hasBeside(params, field)) return false;
  const next = params.from[params.from.indexOf(params[field]) + (action === 'r1' ? 1 : -1)];
  if (next === undefined) return false;
  cue('page');
  nav.replace(route, {[field]: next, from: params.from});
  return true;
}
