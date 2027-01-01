// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's picture settings, its frame rate, its graphics, its comfort, its buttons, and its rumble and triggers, from its page (data/vrset.js): every setting in sight, Cross
// for the next choice, L1 and R1 for the one before and after; the dots are its choices from lowest to highest. A
// change is written at once and shows in the game if it's running.
import {useCallback, useRef, useState} from 'react';
import {View, Text, Controller} from '@ps5-react/core';
import {Button, COLOR, px} from './kit.jsx';
import {SettingRow, Stepping} from './rows.jsx';
import {Dialog, FocusCall} from './dialog.jsx';
import {Hints} from '../../ui.jsx';
import {ButtonMap} from './buttonmap.jsx';
import {buttonsChanged, gameButtons} from '../data/buttons.js';
import {BUTTON_GROUPS, COMFORT_GROUPS, DRIVE_GROUPS, TRACK_GROUPS, FEEL_GROUPS, FRAME_GROUPS, GRAPHICS_GROUPS, GRAPHICS_PRESETS, UPSCALE_GROUPS, VR_GROUPS, VR_PRESETS, setVrValues, vrCount, vrHas, vrLeftOff, vrPreset, vrPresetStep, vrReset, vrRow, vrStep, vrValues, vrWords} from '../data/vrset.js';
import {rumbleStrength} from '../data/tiles.js';
import {showToast} from '../app/events.js';

const COL = 480;
// settled at the game's start: the pictures' memory, and what the game is offered
const LATER = 'Counts from the next start.', QUADS = `${LATER} For games that draw them, such as DCS World and Pavlov.`;
const FAST = 'From the next start. Too heavy for a game: it stays at half. World too fast: set it back.';
const LATE = {rate: FAST, later: 'A newer head position, for a game with time to spare.', eyes: `${LATER} Half the work for the game, both eyes at one moment.`, tenbit: LATER, frames: LATER, double: LATER, turbo: LATER, quads: QUADS, quaddetail: QUADS, filtering: LATER, drawn: LATER,
  firstperson: `${LATER} Off: the game’s own camera behind the character.`,
  horizon: 'The view stays level while the car tips and turns over crests.', shake: 'How much of the game’s own camera shake reaches the headset.',
  eyeway: 'Every frame draws one eye; this is where the other comes from.', noreset: `${LATER} Off: the game doesn’t put you back on the track by itself.`,
  sensewheel: 'Hold both Sense controllers like a wheel and turn them.', wheelturn: 'For Sense steering: how far you turn for full lock.',
  cartriggers: 'Brakes that lock, wheelspin, the rev limiter and gear changes, in the triggers.',
  exposure: 'For the headset: set by what is outside the car, not by the dark cabin around it.',
  surfaces: `${LATER} Sharper roads and walls at a flat angle.`, faraway: 'How early trees, barriers and cars appear.',
  driverate: `${LATER} 30 is the game’s own, for more time on each frame.`,
  keeprate: 'The game slows down when it can’t hold its frame rate. Automatic takes picture extras back until it does.',
  clocks: 'The console’s graphics at 2200 MHz and its processor at 3200, not 1800 and 2560: more frames.',
  hdr: 'Lamps and the sun stand out; the rest is a little darker.', screen: 'How large menus and flat pictures are in the headset.',
  wheelforce: 'Improved: made from the tyres. For Logitech G29 and G923. Not tried on a real wheel yet.',
  wheelway: 'Over USB: try this when the wheel steers but you feel no forces.'};

const SOON = 'Shows at once in a running game.';
const KINDS = {
  picture: {title: 'Picture settings', groups: VR_GROUPS, first: 'sharpen', menu: `${SOON} In the headset: L1 + R1 + touchpad.`},
  frames: {title: 'Frame rate', groups: FRAME_GROUPS, menu: 'For games under 90 or 120 frames a second. In the headset: L1 + R1 + touchpad.'},
  upscale: {title: 'AI upscaling', groups: UPSCALE_GROUPS},
  graphics: {title: 'Graphics', groups: GRAPHICS_GROUPS, presets: GRAPHICS_PRESETS, menu: `${SOON} In the headset: L1 + R1 + touchpad.`},
  comfort: {title: 'Comfort', groups: COMFORT_GROUPS, presets: VR_PRESETS, menu: 'Turning takes the right stick from the game. In the headset: L1 + R1 + touchpad.'},
  buttons: {title: 'Buttons', groups: BUTTON_GROUPS, menu: 'At once in a running game. In the headset: L1 + R1 + touchpad.'},
  driving: {title: 'Driving', groups: DRIVE_GROUPS, first: 'seatahead', width: 1200, col: 366, menu: 'At once in a running game. In the headset: L1 + R1 + touchpad.'},
  track: {title: 'Graphics', groups: TRACK_GROUPS, first: 'exposure', menu: `${SOON} In the headset: L1 + R1 + touchpad.`},
  feel: {title: 'Rumble and triggers', groups: FEEL_GROUPS, first: 'rumble', menu: 'At once in a running game. The headset menu tests it all.'},
};

/** `kind`: one of KINDS. `pad`: the game takes the DualSense, not only the hands. `lead`: the line over the rows, `hint(key,
 * value)`: what to say instead for a row, `actions`: more buttons (ui/upscalepanel.jsx), `without`: settings this game has no use
 * for, `names`: other names for rows, `first`: the row to begin on, `onSaved(now, before)`: after each change, `extra`: a row of the game's own under the presets ({label, value, set, onStep,
 * hint}; ui/graphicspanel.jsx). */
