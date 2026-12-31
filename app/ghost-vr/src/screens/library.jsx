// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Library: what is on this console, and the favourites. Chips pick a kind, the button beside them the order; it can
// be looked at as covers, wide pictures, a list or through the lens (ui/lens.jsx), and stays as it was left.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, Shade, px, soft} from '../ui/kit.jsx';
import {Pane} from '../ui/pane.jsx';
import {PANE_INK} from '../ui/look.js';
import {StoreBadge, TypeBadge, GlassIcon, STATUS_ICON} from '../ui/badges.jsx';
import {ChipButton, SectionRow} from '../ui/chips.jsx';
import {Empty} from '../ui/empty.jsx';
import {Grid, columnsFor} from '../ui/grid.jsx';
import {GameCard} from '../ui/card.jsx';
import {LensView} from '../ui/lens.jsx';
import {NexusGameCard, plural} from '../ui/nexus.jsx';
import {ambient, lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {view} from '../ui/look.js';
import {useLoft} from '../ui/loft.js';
import {HintBar} from '../../ui.jsx';
import {cue} from '../../sounds.js';
import {WidePic} from '../ui/widepic.jsx';
import {gameByKey, inOrder, letterOf, statusOf} from '../catalog/index.js';
import {hasMods, modsFor} from '../data/community.js';
import {isInstalled, subscribeInstalled} from '../data/console.js';
import {yourGames} from '../data/homerows.js';
import {getState, prefs, setPref, subscribe} from '../data/state.js';
import {subscribeWorks} from '../data/works.js';
import {TYPES, typeOf} from '../theme.js';
import {around} from './catalog.jsx';
import {factsOf} from './home.jsx';

const TOP = 76, ROW = 44, GAP = 16;
const favourites = () => getState().favourites.map(gameByKey).filter(Boolean);
const isType = (...types) => game => types.includes(game.t);
const PARTS = [
  {key: 'here', label: 'On this PS5', color: '#4cc38a', games: yourGames},
  {key: 'favourites', label: 'Favourites', color: '#ffcb45', games: favourites},
  {key: 'psvr', label: 'PS VR', color: TYPES.psvr.color, games: () => yourGames().filter(isType('psvr'))},
  {key: 'ps5vr', label: 'PS VR2', color: TYPES.ps5vr.color, games: () => yourGames().filter(isType('ps5vr'))},
  {key: 'pc', label: 'PC', color: TYPES.openvr.color, games: () => yourGames().filter(game => !isType('psvr', 'ps5vr', 'quest')(game))},
  {key: 'quest', label: 'Quest', color: TYPES.quest.color, games: () => yourGames().filter(isType('quest'))},
  {key: 'mods', label: 'With mods', color: '#c6e03a', games: () => yourGames().filter(hasMods)},
];
const ORDER = {recent: 'Played last', name: 'A to Z', newest: 'Newest', standing: 'Best first'};
const VIEWS = [['covers', 'grid', 'Covers'], ['wide', 'wide', 'Wide'], ['list', 'rows', 'List'], ['lens', 'lens', 'Lens']];

const ViewButton = memo(function ViewButton({name, icon, chosen, onPick, onFocus, down}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`lib-view:${name}`} onPress={() => onPick(name)} nextFocusDown={down} onFocus={() => { setFocused(true); onFocus(); }} onBlur={() => setFocused(false)}
      className="w-[42px] h-[36px] items-center justify-center rounded-[10px]">
      {chosen || focused ? <Pane radius={10} focused={focused} /> : null}
      <Icon name={icon} size={17} color={chosen || focused ? PANE_INK : COLOR.soft} />
    </View>
  );
});

/** A game as a line: its picture, name, kind, mods and how it stands. */
const Line = memo(function Line({game, width, height, focusKey: name, nextFocusUp, onFocus, open, dormant, autoFocus}) {
  const [focused, setFocused] = useState(false);
  const {color} = typeOf(game), mods = modsFor(game).length;
  return (
    <View focusKey={name} autoFocus={autoFocus} nextFocusUp={nextFocusUp} onPress={() => open(game)} onFocus={() => { setFocused(true); onFocus(); }} onBlur={() => setFocused(false)}
      className="flex-row items-center pr-[16px] gap-[14px] rounded-xl border-2"
      style={{width: px(width), height: px(height), paddingLeft: px(6), ...soft(focused, color)}}>
      <WidePic game={game} height={height - 16} radius={8} dormant={dormant} />
      <View className="flex-1 gap-[3px]">
        <Text numberOfLines={1} className="font-heavy text-[17px] text-snow">{game.n}</Text>
        <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{[factsOf(game), mods ? plural(mods, 'mod') : ''].filter(Boolean).join('  ·  ')}</Text>
      </View>
      <TypeBadge game={game} />
      <StoreBadge game={game} />
      <GlassIcon {...STATUS_ICON[statusOf(game)]} />
    </View>
  );
});

