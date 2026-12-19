// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// AI upscaling of a PC game, from its page (data/upscaling.js): what it would give and Install, or its settings and Remove.
import {View, Text} from '@ps5-react/core';
import {Button, COLOR} from './kit.jsx';
import {Dialog} from './dialog.jsx';
import {VrPanel} from './vrpanel.jsx';
import {DLSS_FOLDER, UPSCALER_BYTES, hasDlssFiles, upscalingBlocker, upscalersHere} from '../data/upscaling.js';
import {upscalingOf} from '../data/upscalerstate.js';
import {ownGraphics} from '../data/tiles.js';

const mb = bytes => `${Math.round(bytes / 1e6)} MB`;

/** `onJob(source)`: 'upscaler' puts it in, 'upscaler-remove' takes it out. */
export function UpscalePanel({game, info, place, color, onJob, onClose}) {
  const now = upscalingOf(info.tile), has = (now.has || []).join(now.on ? ' or ' : ' and ');
  if (now.on) {
    const alone = info.method === 'uevr' && !ownGraphics(info.tile);
    return (
      <VrPanel kind="upscale" place={place} color={color} onClose={onClose}
        lead={alone ? `The game’s ${now.has?.[0] || 'upscaler'} goes on by itself.` : `Turn on ${has || 'DLSS or FSR'} in the game’s graphics settings.`}
        hint={(key, value) => (key === 'upscaler' && value === 3 && !hasDlssFiles() ? `DLSS takes your own files: ${DLSS_FOLDER}` : null)}
        actions={<Button focusKey="upscale-remove" icon="trash" label="Remove" onPress={() => onJob('upscaler-remove')} />} />
    );
  }
  const why = upscalingBlocker(game), get = upscalersHere() ? 0 : UPSCALER_BYTES;
  return (
    <Dialog focusKey="upscale-dialog" title="AI upscaling" color={color} onClose={onClose} width={720}>
      {now.left ? <Text className="font-mid text-[16px]" style={{color: COLOR.warn}}>It’s out: the game crashed right after it went in.</Text> : null}
      <Text className="font-mid text-[17px] text-snow">{`This game has ${has}.`}</Text>
      <Text className="font-mid text-[16px] text-soft">{why || 'Less for the game to draw, sharp where you look. With FSR 4, FSR 3 or your own DLSS files.'}</Text>
      <View className="flex-row items-center gap-[12px] mt-[6px]">
        {why ? null : <Button focusKey="upscale-install" primary color={color} icon="download" label={get ? `Install · ${mb(get)}` : 'Install'} autoFocus onPress={() => onJob('upscaler')} />}
        <Button focusKey="upscale-close" icon="close" label="Close" autoFocus={Boolean(why)} onPress={onClose} />
      </View>
    </Dialog>
  );
}
