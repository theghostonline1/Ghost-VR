// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Home: the focused game up top (its art, its VR type, whether it works, what it needs), then the
// shelves: what's on this console, what you played, favourites, what the community tested, then one shelf per
// VR type. A shelf shows its best games and ends with a box that opens the whole list.
import {memo, useCallback, useEffect, useMemo, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {CONTENT_X, SectionTitle, px} from '../ui/kit.jsx';
import {Badges} from '../ui/badges.jsx';
import {GameCard, MoreCard} from '../ui/card.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {gameByKey, gamesOfType, worksList} from '../catalog/index.js';
import {CONTROLLERS, TYPES, TYPE_ORDER, WHY} from '../theme.js';
import {installedGames, isInstalled, subscribeInstalled} from '../data/console.js';
import {getState, subscribe, toggleFavourite} from '../data/state.js';
import {subscribeWorks} from '../data/works.js';
import {showToast} from '../app/events.js';

const SPOT_Y = 98, SPOT_H = 270;
const ROWS_Y = SPOT_Y + SPOT_H + 26;
const LIFT = 10;
const W = 132, H = 198, GAP = 16;
const ROW_H = 34 + 6 + H + 2 * LIFT + 18;
const SHELF_MAX = 24;
const SETTLE_MS = 140;

function createStore(initial) {
  let value = initial;
  const listeners = new Set();
  return {
    get: () => value,
    set(next) { value = next; for (const listener of listeners) listener(); },
    subscribe(listener) { listeners.add(listener); return () => listeners.delete(listener); },
  };
}

export function storeOf(game) {
  if (game.t === 'psvr') return 'PS4';
  if (game.t === 'ps5vr') return 'PS5';
  const ids = game.i || {};
  return ids.steam ? 'Steam' : ids.meta ? 'Meta' : ids.vive ? 'Viveport' : ids.quest ? 'Quest' : 'PC';
}

export function factsOf(game) {
  const facts = [];
  if (game.y) facts.push(String(game.y));
  const pads = (game.c || []).map(c => CONTROLLERS[c]).filter(Boolean);
  if (pads.length) facts.push(pads.slice(0, 2).join(', '));
  if (game.f?.includes('o')) facts.push('VR optional');
  if (game.f?.includes('v2')) facts.push('Also on PS VR2');
  if (game.f?.includes('h')) facts.push('Hand tracking');
  if (game.q) facts.push(`UEVR profile ${game.q === 'well' ? 'works well' : game.q === 'ok' ? 'works okay' : 'works poorly'}`);
  return facts.join('  ·  ');
}

// --- spotlight ----------------------------------------------------------------------------------

const Spotlight = memo(function Spotlight({store}) {
  const game = useSyncExternalStore(store.subscribe, store.get);
  if (!game) return null;
  const facts = factsOf(game);
  const here = isInstalled(game);
  return (
    <>
      <View className="absolute w-[620px] gap-[12px]" style={{left: px(CONTENT_X), top: px(SPOT_Y + 22)}}>
        <Badges game={game} here={here} />
        <Text numberOfLines={2} className="font-heavy text-[40px] leading-[46px] text-snow tracking-[-0.5px]">{game.n}</Text>
        {facts ? <Text numberOfLines={1} className="font-mid text-[16px] text-soft">{facts}</Text> : null}
        {game.w ? <Text numberOfLines={1} className="font-mid text-[15px] text-warn">{WHY[game.w]}</Text> : null}
      </View>
    </>
  );
});

// --- shelves ------------------------------------------------------------------------------------

function Rail({children}) {
  return (
    <ScrollView horizontal revealAlign="start" revealMargin={LIFT} className="flex-row"
      style={{marginLeft: px(CONTENT_X - LIFT), height: px(H + 2 * LIFT), paddingLeft: px(LIFT), paddingTop: px(LIFT),
        paddingRight: px(1280 - CONTENT_X - W), gap: px(GAP)}}>
      {children}
    </ScrollView>
  );
}

const Shelf = memo(function Shelf({row, rowIndex, first, dormant, onFocusGame, onOpen, onMore}) {
  return (
    <View scrollAnchor className="w-screen gap-[6px]" style={{height: px(ROW_H)}}>
      <View style={{marginLeft: px(CONTENT_X)}}>
        <SectionTitle title={row.title} count={row.total} color={row.color} />
      </View>
      <Rail>
        {row.games.map((game, index) => (
          <GameCard key={game.k} game={game} width={W} height={H} focusKey={`shelf-${rowIndex}-${index}`}
            autoFocus={first && index === 0} installed={row.key !== 'console' && isInstalled(game)} dormant={dormant}
            onFocus={onFocusGame} onPress={() => onOpen(game)} />
        ))}
        {row.more ? <MoreCard count={row.total} color={row.color} width={W} height={H}
          focusKey={`shelf-${rowIndex}-more`} onPress={() => onMore(row.more)} /> : null}
      </Rail>
    </View>
  );
});

function buildRows() {
  const rows = [];
  const add = (key, title, games, extra = {}) => {
    if (games.length) rows.push({key, title, games: games.slice(0, SHELF_MAX), total: games.length, ...extra});
  };
  const {recent, favourites} = getState();
  // Past SHELF_MAX a row ends with a card to the Library's list of the same name (minjushka, Discord
  // 11-07: 28 games on the console, 24 on Home and no way to the rest from there).
  const more = (key, games) => (games.length > SHELF_MAX ? key : null);
  const installed = installedGames(), favs = favourites.map(gameByKey).filter(Boolean), works = worksList();
  add('console', 'On this console', installed, {color: '#4cc38a', more: more('console', installed)});
  add('recent', 'Played recently', recent.map(gameByKey).filter(Boolean));
  add('favourites', 'Favourites', favs, {color: '#f5b82e', more: more('favourites', favs)});
  add('works', 'Community tested', works, {color: '#4cc38a', more: more('works', works)});
  for (const type of TYPE_ORDER) {
    const games = gamesOfType(type);
    add(type, TYPES[type].section, games, {color: TYPES[type].color, more: games.length > SHELF_MAX ? type : null});
  }
  return rows;
}

// --- screen -------------------------------------------------------------------------------------

export function HomeScreen({hide, covered}) {
  const nav = useNav();
  const spot = useRef(createStore(null)).current;
  const timer = useRef(null);
  const focused = useRef(null);
  const [version, setVersion] = useState(0);
  useEffect(() => subscribeInstalled(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribeWorks(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribe(() => setVersion(v => v + 1)), []);
  const rows = useMemo(buildRows, [version]); // eslint-disable-line react-hooks/exhaustive-deps
  useEffect(() => () => clearTimeout(timer.current), []);

  const onFocusGame = useCallback(game => {
    focused.current = game;
    clearTimeout(timer.current);
    timer.current = setTimeout(() => { spot.set(game); lightFor(game); }, spot.get() ? SETTLE_MS : 0);
  }, [spot]);
  const open = useCallback(game => nav.push('game', {key: game.k}), [nav]);
  // The row's whole list in the Library. Through the Library tab's own focus, which selects it (topbar.jsx):
  // switching the tab first dropped focus into the bar as Home went, and the tab it landed on selected
  // itself (minjushka 11-08: Settings opened, then the card did nothing). The side item is focused once
  // the Library has drawn it.
  const more = useCallback(type => {
    if (!focusKey('tab:library')) nav.selectTab('library');
    const until = Date.now() + 2000;
    const step = () => { if (!focusKey(`side:${type}`) && Date.now() < until) setTimeout(step, 30); };
    setTimeout(step, 30);
  }, [nav]);

  const onAction = useCallback(action => {
    const game = focused.current;
    if (action === 'square' && game) {
      const on = toggleFavourite(game.k);
      showToast(on ? `${game.n} is in Favourites` : `${game.n} left Favourites`);
      return true;
    }
    if (action === 'options' && game) { open(game); return true; }
    if (action === 'triangle') { focusKey('tab:search'); return true; }
    return false;
  }, [open]);

  const renderRow = useCallback(({item, index}) => (
    <Shelf row={item} rowIndex={index} first={index === 0} dormant={hide} onFocusGame={onFocusGame} onOpen={open} onMore={more} />
  ), [onFocusGame, open, more, hide]);

  return (
    <FocusScope autoFocus restoreFocus focusKey="screen-home" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:home'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Spotlight store={spot} />
        <ScrollView revealAlign="start" revealMargin={0} className="absolute left-0 w-screen" style={{top: px(ROWS_Y), bottom: 0}}>
          <VirtualList data={rows} keyExtractor={row => row.key} renderItem={renderRow} itemHeight={ROW_H} rowGap={0} />
          <View style={{height: px(720 - ROWS_Y - ROW_H)}} />
        </ScrollView>
        <View className="absolute left-0 bottom-0 w-screen h-[64px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Open'], ['square', 'Favourite'], ['triangle', 'Search'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}