export const LibraryScreen = memo(function LibraryScreen({hide, covered}) {
  const nav = useNav();
  const [version, setVersion] = useState(0);
  useEffect(() => {
    const stops = [subscribeInstalled, subscribeWorks, subscribe].map(on => on(() => setVersion(v => v + 1)));
    return () => stops.forEach(stop => stop());
  }, []);
  const [part, setPart] = useState('here');
  const [order, setOrder] = useState(() => (ORDER[prefs.libraryOrder] ? prefs.libraryOrder : 'recent'));
  const [look, setLook] = useState(() => (VIEWS.some(([key]) => key === prefs.libraryView) ? prefs.libraryView : 'covers'));
  const options = useMemo(() => PARTS.map(one => ({key: one.key, label: one.label, color: one.color, count: one.games().length})).filter(one => one.count || one.key === 'here' || one.key === 'favourites'),
    [version]); // eslint-disable-line react-hooks/exhaustive-deps
  const items = useMemo(() => {
    const games = PARTS.find(one => one.key === part).games();
    return order === 'recent' ? games : inOrder(games, order);
  }, [part, order, version]); // eslint-disable-line react-hooks/exhaustive-deps
  const focused = useRef(null), place = useRef(null), grid = useRef(null);
  const light = useCallback(() => { const game = focused.current || ambient.get().game; if (game) lightFor(game, {bright: look === 'lens'}); }, [look]);
  useEffect(() => { if (!covered) light(); }, [covered, light]);
  const onFocusItem = useCallback(game => { focused.current = game; place.current = 'grid'; light(); }, [light]);
  const outside = useCallback(() => { place.current = 'chips'; focused.current = null; }, []);
  const nextOrder = useCallback(() => {
    const keys = Object.keys(ORDER), next = keys[(keys.indexOf(order) + 1) % keys.length];
    cue('filter');
    setPref('libraryOrder', next);
    setOrder(next);
  }, [order]);
  const pickView = useCallback(name => { cue('on'); setPref('libraryView', name); setLook(name); }, []);
  const itemsNow = useRef(items);
  itemsNow.current = items;
  const open = useCallback(game => nav.push('game', {key: game.k, from: around(itemsNow.current, game)}), [nav]);
  const onAction = useCallback(action => {
    if (action !== 'square' || !focused.current) return false;
    nav.push('options', {key: focused.current.k});
    return true;
  }, [nav]);

  const loft = useLoft();
  const barY = loft && look !== 'lens' ? Math.round(view.h * .39) : TOP;
  const width = view.w - 2 * CONTENT_X;
  const {columns, itemW} = look === 'covers' ? columnsFor(width, 134, GAP) : look === 'wide' ? columnsFor(width, 240, GAP) : {columns: 2, itemW: Math.floor((width - GAP) / 2)};
  const itemH = look === 'covers' ? Math.round(itemW * 1.5) : look === 'wide' ? Math.round(itemW * 9 / 16) : 72;
  const render = useCallback(({item, focusKey: box, nextFocusUp, onFocus, dormant, autoFocus}) => {
    if (look === 'covers') return <GameCard game={item} width={itemW} height={itemH} installed={part === 'favourites' && isInstalled(item)} focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} open={open} dormant={dormant} autoFocus={autoFocus} />;
    if (look === 'wide') return <NexusGameCard game={item} width={itemW} height={itemH} label={item.n} focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} onPress={() => open(item)} dormant={dormant} autoFocus={autoFocus} />;
    return <Line game={item} width={itemW} height={itemH} focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} open={open} dormant={dormant} autoFocus={autoFocus} />;
  }, [look, itemW, itemH, open, part]);
  const down = items.length ? 'lib-box-grid' : undefined;
  return (
    <FocusScope restoreFocus focusKey="screen-library" inert={covered} onAction={onAction} onBack={() => { focusKey('tab:library'); return true; }}>
      <View className="absolute inset-0">
        <Shade kind="grid" barHeight={ROW} barTop={barY} />
        <View className="absolute flex-row items-center gap-[14px]" style={{left: px(CONTENT_X), right: px(CONTENT_X), top: px(barY), height: px(ROW)}}>
          <View className="flex-1">
            <SectionRow active={loft && !covered && !hide} options={options} value={part} prefix="lib" onPick={setPart} onEnter={outside} name="lib-chips" nextFocusDown={down}
              lead={<ChipButton icon="sort" label={ORDER[order]} name="lib-order" onPress={nextOrder} onFocus={outside} nextFocusDown={down} />} />
          </View>
          <FocusScope focusKey="lib-views">
            <View className="flex-row gap-[2px] rounded-[10px] bg-raised/65">
              {VIEWS.map(([key, icon]) => <ViewButton key={key} name={key} icon={icon} chosen={key === look} onPick={pickView} onFocus={outside} down={down} />)}
            </View>
          </FocusScope>
        </View>
        {!items.length ? (
          <Empty icon={part === 'favourites' ? 'star' : 'library'} top={loft ? barY + 92 : 250} title={part === 'favourites' ? 'No favourites yet' : 'No VR games on this PS5 yet'}
            line={part === 'favourites' ? 'Square on a game, then Cross' : 'Games you install show up here'} action={{icon: 'globe', label: 'Open the Catalog', onPress: () => nav.enterTab('catalog')}} />
        ) : look === 'lens' ? (
          <LensView key={`${part}:${order}`} items={items} prefix="lib-box" start={focused.current?.k} top={barY + ROW + 10} up={`lib:${part}`} dormant={hide} onFocusItem={onFocusItem} onOpen={open} grid={grid} />
        ) : (
          <Grid items={items} list={`${part}:${order}:${look}`} prefix="lib-box" columns={columns} itemW={itemW} itemH={itemH} gap={GAP} rowGap={look === 'list' ? 10 : 18} left={CONTENT_X}
            top={barY + ROW + 10} up={`lib:${part}`} keyOf={keyOf} render={render} letterOf={order === 'name' ? letterOf : undefined} dormant={hide} covered={covered} place={place} onFocusItem={onFocusItem} grid={grid} enter sectionKeys={loft} />
        )}
        {loft ? null : <HintBar items={[['square', 'Options'], ['triggers', order === 'name' && look !== 'lens' ? 'Next letter' : 'Page'], ['triangle', 'Search']]} />}
      </View>
    </FocusScope>
  );
});
const keyOf = game => game.k;
