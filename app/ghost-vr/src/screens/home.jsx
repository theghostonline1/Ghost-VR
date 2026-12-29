// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Home: the focused game or mod up top (its art, its VR type, whether it works, what it needs), a bar of buttons, then
// rows that mix games and mods (data/homerows.js), which Customize Home puts in order and hides. Up and Down go to the
// nearest box on screen. A row ends with a box that opens its whole list.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, SectionTitle, px, unit} from '../ui/kit.jsx';
import {Badges} from '../ui/badges.jsx';
import {GameCard, MoreCard} from '../ui/card.jsx';
import {LAND_H, MakerCard, ModCard} from '../ui/modcard.jsx';
import {QuickBar} from '../ui/quickbar.jsx';
import {lightFor, LoftWindow} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {createStore, useStore} from '../ui/store.js';
import {paleOf, view} from '../ui/look.js';
import {HintBar} from '../../ui.jsx';
import {GENRES} from '../catalog/filter.js';
import {subscribeCharts} from '../data/charts.js';
import {iconHere, modsFor, titleOf, creditOf} from '../data/community.js';
import {homeRows} from '../data/homerows.js';
import {isInstalled, subscribeInstalled} from '../data/console.js';
import {subscribeFeed} from '../data/modfeed.js';
import {subscribe} from '../data/state.js';
import {subscribeWorks, worksCount} from '../data/works.js';
import {CONTROLLERS, WHY} from '../theme.js';
import {surprise} from './surprise.jsx';
import {openCatalog} from './catalog.jsx';

import {HOME_SPOT as SPOT_Y, HOME_BAR as BAR_Y, HOME_ROWS as ROWS_Y, useLoft} from '../ui/loft.js';
const LIFT = 8, GAP = 14, H = 176;
const TITLE_H = 28;
const rowHeight = h => TITLE_H + h + 2 * LIFT + 14;
const ROW_H = rowHeight(H);
const SETTLE_MS = 120;

export function storeOf(game) {
  if (game.t === 'psvr') return 'PS4';
  if (game.t === 'ps5vr') return 'PS5';
  const ids = game.i || {};
  return ids.steam ? 'Steam' : ids.meta ? 'Meta' : ids.vive ? 'Viveport' : ids.quest ? 'Quest' : 'PC';
}

export function factsOf(game) {
  const facts = [];
  if (game.y) facts.push(String(game.y));
  if (game.g) facts.push(game.g.slice(0, 2).split('').map(letter => GENRES[letter]?.label).filter(Boolean).join(', '));
  const pads = (game.c || []).map(c => CONTROLLERS[c]).filter(Boolean);
  if (pads.length) facts.push(pads.slice(0, 2).join(', '));
  if (game.f?.includes('free')) facts.push('Free');
  if (game.f?.includes('o')) facts.push('VR optional');
  if (game.f?.includes('v2')) facts.push('Also on PS VR2');
  if (game.f?.includes('h')) facts.push('Hand tracking');
  if (game.q) facts.push(`UEVR profile ${game.q === 'well' ? 'works well' : game.q === 'ok' ? 'works okay' : 'works poorly'}`);
  return facts.join('  ·  ');
}

const count = (n, one, many) => `${n} ${n === 1 ? one : many}`;

// --- the top ------------------------------------------------------------------------------------

/** What's in focus: {game} or {mod}. */
const Spotlight = memo(function Spotlight({store}) {
  const at = useStore(store);
  const loft = useLoft();
  if (!at) return null;
  const {game, mod} = at;
  const title = mod ? titleOf(mod) : game.n;
  const mods = mod ? 0 : modsFor(game).length, works = mod ? 0 : worksCount(game.k);
  const more = mod ? mod.summary : game.w ? WHY[game.w]
    : [works ? count(works, 'player says it works', 'players say it works') : '', mods ? count(mods, 'mod', 'mods') : ''].filter(Boolean).join('  ·  ');
  return (
    <View className="absolute w-[760px] gap-[8px]" style={{left: px(CONTENT_X), top: px(SPOT_Y),
      ...(loft ? {width: px(530), gap: px(5), paddingHorizontal: px(17), paddingVertical: px(7), borderRadius: px(20), backgroundColor: COLOR.panel + 'ee'} : {})}}>
      <Badges game={game} here={isInstalled(game)} />
      <Text numberOfLines={2} className={(loft || title.length > 40) ? 'font-heavy text-[32px] leading-[37px] text-snow tracking-[-0.5px]'
        : 'font-heavy text-[42px] leading-[48px] text-snow tracking-[-0.5px]'}>{title}</Text>
      <Text numberOfLines={1} className="font-mid text-[15px] text-soft">{mod ? `${creditOf(mod)}  ·  ${game.n}` : factsOf(game) || storeOf(game)}</Text>
      {more ? <Text numberOfLines={1} className={!mod && game.w ? 'font-mid text-[15px] text-warn' : 'font-mid text-[15px] text-muted'}>{more}</Text> : null}
    </View>
  );
});

