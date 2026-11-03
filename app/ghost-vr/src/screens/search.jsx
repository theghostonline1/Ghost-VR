// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Search (Ghost Play's layout): the query over a two-row alphabet strip, the games that match below,
// live as letters go in. Every game in the catalog is searched, PS4 and PC alike.
import {memo, useCallback, useMemo, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {COLOR, Icon, px} from '../ui/kit.jsx';
import {GameCard} from '../ui/card.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {search} from '../catalog/index.js';
import {isInstalled} from '../data/console.js';

const LEFT = 56;
const LETTERS = 'abcdefghijklmnopqrstuvwxyz'.split('');
const DIGITS = '1234567890'.split('');
const KEY_W = 40, KEY_GAP = 4;
const RESULTS_Y = 268, LIFT = 10, CARD_W = 128, CARD_H = 192, COL_GAP = 18, ROW_GAP = 22;
const COLUMNS = Math.floor((1280 - 2 * LEFT + COL_GAP) / (CARD_W + COL_GAP));

function Key({label, icon, width = KEY_W, onPress, focusKey: key}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} focusKey={key} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="h-[46px] rounded-xl bg-panel/90 border-2 border-line items-center justify-center focused:bg-accent focused:border-accent-hi"
      style={{width: px(width)}}>
      {icon ? <Icon name={icon} size={20} color={focused ? COLOR.white : COLOR.soft} />
        : <Text className={focused ? 'font-heavy text-[18px] text-white' : 'font-semi text-[18px] text-soft'}>{label}</Text>}
    </View>
  );
}

const Strip = memo(function Strip({onKey, onSpace, onDelete, onClear}) {
  return (
    <View className="gap-[8px]">
      <View className="flex-row" style={{gap: px(KEY_GAP)}}>
        {LETTERS.map(key => <Key key={key} label={key} focusKey={`key-${key}`} onPress={() => onKey(key)} />)}
      </View>
      <View className="flex-row" style={{gap: px(KEY_GAP)}}>
        {DIGITS.map(key => <Key key={key} label={key} focusKey={`key-${key}`} onPress={() => onKey(key)} />)}
        <View className="w-[16px]" />
        <Key icon="space" width={124} onPress={onSpace} focusKey="key-space" />
        <Key icon="backspace" width={124} onPress={onDelete} focusKey="key-delete" />
        <Key label="Clear" width={124} onPress={onClear} focusKey="key-clear" />
      </View>
    </View>
  );
});

export function SearchScreen({hide, covered}) {
  const nav = useNav();
  const [query, setQuery] = useState('');
  const results = useMemo(() => search(query, 240), [query]);
  const open = useCallback(game => nav.push('game', {key: game.k}), [nav]);
  const renderItem = useCallback(({item, index}) => (
    <GameCard game={item} width={CARD_W} height={CARD_H} focusKey={`result-${index}`} installed={isInstalled(item)} dormant={hide}
      onFocus={lightFor} onPress={() => open(item)} />
  ), [open, hide]);
  const onAction = useCallback(action => {
    if (action === 'triangle') { setQuery(q => q.slice(0, -1)); return true; }
    if (action === 'square') { setQuery(''); focusKey('key-a'); return true; }
    return false;
  }, []);

  return (
    <FocusScope restoreFocus focusKey="screen-search" inert={covered} onAction={onAction}
      onBack={() => { focusKey('tab:search'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute gap-[14px]" style={{left: px(LEFT), top: px(98)}}>
          <View className="flex-row items-center h-[52px] w-[700px] px-[18px] gap-[12px] rounded-2xl bg-panel/90 border-2 border-line">
            <Icon name="search" size={22} color={COLOR.muted} />
            {query ? <Text numberOfLines={1} className="flex-1 font-semi text-[20px] text-snow">{query}</Text>
              : <Text className="flex-1 font-mid text-[18px] text-muted">Search every VR game</Text>}
            {query ? <Text className="font-semi text-[14px] text-muted">{`${results.length === 240 ? '240+' : results.length} found`}</Text> : null}
          </View>
          <Strip onKey={k => setQuery(q => q + k)} onSpace={() => setQuery(q => (q && !q.endsWith(' ') ? `${q} ` : q))}
            onDelete={() => setQuery(q => q.slice(0, -1))} onClear={() => setQuery('')} />
        </View>
        {results.length ? (
          <ScrollView className="absolute bottom-0" style={{top: px(RESULTS_Y), left: px(LEFT - LIFT), right: 0}}>
            <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
              <VirtualList key={query} data={results} keyExtractor={game => game.k} renderItem={renderItem}
                numColumns={COLUMNS} itemHeight={CARD_H} rowGap={ROW_GAP} columnGap={COL_GAP} />
            </View>
            <View className="h-[200px]" />
          </ScrollView>
        ) : query ? (
          <View className="absolute" style={{left: px(LEFT), top: px(RESULTS_Y + 20)}}>
            <Text className="font-heavy text-[22px] text-snow">No game called that</Text>
          </View>
        ) : null}
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Type'], ['triangle', 'Delete'], ['square', 'Clear'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
