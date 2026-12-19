// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings as rows: what it is on the left, what it's at on the right, in the game's colour once the player has set
// it. Cross goes to the next choice or opens what the row leads to; L1 and R1 go back and forward through the
// choices (put a panel's rows in <Stepping>). The game page's panels and a game's picture settings use them.
import {createContext, useContext, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, px} from './kit.jsx';

const Step = createContext(null);

/** Rows in here take L1 and R1. */
export function Stepping({focusKey, children, ...scope}) {
  const step = useRef(null);
  return (
    <Step.Provider value={step}>
      <FocusScope focusKey={focusKey} {...scope} onAction={action => {
        if ((action !== 'l1' && action !== 'r1') || !step.current) return false;
        step.current(action === 'r1' ? 1 : -1);
        return true;
      }}>{children}</FocusScope>
    </Step.Provider>
  );
}

/**
 * `onStep(by)` goes through the row's choices (Cross: by 1); `onPress` does one thing, and `opens` says it leads
 * somewhere. `set`: not at its default. `dots` [how many choices, which it's at]. `framed`: a rim of its own, for a
 * row that isn't in a Panel.
 */
export function SettingRow({icon, label, value, set, color = COLOR.accent, tone, opens, dots, framed, width, focusKey, autoFocus, onPress, onStep, onFocus, onBlur}) {
  const [focused, setFocused] = useState(false);
  const step = useContext(Step);
  useEffect(() => { if (focused && step) step.current = onStep || null; });
  const box = width ? {width: px(width)} : undefined;
  const ink = tone || (set ? color : focused ? COLOR.snow : COLOR.soft);
  return (
    <View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress || (() => onStep(1))}
      onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => { setFocused(false); onBlur?.(); }}
      className={framed
        ? 'flex-row items-center h-[46px] px-[16px] gap-[12px] rounded-xl bg-raised/80 border-2 border-white/10 focused:border-snow focused:bg-raised'
        : 'flex-row items-center h-[42px] px-[12px] gap-[12px] rounded-xl border-2 border-transparent focused:border-snow focused:bg-accent/30'}
      style={box}>
      {icon ? <Icon name={icon} size={18} color={ink} />
        : <View className="w-[8px] h-[8px] rounded-full" style={{backgroundColor: set ? color : '#3a4870'}} />}
      <Text numberOfLines={1} className="flex-1 font-semi text-[16px]" style={{color: tone || COLOR.snow}}>{label}</Text>
      {value ? <Text numberOfLines={1} className="font-semi text-[15px]" style={{color: set || focused ? COLOR.snow : COLOR.soft}}>{value}</Text> : null}
      {dots ? (
        <View className="flex-row gap-[4px]">
          {Array.from({length: dots[0]}, (_, i) => (
            <View key={i} className="w-[6px] h-[6px] rounded-full" style={{backgroundColor: i === dots[1] ? (focused ? COLOR.snow : COLOR.soft) : '#3a4870'}} />
          ))}
        </View>
      ) : null}
      {opens ? <Icon name="chevron" size={16} color={focused ? COLOR.snow : COLOR.muted} /> : null}
    </View>
  );
}

/** A clear glass panel of rows under a heading. */
export function Panel({title, width, children}) {
  return (
    <View className="p-[10px] gap-[2px] rounded-2xl bg-ink/70 border border-white/15" style={{width: px(width)}}>
      <Text className="font-heavy text-[13px] text-soft tracking-[2px] ml-[14px] mt-[4px] mb-[4px]">{title}</Text>
      {children}
    </View>
  );
}

/** A glass button of one icon with its name under it; `lit` gives the icon and rim a colour while it's on. */
export function ActionIcon({icon, label, lit, focusKey, autoFocus, onPress}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="items-center gap-[5px]" style={{width: px(84)}}>
      <View className="w-[56px] h-[56px] items-center justify-center rounded-full border-2"
        style={{borderColor: focused ? COLOR.snow : lit || '#ffffff2e', backgroundColor: focused ? '#5f7dff80' : '#0e1428a6'}}>
        <Icon name={icon} size={22} color={lit || (focused ? COLOR.snow : COLOR.soft)} />
      </View>
      <View className="h-[20px] px-[7px] justify-center rounded-full bg-ink/60">
        <Text numberOfLines={1} className="font-semi text-[13px]" style={{color: focused ? COLOR.snow : COLOR.soft}}>{label}</Text>
      </View>
    </View>
  );
}