// --- rows ---------------------------------------------------------------------------------------

const GenreTile = memo(function GenreTile({letter, width, height, focusKey: name, onPress, onFocus}) {
  const [focused, setFocused] = useState(false);
  const {label, icon, color} = GENRES[letter];
  return (
    <View focusKey={name} onPress={() => onPress(letter)} onFocus={() => { setFocused(true); onFocus?.(); }} onBlur={() => setFocused(false)}
      className="rounded-xl overflow-hidden border-2 flex-row items-center px-[16px] gap-[10px]"
      style={{width: px(width), height: px(height), borderColor: focused ? paleOf(color, 0.7) : 'transparent',
        backgroundGradient: {type: 'linear', angle: 120, stops: [{color: `${color}${focused ? 'f2' : '73'}`}, {color: `${color}${focused ? '99' : '1f'}`}]}}}>
      <View className="absolute right-[-10px] bottom-[-14px] opacity-15"><Icon name={icon} size={74} color={COLOR.white} /></View>
      <Icon name={icon} size={24} color={COLOR.white} />
      <Text numberOfLines={1} className="font-heavy text-[17px] text-white">{label}</Text>
    </View>
  );
});

/** Shows a row's boxes a few at a time, so a row that scrolls in never holds up a frame. */
function useGradual(total, first = 5) {
  const [shown, setShown] = useState(Math.min(first, total));
  useEffect(() => {
    if (shown >= total) return undefined;
    const id = setTimeout(() => setShown(n => Math.min(total, n + 3)), 16);
    return () => clearTimeout(id);
  }, [shown, total]);
  return Math.min(shown, total);
}

const Shelf = memo(function Shelf({row, first, dormant, actions, height}) {
  const width = Math.round(height * 2 / 3);
  const wide = Math.round((height - (H - LAND_H)) * 16 / 9);
  const shown = useGradual(row.items.length, first ? 9 : 5);
  const {onFocus, open, openMod, openMaker, more, genre} = actions;
  const name = index => `home:${row.key}:${index}`;
  return (
    <View scrollAnchor className="w-screen" style={{height: px(rowHeight(height))}}>
      {height > H ? <View pointerEvents="none" className="absolute" style={{top: px(TITLE_H + height - 4),
        left: px(22), right: px(22), height: px(29), borderRadius: px(15), borderBottomWidth: 3,
        borderColor: row.color || COLOR.accentHi, backgroundColor: COLOR.panel + 'ee'}} /> : null}
      <View style={{marginLeft: px(CONTENT_X), height: px(TITLE_H), ...(height > H ?
        {alignSelf: 'flex-start', borderRadius: px(12), backgroundColor: COLOR.ink + 'ed', paddingHorizontal: px(12), justifyContent: 'center'} : {})}}>
        <SectionTitle title={row.title} count={row.kind === 'genres' ? null : row.total} color={row.color} />
      </View>
      {row.kind === 'genres' ? <Genres row={row} name={name} genre={genre} onFocus={onFocus} height={height} /> : (
        <ScrollView horizontal revealInsets={{left: CONTENT_X + width, right: CONTENT_X + width}} className="flex-row w-screen"
          style={{height: px(height + 2 * LIFT), paddingLeft: px(CONTENT_X), paddingTop: px(LIFT), paddingRight: px(CONTENT_X), gap: px(GAP)}}>
          {row.items.slice(0, shown).map((item, index) => (row.kind === 'mods'
            ? <ModCard width={wide} height={height - (H - LAND_H)} key={item.id} mod={item} on={iconHere(item)} focusKey={name(index)} dormant={dormant} onFocus={onFocus} open={openMod} />
            : row.kind === 'makers' ? <MakerCard width={height === H ? 118 : width} height={height} key={item.slug} maker={item} focusKey={name(index)} dormant={dormant} onFocus={onFocus} open={openMaker} />
              : <GameCard key={item.k} game={item} width={width} height={height} focusKey={name(index)} autoFocus={first && index === 0}
                rank={row.ranked ? index + 1 : 0} installed={row.key !== 'yours' && isInstalled(item)} dormant={dormant} onFocus={onFocus} open={open} />))}
          {shown === row.items.length && row.more && row.total > row.items.length ? (
            <MoreCard count={row.total} noun={row.kind === 'mods' ? 'mods' : row.kind === 'makers' ? 'creators' : 'games'} color={row.color}
              width={row.kind === 'mods' ? wide : width} height={row.kind === 'mods' ? height - (H - LAND_H) : height} focusKey={name('more')} onPress={() => more(row)} />
          ) : null}
        </ScrollView>
      )}
    </View>
  );
});

