// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Text entry with the controller (Ghost Play's): a field above a key grid. Links and e-mail addresses
// get their own row of shortcuts, passwords stay hidden until Square shows them. Triangle deletes, R2
// adds a space, L1/R1 move the cursor and Options finishes; each key that has a button shows its glyph
// (Discord suggestion 12-12), so only L1/R1 is left in the hints. The caller gets the text through
// params.onDone.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, Shade, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {Hints, KeyGlyph} from '../../ui.jsx';
import {setSoftPress} from '../../sounds.js';

const LETTERS = ['1234567890', 'qwertyuiop', 'asdfghjkl\'', 'zxcvbnm,.-'];
const SYMBOLS = ['1234567890', '!@#$%^&*()', '-_=+[]{};:', '/\\?<>|~`"\''];
const EXTRAS = {
  url: ['https://', 'http://', 'www.', '.com', '.net', '/', ':', '.', '192.168.'],
  address: ['192.168.', '10.', '.', ':', '.local'],   // a computer on the home network (Stream from PC)
  email: ['@', '.com', '@gmail.com', '@outlook.com', '.', '_', '-'],
  number: [],
  text: [],
  password: [],
};
const KEY_W = 82, GAP = 8;

// A letter key passes its text to onKey, which stays the same function between renders, so typing
// redraws the field and not all forty keys.
const Key = memo(function Key({label, icon, glyph, id, width = KEY_W, onPress, onKey, active, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const press = useCallback(() => (onKey ? onKey(label) : onPress?.()), [onKey, onPress, label]);
  const lit = focused || active;
  return (
    <View onPress={press} autoFocus={autoFocus} focusKey={`key:${id || label || icon}`} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className={active && !focused
        ? 'flex-row gap-[8px] h-[54px] rounded-xl bg-raised border-2 border-accent items-center justify-center'
        : 'flex-row gap-[8px] h-[54px] rounded-xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 items-center justify-center focused:bg-accent focused:border-accent-hi'}
      style={{width: px(width)}}>
      {icon ? <Icon name={icon} size={22} color={lit ? COLOR.white : COLOR.soft} />
        : <Text className={focused ? 'font-heavy text-[20px] text-white' : 'font-semi text-[20px] text-soft'}>{label}</Text>}
      {glyph ? <KeyGlyph name={glyph} /> : null}
    </View>
  );
});

export function KeyboardScreen({params, hide, covered}) {
  const nav = useNav();
  const {title, kind = 'text', onDone} = params;
  const [value, setValue] = useState(params.value || '');
  const [cursor, setCursor] = useState((params.value || '').length);
  const [shift, setShift] = useState(false);
  const [symbols, setSymbols] = useState(kind === 'number');
  const [reveal, setReveal] = useState(kind !== 'password');

  const insert = useCallback(text => {
    setValue(v => v.slice(0, cursor) + text + v.slice(cursor));
    setCursor(c => c + text.length);
    setShift(false);
  }, [cursor]);
  const erase = useCallback(() => {
    if (!cursor) return;
    setValue(v => v.slice(0, cursor - 1) + v.slice(cursor));
    setCursor(c => c - 1);
  }, [cursor]);
  const insertRef = useRef(insert);
  insertRef.current = insert;
  const onKey = useCallback(text => insertRef.current(text), []);
  useEffect(() => { setSoftPress(true); return () => setSoftPress(false); }, []);
  const done = useCallback(() => { nav.pop(); onDone?.(value.trim() === value ? value : value.trim()); }, [nav, onDone, value]);

  const onAction = useCallback(action => {
    if (action === 'triangle') { erase(); return true; }
    if (action === 'r2') { insert(' '); return true; }
    if (action === 'l1') { setCursor(c => Math.max(0, c - 1)); return true; }
    if (action === 'r1') { setCursor(c => Math.min(value.length, c + 1)); return true; }
    if (action === 'square' && kind === 'password') { setReveal(r => !r); return true; }
    if (action === 'options') { done(); return true; }
    return false;
  }, [erase, insert, value.length, kind, done]);

  const rows = symbols ? SYMBOLS : LETTERS;
  const shown = reveal ? value : '•'.repeat(value.length);
  const width = 10 * KEY_W + 9 * GAP;
  return (
    <FocusScope autoFocus trap focusKey="keyboard" inert={covered} onBack={() => { nav.pop(); return true; }} onAction={onAction}>
      <View className={hide ? 'hidden' : 'absolute inset-0 items-center'}>
        <Shade kind="centre" />
        <View style={{width: px(width), marginTop: px(70)}} className="gap-[14px]">
          <Text className="font-heavy text-[26px] text-snow">{title}</Text>
          <View className="h-[64px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-accent flex-row items-center px-[20px]">
            <Text numberOfLines={1} className="font-semi text-[22px] text-snow">{shown.slice(0, cursor)}</Text>
            <View className="w-[3px] h-[30px] bg-accent-hi mx-[2px]" />
            <Text numberOfLines={1} className="font-semi text-[22px] text-snow">{shown.slice(cursor)}</Text>
            {!value ? <Text className="font-mid text-[20px] text-muted">{params.placeholder || ''}</Text> : null}
          </View>
          {EXTRAS[kind]?.length ? (
            <View className="flex-row flex-wrap" style={{gap: px(GAP)}}>
              {EXTRAS[kind].map(text => <Key key={text} id={`more${text}`} label={text} width={text.length > 4 ? 120 : 82} onKey={onKey} />)}
            </View>
          ) : null}
          <View style={{gap: px(GAP)}}>
            {rows.map((row, r) => (
              <View key={r} className="flex-row" style={{gap: px(GAP)}}>
                {[...row].map((ch, i) => {
                  const out = shift ? ch.toUpperCase() : ch;
                  return <Key key={i} label={out} autoFocus={r === 1 && i === 0} onKey={onKey} />;
                })}
              </View>
            ))}
            <View className="flex-row" style={{gap: px(GAP)}}>
              <Key label={shift ? 'ABC' : 'abc'} active={shift} width={KEY_W + 30} onPress={() => setShift(s => !s)} />
              <Key label={symbols ? 'ABC' : '#+='} width={KEY_W + 30} onPress={() => setSymbols(s => !s)} />
              <Key icon="space" glyph="r2" width={KEY_W * 3 + GAP * 2 + 20} onPress={() => insert(' ')} />
              <Key icon="backspace" glyph="triangle" width={KEY_W + 30} onPress={erase} />
              {kind === 'password' ? <Key icon={reveal ? 'eyeoff' : 'eye'} glyph="square" onPress={() => setReveal(r => !r)} /> : null}
              <Key icon="check" glyph={kind === 'password' ? undefined : 'options'} width={kind === 'password' ? KEY_W + 50 : KEY_W * 2 + GAP + 50} active onPress={done} />
            </View>
          </View>
        </View>
        <View className="mt-[16px]"><Hints items={[['shoulders', 'Cursor']]} /></View>
      </View>
    </FocusScope>
  );
}

/** Opens the keyboard and resolves with the text, or null when the user backs out. */
export function askText(nav, {title, value = '', kind = 'text', placeholder = ''}) {
  return new Promise(resolve => {
    let answered = false;
    nav.push('keyboard', {title, value, kind, placeholder, onDone: text => { answered = true; resolve(text); }});
    askText.cancel = () => { if (!answered) resolve(null); };
  });
}
