// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Mods tab: every VR mod Ghost VR installs, as a wall of wide pictures. The top is a banner for the mod that was
// highlighted last (to begin with the one that just joined, else the most popular): its art across the right, what it is, whose it is, and its
// Install or Play. Below it the rows: the mods for this console's games, popular ones, new ones, each kind, and the
// people who make them. A row shows its best and ends with a card to the Library's list of every game with a mod.
// Last, the games on this console Ghost VR puts Nexus Mods' mods in, and a card to all of them.
import {memo, useCallback, useEffect, useMemo, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {CONTENT_X, SectionTitle, TypePill, px} from '../ui/kit.jsx';
import {StoreBadge, TypeBadge} from '../ui/badges.jsx';
import {MoreCard} from '../ui/card.jsx';
import {NEXUS_COLOR, NexusGameCard, fit, plural} from '../ui/nexus.jsx';
import {LAND_H, LAND_W, MakerCard, ModCard} from '../ui/modcard.jsx';
import {ActionButton, ModMarks, factsOfMod, useMod, useModUpdates} from '../ui/modparts.jsx';
import {ambient, lightFor} from '../ui/backdrop.jsx';
import {openList, useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {iconHere, makers, modRows, newcomer, titleOf} from '../data/community.js';
import {nexusGames, nexusModsIn} from '../data/nexusmods.js';
import {installInfo} from '../data/console.js';
import {toggleFavourite} from '../data/state.js';
import {factsOf} from './home.jsx';
import {showToast} from '../app/events.js';

const SPOT_Y = 104;
const ROWS_Y = 396;
const LIFT = 10, GAP = 16;
const ROW_H = 34 + 4 + LAND_H + 2 * LIFT + 14;
const SHELF_MAX = 24;
const SETTLE_MS = 140;
// A row's colour: its kind's, as the Library's lists have them.
const ROW_COLOR = {yours: '#4cc38a', popular: '#ffcb45', new: '#18c6d0', fixes: '#4cc38a', ps5: '#ffffff', ps4: '#3d7dff', pc: '#c6e03a', uevr: '#ff8a1f', makers: '#a77bff', nexus: NEXUS_COLOR};
const NEW_COLOR = '#0b8f9a';   // the New row's, dark enough for white words

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { value = next; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

// --- banner -------------------------------------------------------------------------------------

const Banner = memo(function Banner({store}) {
  const mod = useSyncExternalStore(store.subscribe, store.get);
  return mod?.nexus ? <NexusBanner item={mod} /> : <ModBanner mod={mod} />;
});

/** A game from the Nexus row: what's in it from Nexus Mods, and its list. */
const NexusBanner = memo(function NexusBanner({item}) {
  const nav = useNav();
  const {game, count} = item;
  const browse = {key: 'nexus', icon: 'addon', label: 'Browse mods', onPress: () => nav.push('nexus', {key: game.k})};
  const page = {key: 'game', icon: 'library', label: 'Game page', onPress: () => nav.push('game', {key: game.k})};
  return (
    <View className="absolute w-[760px] gap-[10px]" style={{left: px(CONTENT_X), top: px(SPOT_Y)}}>
      <View className="flex-row items-center gap-[8px] h-[28px]">
        <TypeBadge game={game} />
        <StoreBadge game={game} />
      </View>
      <Text numberOfLines={1} className="font-heavy text-[42px] leading-[48px] text-snow tracking-[-0.5px]">{fit(game.n, 120)}</Text>
      <Text numberOfLines={1} className="font-mid text-[16px] text-soft">{count ? `${plural(count, 'mod')} from Nexus Mods in it` : 'VR mods on Nexus Mods'}</Text>
      <Text numberOfLines={1} className="font-mid text-[16px] text-snow">{fit(factsOf(game) || ' ', 200)}</Text>
      <View className="h-[4px]" />
      <FocusScope focusKey="mods-banner">
        <View className="flex-row gap-[12px]">
          <ActionButton prefix="banner" main color={NEXUS_COLOR} autoFocus action={browse} />
          <ActionButton prefix="banner" action={page} color={NEXUS_COLOR} />
        </View>
      </FocusScope>
    </View>
  );
});

const ModBanner = memo(function ModBanner({mod}) {
  const nav = useNav();
  const have = useMod(mod);
  if (!mod || !have) return null;
  const title = titleOf(mod);
  const {primary, color, job} = have;
  const more = {key: 'more', icon: 'info', label: 'More', onPress: () => nav.push('mod', {id: mod.id})};
  return (
    <View className="absolute w-[760px] gap-[10px]" style={{left: px(CONTENT_X), top: px(SPOT_Y)}}>
      <View className="flex-row items-center gap-[8px] h-[28px]">
        <TypeBadge game={mod.game} />
        <StoreBadge game={mod.game} />
        <ModMarks mod={mod} />
        {mod.id === newcomer()?.id ? <TypePill label="NEW" color={NEW_COLOR} solid /> : null}
      </View>
      <Text numberOfLines={title.length > 34 ? 2 : 1} className={title.length > 34 ? 'font-heavy text-[30px] leading-[35px] text-snow tracking-[-0.5px]'
        : 'font-heavy text-[46px] leading-[52px] text-snow tracking-[-0.5px]'}>{title}</Text>
      <Text numberOfLines={1} className="font-mid text-[16px] text-soft">{factsOfMod(mod)}</Text>
      <Text numberOfLines={1} className="font-mid text-[16px] text-snow">{mod.summary || factsOf(mod.game) || ' '}</Text>
      <View className="h-[4px]" />
      <FocusScope focusKey="mods-banner">
        <View className="flex-row gap-[12px]">
          {job ? <ActionButton prefix="banner" main color={color} autoFocus action={{icon: 'download', label: job.state === 'queued' ? 'Waiting' : 'Installing…', onPress: more.onPress}} />
            : <ActionButton prefix="banner" main color={color} autoFocus action={primary} />}
          <ActionButton prefix="banner" action={more} color={color} />
        </View>
      </FocusScope>
    </View>
  );
});

// --- rows ---------------------------------------------------------------------------------------

/** The games here with Nexus mods, then all of them. */
const NexusShelf = memo(function NexusShelf({row, rowIndex, dormant, onFocusMod, onOpen}) {
  return (
    <View scrollAnchor className="w-screen gap-[4px]" style={{height: px(ROW_H)}}>
      <View style={{marginLeft: px(CONTENT_X)}}><SectionTitle title={row.title} count={row.games.length} color={NEXUS_COLOR} /></View>
      <ScrollView horizontal revealAlign="start" revealMargin={LIFT} className="flex-row"
        style={{marginLeft: px(CONTENT_X - LIFT), height: px(LAND_H + 2 * LIFT), paddingLeft: px(LIFT), paddingTop: px(LIFT),
          paddingRight: px(1280 - CONTENT_X - LAND_W), gap: px(GAP)}}>
        {row.games.slice(0, SHELF_MAX).map(({game, count}, index) => (
          <NexusGameCard key={game.k} game={game} count={count} dormant={dormant} focusKey={`mods-${rowIndex}-${index}`}
            label={count ? `${plural(count, 'mod')} from Nexus` : 'Mods on Nexus'} onFocus={() => onFocusMod({nexus: true, game, count})} onPress={() => onOpen(game)} />))}
        <MoreCard count={row.all} noun="games" color={NEXUS_COLOR} width={LAND_W} height={LAND_H} focusKey={`mods-${rowIndex}-more`} onPress={() => onOpen(null)} />
      </ScrollView>
    </View>
  );
});

const Shelf = memo(function Shelf({row, rowIndex, dormant, onFocusMod, onOpen, onMaker, onMore}) {
  const maker = row.key === 'makers';
  const list = maker ? row.makers : row.mods;
  const color = ROW_COLOR[row.key];
  return (
    <View scrollAnchor className="w-screen gap-[4px]" style={{height: px(ROW_H)}}>
      <View style={{marginLeft: px(CONTENT_X)}}><SectionTitle title={row.title} count={list.length} color={color} /></View>
      <ScrollView horizontal revealAlign="start" revealMargin={LIFT} className="flex-row"
        style={{marginLeft: px(CONTENT_X - LIFT), height: px(LAND_H + 2 * LIFT), paddingLeft: px(LIFT), paddingTop: px(LIFT),
          paddingRight: px(1280 - CONTENT_X - LAND_W), gap: px(GAP)}}>
        {list.slice(0, SHELF_MAX).map((item, index) => (maker
          ? <MakerCard key={item.slug} maker={item} dormant={dormant} focusKey={`mods-${rowIndex}-${index}`} onFocus={onFocusMod} onPress={() => onMaker(item)} />
          : <ModCard key={item.id} mod={item} on={iconHere(item)} dormant={dormant} focusKey={`mods-${rowIndex}-${index}`} onFocus={onFocusMod} onPress={() => onOpen(item)} />))}
        {!maker && list.length > SHELF_MAX ? <MoreCard count={list.length} noun="mods" color={color} width={LAND_W} height={LAND_H}
          focusKey={`mods-${rowIndex}-more`} onPress={() => onMore(row.key === 'uevr' ? 'uevr' : 'mods')} /> : null}
      </ScrollView>
    </View>
  );
});

export function ModsScreen({hide, covered}) {
  const nav = useNav();
  const spot = useRef(null);
  const version = useModUpdates();
  const rows = useMemo(() => {
    const all = nexusGames();
    const games = all.filter(({game}) => installInfo(game)?.kind === 'pc').map(({game}) => ({game, count: nexusModsIn(game).length}));
    return [...modRows(), {key: 'makers', title: 'Makers', makers: makers()}, {key: 'nexus', title: 'Nexus Mods for your games', games, all: all.length}];   // new objects, so the shelves redraw
  }, [version]); // eslint-disable-line react-hooks/exhaustive-deps
  spot.current ??= createStore(newcomer() || (rows.find(row => row.key === 'popular') || rows[0]).mods?.[0] || null);
  const timer = useRef(null);
  const focused = useRef(spot.current.get());
  // Leaving the tab hands the backdrop back without the art.
  useEffect(() => () => { clearTimeout(timer.current); lightFor(ambient.get().game); }, []);
  const light = useCallback(mod => { if (mod) lightFor(mod.game, {banner: mod.banner, bright: true}); }, []);
  // The banner keeps showing the same mod when the list is made again, as it is now (its count, its state).
  useEffect(() => {
    const now = spot.current.get();
    const shelf = now?.nexus && rows.find(row => row.key === 'nexus').games.find(({game}) => game.k === now.game.k);
    const next = now && (now.nexus ? shelf && {nexus: true, ...shelf} : rows.flatMap(row => row.mods || []).find(mod => mod.id === now.id));
    if (next && next !== now) spot.current.set(next);
  }, [rows]);
  useEffect(() => { if (!covered) light(spot.current.get()); }, [covered, light]);

  const onFocusMod = useCallback(mod => {
    focused.current = mod;
    clearTimeout(timer.current);
    timer.current = setTimeout(() => { spot.current.set(mod); light(mod); }, SETTLE_MS);
  }, [light]);
  const open = useCallback(mod => nav.push('mod', {id: mod.id}), [nav]);
  const openMaker = useCallback(maker => nav.push('maker', {slug: maker.slug}), [nav]);
  const more = useCallback(key => openList(nav, key), [nav]);
  const onAction = useCallback(action => {
    const mod = focused.current;
    if (!mod) return false;
    if (action === 'square') {
      const {game} = mod;
      showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`);
      return true;
    }
    if (action === 'options') { if (mod.nexus) nav.push('nexus', {key: mod.game.k}); else open(mod); return true; }
    return false;
  }, [open, nav]);
  const openNexus = useCallback(game => nav.push('nexus', game ? {key: game.k} : {}), [nav]);
  const renderRow = useCallback(({item, index}) => (item.key === 'nexus'
    ? <NexusShelf row={item} rowIndex={index} dormant={hide} onFocusMod={onFocusMod} onOpen={openNexus} />
    : <Shelf row={item} rowIndex={index} dormant={hide} onFocusMod={onFocusMod} onOpen={open} onMaker={openMaker} onMore={more} />), [onFocusMod, open, openMaker, more, hide, openNexus]);

  return (
    <FocusScope restoreFocus focusKey="screen-mods" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:mods'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Banner store={spot.current} />
        <ScrollView revealAlign="start" revealMargin={0} className="absolute left-0 w-screen" style={{top: px(ROWS_Y), bottom: 0}}>
          <VirtualList data={rows} keyExtractor={row => row.key} renderItem={renderRow} itemHeight={ROW_H} rowGap={0} />
          <View style={{height: px(720 - ROWS_Y - ROW_H)}} />
        </ScrollView>
        <View className="absolute left-0 bottom-0 w-screen h-[72px] bg-gradient-to-t from-ink/90 to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['square', 'Favourite'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
