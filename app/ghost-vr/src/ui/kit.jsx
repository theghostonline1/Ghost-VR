// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's building blocks, from Ghost Play's kit: dark panels with hairline edges, a ring and a
// small lift on whatever has focus, the running light on the main action, gliding pills for choices.
// The main action takes the colour of the game's VR type. Class sizes are logical px (1280 wide);
// numbers in a style are render px, so they go through px().
import {memo, useEffect, useRef, useState} from 'react';
import {View, Text, Image, Svg, Path, Circle, FocusScope, motion, AnimatePresence, transitions,
  useIsFocused} from '@ps5-react/core';
import {ICONS} from '../../icons.js';
import {FocusLight} from '../../ui.jsx';
import {inkOn} from '../theme.js';

export const S = 1920 / 1280;
export const px = v => Math.round(v * S);
export const COLOR = {ink: '#070a15', snow: '#f4f7ff', soft: '#c9d3ec', muted: '#93a1c4', accent: '#8fb0ff',
  white: '#ffffff', good: '#4cc38a', bad: '#ff5d73', warn: '#f5b82e', gold: '#ffcb45'};
export const CONTENT_X = 56;   // the screens' left edge, logical px
export const CONTENT_Y = 104;  // below the top bar

const ALIAS = {add: 'plus', chevronRight: 'chevron', history: 'clock', link: 'globe'};

/** A baked icon mask in any colour; size in logical px. */
export const Icon = memo(function Icon({name, size = 24, color = COLOR.snow}) {
  const icon = ICONS[ALIAS[name] || name] || ICONS.info;
  return <Image source={icon[size > 26 ? 1 : 0]} style={{width: px(size), height: px(size), tintColor: color}} />;
});

/** Lighter version of a '#rrggbb' colour, for a focused primary button. */
function lighten(hex, k = 0.22) {
  const n = parseInt(hex.slice(1), 16);
  const c = [(n >> 16) & 255, (n >> 8) & 255, n & 255].map(v => Math.round(v + (255 - v) * k));
  return `#${c.map(v => v.toString(16).padStart(2, '0')).join('')}`;
}

/**
 * The main action in the game's colour (or the house purple), with the running light when focused;
 * the others are quiet panel buttons that take a light ring.
 */
export function Button({icon, label, onPress, primary, color = '#5f7dff', autoFocus, focusKey, onFocus, onBlur, disabled, lit}) {
  const [focused, setFocused] = useState(false);
  if (primary) {
    const ink = disabled ? COLOR.white : inkOn(color, 140);   // the fill is lighter than the colour at its top
    const fill = disabled ? {backgroundColor: '#3a4870'} : {backgroundGradient: {type: 'linear', angle: 180,
      stops: [{color: lighten(color, focused ? 0.28 : 0.2)}, {color: focused ? lighten(color, 0.1) : color}]}};
    return (
      <View onPress={disabled ? undefined : onPress} autoFocus={autoFocus} focusKey={focusKey}
        onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => { setFocused(false); onBlur?.(); }}
        className="flex-row items-center h-[56px] pl-[18px] pr-[26px] gap-[12px] rounded-2xl"
        style={fill}>
        {icon ? <Icon name={icon} size={22} color={ink} /> : null}
        <Text className="font-heavy text-[17px]" style={{color: ink}}>{label}</Text>
        {focused && !disabled ? <FocusLight color="#ffffff" radius={px(16)} /> : null}
      </View>
    );
  }
  const rim = lit && !focused ? {borderColor: lit} : undefined;
  return (
    <View onPress={disabled ? undefined : onPress} autoFocus={autoFocus} focusKey={focusKey}
      onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => { setFocused(false); onBlur?.(); }}
      className="flex-row items-center h-[56px] px-[20px] gap-[10px] rounded-2xl bg-gradient-to-b from-lifted/85 to-raised/75 border-2 border-white/15 focused:border-snow focused:from-accent/60 focused:to-lifted/90"
      style={rim}>
      {icon ? <Icon name={icon} size={20} color={lit && !focused ? lit : focused ? COLOR.snow : COLOR.soft} /> : null}
      <Text className={focused || lit ? 'font-semi text-[16px] text-snow' : 'font-semi text-[16px] text-soft'}>{label}</Text>
    </View>
  );
}

