// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Downloads: what is going in now with its speed, what waits, what failed and can be tried again, and what was finished
// lately; beside them the drives with their free space (Cross picks where new games go) and the mods with a newer
// version. Square stops or clears the line it is on.
import {memo, useCallback, useEffect, useMemo, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope, ScrollView, Svg, Path} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, ProgressBar, ProgressRing, Shade, px, size, soft} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {Empty} from '../ui/empty.jsx';
import {WAIT} from '../ui/jobpanel.jsx';
import {WidePic} from '../ui/widepic.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {useLoft} from '../ui/loft.js';
import {view} from '../ui/look.js';
import {HintBar, KeyGlyph} from '../../ui.jsx';
import {cue} from '../../sounds.js';
import {gameByKey} from '../catalog/index.js';
import {inkOn, typeOf} from '../theme.js';
import {STEP_LABEL, cancel, clearFinished, finishedJobs, forgetFinished, getJobs, retry, subscribeJobs} from '../data/jobs.js';
import {chooseDrive, drives, preferredDrive} from '../data/drives.js';
import {titleOf, updatesHere} from '../data/community.js';
import {subscribeFeed} from '../data/modfeed.js';
import {getState, subscribe} from '../data/state.js';
import {showToast} from '../app/events.js';

const TOP = 84, SIDE_W = 410, GAP = 26;
const SOURCE = {steam: 'Steam', link: 'Link', folder: 'Folder', vr: 'VR build', appmod: 'PS5 app', 'appmod-remove': 'PS5 app', nexusmod: 'Nexus Mods', 'nexusmod-remove': 'Nexus Mods',
  upscaler: 'AI upscaling', 'upscaler-remove': 'AI upscaling', payloadmod: 'Mod', 'payloadmod-remove': 'Mod', filemod: 'Mod', 'filemod-remove': 'Mod'};
const removes = source => source === 'remove' || source.endsWith('-remove');
const share = job => (job.state === 'done' ? 1 : (job.step + job.progress) / job.steps.length);

// --- speed --------------------------------------------------------------------------------------

const SAMPLES = 40;
/** The running download's speed, a sample a second: {list: bytes a second, now, left: seconds}. */
function useSpeed(job) {
  const seen = useRef({id: 0, bytes: 0, at: 0, list: []});
  const [speed, setSpeed] = useState({list: [], now: 0, left: 0});
  const latest = useRef(job);
  latest.current = job;
  useEffect(() => {
    if (!job) { seen.current = {id: 0, bytes: 0, at: 0, list: []}; setSpeed({list: [], now: 0, left: 0}); return undefined; }
    const id = setInterval(() => {
      const one = latest.current, last = seen.current, at = Date.now();
      if (!one?.bytes) return;
      if (last.id !== one.id || one.bytes < last.bytes) { seen.current = {id: one.id, bytes: one.bytes, at, list: []}; return; }
      const list = [...last.list, (one.bytes - last.bytes) / Math.max(0.2, (at - last.at) / 1000)].slice(-SAMPLES);
      seen.current = {id: one.id, bytes: one.bytes, at, list};
      const recent = list.slice(-5), now = recent.reduce((a, b) => a + b, 0) / recent.length;
      setSpeed({list, now, left: one.total && now > 1 ? (one.total - one.bytes) / now : 0});
    }, 1000);
    return () => clearInterval(id);
  }, [job?.id]); // eslint-disable-line react-hooks/exhaustive-deps
  return speed;
}

export function timeLeft(seconds) {
  if (!seconds || !Number.isFinite(seconds)) return '';
  if (seconds < 90) return `${Math.max(1, Math.round(seconds))} s left`;
  if (seconds < 5400) return `${Math.round(seconds / 60)} min left`;
  return `${Math.floor(seconds / 3600)} h ${Math.round((seconds % 3600) / 60)} min left`;
}

const Graph = memo(function Graph({list, color, width, height}) {
  if (list.length < 2) return <View style={{width: px(width), height: px(height)}} />;
  const top = Math.max(...list) * 1.15 || 1, step = 100 / (SAMPLES - 1), from = 100 - (list.length - 1) * step;
  const points = list.map((value, i) => `${(from + i * step).toFixed(2)} ${(30 - (value / top) * 28).toFixed(2)}`);
  return (
    <Svg width={px(width)} height={px(height)} viewBox="0 0 100 30" preserveAspectRatio="none">
      <Path d={`M${from.toFixed(2)} 30 L${points.join(' L')} L100 30 Z`} fill={`${color}33`} />
      <Path d={`M${points.join(' L')}`} stroke={color} strokeWidth={0.8} fill="none" />
    </Svg>
  );
});

