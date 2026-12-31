// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A list with nothing in it says so, and offers the way out when there is one.
import {useLoft} from './loft.js';
import {View, Text} from '@ps5-react/core';
import {Button, COLOR, Icon, px} from './kit.jsx';

/** action: {label, icon, onPress} */
export function Empty({icon, title, line, action, top = 260}) {
  const loft = useLoft();
  return (
    <View className="absolute left-0 right-0 items-center gap-[14px]" style={{top: px(top)}}>
      {loft ? <View pointerEvents="none" className="absolute rounded-[26px] bg-panel/95" style={{top: px(-26), bottom: px(-26), width: px(500)}} /> : null}
      <View className="w-[84px] h-[84px] rounded-[24px] items-center justify-center bg-raised/65"><Icon name={icon} size={38} color={COLOR.muted} /></View>
      <Text className="font-heavy text-[21px] text-snow">{title}</Text>
      {line ? <Text className="font-mid text-[15px] text-muted">{line}</Text> : null}
      {action ? <Button icon={action.icon} label={action.label} onPress={action.onPress} focusKey="empty-action" /> : null}
    </View>
  );
}