export function VrPanel({place, color, kind = 'picture', pad = true, lead, hint, actions, without = [], names = {}, first: at0, onSaved, extra, onClose}) {
  const {title, groups, first = at0, menu, presets, width = 1040, col = COL} = KINDS[kind], feel = kind === 'feel', buttons = kind === 'buttons';
  const [values, setValues] = useState(() => vrValues(place));
  const [off, setOff] = useState(() => vrLeftOff(place));
  const [at, setAt] = useState(null);   // the focused setting
  const [mapping, setMapping] = useState(false);   // what each button does, in a window of its own
  const focus = useRef(null);
  const save = useCallback(next => {
    try {
      const now = setVrValues(place, next);
      setValues(now);
      setOff(false);
      onSaved?.(now, values);
    } catch (error) { showToast(error.message, {error: true}); }
  }, [place, values, onSaved]);
  const step = useCallback((id, by = 1) => save({...values, [id]: vrStep(id, values[id], by)}), [save, values]);
  const any = vrCount(values, groups) > 0;
  const preset = presets ? vrPreset(values, presets) : 0;
  // the DualSense in hand, as a game's full rumble comes out: this game's strength on top of Settings' for every game
  const test = () => Controller.vibrate(Math.min(1, values.rumble * rumbleStrength() / 100), 600);
  const changed = buttons ? buttonsChanged(gameButtons(place)) : 0;
  return (
    <Dialog focusKey="vrset-dialog" title={title} color={color} onClose={onClose} width={width}
      over={mapping ? <>
        <FocusCall call={focus} />
        <ButtonMap place={place} color={color} values={values} pad={pad} onClose={() => { focus.current?.('vr-map'); setMapping(false); }} />
      </> : null}>
      <Text className="font-mid text-[15px]" style={{color: off ? COLOR.warn : COLOR.soft}}>
        {off ? 'Off: the game crashed right after these came on. Change one to try again.' : (at === 'extra' && extra?.hint) || hint?.(at, values[at]) || LATE[at] || lead || (values.menu ? menu : SOON)}
      </Text>
      <Stepping focusKey="vrset-rows">
        <View className="flex-row gap-[24px]">
          {groups.map((column, c) => (
            <View key={c} className="gap-[8px]" style={{width: px(col)}}>
              {presets && c === 0 ? (
                <View className="gap-[8px]">
                  <Text className="font-mid text-[14px] text-muted mt-[4px]">Preset</Text>
                  <SettingRow framed width={COL} focusKey="vr-preset" autoFocus color={color} label={title}
                    value={preset < 0 ? 'your own' : presets[preset][0]} set={preset !== 0} dots={[presets.length, preset]}
                    onStep={by => save(vrPresetStep(values, by, presets))} onFocus={() => setAt(null)} />
                  {extra ? <SettingRow framed width={COL} focusKey="vr-extra" color={color} label={extra.label} value={extra.value} set={extra.set}
                    onStep={extra.onStep} onFocus={() => setAt('extra')} /> : null}
                </View>
              ) : null}
              {buttons && c === 0 ? (
                <View className="gap-[8px]">
                  <Text className="font-mid text-[14px] text-muted mt-[4px]">Buttons</Text>
                  <SettingRow framed width={COL} focusKey="vr-map" autoFocus color={color} label="What each button does" opens
                    value={changed ? `${changed} changed` : 'as it is'} set={changed > 0} onPress={() => setMapping(true)} onFocus={() => setAt(null)} />
                </View>
              ) : null}
              {column.map(([heading, keys]) => {
                const here = keys.filter(key => vrHas(key, place.side) && !without.includes(key));
                return here.length ? (
                  <View key={heading} className="gap-[8px]">
                    <Text className="font-mid text-[14px] text-muted mt-[4px]">{heading}</Text>
                    {here.map(key => {
                      const r = vrRow(key), steps = r.choices.map(([v]) => v).sort((a, b) => a - b);
                      return <SettingRow key={key} framed width={col} focusKey={`vr-${key}`} autoFocus={key === first} color={color}
                        label={names[key] || r.label} value={vrWords(key, values[key])} set={values[key] !== r.def} dots={[steps.length, steps.indexOf(values[key])]}
                        onStep={by => step(key, by)} onFocus={() => setAt(key)} />;
                    })}
                  </View>
                ) : null;
              })}
            </View>
          ))}
        </View>
      </Stepping>
      <View className="h-[2px]" />
      <View className="flex-row items-center gap-[12px]">
        <Button focusKey="vrset-done" icon="check" label="Done" onPress={onClose} />
        {actions}
        {kind !== 'picture' && !feel ? null : feel ? <Button focusKey="vrset-test" icon="play" label="Test rumble" onPress={test} />
          : <Button focusKey="vrset-compare" icon="picture" label={values.compare ? 'Compare: right half' : 'Compare: off'}
            lit={values.compare ? color : null} onPress={() => step('compare')} />}
        {any || (values.compare && kind === 'picture') ? <Button focusKey="vrset-reset" icon="refresh" label="Reset" onPress={() => save(vrReset(values, groups))} /> : null}
        <View className="flex-1" />
        <Hints items={[['cross', 'Change'], ['shoulders', 'Back and forward']]} />
      </View>
    </Dialog>
  );
}