// --- lines --------------------------------------------------------------------------------------

/** The job that runs, large. */
const Now = memo(function Now({job, width, onOpen, onFocus}) {
  const loft = useLoft();
  const [focused, setFocused] = useState(false);
  const speed = useSpeed(job.total ? job : null);
  const game = gameByKey(job.key), {color} = typeOf(game), step = job.steps[job.step];
  return (
    <View focusKey={`job:${job.id}`} autoFocus onPress={() => onOpen(job)} onFocus={() => { setFocused(true); onFocus(job); }} onBlur={() => setFocused(false)}
      className="rounded-2xl border-2 overflow-hidden" style={{width: px(width), borderColor: focused ? COLOR.pane : 'transparent',
        backgroundGradient: {type: 'linear', angle: 135, stops: [{color: `${color}40`}, {color: `${COLOR.panel}e6`, offset: 0.6}, {color: `${COLOR.panel}e6`}]}}}>
      <View className="flex-row items-center px-[18px] pt-[18px] pb-[14px] gap-[20px]">
        <WidePic game={game} height={102} radius={12} />
        <View className="flex-1 gap-[7px]">
          <View className="flex-row items-center gap-[10px]">{game ? <TypeBadge game={game} /> : null}<Text className="font-semi text-[13px] text-muted">{SOURCE[job.source] || ''}</Text>
            {loft && focused ? <JobHint job={job} /> : null}
          </View>
          <Text numberOfLines={1} className="font-heavy text-[22px] text-snow">{job.name}</Text>
          <Text numberOfLines={1} className="font-mid text-[14px] text-soft">{job.wait ? WAIT[job.wait]
            : [STEP_LABEL[step], job.total ? `${size(job.bytes)} of ${size(job.total)}` : '', timeLeft(speed.left)].filter(Boolean).join('  ·  ')}</Text>
        </View>
        {speed.now > 1 ? (
          <View className="items-end gap-[4px]">
            <Text className="font-heavy text-[24px] text-snow">{`${size(speed.now)}/s`}</Text>
            <Graph list={speed.list} color={color} width={210} height={44} />
          </View>
        ) : null}
        <ProgressRing fraction={share(job)} color={color} size={78}><Text className="font-heavy text-[17px] text-snow">{`${Math.round(share(job) * 100)}%`}</Text></ProgressRing>
      </View>
      <View className="flex-row gap-[6px] px-[18px] pb-[18px]">
        {job.steps.map((one, i) => (
          <View key={one} className="flex-1 h-[24px] items-center justify-center rounded-lg" style={{backgroundColor: i < job.step ? `${color}66` : i === job.step ? color : '#ffffff12'}}>
            <Text className="font-semi text-[12px]" style={{color: i === job.step ? inkOn(color) : COLOR.snow}}>{STEP_LABEL[one]}</Text>
          </View>
        ))}
      </View>
    </View>
  );
});

