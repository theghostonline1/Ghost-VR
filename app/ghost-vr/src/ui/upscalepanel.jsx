// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// AI upscaling of a PC or Quest game, from its page. One with DLSS, FSR or XeSS of its own (data/upscaling.js): what it would give
// and Install, or its settings and Remove. Any other: QSSR on the pictures it hands to the headset (PS5XR's xr_qssr.c), nothing to install.
import {useEffect} from 'react';
import {View, Text} from '@ps5-react/core';
import {Button, COLOR} from './kit.jsx';
import {Dialog} from './dialog.jsx';
import {VrPanel} from './vrpanel.jsx';
import {DLSS_FOLDER, QSSR_FOLDER, QSSR_LIBRARY, UPSCALER_BYTES, hasDlssFiles, hasQssrFile, layQssr, settleOpti, upscalingBlocker, upscalersHere} from '../data/upscaling.js';
import {upscalingOf} from '../data/upscalerstate.js';
import {UPSCALE_ANY, UPSCALE_OWN} from '../data/vrset.js';
import {ownGraphics} from '../data/tiles.js';

/** What a pick needs that isn't there yet: the player's own files. */
const qssrFile = () => (hasQssrFile() ? null : `QSSR takes ${QSSR_LIBRARY} from a PS5 game of yours: ${QSSR_FOLDER}`);
const missing = pick => (pick === 3 && !hasDlssFiles() ? `DLSS takes your own files: ${DLSS_FOLDER}` : pick === 5 ? qssrFile() : null);
const mb = bytes => `${Math.round(bytes / 1e6)} MB`;

/** Whether this game gets QSSR from PS5XR: it has no upscaler of its own that ours could stand in for. */
export const qssrForAny = (game, info) => game.t === 'quest' || !upscalingOf(info.tile).has?.length || Boolean(upscalingBlocker(game));

const ANY_LEAD = 'Sony’s AI upscaler: the game draws a smaller picture. Counts from the next start.';
const WORK = 'Less: up to 40 % off its work, a little less sharp. Least: up to 70 % off, softer.';
const ANY = {qssr: 'For a game too heavy for its picture size. For a light one, plain is as good and faster. Counts from the next start.',
  upwork: WORK};

/** `onJob(source)`: 'upscaler' puts it in, 'upscaler-remove' takes it out. */
export function UpscalePanel({game, info, place, color, onJob, onClose}) {
  const now = upscalingOf(info.tile), has = (now.has || []).join(now.on ? ' or ' : ' and ');
  useEffect(() => {
    layQssr().catch(() => {});   // a library put there since the app started counts from the next start too
    return () => { try { settleOpti(game); } catch { /* the game's drive is out */ } };   // and what is picked here
  }, [game]);
  if (!now.on && qssrForAny(game, info)) {
    return (
      <VrPanel kind="upscale" place={place} color={color} onClose={onClose} without={UPSCALE_OWN} first="qssr"
        names={{qssr: 'QSSR'}} lead={qssrFile() || ANY_LEAD} hint={key => (key === 'qssr' ? qssrFile() : null) || ANY[key]} />
    );
  }
  if (now.on) {
    const alone = info.method === 'uevr' && !ownGraphics(info.tile);
    return (
      <VrPanel kind="upscale" place={place} color={color} onClose={onClose} without={UPSCALE_ANY} first="upscaler"
        lead={alone ? `The game’s ${now.has?.[0] || 'upscaler'} goes on by itself.` : `Turn on ${has || 'DLSS or FSR'} in the game’s graphics settings.`}
        hint={(key, value) => (key === 'upscaler' ? missing(value) : key === 'upwork' ? `For QSSR. ${WORK}` : null)}
        actions={<Button focusKey="upscale-remove" icon="trash" label="Remove" onPress={() => onJob('upscaler-remove')} />} />
    );
  }
  const why = upscalingBlocker(game), get = upscalersHere() ? 0 : UPSCALER_BYTES;
  return (
    <Dialog focusKey="upscale-dialog" title="AI upscaling" color={color} onClose={onClose} width={720}>
      {now.left ? <Text className="font-mid text-[16px]" style={{color: COLOR.warn}}>It’s out: the game crashed right after it went in.</Text> : null}
      <Text className="font-mid text-[17px] text-snow">{`This game has ${has}.`}</Text>
      <Text className="font-mid text-[16px] text-soft">{why || 'Less for the game to draw, sharp where you look. With FSR 4, FSR 3 or your own DLSS or QSSR files.'}</Text>
      <View className="flex-row items-center gap-[12px] mt-[6px]">
        {why ? null : <Button focusKey="upscale-install" primary color={color} icon="download" label={get ? `Install · ${mb(get)}` : 'Install'} autoFocus onPress={() => onJob('upscaler')} />}
        <Button focusKey="upscale-close" icon="close" label="Close" autoFocus={Boolean(why)} onPress={onClose} />
      </View>
    </Dialog>
  );
}
