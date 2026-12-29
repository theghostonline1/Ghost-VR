// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The on-screen keyboard: a field with its caret and the keys under it, for Search and for every question the app asks.
// Outside the loft Search keyboard: Square deletes one (held: more, faster and faster), R2 is a space, L2 capitals (then
// symbols), L1 and R1 move the caret, Triangle jumps to the field and back. Each key a button does carries its glyph.
import {memo, useCallback, useEffect, useReducer, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, px} from './kit.jsx';
import {Pane} from './pane.jsx';
import {PANE_INK, paleOf} from './look.js';
import {focusKey} from './focus.jsx';
import {whileHeld} from './hold.js';
import {KeyGlyph} from '../../ui.jsx';
import {cue, sound} from '../../sounds.js';
import {LAYOUTS, after, before, edit, editor, textOf} from '../data/edittext.js';
import {prefs, setPref} from '../data/state.js';

// A letter key hands its text to onKey, which stays the same function, so typing redraws the field and not forty keys.
const Key = memo(function Key({text, label = text, icon, glyph, name, width, height, onKey, onPress, active, accent, autoFocus, nextFocusRight}) {
  const [focused, setFocused] = useState(false);
  const lit = focused || active || accent, ink = lit ? PANE_INK : COLOR.snow;
  const dress = {width: px(width), height: px(height), backgroundColor: COLOR.glass};
  return (
    <View focusKey={name} autoFocus={autoFocus} nextFocusRight={nextFocusRight} onPress={onPress || (() => onKey(text))}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center justify-center gap-[7px] rounded-[10px]" style={dress}>
      {lit ? <Pane radius={10} focused={focused} color={accent && !focused ? paleOf(COLOR.accent, 0.4) : undefined} /> : null}
      {icon ? <Icon name={icon} size={18} color={ink} /> : null}
      {label ? <Text className={label.length > 1 ? 'font-mid text-[14px]' : 'font-mid text-[19px]'} style={{color: ink}}>{label}</Text> : null}
      {glyph ? <KeyGlyph name={glyph} color={lit ? PANE_INK : undefined} /> : null}
    </View>
  );
});

/** The text and what the keys do to it. onChange(text) after every change. */
const WALLS = {left: {left: 0}, right: {right: 0}};

export function useTyping(value, onChange) {
  const [state, dispatch] = useReducer(edit, value, text => editor(text));
  const now = useRef(state);
  now.current = state;
  const text = textOf(state), told = useRef(text);
  useEffect(() => { if (told.current !== text) { told.current = text; onChange?.(text); } }, [text, onChange]);
  const stop = useRef(null);
  useEffect(() => () => stop.current?.(), []);
  const erase = useCallback(() => {
    if (!now.current.at) { cue('error'); return; }
    cue('delete');
    dispatch({type: 'delete'});
    stop.current?.();
    stop.current = whileHeld('square', () => {
      if (!now.current.at) return false;
      dispatch({type: 'delete'});
      sound('delete');
      return true;
    });
  }, []);
  const type = useCallback(key => { cue(key === ' ' ? 'space' : 'key'); dispatch({type: 'insert', text: key}); }, []);
  return {state, text, dispatch, type, erase};
}

/** The field: the text around its caret. In focus, left and right move the caret. */
export function TypeField({typing, name, width, height = 50, icon, placeholder, hidden, down, note, fieldShortcut = true}) {
  const {state, dispatch} = typing;
  const [focused, setFocused] = useState(false);
  const show = part => (hidden ? '•'.repeat([...part].length) : part);
  const step = by => { cue('slide'); dispatch({type: 'move', by}); };
  // Two walls either side keep focus on the field: left and right land on them and the caret moves instead.
  const wall = (side, by) => <View focusKey={`${name}-${side}`} focusable={focused} onFocus={() => { step(by); focusKey(name); }} className="absolute top-0 bottom-0 w-[2px]" style={WALLS[side]} />;
  return (
    <View className="relative" style={{width: px(width + 8), height: px(height)}}>
      {wall('left', -1)}
      <View focusKey={name} nextFocusDown={down} nextFocusLeft={`${name}-left`} nextFocusRight={`${name}-right`} onPress={() => focusKey(down)}
        onFocus={() => setFocused(true)} onBlur={() => setTimeout(() => setFocused(focusKey.at()?.startsWith(name) || false), 0)}
        className="flex-row items-center px-[16px] gap-[12px] rounded-xl border-2 overflow-hidden"
        style={{marginLeft: px(4), width: px(width), height: px(height), borderColor: focused ? COLOR.pane : 'transparent', backgroundColor: focused ? COLOR.glassHi : COLOR.glass}}>
        {icon ? <Icon name={icon} size={19} color={focused ? COLOR.snow : COLOR.muted} /> : null}
        <View className="flex-1 flex-row items-center">
          <Text numberOfLines={1} className="font-mid text-[18px] text-snow">{show(before(state)).slice(-60)}</Text>
          <View className="w-[2px] mx-[1px] rounded-full" style={{height: px(24), backgroundColor: focused ? COLOR.snow : COLOR.accentHi}} />
          {state.chars.length ? <Text numberOfLines={1} className="font-mid text-[18px] text-snow">{show(after(state)).slice(0, 60)}</Text>
            : <Text numberOfLines={1} className="font-mid text-[16px] text-muted">{placeholder || ''}</Text>}
        </View>
        {note ? <Text className="font-semi text-[13px] text-muted">{note}</Text> : null}
        {fieldShortcut ? <KeyGlyph name="triangle" /> : null}
      </View>
      {wall('right', 1)}
    </View>
  );
}

