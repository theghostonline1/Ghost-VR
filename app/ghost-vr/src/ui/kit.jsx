// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's building blocks: soft boxes without outlines, a pale pane on whatever is chosen or has
// focus (pane.jsx), the running light on the main action.
// The main action takes the colour of the game's VR type. Class sizes are logical px (1280 wide);
// numbers in a style are render px, so they go through px() (look.js, which also has the colours).
import {memo, useEffect, useRef, useState} from 'react';
import {View, Text, Image, Svg, Path, Circle, FocusScope, motion, AnimatePresence, transitions,
  useIsFocused} from '@ps5-react/core';
import {ICONS} from '../../icons.js';
import {ICONS2} from '../../icons2.js';
import {FocusLight} from '../../ui.jsx';
import {COLOR, PANE_INK, paleOf, px, tint} from './look.js';
import {useLoft} from './loft.js';
import {PER_UNIT} from './resolution.js';
import {Pane} from './pane.jsx';

export {COLOR, px, tint} from './look.js';
export const CONTENT_X = 48;   // the screens' left edge, logical px
export const CONTENT_Y = 84;   // below the top bar

/** Lengths a VirtualList takes: it scales them itself, for a 1280-wide screen. */
export const unit = value => px(value) / PER_UNIT;   // motion's x and y take these too

const ALIAS = {add: 'plus', chevronRight: 'chevron', history: 'clock', link: 'globe'};

/** A baked icon mask in any colour; size in logical px. */
export const Icon = memo(function Icon({name, size = 24, color = COLOR.snow}) {
  const key = ALIAS[name] || name, icon = ICONS[key] || ICONS2[key] || ICONS.info;
  return <Image source={icon[size > 26 ? 1 : 0]} style={{width: px(size), height: px(size), tintColor: color}} />;
});

/** A box's quiet fill; in focus it lightens and takes a pale ring. For rows and cards of words. */
export const soft = (focused, ring = COLOR.pane) => ({borderColor: focused ? `${ring}b3` : 'transparent', backgroundColor: focused ? COLOR.glassHi : COLOR.glass});

/**
 * The main action in a light shade of the game's colour, with the running light when focused; the others are quiet
 * boxes that light up as a pane. `glyph` is a controller button drawn after the label, `rest` goes to the box itself.
 */
export function Button({icon, label, onPress, primary, color = COLOR.accent, autoFocus, focusKey, onFocus, onBlur, disabled, lit, glyph, ...rest}) {
  const [focused, setFocused] = useState(false);
  const pane = focused && !disabled, main = primary && !disabled;
  const ink = pane || main ? PANE_INK : disabled ? COLOR.muted : lit ? COLOR.snow : COLOR.soft;
  const fill = {backgroundColor: main ? paleOf(color, 0.34) : COLOR.glass};
  return (
    <View {...rest} onPress={disabled ? undefined : onPress} autoFocus={autoFocus} focusKey={focusKey}
      onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => { setFocused(false); onBlur?.(); }}
      className="flex-row items-center h-[52px] px-[20px] gap-[11px] rounded-xl" style={fill}>
      {pane ? <Pane radius={12} focused color={main ? paleOf(color, 0.62) : undefined} /> : null}
      {icon ? <Icon name={icon} size={20} color={lit && !pane ? lit : ink} /> : null}
      <Text className={main ? 'font-semi text-[16px]' : 'font-mid text-[16px]'} style={{color: ink}}>{label}</Text>
      {glyph || null}
      {main && focused ? <FocusLight color="#ffffff" radius={px(12)} width={3} /> : null}
    </View>
  );
}

// Ghost Stream's segmented control: every choice in view, a pill glides to the chosen one.
function SegmentLabel({text, selected}) {
  const focused = useIsFocused();
  return (
    <Text className="font-mid text-[15px]" style={{color: selected ? PANE_INK : focused ? COLOR.snow : COLOR.soft}}>{text}</Text>
  );
}

