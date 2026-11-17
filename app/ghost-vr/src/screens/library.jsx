// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The library: every game as boxes in a grid, with Playden's sidebar of lists on the left (what's on
// this console, all, favourites, what works, then each VR type). Moving along the sidebar shows that
// list, and a VR type's list takes its colour; Triangle changes the order; Square adds the focused
// game to Favourites.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {px} from '../ui/kit.jsx';
import {GameCard} from '../ui/card.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {GAMES, SORTS, gameByKey, gamesOfType, worksList} from '../catalog/index.js';
import {TYPES, TYPE_ORDER} from '../theme.js';
import {installedGames, isInstalled, subscribeInstalled} from '../data/console.js';
import {getState, subscribe, toggleFavourite} from '../data/state.js';
import {subscribeWorks} from '../data/works.js';
import {showToast} from '../app/events.js';

const LEFT = 56, TOP = 100, SIDE_W = 230, GRID_X = LEFT + SIDE_W + 26;
const LIFT = 10, CARD_W = 128, CARD_H = 192, COL_GAP = 18, ROW_GAP = 22;
const COLUMNS = Math.floor((1280 - GRID_X - 30 + COL_GAP) / (CARD_W + COL_GAP));
const SORT_ORDER = ['standing', 'name', 'newest'];
const SORT_LABEL = {standing: 'Best first', name: 'A to Z', newest: 'Newest'};

const LISTS = [
  {key: 'console', label: 'On this console', color: '#4cc38a'},
  {key: 'all', label: 'All games'},
  {key: 'favourites', label: 'Favourites', color: '#f5b82e'},
  {key: 'works', label: 'Community tested', color: '#4cc38a'},
  ...TYPE_ORDER.map(type => ({key: type, label: TYPES[type].section, color: TYPES[type].color})),
];

function gamesFor(list) {
  if (list === 'console') return installedGames();
  if (list === 'all') return GAMES;
  if (list === 'favourites') return getState().favourites.map(gameByKey).filter(Boolean);
  if (list === 'works') return worksList();
  return gamesOfType(list);
}

const SideItem = memo(function SideItem({item, count, selected, onPick}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`side:${item.key}`} onFocus={() => { setFocused(true); onPick(item.key); }} onBlur={() => setFocused(false)}
      className={focused ? 'flex-row items-center h-[44px] px-[14px] gap-[10px] rounded-xl bg-raised border-2 border-snow'
        : selected ? 'flex-row items-center h-[44px] px-[14px] gap-[10px] rounded-xl bg-raised/80 border-2 border-transparent'
          : 'flex-row items-center h-[44px] px-[14px] gap-[10px] rounded-xl border-2 border-transparent'}>
      <View className="w-[4px] h-[18px] rounded-full" style={{backgroundColor: item.color || '#8466ff', opacity: selected || focused ? 1 : 0.5}} />
      <Text numberOfLines={1} className={selected || focused ? 'flex-1 font-semi text-[15px] text-snow' : 'flex-1 font-semi text-[15px] text-muted'}>{item.label}</Text>
      <Text className="font-semi text-[13px] text-muted">{String(count)}</Text>
    </View>
  );
});

export function LibraryScreen({hide, covered}) {
  const nav = useNav();
  const [list, setList] = useState('all');
  const [sort, setSort] = useState('standing');
  const [version, setVersion] = useState(0);
  const focused = useRef(null);
  useEffect(() => subscribeInstalled(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribeWorks(() => setVersion(v => v + 1)), []);
  useEffect(() => subscribe(() => setVersion(v => v + 1)), []);

  const counts = useMemo(() => Object.fromEntries(LISTS.map(item => [item.key, gamesFor(item.key).length])),
    [version]); // eslint-disable-line react-hooks/exhaustive-deps
  const visible = useMemo(() => [...gamesFor(list)].sort(SORTS[sort]),
    [list, sort, version]); // eslint-disable-line react-hooks/exhaustive-deps
  const open = useCallback(game => nav.push('game', {key: game.k}), [nav]);
  const onFocusGame = useCallback(game => { focused.current = game; lightFor(game); }, []);
  // A list of one VR type lights the screen in that type's colour; the mixed lists leave it as it is.
  const pick = useCallback(key => {
    focused.current = null;   // the sidebar has focus, no game
    setList(key);
    if (TYPES[key]) lightFor({k: `type:${key}`, t: key, n: TYPES[key].section});
  }, []);
  const renderItem = useCallback(({item, index}) => (
    <GameCard game={item} width={CARD_W} height={CARD_H} focusKey={`lib-${index}`} installed={list !== 'console' && isInstalled(item)} dormant={hide}
      onFocus={onFocusGame} onPress={() => open(item)} />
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

  return (
    <FocusScope restoreFocus focusKey="screen-library" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:library'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute w-[230px] gap-[4px]" style={{left: px(LEFT), top: px(TOP)}}>
          <FocusScope focusKey="library-side" restoreFocus>
            {LISTS.map((item, index) => (
              <View key={item.key}>
                {index === 4 ? <View className="h-[1px] bg-line my-[8px] mx-[10px]" /> : null}
                <SideItem item={item} count={counts[item.key]} selected={item.key === list} onPick={pick} />
              </View>
            ))}
          </FocusScope>
        </View>
        <View className="absolute flex-row items-center gap-[12px] h-[34px]" style={{left: px(GRID_X), top: px(TOP)}}>
          <Text className="font-heavy text-[22px] text-snow">{current.label}</Text>
          <Text className="font-semi text-[15px] text-muted">{`${visible.length} games  ·  ${SORT_LABEL[sort]}`}</Text>
        </View>
        {visible.length ? (
          // The grid's own scope: when a new order rebuilds it, focus stays among the boxes instead of
          // falling onto the sidebar (which would switch the list).
          <FocusScope focusKey="library-grid">
            <ScrollView className="absolute bottom-0" style={{top: px(TOP + 44), left: px(GRID_X - LIFT), right: 0}}>
              <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
                <VirtualList key={`${list}:${sort}`} data={visible} keyExtractor={game => game.k} renderItem={renderItem}
                  numColumns={COLUMNS} itemHeight={CARD_H} rowGap={ROW_GAP} columnGap={COL_GAP} />
              </View>
              <View className="h-[200px]" />
            </ScrollView>
          </FocusScope>
        ) : (
          <View className="absolute gap-[10px]" style={{left: px(GRID_X), top: px(TOP + 70)}}>
            <Text className="font-heavy text-[20px] text-snow">{list === 'favourites' ? 'No favourites yet' : 'Nothing here yet'}</Text>
            <Text className="font-mid text-[15px] text-muted">{list === 'favourites' ? 'Press Square on a game to add it.'
              : 'Games you install show up here.'}</Text>
          </View>
        )}
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Open'], ['square', 'Favourite'], ['triangle', 'Order'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
