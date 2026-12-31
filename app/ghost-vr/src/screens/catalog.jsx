// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Catalog: every game Ghost VR knows and every mod it installs. Chips across the top pick a part of it, Sort and
// Filter narrows it, and what is on shows as chips to take off again. A row's See all, a genre and a developer open the
// same thing as a page of its own (ListScreen), so Circle goes back to where they were.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, Shade, px} from '../ui/kit.jsx';
import {ChipButton, ChipRow, Dropper, SectionRow} from '../ui/chips.jsx';
import {Empty} from '../ui/empty.jsx';
import {Grid, columnsFor} from '../ui/grid.jsx';
import {GameCard} from '../ui/card.jsx';
import {CAPTION_H, MakerCard, ModCard} from '../ui/modcard.jsx';
import {NexusGameCard, plural} from '../ui/nexus.jsx';
import {ambient, lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {createStore, useStore} from '../ui/store.js';
import {view} from '../ui/look.js';
import {useLoft} from '../ui/loft.js';
import {HintBar} from '../../ui.jsx';
import {cue} from '../../sounds.js';
import {letterOf, nameMatcher} from '../catalog/index.js';
import {ORDERS, SECTIONS, activeFilters, dropFilter, find} from '../catalog/filter.js';
import {allMods, byPopular, iconHere, makers, modRows, titleOf} from '../data/community.js';
import {isInstalled, subscribeInstalled} from '../data/console.js';
import {subscribeFeed} from '../data/modfeed.js';
import {nexusGames, nexusModsIn} from '../data/nexusmods.js';
import {subscribeWorks} from '../data/works.js';
import {TYPES} from '../theme.js';

const TOP = 76, ROW = 44, GAP = 16;
const SETTLE_MS = 110;

export const MOD_PARTS = [
  {key: 'all', label: 'All mods'}, {key: 'yours', label: 'For your games', color: '#4cc38a'}, {key: 'new', label: 'New', color: '#18c6d0'},
  {key: 'ps5', label: 'PS5', color: '#ffffff'}, {key: 'ps4', label: 'PS VR', color: '#3d7dff'}, {key: 'pc', label: 'PC VR', color: '#2bd46b'},
  {key: 'uevr', label: 'UEVR', color: '#ff8a1f'}, {key: 'fixes', label: 'Fixes', color: '#4cc38a'}, {key: 'makers', label: 'Creators', color: '#a77bff'},
  {key: 'nexus', label: 'Nexus Mods', color: '#d98f40'},
];
export const MOD_ORDERS = {standing: 'Popular first', newest: 'Newest', name: 'A to Z'};
const byName = (a, b) => titleOf(a).localeCompare(titleOf(b));

/** What is in a part of the mods, in an order: mods, makers or games with Nexus mods. */
function modsOf(part, order, query) {
  if (part === 'makers') return makers();
  if (part === 'nexus') return nexusGames().map(({game}) => ({k: `nexus:${game.k}`, game, count: isInstalled(game) ? nexusModsIn(game).length : 0}));
  const row = modRows().find(one => one.key === part);
  const mods = part === 'all' ? allMods().filter(mod => mod.kind !== 'settings')
    : part === 'ps5' ? allMods().filter(mod => mod.game.t === 'ps5vr') : part === 'ps4' ? allMods().filter(mod => mod.game.t === 'psvr') : row?.mods || [];
  const match = nameMatcher(query);
  const found = match ? mods.filter(mod => match({k: `mod:${mod.id}`, n: `${titleOf(mod)} ${mod.game.n} ${mod.by}`})) : mods;
  if (order === 'newest') return [...found].sort((a, b) => b.updated.localeCompare(a.updated) || byPopular(a, b));
  if (order === 'name') return [...found].sort(byName);
  return part === 'all' || part === 'ps5' || part === 'ps4' ? [...found].sort(byPopular) : found;
}

const EMPTY = {section: 'all', part: 'all', filters: {}, order: 'standing'};
const tab = createStore(EMPTY);   // what the Catalog tab shows; it stays while the app is open

/** Opens the Catalog tab at a part of it. */
export function openCatalog(nav, what) {
  tab.set({...EMPTY, ...what});
  nav.enterTab('catalog');
}

const ORDERED = Object.fromEntries(SECTIONS.map(one => [one.key, one]));
const keyOf = item => item.k || item.id || `creator:${item.slug}`;

const Browser = memo(function Browser({store, name, heading, hide, covered}) {
  const nav = useNav();
  const at = useStore(store);
  const [shown, setShown] = useState(at);   // what the list shows: the chips move on at once, the list follows
  useEffect(() => {
    if (shown === at) return undefined;
    const id = setTimeout(() => setShown(at), SETTLE_MS);
    return () => clearTimeout(id);
  }, [at, shown]);
  const [version, setVersion] = useState(0);
  useEffect(() => {
    const stops = [subscribeInstalled, subscribeWorks, subscribeFeed].map(on => on(() => setVersion(v => v + 1)));
    return () => stops.forEach(stop => stop());
  }, []);

  const mods = shown.section === 'mods';
  const items = useMemo(() => (mods ? modsOf(shown.part, shown.order, shown.filters.query) : find(shown.section, shown.filters, shown.order)),
    [shown, version, mods]); // eslint-disable-line react-hooks/exhaustive-deps
  const focused = useRef(null), place = useRef(null), grid = useRef(null);
  const onFocusItem = useCallback(item => {
    const game = item.game || (item.k ? item : item.mods[0].game);
    focused.current = item;
    lightFor(game);
  }, []);
  const outside = useCallback(() => { place.current = 'chips'; focused.current = null; }, []);
  useEffect(() => { if (!covered) { const item = focused.current; lightFor(item ? item.game || (item.k ? item : item.mods[0].game) : ambient.get().game); } }, [covered]);

  const pick = useCallback(section => {
    const was = store.get();
    if (was.section === section) return;
    store.set({...was, section, order: 'standing', filters: section === 'mods' || was.section === 'mods' ? {} : was.filters});
    const type = {pc: 'openvr', psvr: 'psvr', ps5vr: 'ps5vr', flat: 'uevr', quest: 'quest'}[section];
    if (type) lightFor({k: `type:${type}`, t: type, n: TYPES[type].section});
  }, [store]);
  const pickPart = useCallback(part => store.set({...store.get(), part}), [store]);
  const change = useCallback(next => store.set({...store.get(), ...next}), [store]);
  const drop = useCallback(chip => {
    cue('filter');
    const filters = dropFilter(store.get().filters, chip);
    change({filters});
    if (!activeFilters(filters).length) setTimeout(() => focusKey(`${name}-sort`), 0);
  }, [store, change, name]);
  const openSort = useCallback(() => { cue('open'); nav.push('sort', {store}); }, [nav, store]);

  const open = useCallback(item => {
    if (item.k?.startsWith('nexus:')) nav.push('nexus', {key: item.game.k});
    else if (item.k) nav.push('game', {key: item.k, from: around(itemsNow.current, item)});
    else if (item.id) nav.push('mod', {id: item.id, from: around(itemsNow.current, item)});
    else nav.push('maker', {slug: item.slug, from: around(itemsNow.current, item)});
  }, [nav]);
  const itemsNow = useRef(items);
  itemsNow.current = items;
  const onAction = useCallback(action => {
    const item = focused.current;
    if (action !== 'square' || !item || item.slug) return false;
    nav.push('options', item.id ? {mod: item.id} : {key: item.game?.k || item.k});
    return true;
  }, [nav]);

  const width = view.w - 2 * CONTENT_X;
  const wide = mods && shown.part !== 'makers';
  const {columns, itemW} = columnsFor(width, mods ? (wide ? 240 : 150) : 134, GAP);
  const itemH = mods ? (wide ? Math.round(itemW * 9 / 16) + CAPTION_H : 176) : Math.round(itemW * 1.5);
  const active = activeFilters(at.filters);
  const second = at.section === 'mods' || active.length > 0;
  const chips = heading ? null : `${name}:${at.section}`;
  const loft = useLoft();
  const barY = loft ? Math.round(view.h * .39) : TOP;
  const top = barY + ROW + (second ? ROW : 0) + 10;
  const up = active.length ? `${name}-drop` : at.section === 'mods' ? `${name}-part:${at.part}` : chips || `${name}-sort`;
  const render = useCallback(({item, focusKey: box, nextFocusUp, onFocus, dormant, autoFocus}) => {
    const same = {focusKey: box, nextFocusUp, onFocus, open, dormant, autoFocus};
    if (!mods) return <GameCard game={item} width={itemW} height={itemH} installed={isInstalled(item)} {...same} />;
    if (item.id) return <ModCard mod={item} on={iconHere(item)} width={itemW} height={itemH - CAPTION_H} {...same} />;
    if (item.slug) return <MakerCard maker={item} width={itemW} height={itemH} {...same} />;
    return <NexusGameCard game={item.game} count={item.count} width={itemW} height={itemH - CAPTION_H} label={item.count ? `${plural(item.count, 'mod')} from Nexus` : 'Mods on Nexus'}
      focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} onPress={() => open(item)} dormant={dormant} autoFocus={autoFocus} />;
  }, [mods, itemW, itemH, open]);

  const noun = !mods ? 'game' : shown.part === 'makers' ? 'creator' : shown.part === 'nexus' ? 'game' : 'mod';
  const down = items.length ? `${name}-box-grid` : undefined;
  const lead = <ChipButton icon="sort" label="Sort and filter" count={active.length} name={`${name}-sort`} onPress={openSort} onFocus={outside} nextFocusDown={second ? undefined : down} />;
  return (
    <FocusScope onAction={onAction}>
      <Shade kind="grid" barTop={barY} barHeight={top - barY - 10} />
      <View className="absolute flex-row items-center gap-[14px]" style={{left: px(CONTENT_X), right: px(CONTENT_X), top: px(barY), height: px(ROW)}}>
        {heading ? <>{heading}{lead}<View className="flex-1" /></>
          : <View className="flex-1"><SectionRow active={loft && !covered && !hide} options={SECTIONS} value={at.section} prefix={name} onPick={pick} onEnter={outside} lead={lead} name={`${name}-chips`} nextFocusDown={second ? undefined : down} /></View>}
        <Text className="font-semi text-[14px] text-muted">{`${plural(items.length, noun)}  ·  ${(mods ? MOD_ORDERS : ORDERS)[shown.order]}`}</Text>
      </View>
      {second ? (
        <View className="absolute flex-row items-center gap-[8px]" style={{left: px(CONTENT_X), right: px(CONTENT_X), top: px(barY + ROW), height: px(ROW)}}>
          {active.length ? (
            <FocusScope focusKey={`${name}-drop`}>
              <View className="flex-row items-center gap-[8px]">
                {active.map((chip, i) => <Dropper key={`${chip.key}:${chip.value ?? ''}`} chip={chip} name={`${name}-drop:${i}`} onDrop={drop} onFocus={outside} nextFocusDown={down} />)}
                {active.length > 1 ? <ChipButton icon="close" label="Clear all" name={`${name}-clear`} onFocus={outside} nextFocusDown={down}
                  onPress={() => { cue('filter'); change({filters: {}}); setTimeout(() => focusKey(`${name}-sort`), 0); }} /> : null}
              </View>
            </FocusScope>
          ) : <View className="flex-1"><ChipRow options={MOD_PARTS} value={at.part} prefix={`${name}-part`} onPick={pickPart} onEnter={outside} name={`${name}-parts`} nextFocusDown={down} /></View>}
        </View>
      ) : null}
      {items.length ? (
        <Grid items={items} list={`${shown.section}:${shown.part}:${shown.order}:${JSON.stringify(shown.filters)}`} prefix={`${name}-box`} columns={columns} itemW={itemW} itemH={itemH}
          gap={GAP} rowGap={mods ? 14 : 18} left={CONTENT_X} top={top} up={up} keyOf={keyOf} render={render} letterOf={!mods && shown.order === 'name' ? letterOf : undefined}
          dormant={hide} covered={covered} place={place} onFocusItem={onFocusItem} grid={grid} enter sectionKeys={loft && !heading} />
      ) : (
        <Empty icon={mods ? 'addon' : 'search'} title={shown.part === 'yours' && mods ? 'No mods for the games on this PS5 yet' : 'Nothing fits all of that'} top={top + 60}
          action={active.length ? {label: 'Clear all filters', icon: 'close', onPress: () => { change({filters: {}}); setTimeout(() => focusKey(`${name}-sort`), 0); }} : null} />
      )}
      {heading || !loft ? <HintBar items={[['square', 'Options'], ['triggers', shown.order === 'name' && !mods ? 'Next letter' : 'Page'], ['triangle', 'Search']]} /> : null}
    </FocusScope>
  );
});