/** A square glass button holding one icon; `lit` gives the icon and rim a colour while it's on. */
export function IconButton({icon, onPress, lit, focusKey, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const rim = lit && !focused ? {borderColor: lit} : undefined;
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={focusKey}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="w-[56px] h-[56px] items-center justify-center rounded-2xl bg-gradient-to-b from-lifted/85 to-raised/75 border-2 border-white/15 focused:border-snow focused:from-accent/60 focused:to-lifted/90"
      style={rim}>
      <Icon name={icon} size={22} color={lit || (focused ? COLOR.snow : COLOR.soft)} />
    </View>
  );
}

// Ghost Stream's segmented control: every choice in view, a pill glides to the chosen one.
function SegmentLabel({text, selected}) {
  const focused = useIsFocused();
  return (
    <Text focused={focused} className={selected ? 'font-semi text-[15px] text-white'
      : 'font-semi text-[15px] text-muted focused:text-snow'}>{text}</Text>
  );
}

export function Segmented({options, value, onPick, width = 112, pickOnFocus, keyPrefix = 'seg', autoFocus}) {
  const index = Math.max(0, options.findIndex(option => option.value === value));
  return (
    <FocusScope wrap restoreFocus={false}>
      <View className="self-start relative flex-row gap-1 p-1 rounded-full bg-ink/80 border border-white/10">
        <motion.View className="absolute top-1 left-1 h-9 rounded-full bg-gradient-to-b from-accent-hi to-accent"
          style={{width: px(width)}} initial={false} animate={{x: index * (width + 4)}} transition={transitions.focus} />
        {options.map((option, i) => (
          <View key={String(option.value)} focusKey={`${keyPrefix}:${option.value}`} autoFocus={autoFocus && i === index}
            onPress={() => onPick(option.value)} onFocus={pickOnFocus ? () => onPick(option.value) : undefined}
            style={{width: px(width)}}
            className="h-9 items-center justify-center rounded-full border-2 border-transparent focused:border-snow">
            <SegmentLabel text={option.label} selected={option.value === value} />
          </View>
        ))}
      </View>
    </FocusScope>
  );
}

/** A switch's face (the row around it takes focus). */
export function Switch({on}) {
  return (
    <View className={on ? 'w-[46px] h-[26px] rounded-full p-[3px] bg-accent items-end' : 'w-[46px] h-[26px] rounded-full p-[3px] bg-line items-start'}>
      <View className="w-[20px] h-[20px] rounded-full bg-snow" />
    </View>
  );
}

/** A small label in a game's colour: the VR type on the hero and the game page. */
export function TypePill({label, color, solid}) {
  return (
    <View className="h-[26px] px-[10px] justify-center rounded-full border-2"
      style={{borderColor: color, backgroundColor: solid ? color : `${color}26`}}>
      <Text className="font-heavy text-[12px] text-white tracking-[1.5px]">{label}</Text>
    </View>
  );
}

/** A plain fact chip: store, installed, untested. */
export function Chip({children, tone}) {
  return (
    <View className={tone === 'good' ? 'h-[26px] px-[10px] justify-center rounded-full bg-good/20 border border-good/60'
      : tone === 'bad' ? 'h-[26px] px-[10px] justify-center rounded-full bg-bad/20 border border-bad/60'
        : tone === 'warn' ? 'h-[26px] px-[10px] justify-center rounded-full bg-warn/20 border border-warn/60'
          : 'h-[26px] px-[10px] justify-center rounded-full bg-ink/60 border border-white/10'}>
      <Text className={tone === 'good' ? 'font-semi text-[12px] text-good' : tone === 'bad' ? 'font-semi text-[12px] text-bad'
        : tone === 'warn' ? 'font-semi text-[12px] text-warn' : 'font-semi text-[12px] text-soft'}>{children}</Text>
    </View>
  );
}

export function SectionTitle({title, count, color}) {
  return (
    <View className="flex-row items-center gap-[10px] h-[34px]">
      {color ? <View className="w-[4px] h-[18px] rounded-full" style={{backgroundColor: color}} /> : null}
      <Text className="font-heavy text-[18px] text-snow">{title}</Text>
      {count ? <Text className="font-semi text-[14px] text-muted">{String(count)}</Text> : null}
    </View>
  );
}