function Genres({row, name, genre, onFocus, height}) {
  const width = Math.floor((view.w - 2 * CONTENT_X - 6 * 12) / 7);
  return (
    <View className="flex-row flex-wrap gap-[12px]" style={{marginLeft: px(CONTENT_X), width: px(view.w - 2 * CONTENT_X + 4), paddingTop: px(LIFT)}}>
      {row.items.map((letter, index) => <GenreTile key={letter} letter={letter} width={width} height={(height - 12) / 2} focusKey={name(index)} onPress={genre} onFocus={onFocus} />)}
    </View>
  );
}

/** The last row: the way to Customize Home. */
const Customize = memo(function Customize({onPress}) {
  return (
    <View scrollAnchor className="w-screen" style={{height: px(ROW_H), paddingLeft: px(CONTENT_X), paddingTop: px(20)}}>
      <View focusKey="home:customize" onPress={onPress}
        className="self-start flex-row items-center h-[48px] px-[20px] gap-[10px] rounded-xl bg-raised/65 border-2 border-transparent focused:border-pane/70 focused:bg-lifted/90">
        <Icon name="sliders" size={18} color={COLOR.soft} />
        <Text className="font-semi text-[15px] text-snow">Customize Home</Text>
      </View>
    </View>
  );
});
const LAST = {key: 'customize'};

// --- screen -------------------------------------------------------------------------------------

