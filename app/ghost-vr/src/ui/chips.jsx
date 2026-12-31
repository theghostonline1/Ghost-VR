// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Chips: small soft buttons in a line. ChipRow is a line of which one is chosen: entering the line lands on the chosen
// one, moving along it chooses at once (the caller lets the list settle before it follows). Toggle is on or off, for
// filters; Dropper takes a filter off again.
import {memo, useCallback, useLayoutEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, Icon, px} from './kit.jsx';
import {Pane} from './pane.jsx';
import {PANE_INK, paleOf} from './look.js';
import {focusKey} from './focus.jsx';
import {KeyGlyph} from '../../ui.jsx';
import {useLoft} from './loft.js';
import {useNav} from './nav.jsx';

const RADIUS = 10;
const inkFor = lit => (lit ? PANE_INK : COLOR.soft);

const Choice = memo(function Choice({option, chosen, prefix, onFocus, onBlur, onPress, nextFocusDown}) {
  const [focused, setFocused] = useState(false);
  const {key, label, icon, count} = option;
  const lit = chosen || focused, ink = inkFor(lit);
  const dress = {backgroundColor: COLOR.glass};
  return (
    <View focusKey={`${prefix}:${key}`} onPress={() => onPress(key)} nextFocusDown={nextFocusDown}
      onFocus={() => { setFocused(true); onFocus(key); }} onBlur={() => { setFocused(false); onBlur(key); }}
      className="flex-row items-center justify-center h-[36px] px-[16px] gap-[8px] rounded-[10px]" style={dress}>
      {lit ? <Pane radius={RADIUS} focused={focused} /> : null}
      {icon ? <Icon name={icon} size={16} color={ink} /> : null}
      <Text className="font-mid text-[15px]" style={{color: ink}}>{label}</Text>
      {count != null ? <Text className="font-mid text-[13px]" style={{color: lit ? ink : COLOR.muted}}>{String(count)}</Text> : null}
    </View>
  );
});

/** A button in a line of chips that isn't one of the choices. */
export function ChipButton({icon, label, count, name, onPress, onFocus, nextFocusDown, glyph}) {
  const [focused, setFocused] = useState(false);
  const dress = {backgroundColor: COLOR.glass}, ink = inkFor(focused);
  return (
    <View focusKey={name} onPress={onPress} nextFocusDown={nextFocusDown} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className="flex-row items-center justify-center h-[36px] px-[16px] gap-[9px] rounded-[10px]" style={dress}>
      {focused ? <Pane radius={RADIUS} focused /> : null}
      {icon ? <Icon name={icon} size={16} color={ink} /> : null}
      <Text className="font-mid text-[15px]" style={{color: ink}}>{label}</Text>
      {count ? (
        <View className="min-w-[20px] h-[20px] px-[5px] rounded-md bg-accent items-center justify-center">
          <Text className="font-heavy text-[12px] text-white">{String(count)}</Text>
        </View>
      ) : null}
      {glyph || null}
    </View>
  );
}

// A tab's categories. In the loft (`active`) L2 and R2 go through them from anywhere on the screen, and their hints
// remain outside the scroller so both are always visible: the newly selected chip takes focus even when navigation
// started on a game. On the TV it is the row of chips alone, and L2 and R2 stay the list's.
export function SectionRow({active, ...props}) {
  const {sections} = useNav();
  const {options, value, prefix, onPick} = props;
  const target = useRef(null);
  useLayoutEffect(() => {
    if (!active) return undefined;
    const move = direction => {
      if (!options.length) return false;
      const at = options.findIndex(item => item.key === value);
      const next = options[(at + direction + options.length) % options.length].key;
      target.current = next;
      onPick(next);
      focusKey(`${prefix}:${next}`);
      target.current = null;
      return true;
    };
    sections.current = move;
    return () => { if (sections.current === move) sections.current = null; };
  }, [sections, active, options, value, prefix, onPick]);
  if (!useLoft()) return <ChipRow {...props} />;
  return (
    <View className="flex-row items-center gap-[8px]">
      <KeyGlyph name="l2" />
      <View className="flex-1"><ChipRow {...props} triggerTarget={target} /></View>
      <KeyGlyph name="r2" />
    </View>
  );
}

/** options: [{key, label, icon, color, count}]. `lead` goes before them; `onEnter` is called as any of them takes focus. */
export const ChipRow = memo(function ChipRow({options, value, prefix, onPick, onEnter, lead, name, nextFocusDown, triggerTarget}) {
  const from = useRef(null), chosen = useRef(value);   // the chip focus is just leaving
  chosen.current = value;
  const focus = useCallback(key => {
    onEnter?.();
    if (key === chosen.current || key === triggerTarget?.current) return;
    if (from.current) onPick(key);
    else setTimeout(() => focusKey(`${prefix}:${chosen.current}`), 0);   // came from elsewhere: onto the chosen one
  }, [onPick, onEnter, prefix, triggerTarget]);
  const blur = useCallback(key => {
    from.current = key;
    Promise.resolve().then(() => { if (from.current === key) from.current = null; });
  }, []);
  return (
    <FocusScope focusKey={name}>
      <ScrollView horizontal className="flex-row items-center gap-[8px] h-[44px]" revealInsets={{left: 90, right: 90}}>
        {lead}
        {options.map(option => (
          <Choice key={option.key} option={option} chosen={option.key === value} prefix={prefix} onFocus={focus} onBlur={blur} onPress={onPick} nextFocusDown={nextFocusDown} />
        ))}
      </ScrollView>
    </FocusScope>
  );
});

/** A choice that is on or off. */
export const Toggle = memo(function Toggle({id, label, icon, on, width, color = COLOR.accent, autoFocus, prefix, onPress}) {
  const [focused, setFocused] = useState(false);
  const lit = on || focused, ink = inkFor(lit), dress = {backgroundColor: COLOR.glass, ...(width ? {width: px(width)} : {})}, pale = paleOf(color, 0.72);
  return (
    <View focusKey={`${prefix}:${id}`} autoFocus={autoFocus} onPress={() => onPress(id)} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[34px] px-[14px] gap-[7px] rounded-[10px]" style={dress}>
      {lit ? <Pane radius={RADIUS} focused={focused} color={on ? pale : undefined} /> : null}
      {on ? <Icon name="check" size={13} color={ink} /> : icon ? <Icon name={icon} size={14} color={ink} /> : null}
      <Text className="font-mid text-[14px]" style={{color: ink}}>{label}</Text>
    </View>
  );
});

/** A filter that is on: Cross takes it off. */
export const Dropper = memo(function Dropper({chip, name, onDrop, onFocus, nextFocusDown}) {
  const [focused, setFocused] = useState(false);
  const dress = {backgroundColor: `${COLOR.accent}38`};
  return (
    <View focusKey={name} onPress={() => onDrop(chip)} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)} nextFocusDown={nextFocusDown}
      className="flex-row items-center h-[32px] pl-[13px] pr-[10px] gap-[7px] rounded-[10px]" style={dress}>
      {focused ? <Pane radius={RADIUS} focused /> : null}
      <Text numberOfLines={1} className="font-mid text-[14px]" style={{color: focused ? PANE_INK : COLOR.snow}}>{chip.label}</Text>
      <Icon name="close" size={13} color={focused ? PANE_INK : COLOR.soft} />
    </View>
  );
});
