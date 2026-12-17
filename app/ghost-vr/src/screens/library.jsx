// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The library: every game as boxes in a grid, with Playden's sidebar of lists on the left (what's on
// this console, all, favourites, what works, every game with a mod, then each VR type, VR mods sharing UEVR's). Moving along the
// sidebar shows that list, and a VR type's list takes its colour; Triangle changes the order; Square adds
// the focused game to Favourites. The search field searches the list that's picked, live as letters go in,
// and the sidebar's counts become each list's matches (Discord suggestion 12-12: search and the Library in
// one place, so a search can be narrowed to a list; this was the Search tab). The touchpad opens it.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {COLOR, Icon, Shade, px} from '../ui/kit.jsx';
import {SearchStrip, STRIP_H} from '../ui/searchstrip.jsx';
import {GameCard} from '../ui/card.jsx';
import {ambient, lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {GAMES, SORTS, gameByKey, gamesOfList, nameMatcher, worksList} from '../catalog/index.js';
import {LIST_ORDER, TYPES} from '../theme.js';
import {installedGames, isInstalled, subscribeInstalled} from '../data/console.js';
import {getState, subscribe, toggleFavourite} from '../data/state.js';
import {subscribeWorks} from '../data/works.js';
import {moddedGames} from '../data/community.js';
import {subscribeFeed} from '../data/modfeed.js';
import {appEvents, showToast} from '../app/events.js';

const LEFT = 56, TOP = 100, SIDE_W = 230, GRID_X = LEFT + SIDE_W + 26;
const LIFT = 10, CARD_W = 128, CARD_H = 192, COL_GAP = 18, ROW_GAP = 22;
const COLUMNS = Math.floor((1280 - GRID_X - 30 + COL_GAP) / (CARD_W + COL_GAP));
const GRID_W = COLUMNS * (CARD_W + COL_GAP) - COL_GAP;
const SEARCH_W = 340, HEAD_H = 44;
const SORT_ORDER = ['standing', 'name', 'newest'];
const SORT_LABEL = {standing: 'Best first', name: 'A to Z', newest: 'Newest'};

const LISTS = [
  {key: 'console', label: 'On this console', color: '#4cc38a'},
  {key: 'all', label: 'All games'},
  {key: 'favourites', label: 'Favourites', color: '#f5b82e'},
  {key: 'works', label: 'Community tested', color: '#4cc38a'},
  {key: 'mods', label: 'Community mods', color: '#ffcb45'},
  ...LIST_ORDER.map(type => ({key: type, label: TYPES[type].section, color: TYPES[type].color})),
];

function gamesFor(list) {
  if (list === 'console') return installedGames();
  if (list === 'all') return GAMES;
  if (list === 'favourites') return getState().favourites.map(gameByKey).filter(Boolean);
  if (list === 'works') return worksList();
  if (list === 'mods') return moddedGames();
  return gamesOfList(list);
}

// The touchpad (index.jsx): the open Library's search opens; from another tab, the Library opens first and
// its search with it.
let searchAsked = false;
export function openLibrarySearch() {
  if (appEvents.emit('library-search')) return;
  searchAsked = true;
  if (!focusKey('tab:library')) searchAsked = false;
}

const SearchField = memo(function SearchField({query, label, onPress, left, down}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey="lib-search" onPress={onPress} nextFocusLeft={left} nextFocusDown={down}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[40px] px-[14px] gap-[10px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 focused:border-snow focused:bg-raised"
      style={{width: px(SEARCH_W)}}>
      <Icon name="search" size={18} color={focused ? COLOR.snow : COLOR.muted} />
      {query ? <Text numberOfLines={1} className="flex-1 font-semi text-[16px] text-snow">{query}</Text>
        : <Text numberOfLines={1} className="flex-1 font-mid text-[15px] text-muted">{`Search ${label}`}</Text>}
    </View>
  );
});

const SideItem = memo(function SideItem({item, count, selected, onPick}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`side:${item.key}`} onFocus={() => { setFocused(true); onPick(item.key); }} onBlur={() => setFocused(false)}
      className={focused ? 'flex-row items-center h-[40px] px-[14px] gap-[10px] rounded-xl bg-raised border-2 border-snow'
        : selected ? 'flex-row items-center h-[40px] px-[14px] gap-[10px] rounded-xl bg-raised/80 border-2 border-transparent'
          : 'flex-row items-center h-[40px] px-[14px] gap-[10px] rounded-xl border-2 border-transparent'}>
      <View className="w-[4px] h-[18px] rounded-full" style={{backgroundColor: item.color || '#5f7dff', opacity: selected || focused ? 1 : 0.5}} />
      <Text numberOfLines={1} className={selected || focused ? 'flex-1 font-semi text-[15px] text-snow' : 'flex-1 font-semi text-[15px] text-soft'}>{item.label}</Text>
      <Text className="font-semi text-[13px] text-soft">{String(count)}</Text>
    </View>
  );
});