export const HomeScreen = memo(function HomeScreen({hide, covered}) {
  const nav = useNav();
  const loft = useLoft();
  const height = loft ? Math.min(336, view.h - ROWS_Y - 128) : H;
  const spot = useRef(createStore(null)).current;
  const timer = useRef(null);
  const focused = useRef(null);
  const [version, setVersion] = useState(0);
  useEffect(() => {
    const again = () => setVersion(v => v + 1);
    const stops = [subscribeInstalled, subscribeWorks, subscribe, subscribeCharts, subscribeFeed].map(on => on(again));
    return () => stops.forEach(stop => stop());
  }, []);
  const rows = useMemo(() => [...homeRows(), LAST], [version]); // eslint-disable-line react-hooks/exhaustive-deps
  useEffect(() => () => clearTimeout(timer.current), []);

  const light = useCallback(() => {
    const at = spot.get();
    if (at) lightFor(at.game, {banner: at.mod?.banner || '', bright: true});
  }, [spot]);
  // What has focus: a game (it has a key), a mod, or nothing of either
  const onFocus = useCallback(item => {
    const at = !item ? null : item.k ? {game: item} : {game: item.game, mod: item};
    focused.current = at;
    clearTimeout(timer.current);
    if (!at) return;
    timer.current = setTimeout(() => { spot.set(at); light(); }, spot.get() ? SETTLE_MS : 0);
  }, [spot, light]);
  // Until something has had focus, the first game stands there: focus can start on a button.
  useEffect(() => {
    const first = rows.find(row => row.kind === 'games')?.items[0];
    if (!spot.get() && first) spot.set({game: first});
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  // Coming back from a tab or a page that lit the lens its own way: the game that had focus lights it again.
  useEffect(() => { if (!hide) light(); }, [hide, light]);

  const actions = useMemo(() => ({
    onFocus,
    open: game => nav.push('game', {key: game.k, from: rowKeys(game)}),
    openMod: mod => nav.push('mod', {id: mod.id, from: rowKeys(mod)}),
    openMaker: maker => nav.push('maker', {slug: maker.slug, from: rowKeys(maker)}),
    genre: letter => nav.push('list', {title: GENRES[letter].label, icon: GENRES[letter].icon, color: GENRES[letter].color, filters: {genre: [letter]}}),
    more: row => {
      const {tab, ...list} = row.more;
      if (tab) nav.enterTab(tab);
      else if (list.section === 'mods') openCatalog(nav, list);
      else nav.push('list', {title: row.title, color: row.color, ...list});
    },
  }), [nav, onFocus]);
  const quick = useMemo(() => [
    {key: 'search', label: 'Search', icon: 'search', color: '#8fb0ff', onPress: () => nav.search()},
    {key: 'surprise', label: 'Surprise me', icon: 'shuffle', color: '#ff8a5c', onPress: () => surprise(nav)},
    {key: 'new', label: 'What’s new', icon: 'bell', color: '#ffcb45', onPress: () => nav.push('news')},
    {key: 'mods', label: 'Mods', icon: 'addon', color: '#c6e03a', onPress: () => openCatalog(nav, {section: 'mods'})},
    {key: 'free', label: 'Free games', icon: 'gift', color: '#4cc38a', onPress: () => openCatalog(nav, {section: 'free'})},
    {key: 'add', label: 'Add a game', icon: 'plus', color: '#18c6d0', onPress: () => nav.push('add', {mode: 'custom'})},
    {key: 'stream', label: 'Streaming', icon: 'cast', color: '#a77bff', onPress: () => nav.push('stream')},
    {key: 'check', label: 'Check this PS5', icon: 'shield', color: '#2bd46b', onPress: () => nav.push('check')},
  ], [nav]);

  const onAction = useCallback(action => {
    if (action !== 'square' || !focused.current) return false;
    const {game, mod} = focused.current;
    nav.push('options', mod ? {mod: mod.id} : {key: game.k});
    return true;
  }, [nav]);
  const customize = useCallback(() => nav.push('customize'), [nav]);
  const renderRow = useCallback(({item, index}) => (item === LAST ? <Customize onPress={customize} />
    : <Shelf row={item} first={index === 0} dormant={hide} height={height} actions={actions} />), [actions, hide, customize, height]);

  return (
    <FocusScope autoFocus restoreFocus focusKey="screen-home" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:home'); return true; }}>
      <View className="absolute inset-0">
        {loft && !covered ? <LoftWindow top={px(72)} /> : null}
        <Spotlight store={spot} />
        <QuickBar items={quick} top={BAR_Y} />
        <FocusScope autoFocus focusKey="home-rows">
          <ScrollView revealAlign="start" revealMargin={0} className="absolute left-0 w-screen" style={{top: px(ROWS_Y), bottom: 0}}>
            <VirtualList data={rows} keyExtractor={row => row.key} renderItem={renderRow} itemHeight={unit(rowHeight(height))} rowGap={0} overscan={1} />
            <View style={{height: px(Math.max(0, view.h - ROWS_Y - (loft ? rowHeight(height) : 2 * ROW_H)))}} />
          </ScrollView>
        </FocusScope>
        <HintBar items={[['square', 'Options'], ...(loft ? [] : [['r3', 'Surprise me']]), ['options', 'Downloads']]} />
      </View>
    </FocusScope>
  );
});

/** The games of the row a game was opened from, for L1 and R1 on its page. */
function rowKeys(item) {
  const key = focusKey.at()?.split(':');
  const row = key?.[0] === 'home' ? homeRows().find(one => one.key === key[1]) : null;
  return row?.items.includes(item) ? row.items.map(one => one.k || one.id || one.slug) : null;
}