const ICON = {queued: ['clock', COLOR.soft], failed: ['refresh', COLOR.bad], done: ['check', COLOR.good]};
const Line = memo(function Line({job, name, width, onPress, onFocus}) {
  const loft = useLoft();
  const [focused, setFocused] = useState(false);
  const [icon, tint] = ICON[job.state];
  const words = job.state === 'failed' ? `${job.error}. Press to try again` : job.state === 'queued' ? 'Waiting for the one before it'
    : removes(job.source) ? 'Removed' : [job.size ? size(job.size) : '', job.at ? ago(job.at) : 'Ready'].filter(Boolean).join('  ·  ');
  return (
    <View focusKey={name} onPress={() => onPress(job)} onFocus={() => { setFocused(true); onFocus(job); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[56px] pr-[18px] gap-[14px] rounded-xl border-2 " style={{width: px(width), paddingLeft: px(5), ...soft(focused)}}>
      <WidePic game={gameByKey(job.key)} height={42} radius={8} />
      <Icon name={icon} size={18} color={tint} />
      <Text numberOfLines={1} className="font-semi text-[16px] text-snow" style={{maxWidth: px(width * 0.5)}}>{job.name}</Text>
      <Text numberOfLines={1} className={job.state === 'failed' ? 'flex-1 font-mid text-[14px] text-bad' : 'flex-1 font-mid text-[14px] text-muted'}>{words}</Text>
      {loft && focused ? <JobHint job={job} /> : <Text className="font-semi text-[13px] text-muted">{SOURCE[job.source] || ''}</Text>}
    </View>
  );
});

/** What Square does to the line in focus. */
const squareOn = job => (job.state === 'running' || job.state === 'queued' ? 'Stop' : 'Clear');

// The loft has no line of hints: they stand on the job itself.
function JobHint({job}) {
  return (
    <View pointerEvents="none" className="flex-row gap-[6px] items-center">
      <KeyGlyph name="square" />
      <Text className="font-mid text-[15px] text-snow">{squareOn(job)}</Text>
    </View>
  );
}

export function ago(at, now = Date.now()) {
  const minutes = Math.max(0, Math.round((now - at) / 60000));
  if (minutes < 2) return 'Just now';
  if (minutes < 60) return `${minutes} min ago`;
  if (minutes < 1440) return `${Math.round(minutes / 60)} h ago`;
  const days = Math.round(minutes / 1440);
  return days === 1 ? 'Yesterday' : `${days} days ago`;
}

const Heading = ({children, count}) => (
  <View className="flex-row items-center gap-[8px] h-[30px]">
    <Text className="font-mid text-[14px] text-muted">{children}</Text>
    {count ? <Text className="font-semi text-[13px] text-muted">{String(count)}</Text> : null}
  </View>
);

const Drive = memo(function Drive({drive, chosen, onPick, onFocus}) {
  const [focused, setFocused] = useState(false);
  const used = drive.total ? 1 - drive.free / drive.total : 0;
  return (
    <View focusKey={`drive:${drive.key}`} onPress={() => onPick(drive)} onFocus={() => { setFocused(true); onFocus(null); }} onBlur={() => setFocused(false)}
      className="px-[16px] py-[12px] gap-[9px] rounded-xl border-2" style={{...soft(focused)}}>
      <View className="flex-row items-center gap-[10px]">
        <Icon name="drive" size={18} color={chosen ? COLOR.accentHi : COLOR.muted} />
        <Text className="flex-1 font-semi text-[15px] text-snow">{drive.label}</Text>
        {chosen ? <Icon name="check" size={17} color={COLOR.accentHi} /> : null}
      </View>
      <ProgressBar fraction={used} color={used > 0.93 ? COLOR.bad : COLOR.accentHi} />
      <Text className="font-mid text-[13px] text-muted">{drive.total ? `${size(drive.free)} free of ${size(drive.total)}` : 'Free space unknown'}</Text>
    </View>
  );
});

const Update = memo(function Update({mod, onOpen, onFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`update:${mod.id}`} onPress={() => onOpen(mod)} onFocus={() => { setFocused(true); onFocus(null); lightFor(mod.game); }} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[52px] px-[16px] gap-[12px] rounded-xl border-2" style={{...soft(focused)}}>
      <Icon name="download" size={17} color={typeOf(mod.game).color} />
      <View className="flex-1">
        <Text numberOfLines={1} className="font-semi text-[14px] text-snow">{titleOf(mod)}</Text>
        <Text numberOfLines={1} className="font-mid text-[12px] text-muted">{mod.game.n}</Text>
      </View>
      <Icon name="chevron" size={14} color={COLOR.muted} />
    </View>
  );
});

// --- screen -------------------------------------------------------------------------------------

export const DownloadsScreen = memo(function DownloadsScreen({hide, covered}) {
  const nav = useNav();
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  useSyncExternalStore(subscribe, getState);   // a new drive, a finished job
  const [tick, setTick] = useState(0);
  useEffect(() => subscribeFeed(() => setTick(t => t + 1)), []);
  const space = useMemo(() => (hide ? [] : drives()), [hide, jobs.length, tick]); // eslint-disable-line react-hooks/exhaustive-deps
  const updates = useMemo(() => (hide ? [] : updatesHere()), [hide, jobs.length, tick]); // eslint-disable-line react-hooks/exhaustive-deps
  const running = jobs.find(job => job.state === 'running'), waiting = jobs.filter(job => job.state === 'queued');
  const failed = jobs.filter(job => job.state === 'failed' && job.error !== 'Cancelled').reverse();
  const finished = finishedJobs().map((job, i) => ({...job, id: `f${i}`, state: 'done'}));
  const focused = useRef(null);
  const [does, setDoes] = useState('');
  const onFocus = useCallback(job => { focused.current = job; setDoes(job ? squareOn(job) : ''); if (job) lightFor(gameByKey(job.key)); }, []);
  useEffect(() => { if (!covered && !focused.current) lightFor(null); }, [covered]);
  const open = useCallback(job => nav.push('game', {key: job.key}), [nav]);
  const again = useCallback(job => { cue('queue'); retry(job.id); }, []);
  const openMod = useCallback(mod => nav.push('mod', {id: mod.id}), [nav]);
  const pick = useCallback(drive => { cue('on'); chooseDrive(drive); showToast(`New games go to ${drive.label}`); }, []);
  const onAction = useCallback(action => {
    const job = focused.current;
    if (action !== 'square' || !job) return false;
    cue('delete');
    if (job.state === 'done') forgetFinished();
    else if (job.state === 'failed') clearFinished();
    else cancel(job.id);
    setTimeout(() => focusKey('screen-downloads'), 30);
    return true;
  }, []);
  const width = view.w - 2 * CONTENT_X - SIDE_W - GAP;
  const loft = useLoft();
  const nothing = !running && !waiting.length && !failed.length && !finished.length;
  const chosen = space.length ? preferredDrive(space) : null;
  return (
    <FocusScope restoreFocus focusKey="screen-downloads" inert={covered} onAction={onAction} onBack={() => { focusKey('tab:downloads'); return true; }}>
      <View className="absolute inset-0">
        {loft ? <>
          {nothing ? null : <View pointerEvents="none" className="absolute rounded-[22px] bg-ink/95" style={{left: px(CONTENT_X - 12), width: px(width + 24), top: px(TOP - 6), bottom: 0}} />}
          <View pointerEvents="none" className="absolute rounded-[22px] bg-panel/95" style={{right: px(CONTENT_X - 12), width: px(SIDE_W + 24), top: px(TOP - 6),
            height: px(Math.min(view.h - TOP, 72 + Math.max(1, space.length) * 92 + (updates.length ? 48 + updates.length * 90 : 0)))}} />
        </> : <Shade kind="grid" />}
        <FocusScope focusKey="downloads-list">
          <ScrollView className="absolute bottom-0" style={{left: px(CONTENT_X), top: px(TOP), width: px(width + 4)}}>
            <View className="gap-[8px] pb-[90px]">
              {running ? <Now job={running} width={width} onOpen={open} onFocus={onFocus} /> : null}
              {waiting.length ? <Heading count={waiting.length}>Next</Heading> : null}
              {waiting.map(job => <Line key={job.id} job={job} name={`job:${job.id}`} width={width} onPress={open} onFocus={onFocus} />)}
              {failed.length ? <Heading count={failed.length}>Didn’t finish</Heading> : null}
              {failed.map(job => <Line key={job.id} job={job} name={`job:${job.id}`} width={width} onPress={again} onFocus={onFocus} />)}
              {finished.length ? <Heading>Finished</Heading> : null}
              {finished.map(job => <Line key={job.id} job={job} name={`job:${job.id}`} width={width} onPress={open} onFocus={onFocus} />)}
            </View>
          </ScrollView>
        </FocusScope>
        {nothing ? (
          <View className="absolute top-0 bottom-0" style={{left: px(CONTENT_X), width: px(width)}}>
            <Empty icon="download" title="Nothing downloading" line="Games and mods you install show up here" top={250}
              action={{icon: 'globe', label: 'Open the Catalog', onPress: () => nav.enterTab('catalog')}} />
          </View>
        ) : null}
        <FocusScope focusKey="downloads-side">
          <ScrollView className="absolute bottom-0" style={{right: px(CONTENT_X), top: px(TOP), width: px(SIDE_W)}}>
            <View className="gap-[8px] pb-[90px]">
              <Heading>New games go to</Heading>
              {space.map(drive => <Drive key={drive.key} drive={drive} chosen={drive.key === chosen?.key} onPick={pick} onFocus={onFocus} />)}
              {updates.length ? <Heading count={updates.length}>Mod updates</Heading> : null}
              {updates.slice(0, 12).map(mod => <Update key={mod.id} mod={mod} onOpen={openMod} onFocus={onFocus} />)}
            </View>
          </ScrollView>
        </FocusScope>
        {loft ? null : <HintBar items={does && !nothing ? [['square', does], ['shoulders', 'Tabs']] : [['shoulders', 'Tabs']]} />}
      </View>
    </FocusScope>
  );
});

/** The jobs, newest first with the running one on top. */
export function useJobs() {
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  return [...jobs].sort((a, b) => (a.state === 'running' ? -1 : b.state === 'running' ? 1 : 0) || b.id - a.id);
}
