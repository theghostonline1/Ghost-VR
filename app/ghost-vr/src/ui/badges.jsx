// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game is, as icons rather than words: its VR type (PS VR and PS VR2 in PlayStation-style
// lettering, the others with the PS VR2 headset), where it comes from (the PS4 or PS5 logo lettering
// for console games), whether it is on this console, and whether it works. Every page that describes
// a game uses this row.
import {memo} from 'react';
import {View, Text, Image, Svg, Path, Circle} from '@ps5-react/core';
import {COLOR, Icon, px} from './kit.jsx';
import {OTHER_BAND, TYPES, inkOf, typeOf} from '../theme.js';
import {statusOf} from '../catalog/index.js';
import logoPs4 from '../../assets/logo-ps4.png';
import logoPs5 from '../../assets/logo-ps5.png';
import logoPsvr from '../../assets/logo-psvr.png';
import logoPsvr2 from '../../assets/logo-psvr2.png';

// Logo sizes at their 48 px bake, scaled to a height in render px.
const LOGO = {ps4: [logoPs4, 192 / 48], ps5: [logoPs5, 191 / 48], psvr: [logoPsvr, 262 / 48], psvr2: [logoPsvr2, 330 / 48]};

/** The lettering a console game's VR type carries, or null for the PC types. */
export const TYPE_LOGO = {psvr: 'psvr', ps5vr: 'psvr2'};
const STORE_LOGO = {psvr: 'ps4', ps5vr: 'ps5'};

export function Logo({name, height, color = COLOR.white}) {
  const [source, ratio] = LOGO[name];
  return <Image source={source} style={{width: Math.round(height * ratio), height, tintColor: color}} />;
}

const STORE = {steam: 'STEAM', meta: 'META', vive: 'VIVEPORT', quest: 'QUEST'};

/** The VR type: a tile in its colour; PS VR and PS VR2 in the PlayStation lettering, the rest the headset and name. */
export function TypeBadge({game, size = 'md'}) {
  const type = typeOf(game);
  const big = size === 'lg';
  return (
    <View className={big ? 'h-[34px] px-[12px] flex-row items-center gap-[8px] rounded-lg' : 'h-[28px] px-[10px] flex-row items-center gap-[7px] rounded-lg'}
      style={{backgroundColor: type.color}}>
      {TYPE_LOGO[game.t] ? <Logo name={TYPE_LOGO[game.t]} height={px(big ? 15 : 12)} color={inkOf(type)} /> : (
        <>
          <Icon name="vr2" size={big ? 22 : 18} color={inkOf(type)} />
          <Text className={big ? 'font-heavy text-[14px] tracking-[1.5px]' : 'font-heavy text-[12px] tracking-[1.5px]'} style={{color: inkOf(type)}}>
            {game.t === 'other' ? OTHER_BAND[game.w] || TYPES.other.band : type.band}
          </Text>
        </>
      )}
    </View>
  );
}

/** Where the game comes from: the PS4 or PS5 lettering, or the store's name in caps. */
export function StoreBadge({game, size = 'md'}) {
  const big = size === 'lg';
  if (STORE_LOGO[game.t]) {
    return (
      <View className={big ? 'h-[34px] px-[10px] justify-center rounded-lg bg-ink/70 border border-white/20' : 'h-[28px] px-[9px] justify-center rounded-lg bg-ink/70 border border-white/20'}>
        <Logo name={STORE_LOGO[game.t]} height={px(big ? 15 : 12)} />
      </View>
    );
  }
  const ids = game.i || {};
  const store = ids.steam ? 'steam' : ids.meta ? 'meta' : ids.vive ? 'vive' : ids.quest ? 'quest' : null;
  if (!store) return null;
  return (
    <View className={big ? 'h-[34px] px-[11px] justify-center rounded-lg bg-ink/70 border border-white/20' : 'h-[28px] px-[9px] justify-center rounded-lg bg-ink/70 border border-white/20'}>
      <Text className={big ? 'font-heavy text-[13px] text-snow tracking-[2px]' : 'font-heavy text-[11px] text-snow tracking-[2px]'}>{STORE[store]}</Text>
    </View>
  );
}

export const STATUS_ICON = {
  works: {icon: 'check', color: '#5be39b'},
  fails: {icon: 'close', color: '#ff7a8c'},
  parked: {icon: 'warning', color: '#ffc94d'},
  untested: {icon: 'question', color: '#c9c5e0'},
};

/** A clear glass disc, as Apple's liquid glass: almost no fill, a faint sheen from the top and a thin
 * bright rim, holding one icon in its own colour. */
export function GlassIcon({icon, color = COLOR.white, size = 'md'}) {
  const d = size === 'lg' ? 34 : size === 'sm' ? 26 : 28;
  return (
    <View className="rounded-full items-center justify-center border border-white/45 bg-gradient-to-b from-white/15 via-white/0 to-white/5"
      style={{width: px(d), height: px(d)}}>
      <Icon name={icon} size={size === 'lg' ? 18 : size === 'sm' ? 14 : 15} color={color} />
    </View>
  );
}

/** Easy Anti-Cheat: a small "EAC" in a clear glass disc with the block sign (circle and slash) over it. */
export function EacMark({size = 'sm'}) {
  const d = size === 'lg' ? 40 : 30;
  return (
    <View className="rounded-full items-center justify-center bg-ink/55" style={{width: px(d), height: px(d)}}>
      <Text className={size === 'lg' ? 'font-heavy text-[11px] text-white' : 'font-heavy text-[8px] text-white'}>EAC</Text>
      <View className="absolute left-0 top-0">
        <Svg width={px(d)} height={px(d)} viewBox="0 0 24 24">
          <Circle cx={12} cy={12} r={10.8} stroke="#ff5a6e" strokeWidth={2} fill="none" />
          <Path d="M4.4 4.4L19.6 19.6" stroke="#ff5a6e" strokeWidth={2} fill="none" />
        </Svg>
      </View>
    </View>
  );
}

export const StatusBadge = ({game, size}) => <GlassIcon {...STATUS_ICON[statusOf(game)]} size={size} />;
export const HereBadge = ({size}) => <GlassIcon icon="ps5" size={size} />;

/** The whole row: type, store, on this console, status. */
export const Badges = memo(function Badges({game, here, size = 'md', extra}) {
  return (
    <View className={size === 'lg' ? 'flex-row items-center gap-[10px] h-[34px]' : 'flex-row items-center gap-[8px] h-[28px]'}>
      <TypeBadge game={game} size={size} />
      {extra}
      <StoreBadge game={game} size={size} />
      {here ? <HereBadge size={size} /> : null}
      <StatusBadge game={game} size={size} />
    </View>
  );
});