export function Segmented({options, value, onPick, width = 112, pickOnFocus, keyPrefix = 'seg', autoFocus}) {
  const index = Math.max(0, options.findIndex(option => option.value === value));
  return (
    <FocusScope wrap restoreFocus={false}>
      <View className="self-start relative flex-row gap-1 p-1 rounded-[14px] bg-raised/65">
        <motion.View className="absolute top-1 left-1 h-9" style={{width: px(width)}} initial={false} animate={{x: unit(index * (width + 4))}} transition={transitions.focus}>
          <Pane radius={10} />
        </motion.View>
        {options.map((option, i) => (
          <View key={String(option.value)} focusKey={`${keyPrefix}:${option.value}`} autoFocus={autoFocus && i === index}
            onPress={() => onPick(option.value)} onFocus={pickOnFocus ? () => onPick(option.value) : undefined}
            style={{width: px(width)}}
            className="h-9 items-center justify-center rounded-[10px] border-2 border-transparent focused:border-pane/70">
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
    <View className="h-[26px] px-[10px] justify-center rounded-lg" style={{backgroundColor: solid ? color : `${color}40`}}>
      <Text className="font-heavy text-[12px] text-white tracking-[1.5px]">{label}</Text>
    </View>
  );
}

/** A plain fact chip: store, installed, untested. */
export function Chip({children, tone}) {
  return (
    <View className={tone === 'good' ? 'h-[26px] px-[10px] justify-center rounded-lg bg-good/20'
      : tone === 'bad' ? 'h-[26px] px-[10px] justify-center rounded-lg bg-bad/20'
        : tone === 'warn' ? 'h-[26px] px-[10px] justify-center rounded-lg bg-warn/20'
          : 'h-[26px] px-[10px] justify-center rounded-lg bg-ink/50'}>
      <Text className={tone === 'good' ? 'font-semi text-[12px] text-good' : tone === 'bad' ? 'font-semi text-[12px] text-bad'
        : tone === 'warn' ? 'font-semi text-[12px] text-warn' : 'font-semi text-[12px] text-soft'}>{children}</Text>
    </View>
  );
}

export function SectionTitle({title, count}) {
  return (
    <View className="flex-row items-center gap-[10px] h-[34px]">
      <Text className="font-heavy text-[18px] text-snow">{title}</Text>
      {count ? <Text className="font-semi text-[14px] text-muted">{String(count)}</Text> : null}
    </View>
  );
}

export function ProgressBar({fraction, color = COLOR.accentHi}) {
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

export function Spinner({size = 32, color = COLOR.accentHi}) {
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
        <motion.View key={toast.key} className="absolute bottom-[40px] right-[48px] w-[400px] py-4 px-5 flex-row items-center gap-[12px] rounded-2xl bg-lifted"
          initial={{opacity: 0, y: 24}} animate={{opacity: 1, y: 0}}
          exit={{opacity: 0, y: 12, transition: transitions.exit}} transition={transitions.pop}>
          <Icon name={toast.error ? 'warning' : 'check'} size={18} color={toast.error ? COLOR.bad : COLOR.pane} />
          <Text numberOfLines={2} className="flex-1 font-mid text-[15px] text-snow">{toast.message}</Text>
        </motion.View>
      ) : null}
    </AnimatePresence>
  );
}

const SHADE = {
  list: {type: 'linear', angle: 90, stops: [{color: '#070a15d9', offset: 0}, {color: '#070a15cc', offset: 0.2}, {color: '#070a1500', offset: 0.32}]},
  page: {type: 'linear', angle: 90, stops: [{color: '#070a15b8', offset: 0}, {color: '#070a158c', offset: 0.55}, {color: '#070a151f', offset: 1}]},
  grid: {type: 'linear', angle: 180, stops: [{color: '#070a15d9', offset: 0}, {color: '#070a158c', offset: 0.25}, {color: '#070a1573', offset: 1}]},
  search: {type: 'linear', angle: 90, stops: [{color: '#070a15e6', offset: 0}, {color: '#070a15b3', offset: 0.42}, {color: '#070a1599', offset: 1}]},
  centre: {type: 'linear', angle: 180, stops: [{color: '#070a158c'}, {color: '#070a15d9'}, {color: '#070a158c'}]},
};
/** The dark behind a page (heavier on the left, where its words are), a list down the left side, or something in the
 * middle of the screen. */
export function Shade({kind = 'page', barHeight = 0, barTop = 76}) {
  if (useLoft()) {
    if (barHeight) return <View pointerEvents="none" className="absolute" style={{left: px(CONTENT_X - 16),
      right: px(CONTENT_X - 16), top: px(barTop), height: px(barHeight), borderRadius: px(17), backgroundColor: COLOR.ink + 'f2'}} />;
    const tab = kind === 'grid' || kind === 'list';
    return <View pointerEvents="none" className="absolute" style={{top: tab ? px(74) : 0, bottom: 0,
      left: px(12), right: px(12), borderRadius: px(24), backgroundColor: COLOR.ink + (kind === 'grid' ? 'da' : 'ee')}} />;
  }
  return <View pointerEvents="none" className="absolute inset-0" style={{backgroundGradient: {...SHADE[kind], stops: SHADE[kind].stops.map(stop => ({...stop, color: tint(stop.color)}))}}} />;
}

/** Bytes as "4.2 GB". */
export function size(bytes) {
  if (!bytes) return '';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let value = bytes, unit = 0;
  while (value >= 1000 && unit < units.length - 1) { value /= 1000; unit += 1; }
  return `${value >= 100 || unit === 0 ? Math.round(value) : value.toFixed(1)} ${units[unit]}`;
}