export function ProgressBar({fraction, color = COLOR.accent}) {
  const value = Math.max(0, Math.min(1, Number(fraction || 0)));
  return (
    <View className="h-[5px] rounded-full bg-snow/15 overflow-hidden">
      <View className="h-full rounded-full" style={{width: `${Math.round(value * 100)}%`, backgroundColor: color}} />
    </View>
  );
}

/** ProsperoStore-style progress ring: the done share of a circle, in the job's colour. */
export function ProgressRing({fraction, color, size = 64, children}) {
  const r = 26;
  const value = Math.max(0, Math.min(0.9999, Number(fraction || 0)));
  const a = value * 2 * Math.PI;
  const x = 32 + r * Math.sin(a), y = 32 - r * Math.cos(a);
  return (
    <View className="items-center justify-center" style={{width: px(size), height: px(size)}}>
      <View className="absolute inset-0">
        <Svg width={px(size)} height={px(size)} viewBox="0 0 64 64">
          <Circle cx={32} cy={32} r={r} stroke="#ffffff22" strokeWidth={5} fill="none" />
          {value > 0.001 ? (
            <Path d={`M32 ${32 - r} A${r} ${r} 0 ${value > 0.5 ? 1 : 0} 1 ${x.toFixed(2)} ${y.toFixed(2)}`}
              stroke={color} strokeWidth={5} fill="none" strokeLinecap="round" />
          ) : null}
        </Svg>
      </View>
      {children}
    </View>
  );
}

export function Spinner({size = 32, color = '#8fb0ff'}) {
  return (
    <View className="animate-spin">
      <Svg width={px(size)} height={px(size)} viewBox="0 0 24 24">
        <Circle cx={12} cy={12} r={10} stroke={`${color}33`} strokeWidth={2.5} fill="none" />
        <Path d="M12 2a10 10 0 0 1 10 10" stroke={color} strokeWidth={2.5} fill="none" strokeLinecap="round" />
      </Svg>
    </View>
  );
}

// Ghost Stream's toast: a one-line card that pops in bottom right with an accent bar.
export function useToast() {
  const [toast, setToast] = useState(null);
  const timer = useRef(null);
  useEffect(() => () => clearTimeout(timer.current), []);
  const show = (message, {error = false, ms = 2800} = {}) => {
    clearTimeout(timer.current);
    setToast({message, error, key: Date.now()});
    timer.current = setTimeout(() => setToast(null), ms);
  };
  return [toast, show];
}

export function Toast({toast}) {
  return (
    <AnimatePresence>
      {toast ? (
        <motion.View key={toast.key} className="absolute bottom-[40px] right-[48px] w-[400px] py-4 pl-6 pr-4 rounded-2xl
          bg-raised border border-white/10 overflow-hidden"
          initial={{opacity: 0, y: 24}} animate={{opacity: 1, y: 0}}
          exit={{opacity: 0, y: 12, transition: transitions.exit}} transition={transitions.pop}>
          <View className={toast.error ? 'absolute left-0 top-0 bottom-0 w-[4px] bg-bad' : 'absolute left-0 top-0 bottom-0 w-[4px] bg-accent'} />
          <Text numberOfLines={2} className="font-semi text-[15px] text-snow">{toast.message}</Text>
        </motion.View>
      ) : null}
    </AnimatePresence>
  );
}

const SHADE = {
  list: {type: 'linear', angle: 90, stops: [{color: '#070a15d9', offset: 0}, {color: '#070a15cc', offset: 0.2}, {color: '#070a1500', offset: 0.32}]},
  page: {type: 'linear', angle: 90, stops: [{color: '#070a15b8', offset: 0}, {color: '#070a158c', offset: 0.55}, {color: '#070a151f', offset: 1}]},
  centre: {type: 'linear', angle: 180, stops: [{color: '#070a158c'}, {color: '#070a15d9'}, {color: '#070a158c'}]},
};
/** The dark behind a page (heavier on the left, where its words are), a list down the left side, or something in the
 * middle of the screen. */
export function Shade({kind = 'page'}) {
  return <View pointerEvents="none" className="absolute inset-0" style={{backgroundGradient: SHADE[kind]}} />;
}

/** Bytes as "4.2 GB". */
export function size(bytes) {
  if (!bytes) return '';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let value = bytes, unit = 0;
  while (value >= 1000 && unit < units.length - 1) { value /= 1000; unit += 1; }
  return `${value >= 100 || unit === 0 ? Math.round(value) : value.toFixed(1)} ${units[unit]}`;
}
