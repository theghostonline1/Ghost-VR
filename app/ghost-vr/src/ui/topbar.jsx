// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The top of every main screen: the mark and the wordmark, the tabs on one soft bar with the open one on a pale pane that
// glides to it, then search, the Steam account and the clock. The mark, the wordmark's "VR" and the pane take shades of
// the focused game's colours and fade smoothly to the next game's, or keep the accent chosen in Settings. Focusing
// a tab opens it, Cross or Down enters it; L1/R1 switch tabs from anywhere. Downloads has the number that wait or run.
import {memo, useCallback, useEffect, useMemo, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, motion, transitions} from '@ps5-react/core';
import {fromHD} from './resolution.js';
import {MARK as HD_MARK, WORD_PARTS} from '../../art.js';
import markVisor from '../../assets/mark-visor.png';
import markRing from '../../assets/mark-ring.png';
import markRingFade from '../../assets/mark-ring-fade.png';
import markLine from '../../assets/mark-line.png';
import wordGhost from '../../assets/word-ghost.png';
import wordVr from '../../assets/word-vr.png';
import wordVrFade from '../../assets/word-vr-fade.png';
import {ColorFade} from './fade.jsx';
import {COLOR, Icon, px, unit} from './kit.jsx';
import {focusKey} from './focus.jsx';
import {ambient} from './backdrop.jsx';
import {PANE_INK, ownAccent, view} from './look.js';
import {Pane} from './pane.jsx';
import {paletteFor, shadesOf} from '../theme.js';
import {hasSelection, useLoft} from './loft.js';
import {TABS, useNav} from './nav.jsx';
import {getJobs, subscribeJobs} from '../data/jobs.js';
import {steamState, subscribeSteam} from '../data/steam.js';
import {BetaTag, KeyGlyph} from '../../ui.jsx';

const LABELS = {home: 'Home', catalog: 'Catalog', library: 'Library', downloads: 'Downloads', settings: 'Settings'};
const ICONS = {home: 'home', catalog: 'globe', library: 'library', downloads: 'download', settings: 'settings'};
const GAP = 2;
// At size Large everything on the bar is wider and the screen isn't: narrower tabs, and no name beside the account's icon.
const roomy = () => view.w > 1300;
// In the loft the hint for Square has a place on the bar, so the tabs give some up.
const tabW = loft => (loft ? (roomy() ? 130 : 108) : roomy() ? 126 : 114);

const MARK = fromHD(HD_MARK);
const AT = {position: 'absolute', left: 0, top: 0, width: MARK, height: MARK};

// These follow the focused game; Downloads and Settings have none, so they show the app's colours instead of
// whichever game was focused last.
const GAME_TABS = new Set(['home', 'catalog', 'library']);

function usePalette(tab) {
  const {game, color} = useSyncExternalStore(ambient.subscribe, ambient.get);
  const own = GAME_TABS.has(tab) ? game : null, accent = ownAccent();
  return useMemo(() => (accent ? shadesOf(accent) : paletteFor(own, color)), [own, color, accent]);
}

/** The mark and the wordmark, coloured like the tab ring and fading with it: the lens behind the headset and the
 * light line in its shell take the colours, the headset stays white. */
function Brand({tab}) {
  const palette = usePalette(tab);
  const ghost = WORD_PARTS.ghost.map(fromHD), vr = WORD_PARTS.vr.map(fromHD);
  const vrLeft = fromHD(WORD_PARTS.vrLeft);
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
        <Image source={wordGhost} style={{position: 'absolute', left: 0, top: 0, width: ghost[0], height: ghost[1], tintColor: COLOR.snow}} />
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
  return <Text className="font-mid text-[17px] text-snow">{now}</Text>;
}

function useActiveJobs() {
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  return jobs.filter(job => job.state === 'queued' || job.state === 'running').length;
}

const Tab = memo(function Tab({name, open, onFocus, onBlur, badge}) {
  const loft = useLoft();
  const target = `screen-${name}`;
  return (
    <View focusKey={`tab:${name}`} onFocus={() => onFocus(name)} onBlur={() => onBlur(name)}
      onPress={() => focusKey(target)} nextFocusDown={target}
      className="h-[38px] flex-row items-center justify-center gap-[8px]" style={{width: px(tabW(loft))}}>
      {open && !badge && (!loft || roomy()) ? <Icon name={ICONS[name]} size={16} color={PANE_INK} /> : null}
      <Text className={loft ? 'font-semi text-[17px]' : open ? 'font-semi text-[15px]' : 'font-mid text-[15px]'} style={{color: open ? PANE_INK : COLOR.soft}}>{LABELS[name]}</Text>
      {badge ? (
        <View className="min-w-[20px] h-[20px] px-[5px] rounded-md items-center justify-center" style={{backgroundColor: open ? PANE_INK : COLOR.accent}}>
          <Text className="font-heavy text-[12px] text-white">{String(badge)}</Text>
        </View>
      ) : null}
    </View>
  );
});

