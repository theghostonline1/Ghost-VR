// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Nexus Mods for one game: its mods as Nexus lists them (the most liked, the last updated, the newest, or what's in the game
// here), a search, and each one's page. Without a game: every game Ghost VR knows how to put Nexus mods in, the ones on this
// console first. A flat game played in VR (UEVR, REFramework) lists the mods that say VR only: the rest are for its flat screen.
import {memo, useCallback, useEffect, useMemo, useRef, useState} from 'react';
import {View, Text, Image, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Button, COLOR, Icon, Segmented, Spinner, px} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {NEXUS_COLOR, NexusGameCard, fit, plural, shortCount, useNexus} from '../ui/nexus.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {Hints} from '../../ui.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {listMods} from '../data/nexus.js';
import {nexusGame, nexusGames, nexusModsIn} from '../data/nexusmods.js';
import {installInfo, subscribeInstalled} from '../data/console.js';
import {useJobs} from './downloads.jsx';
import {askText} from './keyboard.jsx';
import {note} from '../data/state.js';

const LEFT = 56, TOP = 96, LIST_Y = 236, ROW_H = 96, ROW_W = 1280 - 2 * LEFT, HINTS_H = 60;   // the lists stop above the button hints
const SORTS = [{value: 'popular', label: 'Popular'}, {value: 'updated', label: 'Updated'}, {value: 'new', label: 'New'}, {value: 'in', label: 'In the game'}];

const ModRow = memo(function ModRow({mod, index, inside, onPress, onFocus}) {
  const [broken, setBroken] = useState(false);
  return (
    <View focusKey={`nexus-row-${index}`} onPress={() => onPress(mod)} onFocus={() => onFocus(index)}
      className="flex-row items-center px-[14px] gap-[18px] rounded-2xl bg-panel/85 border-2 border-line focused:border-snow focused:bg-raised"
      style={{width: px(ROW_W), height: px(ROW_H - 10)}}>
      <View className="rounded-lg overflow-hidden bg-raised" style={{width: px(118), height: px(66)}}>
        {mod.card && !broken ? <Image source={{uri: mod.card}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(118), height: px(66)}} />
          : <View className="flex-1 items-center justify-center"><Icon name="addon" size={26} color={COLOR.muted} /></View>}
      </View>
      <View className="flex-1 gap-[4px]">
        <View className="flex-row items-center gap-[10px]">
          <Text numberOfLines={1} className="font-heavy text-[17px] text-snow">{fit(mod.name, 120)}</Text>
          {inside ? <Icon name="check" size={18} color={NEXUS_COLOR} /> : null}
        </View>
        <Text numberOfLines={1} className="font-mid text-[14px] text-soft">{fit(mod.summary || ' ', 200)}</Text>
        <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{fit([mod.by && `by ${mod.by}`, mod.version && `v${mod.version.replace(/^v/i, '')}`, mod.updated && `updated ${mod.updated}`].filter(Boolean).join('  ·  '), 200)}</Text>
      </View>
      <View className="items-end gap-[6px]" style={{width: px(110)}}>
        <View className="flex-row items-center gap-[6px]"><Icon name="star" size={16} color={COLOR.gold} /><Text className="font-semi text-[14px] text-snow">{shortCount(mod.likes)}</Text></View>
        <View className="flex-row items-center gap-[6px]"><Icon name="download" size={16} color={COLOR.muted} /><Text className="font-semi text-[14px] text-muted">{shortCount(mod.downloads)}</Text></View>
      </View>
    </View>
  );
});

