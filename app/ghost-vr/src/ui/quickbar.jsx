// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The buttons between Home's top and its rows: what isn't a game or a mod but is one press away.
import {memo, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, px} from './kit.jsx';
import {useLoft} from './loft.js';
import {Pane} from './pane.jsx';
import {PANE_INK, view} from './look.js';

export const BAR_H = 42;

const Quick = memo(function Quick({item, down}) {
  const [focused, setFocused] = useState(false);
  // Equal widths, or by its words where there's no room for that (size Large)
  const loft = useLoft();
  const dress = {backgroundColor: loft ? COLOR.panel + 'fa' : COLOR.glass, flexGrow: 1, flexBasis: view.w > 1300 ? 0 : 'auto'};
  return (
    <View focusKey={`quick:${item.key}`} onPress={item.onPress} nextFocusDown={down} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center justify-center h-[42px] gap-[9px] rounded-xl" style={dress}>
      {focused ? <Pane radius={12} focused /> : null}
      <Icon name={item.icon} size={18} color={focused ? PANE_INK : item.color} />
      <Text numberOfLines={1} className={loft && view.w > 1300 ? 'font-semi text-[17px]' : 'font-mid text-[15px]'} style={{color: focused ? PANE_INK : loft ? COLOR.snow : COLOR.soft}}>{item.label}</Text>
    </View>
  );
});

/** items: [{key, label, icon, color, onPress}] */
export const QuickBar = memo(function QuickBar({items, top, down}) {
  return (
    <FocusScope focusKey="quickbar">
      <View className="absolute flex-row gap-[10px]" style={{left: px(CONTENT_X), right: px(CONTENT_X), top: px(top)}}>
        {items.map(item => <Quick key={item.key} item={item} down={down} />)}
      </View>
    </FocusScope>
  );
});
