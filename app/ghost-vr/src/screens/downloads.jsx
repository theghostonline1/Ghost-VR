// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Downloads: every install job, the running one first, each with its ring, its steps and what's
// left. Cross on a job opens its game; Square stops a job that hasn't finished; Triangle clears the
// finished ones.
import {memo, useCallback, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, Icon, ProgressRing, px, size} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {STEP_LABEL, cancel, clearFinished, getJobs, subscribeJobs} from '../data/jobs.js';

const LEFT = 56, WIDTH = 1280 - 2 * LEFT;
const SOURCE = {steam: 'Steam', link: 'Link', folder: 'Folder', vr: 'VR build'};

function remaining(job) {
  if (job.state !== 'running' || job.steps[job.step] !== 'download' || !job.total || !job.bytes || !job.startedAt) return '';
  const seconds = (Date.now() - job.startedAt) / 1000;
  const rate = job.bytes / Math.max(1, seconds);
  const left = (job.total - job.bytes) / Math.max(1, rate);
  return left > 90 ? `${Math.round(left / 60)} min left` : `${Math.max(1, Math.round(left))} s left`;
}

const JobRow = memo(function JobRow({job, index, onOpen, onFocus}) {
  const [focused, setFocused] = useState(false);
  const game = gameByKey(job.key);
  const type = typeOf(game);
  const whole = job.state === 'done' ? 1 : (job.step + job.progress) / job.steps.length;
  const step = job.steps[job.step];
  const line = job.state === 'done' ? (job.source === 'remove' ? 'Removed' : 'Ready on the Home screen')
    : job.state === 'failed' ? job.error
      : job.state === 'queued' ? 'Waiting for the one before it'
        : [STEP_LABEL[step], job.total && step === 'download' ? `${size(job.bytes)} of ${size(job.total)}` : '', remaining(job)]
          .filter(Boolean).join('  ·  ');
  return (
    <View focusKey={`job-${index}`} onPress={() => onOpen(job)} onFocus={() => { setFocused(true); onFocus(index); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[92px] px-[20px] gap-[20px] rounded-2xl bg-panel/90 border-2"
      style={{width: px(WIDTH), borderColor: focused ? type.color : '#332e55'}}>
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

export function DownloadsScreen({hide, covered}) {
  const nav = useNav();
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  const focused = useRef(null);
  const ordered = [...jobs].sort((a, b) => (a.state === 'running' ? -1 : b.state === 'running' ? 1 : 0) || b.id - a.id);
  const open = useCallback(job => nav.push('game', {key: job.key}), [nav]);
  const onFocusRow = useCallback(index => { focused.current = index; }, []);
  const onAction = useCallback(action => {
    if (action === 'triangle') { clearFinished(); focusKey('tab:downloads'); return true; }
    if (action === 'square' && focused.current != null) {
      const job = ordered[focused.current];
      if (job && job.state !== 'done' && job.state !== 'failed') cancel(job.id);
      return true;
    }
    return false;
  }, [ordered]);

  return (
    <FocusScope restoreFocus focusKey="screen-downloads" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:downloads'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        {ordered.length ? (
          <ScrollView className="absolute bottom-0" style={{top: px(100), left: px(LEFT), right: 0}}>
            <View className="gap-[12px] pt-[4px]">
              {ordered.map((job, index) => <JobRow key={job.id} job={job} index={index} onOpen={open} onFocus={onFocusRow} />)}
            </View>
            <View className="h-[160px]" />
          </ScrollView>
        ) : (
          <View className="absolute gap-[10px]" style={{left: px(LEFT), top: px(120)}}>
            <Text className="font-heavy text-[24px] text-snow">Nothing downloading</Text>
            <Text className="font-mid text-[16px] text-muted">Games you get from Steam, a folder or a link show up here while they install.</Text>
          </View>
        )}
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={ordered.length
            ? [['cross', 'Open game'], ['square', 'Stop'], ['triangle', 'Clear finished'], ['shoulders', 'Tabs']]
            : [['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
