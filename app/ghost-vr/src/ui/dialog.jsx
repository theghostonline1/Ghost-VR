// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
import {View, Text, FocusScope} from '@ps5-react/core';
import {px} from './kit.jsx';

/** A dialog over the page: a title in the game's colour and its own focus. */
export function Dialog({focusKey, title, color, onClose, width = 620, children}) {
  return (
    <View className="absolute inset-0 items-center justify-center bg-ink/80">
      <FocusScope autoFocus trap focusKey={focusKey} onBack={() => { onClose(); return true; }}>
        <View className="gap-[14px] p-[28px] rounded-2xl bg-panel border border-line" style={{width: px(width)}}>
          <View className="flex-row items-center gap-[10px]">
            <View className="w-[4px] h-[20px] rounded-full" style={{backgroundColor: color}} />
            <Text className="font-heavy text-[22px] text-snow">{title}</Text>
          </View>
          {children}
        </View>
      </FocusScope>
    </View>
  );
}