/** One game's mods. */
function GameList({game, covered, hide}) {
  const nav = useNav();
  const rule = nexusGame(game);
  const there = useMemo(() => ({...rule, key: game.k}), [rule, game.k]);
  const jobs = useJobs();
  const settled = jobs.filter(job => job.key === game.k && (job.state === 'done' || job.state === 'failed')).length;
  const [sort, setSort] = useState('popular');
  const [words, setWords] = useState('');
  const [page, setPage] = useState({mods: [], next: 0, total: 0, loading: true, error: null});
  const asked = useRef(0);
  const inside = useMemo(() => nexusModsIn(game), [game, settled]); // eslint-disable-line react-hooks/exhaustive-deps
  const insideIds = useMemo(() => new Set(inside.map(mod => mod.id)), [inside]);
  const load = useCallback((offset, more) => {
    const mine = ++asked.current;
    setPage(now => ({...now, loading: true, error: null, ...(more ? {} : {mods: []})}));
    listMods(there, {sort, words, offset}).then(found => {
      if (mine !== asked.current) return;
      setPage(now => {
        const seen = new Set(more ? now.mods.map(mod => mod.id) : []);
        return {mods: [...(more ? now.mods : []), ...found.mods.filter(mod => !seen.has(mod.id))], next: found.next, total: found.total, loading: false, error: null};
      });
    }, error => {
      if (mine !== asked.current) return;
      note(`nexus list ${game.k}: ${error.message}`);
      setPage(now => ({...now, loading: false, error: error.message}));
    });
  }, [there, sort, words, game.k]);
  useEffect(() => { if (sort !== 'in') load(0, false); }, [load, sort]);
  // A list that says VR only can come back short: the next page until there's enough to scroll.
  useEffect(() => { if (sort !== 'in' && !page.loading && !page.error && page.next && page.mods.length < 12) load(page.next, true); }, [page, sort, load]);
  const shown = sort === 'in' ? inside.map(mod => ({id: mod.id, gid: mod.gid, domain: mod.domain, name: mod.name, by: mod.by, summary: mod.files.map(file => file.name).join(', '),
    version: mod.files[0]?.version, likes: 0, downloads: 0, card: ''})) : page.mods;
  const open = useCallback(mod => nav.push('nexusMod', {key: game.k, id: mod.id}), [nav, game.k]);
  const onFocus = useCallback(index => {
    if (sort !== 'in' && index >= page.mods.length - 4 && page.next && !page.loading) load(page.next, true);
  }, [sort, page, load]);
  const search = useCallback(async () => {
    const text = await askText(nav, {title: `Look for a mod for ${game.n}`, value: words, placeholder: 'A word in its name'});
    if (text !== null) { setWords(text.trim()); if (sort === 'in') setSort('popular'); }
  }, [nav, game.n, words, sort]);
  const renderItem = useCallback(({item, index}) => <ModRow mod={item} index={index} inside={insideIds.has(item.id)} onPress={open} onFocus={onFocus} />, [insideIds, open, onFocus]);
  const type = typeOf(game);
  const count = sort === 'in' ? `${plural(inside.length, 'mod')} in it` : page.total ? `${plural(page.total, 'mod')}${rule.vr ? ', VR ones shown' : ''}` : '';
  return (
    <View className={hide ? 'hidden' : 'absolute inset-0'}>
      <View className="absolute gap-[10px]" style={{left: px(LEFT), top: px(TOP), width: px(ROW_W)}}>
        <View className="flex-row items-center gap-[10px] h-[28px]">
          <TypeBadge game={game} />
          <Text numberOfLines={1} className="font-semi text-[16px] text-soft">{fit(game.n, 120)}</Text>
          {count ? <Text numberOfLines={1} className="font-mid text-[14px] text-muted">{fit(`·  ${count}`, 120)}</Text> : null}
        </View>
        <Text className="font-heavy text-[32px] leading-[38px] text-snow">{rule.vr ? 'VR mods on Nexus Mods' : 'Mods on Nexus Mods'}</Text>
        <FocusScope focusKey="nexus-tools">
          <View className="flex-row items-center gap-[16px]">
            <Segmented options={SORTS} value={sort} onPick={setSort} width={124} keyPrefix="nexus-sort" autoFocus={!covered} />
            <Button focusKey="nexus-search" icon="search" label={words ? fit(`“${words}”`, 60) : 'Search'} lit={words ? NEXUS_COLOR : null} onPress={search} />
            {words ? <Button focusKey="nexus-clear" icon="close" label="All" onPress={() => setWords('')} /> : null}
          </View>
        </FocusScope>
      </View>
      <ScrollView revealAlign="center" className="absolute left-0 right-0" style={{top: px(LIST_Y), bottom: px(HINTS_H), paddingLeft: px(LEFT)}}>
        <VirtualList data={shown} keyExtractor={mod => String(mod.id)} renderItem={renderItem} itemHeight={ROW_H} rowGap={0} />
        {page.loading && sort !== 'in' ? <View className="flex-row items-center gap-[12px] h-[60px]"><Spinner color={type.color} /><Text className="font-mid text-[15px] text-soft">Asking Nexus Mods…</Text></View> : null}
        {page.error && sort !== 'in' ? (
          <View className="gap-[10px] pt-[10px]">
            <Text numberOfLines={2} className="font-semi text-[15px] text-bad">{fit(page.error)}</Text>
            <View className="flex-row"><Button focusKey="nexus-retry" icon="refresh" label="Try again" onPress={() => load(page.mods.length ? page.next : 0, Boolean(page.mods.length))} /></View>
          </View>
        ) : null}
        {!shown.length && !page.loading && !page.error ? (
          <Text className="font-mid text-[15px] leading-[22px] text-soft pt-[10px]" style={{width: px(760)}}>{sort === 'in' ? 'None yet. Pick one from Popular, Updated or New.'
            : words ? 'Nothing by that name.' : 'Nexus Mods has none listed for it.'}</Text>
        ) : null}
        <View style={{height: px(40)}} />
      </ScrollView>
      <View className="absolute left-0 bottom-0 w-screen h-[64px] bg-gradient-to-t from-ink to-transparent" />
      <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Open'], ['circle', 'Back']]} /></View>
    </View>
  );
}