/** What the games, mods or makers near one in a list go by, for L1 and R1 on its page. */
export function around(items, item, reach = 60) {
  const at = items.indexOf(item), key = item.k ? 'k' : item.id ? 'id' : 'slug';
  return at < 0 ? null : items.slice(Math.max(0, at - reach), at + reach + 1).map(one => one[key]).filter(Boolean);
}

export const CatalogScreen = memo(function CatalogScreen({hide, covered}) {
  const reset = useCallback(() => {
    const at = tab.get();
    if (activeFilters(at.filters).length) { cue('filter'); tab.set({...at, filters: {}}); return true; }
    focusKey('tab:catalog');
    return true;
  }, []);
  return (
    <FocusScope restoreFocus focusKey="screen-catalog" inert={covered} onBack={reset}>
      <View className="absolute inset-0"><Browser store={tab} name="cat" hide={hide} covered={covered} /></View>
    </FocusScope>
  );
});

/** A list as a page: {title, icon, color, section, filters, order}. */
export const ListScreen = memo(function ListScreen({params, hide, covered}) {
  const nav = useNav();
  const {title, icon, color = COLOR.accentHi, section = 'all', filters = {}, order = 'standing'} = params;
  const [store] = useState(() => createStore({...EMPTY, section, filters, order}));
  const [name] = useState(() => `list${++lists}`);
  useEffect(() => { const id = setTimeout(() => focusKey(`${name}-box-grid`), 40); return () => clearTimeout(id); }, [name]);
  return (
    <FocusScope autoFocus restoreFocus focusKey={`screen-${name}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className="absolute inset-0">
        <Browser store={store} name={name} hide={hide} covered={covered} heading={(
          <View className="flex-row items-center gap-[12px]">
            {icon ? <Icon name={icon} size={26} color={color} /> : null}
            <Text numberOfLines={1} className="font-heavy text-[26px] text-snow">{title || ORDERED[section]?.label}</Text>
          </View>
        )} />
      </View>
    </FocusScope>
  );
});
let lists = 0;
