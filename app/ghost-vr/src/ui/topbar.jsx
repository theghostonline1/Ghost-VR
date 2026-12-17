// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The top of every main screen: the mark and the wordmark, the tabs with their icons in a glass bar,
// the open tab ringed by a slowly turning band, then the Steam account and the clock. The mark, the
// wordmark's "VR" and the ring take shades of the focused game's colours (the VR type colours before
// any game has focus) and fade smoothly to the next game's. Focusing a tab opens it, Cross or Down enters it;
// L1/R1 switch tabs from anywhere. Settings shows how many installs are waiting or running, and while there are
// any, entering it lands on its Downloads section (the list that was the Downloads tab). Mods shows how many mods here
// have a newer version.
import {memo, useCallback, useEffect, useMemo, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, Animated, Easing, useAnimatedValue, motion, transitions} from '@ps5-react/core';
import {MARK, WORD_PARTS} from '../../art.js';
import markVisor from '../../assets/mark-visor.png';
import markRing from '../../assets/mark-ring.png';
import markRingFade from '../../assets/mark-ring-fade.png';
import markLine from '../../assets/mark-line.png';
import wordGhost from '../../assets/word-ghost.png';
import wordVr from '../../assets/word-vr.png';
import wordVrFade from '../../assets/word-vr-fade.png';
import {ColorFade} from './fade.jsx';
import {COLOR, Icon, px} from './kit.jsx';
import {focusKey} from './focus.jsx';
import {ambient} from './backdrop.jsx';
import {paletteFor} from '../theme.js';
import {TABS} from './nav.jsx';
import {useModUpdates} from './modparts.jsx';
import {updatesHere} from '../data/community.js';
import {getJobs, subscribeJobs} from '../data/jobs.js';
import {steamState, subscribeSteam} from '../data/steam.js';
import {BetaTag} from '../../ui.jsx';

const LABELS = {home: 'Home', library: 'Library', mods: 'Mods', settings: 'Settings'};
const ICONS = {home: 'home', library: 'library', mods: 'vr2', settings: 'settings'};
const TAB_W = 136, GAP = 6;
const STEP = TAB_W + GAP;

const ring = colors => ({type: 'conic', width: 3, stops: colors.map((color, i) => ({color, offset: i / (colors.length - 1)}))});
const AT = {position: 'absolute', left: 0, top: 0, width: MARK, height: MARK};

// Home, Library and Mods follow the focused game; Settings has none, so it shows the app's colours instead of
// whichever game was focused last.
const GAME_TABS = new Set(['home', 'library', 'mods']);

function usePalette(tab) {
  const {game, color} = useSyncExternalStore(ambient.subscribe, ambient.get);
  const own = GAME_TABS.has(tab) ? game : null;
  return useMemo(() => paletteFor(own, color), [own, color]);
}

/** The mark and the wordmark, coloured like the tab ring and fading with it: the lens behind the headset and the
 * light line in its shell take the colours, the headset stays white. */
function Brand({tab}) {
  const palette = usePalette(tab);
  const {ghost, vr, vrLeft} = WORD_PARTS;
  return (
    <View className="flex-row items-center gap-[10px]">
      <View style={{width: MARK, height: MARK}}>
        <ColorFade value={palette} render={p => (
          <>
            <Image source={markRing} style={{...AT, tintColor: p[0]}} />
            <Image source={markRingFade} style={{...AT, tintColor: p[3]}} />
          </>
        )} />
        <Image source={markVisor} style={AT} />
        <ColorFade value={palette} render={p => <Image source={markLine} style={{...AT, tintColor: p[2]}} />} />
      </View>
      <View style={{width: vrLeft + vr[0], height: ghost[1]}}>
        <Image source={wordGhost} style={{position: 'absolute', left: 0, top: 0, width: ghost[0], height: ghost[1], tintColor: '#f4f7ff'}} />
        <ColorFade value={palette} style={{position: 'absolute', left: vrLeft, top: 0, width: vr[0], height: vr[1]}} render={p => (
          <>
            <Image source={wordVr} style={{position: 'absolute', left: 0, top: 0, width: vr[0], height: vr[1], tintColor: p[1]}} />
            <Image source={wordVrFade} style={{position: 'absolute', left: 0, top: 0, width: vr[0], height: vr[1], tintColor: p[0]}} />
          </>
        )} />
      </View>
      <BetaTag />
    </View>
  );
}

function clockText() {
  const now = new Date();
  return `${String(now.getHours()).padStart(2, '0')}:${String(now.getMinutes()).padStart(2, '0')}`;
}

