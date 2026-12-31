// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings' lines: a switch, a slider, a choice, or something that opens. Left and Right change a slider or a choice in
// place (at its first value Left leaves for the list beside it), Cross does the usual thing. The one in focus tells the
// screen what it is about, for the card on the right.
import {memo, useCallback, useRef, useState} from 'react';
import {View, Text} from '@ps5-react/core';
import {COLOR, Icon, Switch, px, soft} from './kit.jsx';
import {focusKey} from './focus.jsx';
import {useLoft} from './loft.js';
import {cue} from '../../sounds.js';

const TURNED = {transform: [{rotate: '180deg'}]};
const WALLS = {l: {left: 0}, r: {right: 0}};

export const ROW_H = 52;
/** Whether the focus is on the row or one of its two walls; `set:steam` isn't on `set:steam-notice`. */
const within = name => { const at = focusKey.at(); return at === name || Boolean(at?.startsWith(`${name}<`)); };

/**
 * row: {key, icon, label, value, on, choices: [{value, label, color}], at, slider: {value, step}, tone, onPress, onSet}
 * `on` draws a switch, `choices` with `at` a choice, `slider` a bar from 0 to 100; the rest opens something.
 */
export const OptionRow = memo(function OptionRow({row, width, left, down, onFocus}) {
  const loft = useLoft();
  const [focused, setFocused] = useState(false);
  const name = `set:${row.key}`, now = useRef(row);
  now.current = row;
  const step = useCallback(by => {
    const {choices, at, slider, onSet} = now.current;
    if (slider) {
      const next = Math.max(0, Math.min(100, slider.value + by * (slider.step || 5)));
      if (next === slider.value) { cue('error'); return; }
      cue('slide');
      onSet(next);
      return;
    }
    const index = choices.findIndex(one => one.value === at) + by;
    if (index < 0 || index >= choices.length) { cue('error'); return; }
    cue('filter');
    onSet(choices[index].value);
  }, []);
  const steps = row.choices || row.slider;
  const atStart = row.slider ? row.slider.value <= 0 : row.choices && row.choices[0].value === row.at;
  const press = () => {
    if (row.on !== undefined) { cue(row.on ? 'off' : 'on'); row.onPress(); }
    else if (row.choices) { const i = row.choices.findIndex(one => one.value === row.at); cue('filter'); row.onSet(row.choices[(i + 1) % row.choices.length].value); }
    else if (row.slider) step(1);
    else row.onPress();
  };
  const wall = (side, by) => (steps && focused ? <View focusKey={`${name}<${side}`} focusable onFocus={() => { step(by); focusKey(name); }} className="absolute top-0 bottom-0 w-[2px]" style={WALLS[side]} /> : null);
  const chosen = row.choices?.find(one => one.value === row.at);
  return (
    <View className="relative" style={{width: px(width), height: px(ROW_H)}}>
      {wall('l', -1)}
      <View focusKey={name} onPress={press} nextFocusLeft={steps && !atStart ? `${name}<l` : left} nextFocusRight={steps ? `${name}<r` : undefined} nextFocusDown={down}
        onFocus={() => { setFocused(true); onFocus?.(row); }} onBlur={() => setTimeout(() => setFocused(within(name)), 0)}
        className="flex-row items-center px-[16px] gap-[14px] rounded-xl border-2" style={{height: px(ROW_H), ...soft(focused)}}>
        <Icon name={row.icon} size={19} color={focused ? COLOR.snow : COLOR.accentHi} />
        <Text numberOfLines={1} className={loft ? 'flex-1 font-semi text-[18px]' : 'flex-1 font-semi text-[16px]'} style={{color: row.tone || COLOR.snow}}>{row.label}</Text>
        {row.slider ? (
          <>
            <View className="h-[6px] w-[150px] rounded-full bg-white/15"><View className="h-[6px] rounded-full" style={{width: `${row.slider.value}%`, backgroundColor: focused ? COLOR.accentHi : COLOR.accent}} /></View>
            <Text className="w-[44px] text-right font-semi text-[14px] text-soft">{`${row.slider.value}%`}</Text>
          </>
        ) : row.choices ? (
          <>
            <View style={TURNED}><Icon name="chevron" size={13} color={focused && !atStart ? COLOR.snow : `${COLOR.muted}66`} /></View>
            {chosen?.color ? <View className="w-[14px] h-[14px] rounded-full" style={{backgroundColor: chosen.color}} /> : null}
            <Text className={loft ? 'font-semi text-[17px] text-snow' : 'font-semi text-[15px] text-snow'}>{chosen?.label || ''}</Text>
            <Icon name="chevron" size={13} color={focused && row.choices.at(-1).value !== row.at ? COLOR.snow : `${COLOR.muted}66`} />
          </>
        ) : (
          <>
            {row.value ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted" style={{maxWidth: px(width * 0.5)}}>{row.value}</Text> : null}
            {row.on !== undefined ? <Switch on={row.on} /> : <Icon name="chevron" size={15} color={COLOR.muted} />}
          </>
        )}
      </View>
      {wall('r', 1)}
    </View>
  );
});
