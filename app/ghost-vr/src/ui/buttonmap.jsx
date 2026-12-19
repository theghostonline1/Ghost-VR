// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What each button does in one game (data/buttons.js): every button in its hand, what it is in the game beside it. Cross
// for the next, L1 and R1 back and forward, Triangle keeps it on until the next press, Square makes it the one that
// switches to a second set of buttons while it's held. What the player may not want stands under the title.
import {useCallback, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, COLOR, px} from './kit.jsx';
import {SettingRow, Stepping} from './rows.jsx';
import {Dialog} from './dialog.jsx';
import {Hints} from '../../ui.jsx';
import {BUTTONS, OFF, buttonConflicts, buttonLabel, buttonsChanged, doesOn, gameButtons, plainMap, setGameButtons, stepButton,
  toggleDpad, toggleShift, toggleStays} from '../data/buttons.js';
import {showToast} from '../app/events.js';

const COL = 324;
const COLUMNS = [
  ['LEFT HAND', ['l2', 'l1', 'l3', 'triangle', 'square', 'create']],
  ['RIGHT HAND', ['r2', 'r1', 'r3', 'circle', 'cross', 'options']],
  ['DUALSENSE', BUTTONS.filter(b => b.group === 'pad').map(b => b.key)],
];

/** `values`: the game's settings (data/vrset.js); `pad`: whether it takes the DualSense's other buttons too. */
export function ButtonMap({place, color, values, pad, onClose}) {
  const [map, setMap] = useState(() => gameButtons(place));
  const [second, setSecond] = useState(false);
  const focused = useRef(null);
  const save = useCallback(next => {
    try {
      const now = setGameButtons(place, next);
      setMap(now);
      if (now.shift === OFF) setSecond(false);
    } catch (error) {
      showToast(error.message, {error: true});
    }
  }, [place]);
  const onAction = useCallback(action => {
    const key = focused.current;
    if (!key || (action !== 'triangle' && action !== 'square')) return false;
    if (action === 'triangle') save(toggleStays(map, key));
    else { save(toggleShift(map, key)); setSecond(false); }
    return true;
  }, [map, save]);
  const crouch = values.crouch === 2 ? 'r3' : values.crouch ? 'l3' : OFF;
  const warnings = buttonConflicts(map, values, pad), more = warnings.length - 2;
  const set = second ? 1 : 0;
  const says = key => {
    if (key === map.shift) return ['second set', true];
    if (key === crouch) return ['crouch', true];
    const to = doesOn(map, key, set), stays = !second && map.stays.includes(key);
    return [`${buttonLabel(to)}${stays ? ', stays on' : ''}`, second ? map.second[key] !== undefined : to !== key || stays];
  };
  const line = warnings.length ? `${warnings.slice(0, 2).join('. ')}${more > 0 ? `, and ${more} more` : ''}.`
    : second ? `While ${buttonLabel(map.shift)} is held.` : 'On the left what you press, on the right what the game gets.';
  return (
    <Dialog focusKey="map-dialog" title={second ? 'Buttons: second set' : 'What each button does'} color={color} onClose={onClose} width={1084}>
      <Text numberOfLines={1} className="font-mid text-[15px]" style={{color: warnings.length ? COLOR.warn : COLOR.soft}}>{line}</Text>
      <FocusScope focusKey="map-keys" onAction={onAction}>
        <Stepping focusKey="map-rows">
          <View className="flex-row gap-[28px]">
            {COLUMNS.map(([heading, keys], c) => (
              <View key={heading} className="gap-[8px]" style={{width: px(COL)}}>
                <Text className="font-heavy text-[13px] text-soft tracking-[2px] mt-[4px]">{heading}</Text>
                {keys.map(key => {
                  const [value, changed] = says(key);
                  return <SettingRow key={key} framed width={COL} focusKey={`map-${key}`} autoFocus={c === 1 && key === 'cross'} color={color}
                    label={buttonLabel(key)} value={value} set={changed} onFocus={() => { focused.current = key; }}
                    onStep={by => save(stepButton(map, key, set, by))} />;
                })}
                {c === 2 && map.shift !== OFF ? (
                  <SettingRow framed width={COL} focusKey="map-dpad" color={color} label="Left stick" value={map.dpad ? 'D-pad in the second set' : 'as it is'} set={map.dpad}
                    onFocus={() => { focused.current = null; }} onStep={() => save(toggleDpad(map))} />
                ) : null}
              </View>
            ))}
          </View>
        </Stepping>
      </FocusScope>
      <View className="h-[2px]" />
      <View className="flex-row items-center gap-[12px]">
        <Button focusKey="map-done" icon="check" label="Done" onPress={onClose} onFocus={() => { focused.current = null; }} />
        {map.shift !== OFF ? <Button focusKey="map-second" icon="layers" label={second ? 'First set' : 'Second set'} lit={second ? color : null} onPress={() => setSecond(!second)} /> : null}
        {buttonsChanged(map) ? <Button focusKey="map-reset" icon="refresh" label="Reset" onPress={() => save(plainMap())} /> : null}
        <View className="flex-1" />
        <Hints items={[['cross', 'Change'], ['triangle', 'Stays on'], ['square', 'Second set'], ['shoulders', 'Back and forward']]} />
      </View>
    </Dialog>
  );
}