export function LibraryScreen({hide, covered}) {
  const nav = useNav();
  const [list, setList] = useState('all');
  const [sort, setSort] = useState('standing');
  const [query, setQuery] = useState('');
  const [searching, setSearching] = useState(false);
  const [version, setVersion] = useState(0);
  const focused = useRef(null);
  // The light of the game you came from, without its art behind the grid.
  useEffect(() => { if (!covered) lightFor(focused.current || ambient.get().game); }, [covered]);
  useEffect(() => subscribeInstalled(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribeWorks(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribeFeed(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribe(() => setVersion(v => v + 1)), []);

  const match = useMemo(() => nameMatcher(query), [query]);
  const counts = useMemo(() => Object.fromEntries(LISTS.map(item => {
    const games = gamesFor(item.key);
    return [item.key, match ? games.filter(match).length : games.length];
  })), [version, match]); // eslint-disable-line react-hooks/exhaustive-deps
  // With a search, names that start with its first word come first, then the chosen order.
  const visible = useMemo(() => {
    const games = gamesFor(list), order = SORTS[sort];
    return match ? games.filter(match).sort((a, b) => (match.starts(b) - match.starts(a)) || order(a, b)) : [...games].sort(order);
  }, [list, sort, version, match]); // eslint-disable-line react-hooks/exhaustive-deps
  const open = useCallback(game => nav.push('game', {key: game.k}), [nav]);
  // Moving into the games folds the keys away, so the grid has the room; the field keeps the search.
  const onFocusGame = useCallback(game => { focused.current = game; lightFor(game); setSearching(false); }, []);
  // A list of one VR type lights the screen in that type's colour; the mixed lists leave it as it is.
  const pick = useCallback(key => {
    focused.current = null;   // the sidebar has focus, no game
    setList(key);
    if (TYPES[key]) lightFor({k: `type:${key}`, t: key, n: TYPES[key].section});
  }, []);
  const openSearch = useCallback(() => {
    focused.current = null;
    setSearching(true);
    setTimeout(() => focusKey('skey-a'), 30);
  }, []);
  const closeSearch = useCallback(() => { focusKey('lib-search'); setSearching(false); return true; }, []);
  useEffect(() => {
    if (searchAsked) { searchAsked = false; openSearch(); }
    return appEvents.on('library-search', () => { if (!covered) openSearch(); });
  }, [openSearch, covered]);

  const renderItem = useCallback(({item, index}) => (
    <GameCard game={item} width={CARD_W} height={CARD_H} focusKey={`lib-${index}`} installed={list !== 'console' && isInstalled(item)} dormant={hide}
      nextFocusUp={index < COLUMNS ? 'lib-search' : undefined} onFocus={onFocusGame} onPress={() => open(item)} />
  ), [open, onFocusGame, list, hide]);
  const onAction = useCallback(action => {
    if (action === 'triangle') {
      // The grid is rebuilt in the new order; a box that had focus hands it to the first box.
      const inGrid = Boolean(focused.current);
      setSort(s => SORT_ORDER[(SORT_ORDER.indexOf(s) + 1) % SORT_ORDER.length]);
      if (inGrid) setTimeout(() => focusKey('lib-0'), 30);
      return true;
    }
    if (action === 'square' && focused.current) {
      const game = focused.current;
      showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`);
      return true;
    }
    return false;
  }, []);
  const current = LISTS.find(item => item.key === list);
  const gridY = TOP + HEAD_H + (searching ? STRIP_H + 16 : 0);
  const anywhere = match && LISTS.some(item => counts[item.key]);

  return (
    <FocusScope restoreFocus focusKey="screen-library" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:library'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade kind="list" />
        <View className="absolute w-[230px] gap-[2px]" style={{left: px(LEFT), top: px(TOP)}}>
          <FocusScope focusKey="library-side" restoreFocus>
            {LISTS.map((item, index) => (
              <View key={item.key}>
                {index === 5 ? <View className="h-[1px] bg-line my-[6px] mx-[10px]" /> : null}
                <SideItem item={item} count={counts[item.key]} selected={item.key === list} onPick={pick} />
              </View>
            ))}
          </FocusScope>
        </View>
        <View className="absolute flex-row items-center gap-[12px] h-[40px]" style={{left: px(GRID_X), top: px(TOP)}}>
          <Text className="font-heavy text-[22px] text-snow">{current.label}</Text>
          <Text className="font-semi text-[15px] text-muted">{`${match ? `${visible.length} found` : `${visible.length} games`}  ·  ${SORT_LABEL[sort]}`}</Text>
        </View>
        <View className="absolute" style={{left: px(GRID_X + GRID_W - SEARCH_W), top: px(TOP)}}>
          <SearchField query={query} label={current.label} onPress={openSearch} left={`side:${list}`}
            down={searching ? 'skey-a' : visible.length ? 'lib-0' : undefined} />
        </View>
        {searching ? (
          <View className="absolute" style={{left: px(GRID_X), top: px(TOP + HEAD_H + 6)}}>
            <SearchStrip up="lib-search" left={`side:${list}`} onBack={closeSearch}
              onKey={k => setQuery(q => q + k)} onSpace={() => setQuery(q => (q && !q.endsWith(' ') ? `${q} ` : q))}
              onDelete={() => setQuery(q => q.slice(0, -1))} onClear={() => setQuery('')} />
          </View>
        ) : null}
        {visible.length ? (
          // The grid's own scope: when a new order rebuilds it, focus stays among the boxes instead of
          // falling onto the sidebar (which would switch the list).
          <FocusScope focusKey="library-grid">
            <ScrollView className="absolute bottom-0" style={{top: px(gridY), left: px(GRID_X - LIFT), right: 0}}>
              <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
                <VirtualList key={`${list}:${sort}:${query}`} data={visible} keyExtractor={game => game.k} renderItem={renderItem}
                  numColumns={COLUMNS} itemHeight={CARD_H} rowGap={ROW_GAP} columnGap={COL_GAP} />
              </View>
              <View className="h-[200px]" />
            </ScrollView>
          </FocusScope>
        ) : (
          <View className="absolute gap-[10px]" style={{left: px(GRID_X), top: px(gridY + 26)}}>
            <Text className="font-heavy text-[20px] text-snow">{match ? 'No game called that here'
              : list === 'favourites' ? 'No favourites yet' : 'Nothing here yet'}</Text>
            <Text className="font-mid text-[15px] text-muted">{match ? (anywhere ? 'The lists on the left show where.' : 'No list has one either.')
              : list === 'favourites' ? 'Press Square on a game to add it.' : 'Games you install show up here.'}</Text>
          </View>
        )}
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={searching ? [['shoulders', 'Tabs']] : [['square', 'Favourite'], ['triangle', 'Order'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
