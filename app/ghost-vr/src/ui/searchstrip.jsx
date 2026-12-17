// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Library's search keys (Ghost Play's alphabet strip, once the Search tab): letters in two rows, then the
// digits with space, delete and clear. Delete and Clear carry the Triangle and Square glyphs, the buttons that do
// the same, instead of a hint in the corner (Discord suggestion 12-12). Up from the top row goes to the search
// field, Left from any row to the list the search is in, never to whichever list sits level with it (moving
// onto a list picks it).
import {memo, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, px} from './kit.jsx';
import {KeyGlyph} from '../../ui.jsx';

const ROWS = ['abcdefghijklm', 'nopqrstuvwxyz', '1234567890'];
export const KEY_W = 40, KEY_H = 42, KEY_GAP = 4, ROW_GAP = 6;
export const STRIP_H = ROWS.length * KEY_H + (ROWS.length - 1) * ROW_GAP;
const WIDE = 104;

const Key = memo(function Key({label, icon, glyph, width = KEY_W, onPress, focusKey: key, nextFocusUp, nextFocusLeft}) {
  const [focused, setFocused] = useState(false);
  const ink = focused ? COLOR.white : COLOR.soft;
  return (
    <View onPress={onPress} focusKey={key} nextFocusUp={nextFocusUp} nextFocusLeft={nextFocusLeft}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row gap-[7px] rounded-xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 items-center justify-center focused:bg-accent focused:border-accent-hi"
      style={{width: px(width), height: px(KEY_H)}}>
      {icon ? <Icon name={icon} size={20} color={ink} />
        : <Text className={focused ? 'font-heavy text-[17px] text-white' : 'font-semi text-[17px] text-soft'}>{label}</Text>}
      {glyph ? <KeyGlyph name={glyph} /> : null}
    </View>
  );
});

/** The keys. onBack closes the strip; up is the search field's focusKey, left the list's. */
export const SearchStrip = memo(function SearchStrip({onKey, onSpace, onDelete, onClear, onBack, up, left}) {
  const onAction = action => {
    if (action === 'triangle') { onDelete(); return true; }
    if (action === 'square') { onClear(); return true; }
    return false;
  };
  return (
    <FocusScope focusKey="library-strip" onAction={onAction} onBack={onBack}>
      <View style={{gap: px(ROW_GAP)}}>
        {ROWS.map((row, r) => (
          <View key={row} className="flex-row" style={{gap: px(KEY_GAP)}}>
            {[...row].map((ch, i) => (
              <Key key={ch} label={ch} focusKey={`skey-${ch}`} onPress={() => onKey(ch)}
                nextFocusUp={r === 0 ? up : undefined} nextFocusLeft={i === 0 ? left : undefined} />
            ))}
            {r === 2 ? (
              <>
                <View style={{width: px(16)}} />
                <Key icon="space" width={WIDE} onPress={onSpace} focusKey="skey-space" />
                <Key icon="backspace" glyph="triangle" width={WIDE} onPress={onDelete} focusKey="skey-delete" />
                <Key label="Clear" glyph="square" width={WIDE} onPress={onClear} focusKey="skey-clear" />
              </>
            ) : null}
          </View>
        ))}
      </View>
    </FocusScope>
  );
});