// The grid of every game: four wide cards across the row.
const CARD_GAP = 16, CARD_W = (ROW_W - 3 * CARD_GAP) / 4, CARD_H = Math.round(CARD_W * 9 / 16);

/** Every game of the list, the ones here first. */
function AllGames({hide, covered}) {
  const nav = useNav();
  const [, setTick] = useState(0);
  useEffect(() => subscribeInstalled(() => setTick(n => n + 1)), []);
  const games = nexusGames().map(({game}) => ({game, here: installInfo(game)?.kind === 'pc'}));
  games.sort((a, b) => Number(b.here) - Number(a.here) || a.game.n.localeCompare(b.game.n));
  const rows = [];
  for (let i = 0; i < games.length; i += 4) rows.push(games.slice(i, i + 4));
  const light = useCallback(game => lightFor(game), []);
  const renderItem = useCallback(({item, index}) => (
    <View className="flex-row" style={{gap: px(CARD_GAP)}}>
      {item.map(({game, here}, column) => <NexusGameCard key={game.k} game={game} width={CARD_W} height={CARD_H} count={here ? nexusModsIn(game).length : 0} dormant={hide} autoFocus={!covered && index === 0 && column === 0}
        focusKey={`nexus-game-${index}-${column}`} onFocus={light} onPress={() => nav.push('nexus', {key: game.k})} />)}
    </View>
  ), [nav, hide, covered, light]);
  return (
    <View className={hide ? 'hidden' : 'absolute inset-0'}>
      <View className="absolute gap-[8px]" style={{left: px(LEFT), top: px(TOP), width: px(ROW_W)}}>
        <Text className="font-heavy text-[32px] leading-[38px] text-snow">Mods on Nexus Mods</Text>
        <Text className="font-mid text-[15px] leading-[22px] text-soft" style={{width: px(900)}}>
          {fit(`${plural(games.length, 'game')}. The ones on this console come first.`)}
        </Text>
      </View>
      <ScrollView revealAlign="center" className="absolute left-0 right-0" style={{top: px(200), bottom: px(HINTS_H), paddingLeft: px(LEFT), paddingTop: px(10)}}>
        <VirtualList data={rows} keyExtractor={row => row[0].game.k} renderItem={renderItem} itemHeight={CARD_H + 22} rowGap={0} />
        <View style={{height: px(40)}} />
      </ScrollView>
      <View className="absolute left-0 bottom-0 w-screen h-[64px] bg-gradient-to-t from-ink to-transparent" />
      <View className="absolute right-[56px] bottom-[18px]"><Hints items={[['cross', 'Open'], ['circle', 'Back']]} /></View>
    </View>
  );
}

export function NexusScreen({params, hide, covered}) {
  const nav = useNav();
  useNexus();
  const game = params.key ? gameByKey(params.key) : null;
  useEffect(() => { if (game && !covered) lightFor(game); }, [game, covered]);
  return (
    <FocusScope autoFocus restoreFocus focusKey={`nexus-${params.key || 'all'}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      {game && nexusGame(game) ? <GameList game={game} hide={hide} covered={covered} /> : <AllGames hide={hide} covered={covered} />}
    </FocusScope>
  );
}