// Read focus itself so a stale card reference never advertises Square on
// a category, shortcut, creator, or another tab. Reserve space to avoid jumps.
function offersOptions() {
  const key = focusKey.at() || '';
  return /^(home:|cat-box:|lib-box:)/.test(key) && hasSelection(null, key);
}

export const TopBar = memo(function TopBar({tab, onSelect}) {
  const [focused, setFocused] = useState(null);
  const [finding, setFinding] = useState(false);
  const loft = useLoft();
  const active = useActiveJobs();
  const options = useSyncExternalStore(focusKey.watch, offersOptions);
  const steam = useSyncExternalStore(subscribeSteam, steamState);
  const nav = useNav();
  const enter = useCallback(key => { setFocused(key); onSelect(key); }, [onSelect]);
  const leave = useCallback(key => {
    setTimeout(() => setFocused(current => (current === key ? null : current)), 0);
  }, []);
  const index = Math.max(0, TABS.indexOf(tab));
  return (
    <>
      {loft ? <View className="absolute" pointerEvents="none" style={{top: px(10), left: px(28), right: px(28),
        height: px(61), borderRadius: px(31), backgroundColor: COLOR.panel + 'f5', borderColor: COLOR.line, borderWidth: 2}} />
        : <View className="absolute left-0 right-0 top-0 h-[90px] bg-gradient-to-b from-ink/70 via-ink/30 to-transparent" pointerEvents="none" />}
      <View className="absolute left-[48px] right-[48px] top-[16px] h-[50px] flex-row items-center gap-[10px]">
        <Brand tab={tab} />
        <View className="flex-1" />
        <KeyGlyph name="l1" />
        <FocusScope focusKey="tabs" wrap>
          <View className="relative flex-row p-[5px] rounded-[15px] bg-raised/60" style={{gap: px(GAP)}}>
            <motion.View className="absolute top-[5px] left-[5px] h-[38px]" style={{width: px(tabW(loft))}}
              initial={false} animate={{x: unit(index * (tabW(loft) + GAP))}} transition={transitions.focus}>
              <Pane radius={10} focused={Boolean(focused)} follow={GAME_TABS.has(tab)} />
            </motion.View>
            {TABS.map(key => (
              <Tab key={key} name={key} open={key === tab} onFocus={enter} onBlur={leave}
                badge={key === 'downloads' ? active : 0} />
            ))}
          </View>
        </FocusScope>
        <KeyGlyph name="r1" />
        <View className="flex-1" />
        {loft ? (
          <View pointerEvents="none" className="flex-row items-center justify-center gap-[7px]" style={{width: px(96)}}>
            {options ? <><KeyGlyph name="square" /><Text className="font-mid text-[15px] text-soft">Options</Text></> : null}
          </View>
        ) : null}
        <View focusKey="top-search" onPress={() => nav.search()} nextFocusDown={`screen-${tab}`} onFocus={() => setFinding(true)} onBlur={() => setFinding(false)}
          className="flex-row items-center gap-[9px] h-[36px] px-[14px] rounded-[10px] bg-raised/60">
          {finding ? <Pane radius={10} focused follow={GAME_TABS.has(tab)} /> : null}
          <Icon name="search" size={16} color={finding ? PANE_INK : COLOR.soft} />
          <Text className="font-mid text-[15px]" style={{color: finding ? PANE_INK : COLOR.soft}}>Search</Text>
          <KeyGlyph name="triangle" />
        </View>
        {steam.signedIn ? (
          <View className="flex-row items-center gap-[8px] h-[36px] px-[12px] rounded-[10px] bg-raised/60">
            <Icon name="person" size={16} color={COLOR.soft} />
            {(loft ? view.w > 1500 : roomy()) ? <Text numberOfLines={1} className="font-mid text-[14px] text-soft" style={loft ? {maxWidth: px(102)} : undefined}>{steam.account}</Text> : null}
          </View>
        ) : null}
        <Clock />
      </View>
    </>
  );
});