function Clock() {
  const [now, setNow] = useState(clockText);
  useEffect(() => {
    const id = setInterval(() => setNow(clockText()), 15000);
    return () => clearInterval(id);
  }, []);
  return <Text className="font-semi text-[18px] text-snow">{now}</Text>;
}

/** The open tab's pill: a dark glass fill and the turning colour ring, fading to new colours. */
function Pill({focused, tab}) {
  const palette = usePalette(tab);
  const angle = useAnimatedValue(0);
  useEffect(() => {
    const run = Animated.loop(Animated.timing(angle, {toValue: 360, duration: 9000, easing: Easing.linear}));
    run.start();
    return () => run.stop();
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <View className="absolute inset-0">
      <View className="absolute inset-0" style={{borderRadius: px(21), backgroundGradient: {type: 'linear', angle: 180,
        stops: focused ? [{color: '#ffffff47'}, {color: '#ffffff1f'}] : [{color: '#ffffff26'}, {color: '#ffffff0d'}]}}} />
      <ColorFade value={palette} render={p => (
        <Animated.View pointerEvents="none" style={{position: 'absolute', left: 0, top: 0, right: 0, bottom: 0,
          borderRadius: px(21), borderGradient: ring(p), borderGradientAngle: angle}} />
      )} />
    </View>
  );
}

function useActiveJobs() {
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  return jobs.filter(job => job.state === 'queued' || job.state === 'running').length;
}

const Tab = memo(function Tab({name, open, onFocus, onBlur, badge, into}) {
  const target = into || `screen-${name}`;
  return (
    <View focusKey={`tab:${name}`} onFocus={() => onFocus(name)} onBlur={() => onBlur(name)}
      onPress={() => focusKey(target)} nextFocusDown={target}
      className="h-[42px] flex-row items-center justify-center gap-[8px]" style={{width: px(TAB_W)}}>
      <Icon name={ICONS[name]} size={18} color={open ? COLOR.white : COLOR.muted} />
      <Text className={open ? 'font-semi text-[15px] text-white' : 'font-semi text-[15px] text-muted'}>{LABELS[name]}</Text>
      {badge ? (
        <View className="min-w-[20px] h-[20px] px-[5px] rounded-full bg-accent items-center justify-center">
          <Text className="font-heavy text-[12px] text-white">{String(badge)}</Text>
        </View>
      ) : null}
    </View>
  );
});

export const TopBar = memo(function TopBar({tab, onSelect}) {
  const [focused, setFocused] = useState(null);
  const active = useActiveJobs();
  const changes = useModUpdates();
  const newer = useMemo(() => updatesHere().length, [changes]); // eslint-disable-line react-hooks/exhaustive-deps
  const steam = useSyncExternalStore(subscribeSteam, steamState);
  const enter = useCallback(key => { setFocused(key); onSelect(key); }, [onSelect]);
  const leave = useCallback(key => {
    setTimeout(() => setFocused(current => (current === key ? null : current)), 0);
  }, []);
  const index = Math.max(0, TABS.indexOf(tab));
  return (
    <>
      <View className="absolute left-0 right-0 top-0 h-[110px] bg-gradient-to-b from-ink/70 via-ink/30 to-transparent" pointerEvents="none" />
      <View className="absolute left-[56px] right-[56px] top-[24px] h-[54px] flex-row items-center gap-[12px]">
        <Brand tab={tab} />
        <View className="w-[8px]" />
        <FocusScope focusKey="tabs" wrap>
          <View className="relative flex-row p-[5px] rounded-full bg-gradient-to-b from-white/10 to-white/[0.03] border border-white/15" style={{gap: px(GAP)}}>
            <motion.View className="absolute top-[5px] left-[5px] h-[42px]" style={{width: px(TAB_W)}}
              initial={false} animate={{x: index * STEP}} transition={transitions.focus}>
              <Pill focused={Boolean(focused)} tab={tab} />
            </motion.View>
            {TABS.map(key => (
              <Tab key={key} name={key} open={key === tab} onFocus={enter} onBlur={leave}
                badge={key === 'settings' ? active : key === 'mods' ? newer : 0} into={key === 'settings' && active ? 'setside:downloads' : undefined} />
            ))}
          </View>
        </FocusScope>
        <View className="flex-1" />
        {steam.signedIn ? (
          <View className="flex-row items-center gap-[8px] h-[34px] px-[12px] rounded-full bg-gradient-to-b from-white/10 to-white/[0.03] border border-white/15">
            <Icon name="person" size={16} color={COLOR.soft} />
            <Text numberOfLines={1} className="font-semi text-[14px] text-soft">{steam.account}</Text>
          </View>
        ) : null}
        <Clock />
      </View>
    </>
  );
});
