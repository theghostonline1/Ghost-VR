// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Search: the keys on the left, what they find on the right as it is typed. Right goes over to the results, Left comes
// back to the key it left from; Triangle does the same from anywhere, and on the keys it closes the page. Chips over the
// results pick a part of them. Under the keys are names to finish with, or the last searches while nothing is typed;
// the genres and what is popular then stand where the results will be.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {onFrame} from '@ps5-react/core/../frame.js';
import {Controller, View, Text, FocusScope} from '@ps5-react/core';
import {COLOR, CONTENT_X, Icon, Shade, px} from '../ui/kit.jsx';
import {ChipRow, Toggle} from '../ui/chips.jsx';
import {Empty} from '../ui/empty.jsx';
import {Grid, columnsFor} from '../ui/grid.jsx';
import {Keys, TypeField, typingAction, useTyping} from '../ui/keys.jsx';
import {GameCard} from '../ui/card.jsx';
import {CAPTION_H, ModCard} from '../ui/modcard.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {view} from '../ui/look.js';
import {plural} from '../ui/nexus.jsx';
import {HintBar, KeyGlyph} from '../../ui.jsx';
import {SEARCH_SPLIT, useLoft} from '../ui/loft.js';
import {cue, setSoftPress} from '../../sounds.js';
import {allGames, familyOf} from '../catalog/index.js';
import {GENRES, SECTIONS} from '../catalog/filter.js';
import {trendingGames} from '../data/charts.js';
import {iconHere} from '../data/community.js';
import {isInstalled} from '../data/console.js';
import {countSections, findGames, findMods, forgetSearch, recentSearches, rememberSearch, suggestions} from '../data/find.js';
import {around} from './catalog.jsx';

const GAP = 14;
const SETTLE_MS = 70;
const GENRE_W = 1560;   // all the genres' chips in one line

/** A name to finish the search with, or a search made before (`past`), which Square forgets. */
const Words = memo(function Words({text, past, index, onPick, right}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={`words:${index}`} onPress={() => onPick(text)} nextFocusRight={right} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[36px] px-[12px] gap-[11px] rounded-xl border-2"
      style={{borderColor: focused ? COLOR.pane : 'transparent', backgroundColor: focused ? COLOR.glassHi : 'transparent'}}>
      <Icon name={past ? 'clock' : 'search'} size={14} color={focused ? COLOR.snow : COLOR.muted} />
      <Text numberOfLines={1} className="flex-1 font-mid text-[15px]" style={{color: focused ? COLOR.snow : COLOR.soft}}>{text}</Text>
    </View>
  );
});

const Title = ({children}) => <Text className="font-mid text-[14px] text-muted">{children}</Text>;