/**
 * The keys. `more`: ready texts above them ('.com'); `capitals`: whether L2 makes capitals first; `extra`: [{key, label,
 * icon, onPress}] on the bottom line; `done`: {label, icon, onPress}. `right`: where Right from the last column goes.
 */
export const Keys = memo(function Keys({typing, width, keyH = 44, gap = 6, prefix, more, capitals, start, extra, done, right, vrSymbols, onSymbols}) {
  const {state, type, erase, dispatch} = typing;
  const [face, setFace] = useState(start === 'number' ? 'symbols' : null);   // null: the player's letters
  const [layout, setLayout] = useState(LAYOUTS[prefs.keys] && prefs.keys !== 'symbols' ? prefs.keys : 'abc');
  const floating = vrSymbols !== undefined;
  const rows = LAYOUTS[floating ? (vrSymbols ? 'symbols' : layout) : face || layout];
  const keyW = (width - 9 * gap) / 10;
  const shift = useCallback(() => {
    cue('shift');
    if (floating) { if (!vrSymbols) dispatch({type: 'shift'}); return; }
    if (!capitals) setFace(f => (f ? null : 'symbols'));
    else if (face) setFace(null);
    else if (state.shift) { dispatch({type: 'shift'}); setFace('symbols'); }
    else dispatch({type: 'shift'});
  }, [capitals, face, state.shift, dispatch, floating, vrSymbols]);
  const other = useCallback(() => { const next = layout === 'abc' ? 'qwerty' : 'abc'; cue('shift'); setPref('keys', next); setLayout(next); }, [layout]);
  const onAction = useCallback(action => { if (action !== 'l2') return false; shift(); return true; }, [shift]);
  const wide = n => keyW * n + gap * (n - 1);
  const free = 10 - 2 - 2 - (extra?.length || 0) * 1.5 - (done ? 2 : 0) - 2;
  return (
    <FocusScope focusKey={`${prefix}-keys`} onAction={onAction}>
      <View style={{gap: px(gap)}}>
        {more?.length ? (
          <View className="flex-row flex-wrap" style={{gap: px(gap)}}>
            {more.map(text => <Key key={text} text={text} name={`${prefix}-more:${text}`} width={Math.max(keyW, 16 + text.length * 9)} height={keyH * 0.84} onKey={type} />)}
          </View>
        ) : null}
        {rows.map((row, r) => (
          <View key={r} className="flex-row" style={{gap: px(gap)}}>
            {[...row].map((char, i) => (
              <Key key={i} text={char} label={state.shift && !face ? char.toUpperCase() : char} name={`${prefix}-key:${r}:${i}`} width={keyW} height={keyH}
                autoFocus={r === 0 && i === 0} onKey={type} nextFocusRight={i === 9 ? right : undefined} />
            ))}
          </View>
        ))}
        {floating ? (
          <View className="flex-row" style={{gap: px(gap)}}>
            <Key label={state.shift ? 'abc' : 'ABC'} glyph="l2" name={`${prefix}-shift`} width={wide(1.9)} height={keyH} active={state.shift} onPress={shift} />
            <Key label={vrSymbols ? 'abc' : '#+='} name={`${prefix}-symbols`} width={wide(1.25)} height={keyH} active={vrSymbols} onPress={onSymbols} />
            <Key icon="space" glyph="triangle" name={`${prefix}-space`} width={wide(2.15)} height={keyH} onPress={() => type(' ')} />
            <Key icon="backspace" glyph="square" name={`${prefix}-delete`} width={wide(1.65)} height={keyH} onPress={erase} />
            <Key label={layout === 'abc' ? 'QWERTY' : 'A to Z'} name={`${prefix}-layout`} width={wide(1.85)} height={keyH} onPress={other} />
            {extra?.map(one => <Key key={one.key} icon={one.icon} name={`${prefix}-${one.key}`} width={wide(1.2)} height={keyH} onPress={one.onPress} nextFocusRight={right} />)}
          </View>
        ) : (
        <View className="flex-row" style={{gap: px(gap)}}>
          <Key label={face ? 'abc' : state.shift ? '#+=' : capitals ? 'ABC' : '#+='} glyph="l2" name={`${prefix}-shift`} width={wide(2)} height={keyH} active={state.shift || Boolean(face)} onPress={shift} />
          <Key icon="space" glyph="r2" name={`${prefix}-space`} width={wide(Math.max(1.5, free))} height={keyH} onPress={() => type(' ')} />
          <Key icon="backspace" glyph="square" name={`${prefix}-delete`} width={wide(2)} height={keyH} onPress={erase} />
          <Key label={layout === 'abc' ? 'QWERTY' : 'A to Z'} name={`${prefix}-layout`} width={wide(2)} height={keyH} onPress={other} />
          {(extra || []).map(one => <Key key={one.key} icon={one.icon} label={one.label || ''} name={`${prefix}-${one.key}`} width={wide(1.5)} height={keyH} onPress={one.onPress} nextFocusRight={!done ? right : undefined} />)}
          {done ? <Key icon={done.icon || 'check'} glyph="options" accent name={`${prefix}-done`} width={wide(2)} height={keyH} onPress={done.onPress} nextFocusRight={right} /> : null}
        </View>
        )}
      </View>
    </FocusScope>
  );
});

/** What the buttons do while typing: true when it was one of theirs. `keys` is where Triangle returns to from the field. */
export function typingAction(action, typing, {field, keys}) {
  if (action === 'square') { typing.erase(); return true; }
  if (action === 'r2') { typing.type(' '); return true; }
  if (action === 'l1' || action === 'r1') {
    cue('slide');
    typing.dispatch({type: 'move', by: action === 'l1' ? -1 : 1});
    return true;
  }
  if (action === 'triangle') { cue('jump'); return focusKey(focusKey.at()?.startsWith(field) ? keys : field); }
  return false;
}
