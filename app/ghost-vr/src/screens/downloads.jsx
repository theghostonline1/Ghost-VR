// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Downloads: every install job, the running one first, each with its ring, its steps and what's
// left. Cross on a job opens its game; Square stops a job that hasn't finished; Triangle clears the
// finished ones. Shown in Settings > Downloads (it was a tab of its own until the Discord suggestion of 12-12).
import {memo, useCallback, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, Icon, ProgressRing, px, size} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {WAIT} from '../ui/jobpanel.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {STEP_LABEL, cancel, clearFinished, getJobs, subscribeJobs} from '../data/jobs.js';

const SOURCE = {steam: 'Steam', link: 'Link', folder: 'Folder', vr: 'VR build', appmod: 'PS5 app', 'appmod-remove': 'PS5 app', nexusmod: 'Nexus Mods', 'nexusmod-remove': 'Nexus Mods', upscaler: 'AI upscaling', 'upscaler-remove': 'AI upscaling'};

function remaining(job) {
  if (job.state !== 'running' || job.steps[job.step] !== 'download' || !job.total || !job.bytes || !job.startedAt) return '';
  const seconds = (Date.now() - job.startedAt) / 1000;
  const rate = job.bytes / Math.max(1, seconds);
  const left = (job.total - job.bytes) / Math.max(1, rate);
  return left > 90 ? `${Math.round(left / 60)} min left` : `${Math.max(1, Math.round(left))} s left`;
}

const JobRow = memo(function JobRow({job, index, width, nextFocusLeft, onOpen, onFocus}) {
  const [focused, setFocused] = useState(false);
  const game = gameByKey(job.key);
  const type = typeOf(game);
  const whole = job.state === 'done' ? 1 : (job.step + job.progress) / job.steps.length;
  const step = job.steps[job.step];
  const line = job.state === 'done' ? (job.source === 'remove' || job.source.endsWith('-remove') ? 'Removed' : job.source === 'nexusmod' || job.source === 'upscaler' ? 'In the game from its next start' : 'Ready on the Home screen')
    : job.state === 'failed' ? job.error
      : job.state === 'queued' ? 'Waiting for the one before it'
        : job.wait ? WAIT[job.wait]
        : [STEP_LABEL[step], job.total && step === 'download' ? `${size(job.bytes)} of ${size(job.total)}` : '', remaining(job)]
          .filter(Boolean).join('  ·  ');
  return (
    <View focusKey={`job-${index}`} nextFocusLeft={nextFocusLeft} onPress={() => onOpen(job)} onFocus={() => { setFocused(true); onFocus(index); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[92px] px-[20px] gap-[20px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2"
      style={{width: px(width), borderColor: focused ? type.color : '#2c3a60'}}>
      <ProgressRing fraction={whole} color={job.state === 'failed' ? COLOR.bad : type.color} size={60}>
        {job.state === 'done' ? <Icon name="check" size={22} color={COLOR.good} />
          : job.state === 'failed' ? <Icon name="close" size={22} color={COLOR.bad} />
            : <Text className="font-heavy text-[14px] text-snow">{`${Math.round(whole * 100)}%`}</Text>}
      </ProgressRing>
      <View className="flex-1 gap-[6px]">
        <View className="flex-row items-center gap-[10px]">
          {game ? <TypeBadge game={game} /> : null}
          <Text numberOfLines={1} className="font-heavy text-[18px] text-snow">{job.name}</Text>
          <Text className="font-semi text-[13px] text-muted">{SOURCE[job.source]}</Text>
        </View>
        <Text numberOfLines={1} className={job.state === 'failed' ? 'font-semi text-[14px] text-bad' : 'font-mid text-[14px] text-soft'}>{line}</Text>
      </View>
      <View className="flex-row gap-[6px]">
        {job.steps.map((s, i) => (
          <View key={s} className="h-[24px] px-[9px] justify-center rounded-full"
            style={{backgroundColor: job.state === 'done' || i < job.step ? `${type.color}55` : i === job.step && job.state === 'running' ? type.color : '#ffffff12'}}>
            <Text className="font-semi text-[11px] text-white">{STEP_LABEL[s]}</Text>
          </View>
        ))}
      </View>
    </View>
  );
});

/** The jobs, newest first with the running one on top, or a line saying there are none. `after` is where focus goes
 * once Triangle has cleared the finished ones. */
export function useJobs() {
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  return [...jobs].sort((a, b) => (a.state === 'running' ? -1 : b.state === 'running' ? 1 : 0) || b.id - a.id);
}

export function JobList({width, nextFocusLeft, after}) {
  const nav = useNav();
  const ordered = useJobs();
  const focused = useRef(null);
  const open = useCallback(job => nav.push('game', {key: job.key}), [nav]);
  const onFocusRow = useCallback(index => { focused.current = index; }, []);
  const onAction = useCallback(action => {
    if (action === 'triangle') { clearFinished(); focusKey(after); return true; }
    if (action === 'square' && focused.current != null) {
      const job = ordered[focused.current];
      if (job && job.state !== 'done' && job.state !== 'failed') cancel(job.id);
      return true;
    }
    return false;
  }, [ordered, after]);
  if (!ordered.length) {
    return (
      <View className="pt-[4px]"><Text className="font-mid text-[16px] text-muted">Nothing downloading</Text></View>
    );
  }
  return (
    <FocusScope focusKey="settings-jobs" onAction={onAction}>
      <View className="gap-[10px]">
        {ordered.map((job, index) => <JobRow key={job.id} job={job} index={index} width={width} nextFocusLeft={nextFocusLeft}
          onOpen={open} onFocus={onFocusRow} />)}
      </View>
    </FocusScope>
  );
}