export const SearchScreen = memo(function SearchScreen({params, hide, covered}) {
  const nav = useNav();
  const loft = useLoft();
  const TOP = loft ? 105 : 34, KEYS_W = loft ? 484 : 430;
  const PANE_X = loft ? SEARCH_SPLIT + 24 : CONTENT_X + KEYS_W + 34;
  const typing = useTyping(params.query || '');
  const {text, dispatch} = typing;
  const [symbols, setSymbols] = useState(false);
  const changePage = useCallback(() => {
    cue('shift');
    setSymbols(value => !value);
  }, []);
  const [query, setQuery] = useState(text);
  const [section, setSection] = useState('all');
  const [recents, setRecents] = useState(recentSearches);
  const place = useRef('keys'), focused = useRef(null), grid = useRef(null);
  useEffect(() => {
    if (query === text) return undefined;
    const id = setTimeout(() => setQuery(text), SETTLE_MS);
    return () => clearTimeout(id);
  }, [text, query]);
  useEffect(() => { focusKey('find-keys'); }, []);
  // Ghostlight's touchpad press is a held pad bit in the React host.
  // Read its rising edge only while the floating keyboard owns focus.
  useEffect(() => {
    if (!loft || covered) return undefined;
    const down = () => Controller.getState().buttons.includes('touchpad');
    let held = down();
    return onFrame(() => {
      const pressed = down();
      if (pressed && !held && place.current === 'keys') changePage();
      held = pressed;
    });
  }, [loft, covered, changePage]);
  useEffect(() => {
    if (symbols && typing.state.shift) dispatch({type: 'shift'});
  }, [symbols, typing.state.shift, dispatch]);
  useEffect(() => { if (covered) setSoftPress(false); }, [covered]);
  useEffect(() => () => setSoftPress(false), []);

  const found = useMemo(() => findGames(query), [query]);
  const mods = useMemo(() => findMods(query), [query]);
  const counts = useMemo(() => ({...countSections(found), mods: mods.length}), [found, mods]);
  const typed = query.trim().length > 0;
  const options = useMemo(() => SECTIONS.map(one => ({...one, count: counts[one.key] || 0})).filter(one => one.key === 'all' || one.count > 0 || one.key === section), [counts, section]);
  const showing = section === 'mods' ? 'mods' : 'games';
  const words = useMemo(() => (typed ? suggestions(query, found, mods) : recents.slice(0, 6)), [typed, query, found, mods, recents]);
  const items = useMemo(() => {
    if (!typed) return (trendingGames().length > 5 ? trendingGames() : allGames('popular')).slice(0, 40);
    if (section === 'mods') return mods;
    const test = SECTIONS.find(one => one.key === section)?.test;
    return test ? found.filter(game => familyOf(game).some(test)) : found;
  }, [typed, section, mods, found]);

  const keep = useCallback(() => { rememberSearch(text); setRecents(recentSearches()); }, [text]);
  const now = useRef({});
  now.current = {items, keep, typed};
  const open = useCallback(item => {
    if (now.current.typed) now.current.keep();
    if (item.k) nav.push('game', {key: item.k, from: around(now.current.items, item)});
    else nav.push('mod', {id: item.id, from: around(now.current.items, item)});
  }, [nav]);
  const onFocusItem = useCallback(item => { focused.current = item; setSoftPress(false); lightFor(item.k ? item : item.game); }, []);
  const atKeys = useCallback(() => { place.current = 'keys'; focused.current = null; setSoftPress(true); }, []);
  const outside = useCallback(() => { place.current = 'chips'; focused.current = null; setSoftPress(false); }, []);
  const results = useCallback(() => { if (now.current.items.length) { cue('jump'); return Boolean(grid.current?.focus()); } return false; }, []);
  const again = useCallback(words => { cue('search'); dispatch({type: 'set', text: words}); setQuery(words); setSection('all'); setTimeout(() => focusKey('find-keys'), 0); }, [dispatch]);
  const all = useCallback(() => { keep(); nav.push('list', {title: `“${text.trim()}”`, icon: 'search', filters: {query: text.trim()}, section: section === 'all' ? 'all' : section}); }, [keep, nav, text, section]);

  const finish = useRef(false);
  useEffect(() => {
    if (!finish.current || query !== text) return;
    finish.current = false;
    if (!covered && !results()) focusKey('empty-action');
  }, [query, text, covered, results]);

  const onKeys = useCallback(action => {
    if (loft) {
      if (action === 'triangle') { typing.type(' '); return true; }
      if (action === 'l2') { if (!symbols) { cue('shift'); dispatch({type: 'shift'}); } return true; }
      if (action === 'r2' || action === 'options') {
        if (query !== typing.text) { finish.current = true; setQuery(typing.text); }
        else if (!results()) focusKey('empty-action');
        return true;
      }
    }
    if (action === 'triangle') { nav.pop(); return true; }
    if (action === 'options') return results();
    const at = focusKey.at() || '';
    if (action === 'square' && at.startsWith('words:') && !now.current.typed) {
      cue('delete');
      forgetSearch(recents[Number(at.slice(6))]);
      setRecents(recentSearches());
      setTimeout(() => { if (!focusKey(at)) focusKey('find-keys'); }, 0);
      return true;
    }
    return typingAction(action, typing, {field: 'find-field', keys: 'find-keys'});
  }, [typing, nav, results, recents, loft, symbols, dispatch, query]);
  const onPane = useCallback(action => {
    if (action === 'triangle') { cue('jump'); return focusKey('find-keys'); }
    if (action !== 'square') return false;
    const item = focused.current;
    if (!item) return false;
    nav.push('options', item.k ? {key: item.k} : {mod: item.id});
    return true;
  }, [nav]);

  const width = view.w - PANE_X - CONTENT_X;
  const wide = typed && showing === 'mods';
  const {columns, itemW} = columnsFor(width, wide ? 230 : 128, GAP);
  const itemH = wide ? Math.round(itemW * 9 / 16) + CAPTION_H : Math.round(itemW * 1.5);
  const render = useCallback(({item, focusKey: box, nextFocusUp, onFocus, dormant}) => (item.k
    ? <GameCard game={item} width={itemW} height={itemH} installed={isInstalled(item)} focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} open={open} dormant={dormant} />
    : <ModCard mod={item} on={iconHere(item)} width={itemW} height={itemH - CAPTION_H} focusKey={box} nextFocusUp={nextFocusUp} onFocus={onFocus} open={open} dormant={dormant} />), [itemW, itemH, open]);
  const across = Math.max(1, Math.floor((width + 8) / 156));
  const genreWidth = loft ? Math.floor((width + 8) / across) - 9 : undefined;
  const lines = loft ? Math.ceil(Object.keys(GENRES).length / across) : Math.ceil(GENRE_W / width);
  const gridTop = TOP + (typed ? (loft ? 82 : 58) : (loft ? 108 : 74) + lines * 42);
  const keyH = loft ? 48 : 42;
  const wordLimit = Math.max(0, Math.floor((view.h - TOP - 416) / 37));
  const shownWords = loft ? words.slice(0, wordLimit) : words;
  const over = items.length ? 'find-box-grid' : undefined;
  return (
    <FocusScope autoFocus trap focusKey="search" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className="absolute inset-0">
        {loft ? (
          <View pointerEvents="none" className="absolute flex-row items-center gap-[14px] rounded-2xl bg-panel/95 px-[18px] h-[48px]"
            style={{top: px(19), left: px(CONTENT_X - 12)}}>
            <Icon name="search" color={COLOR.accentHi} size={22} />
            <Text className="font-heavy text-[22px] text-snow">Search</Text>
            <KeyGlyph name="circle" /><Text className="font-mid text-[16px] text-soft">Back</Text>
            <KeyGlyph name="r2" /><Text className="font-mid text-[16px] text-soft">Results</Text>
          </View>
        ) : <Shade kind="search" />}
        <FocusScope onAction={onKeys}>
          <View className="absolute gap-[14px]" style={loft ? {
            left: px(CONTENT_X - 24), top: px(TOP - 20), padding: px(20), width: px(KEYS_W + 48),
            borderRadius: px(24), backgroundColor: COLOR.panel + 'f5', borderWidth: 2, borderColor: COLOR.line,
          } : {left: px(CONTENT_X - 4), top: px(TOP)}}>
            <TypeField typing={typing} name="find-field" icon="search" fieldShortcut={!loft} width={KEYS_W} placeholder="Search games and mods" down="find-keys" note={typed ? plural(items.length, 'result') : ''} />
            <View style={{marginLeft: px(4)}}>
              <FocusArea onEnter={atKeys}><Keys typing={typing} prefix="find" width={KEYS_W} keyH={keyH} gap={5} right={over}
                vrSymbols={loft ? symbols : undefined} onSymbols={changePage}
                extra={[{key: 'clear', icon: 'close', onPress: () => { cue('delete'); dispatch({type: 'clear'}); }}]} /></FocusArea>
            </View>
            {shownWords.length ? (
              <View className="gap-[1px]" style={{marginLeft: px(4), width: px(KEYS_W)}}>
                <View className="ml-[12px] mb-[5px]"><Title>{typed ? 'Finish with' : 'Last searches'}</Title></View>
                {shownWords.map((one, i) => <Words key={one} text={one} past={!typed} index={i} onPick={again} right={over} />)}
              </View>
            ) : null}
          </View>
        </FocusScope>
        <FocusScope onAction={onPane}>
          {loft ? <View className="absolute rounded-[22px] bg-ink/95" pointerEvents="none"
            style={{top: px(TOP - 16), height: px(gridTop - TOP - 4), left: px(PANE_X - 16), right: px(CONTENT_X - 16)}} /> : null}
          {typed ? (
            <View className="absolute flex-row items-center gap-[10px]" style={{left: px(PANE_X), right: px(CONTENT_X), top: px(TOP), height: px(50)}}>
              <View className="flex-1"><ChipRow options={options} value={section} prefix="find-part" onPick={setSection} onEnter={outside} name="find-parts" nextFocusDown={over} /></View>
              {items.length > columns * 3 && section !== 'mods' ? <Toggle id="all" prefix="find" label="Open as a list" icon="grid" onPress={all} /> : null}
            </View>
          ) : (
            <View className="absolute gap-[10px]" style={{left: px(PANE_X), right: 0, top: px(TOP)}}>
              <Title>Genres</Title>
              <View className="flex-row flex-wrap gap-[8px]" style={{width: px(width)}}>
                {Object.entries(GENRES).map(([letter, {label, icon, color}]) => (
                  <Toggle key={letter} id={letter} prefix="find-genre" width={genreWidth} label={label} icon={icon} color={color} onPress={() => nav.push('list', {title: label, icon, color, filters: {genre: [letter]}})} />))}
              </View>
              <View className="h-[2px]" />
              <Title>{trendingGames().length > 5 ? 'Trending this week' : 'Most played'}</Title>
            </View>
          )}
          {items.length ? (
            <Grid items={items} list={`${query}:${section}`} prefix="find-box" columns={columns} itemW={itemW} itemH={itemH} gap={GAP} rowGap={wide ? 14 : 16} left={PANE_X} top={gridTop}
              up={typed ? `find-part:${section}` : undefined} keyOf={keyOf} render={render} dormant={hide} covered={covered} place={place} onFocusItem={onFocusItem} grid={grid} />
          ) : (
            <View className="absolute top-0 bottom-0" style={{left: px(PANE_X), right: px(CONTENT_X)}}>
              <Empty icon="search" title="Nothing called that" line="Fewer letters find more" top={260}
                action={{icon: 'plus', label: 'Add it yourself', onPress: () => nav.push('add', {mode: 'custom', name: text.trim()})}} />
            </View>
          )}
        </FocusScope>
        {loft ? null : <Hint />}
      </View>
    </FocusScope>
  );
});
const keyOf = item => item.k || item.id;

const Hint = memo(function Hint() {
  return <HintBar items={[['triangle', 'Keys and back'], ['shoulders', 'Move the caret'], ['options', 'Results']]} />;
});

/** Tells when focus comes into what it holds. */
function FocusArea({onEnter, children}) {
  useEffect(() => focusKey.watch(key => { if (key?.startsWith('find-key') || key?.startsWith('find-field') || key === 'find-space') onEnter(); }), [onEnter]);
  return children;
}
