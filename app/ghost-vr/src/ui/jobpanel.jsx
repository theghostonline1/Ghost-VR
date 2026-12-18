// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A running install on a game's or a mod's page: how far it is, its steps, its bytes.
import {View, Text} from '@ps5-react/core';
import {ProgressRing, size} from './kit.jsx';
import {STEP_LABEL} from '../data/jobs.js';
import {inkOn} from '../theme.js';

/** What a waiting job needs from the player. */
export const WAIT = {nexus: 'Press Slow download on the page that opened, then come back here'};

export function JobPanel({job, color}) {
  const step = job.steps[job.step];
  const whole = (job.step + job.progress) / job.steps.length;
  return (
    <View className="flex-row items-center gap-[18px] h-[84px] px-[18px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border border-white/10 w-[620px]">
      <ProgressRing fraction={whole} color={color} size={60}>
        <Text className="font-heavy text-[14px] text-snow">{`${Math.round(whole * 100)}%`}</Text>
      </ProgressRing>
      <View className="flex-1 gap-[6px]">
        <Text numberOfLines={1} className="font-heavy text-[17px] text-snow">{job.state === 'queued' ? 'Waiting' : WAIT[job.wait] || STEP_LABEL[step]}</Text>
        <View className="flex-row gap-[6px]">
          {job.steps.map((s, i) => (
            <View key={s} className="h-[22px] px-[8px] justify-center rounded-full"
              style={{backgroundColor: i < job.step ? `${color}55` : i === job.step ? color : '#ffffff14'}}>
              <Text className="font-semi text-[11px]" style={{color: i === job.step ? inkOn(color) : '#ffffff'}}>{STEP_LABEL[s]}</Text>
            </View>
          ))}
        </View>
      </View>
      {job.total ? <Text className="font-semi text-[13px] text-muted">{`${size(job.bytes)} of ${size(job.total)}`}</Text> : null}
    </View>
  );
}
