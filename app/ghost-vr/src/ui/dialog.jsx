// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
import {View, Text, FocusScope, useFocus} from '@ps5-react/core';
import {px} from './kit.jsx';

/** A dialog over the page: a title in the game's colour and its own focus. `over`: a second window on top (FocusCall). */
export function Dialog({focusKey, title, color, onClose, width = 620, over = null, children}) {
  return (
    <View className="absolute inset-0 items-center justify-center bg-gradient-to-b from-ink/60 via-ink/80 to-ink/60">
      <FocusScope autoFocus trap focusKey={focusKey} onBack={() => { onClose(); return true; }}>
        <View className="gap-[14px] p-[28px] rounded-2xl bg-gradient-to-b from-lifted to-panel border border-white/20 overflow-hidden" style={{width: px(width)}}>
          <View className="absolute left-0 right-0 top-0 h-[140px] rounded-2xl" style={{backgroundGradient: {type: 'linear', angle: 180, stops: [{color: `${color || '#5f7dff'}3d`}, {color: `${color || '#5f7dff'}00`}]}}} />
          <View className="flex-row items-center gap-[10px]">
            <View className="w-[4px] h-[20px] rounded-full" style={{backgroundColor: color}} />
            <Text className="font-heavy text-[22px] text-snow">{title}</Text>
          </View>
          {children}
        </View>
        {over}
      </FocusScope>
    </View>
  );
}

/**
 * Puts the focus on a key, from `call.current(key)`. A second window hands the focus back this way before it goes: a
 * focus that is lost and found again makes the toolkit forget where the first window was opened from. An element of its
 * own, so only this draws again as the focus moves.
 */
export function FocusCall({call}) {
  call.current = useFocus().focus;
  return null;
}
