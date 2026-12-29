// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A long list of boxes, as many across as fit. L2 and R2 go a page up or down, or to the next letter in a list from A
// to Z (which shows for a moment); Up from the first row leaves to `up`. The box with focus keeps it when the list
// changes around it: an order, a filter, a game that got installed.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {px, unit} from './kit.jsx';
import {createStore, useStore} from './store.js';
import {focusKey} from './focus.jsx';
import {HEIGHT} from './resolution.js';

const LIFT = 10;

const Letter = memo(function Letter({store}) {
  const letter = useStore(store);
  useEffect(() => {
    if (!letter) return undefined;
    const id = setTimeout(() => store.set(null), 900);
    return () => clearTimeout(id);
  }, [letter, store]);
  if (!letter) return null;
  return (
    <View pointerEvents="none" className="absolute inset-0 items-center justify-center">
      <View className="w-[112px] h-[112px] rounded-[20px] items-center justify-center bg-lifted">
        <Text className="font-heavy text-[48px] text-snow">{letter.text}</Text>
      </View>
    </View>
  );
});

/**
 * `list` names what is shown: another one starts from the top. `keyOf(item)`, `render({item, index, focusKey,
 * nextFocusUp})`, `letterOf(item)` when the list is from A to Z. `place` is a ref the screen shares with its other parts: 'grid' while
 * focus is, or was last, in here, null before anything had it. `enter` gives the first box focus when the screen opens. `grid` is a ref: grid.current.focus() enters it.
 */
export const Grid = memo(function Grid({items, list, prefix, columns, itemW, itemH, gap, rowGap, left, top, bottom = 60, up, keyOf, render, letterOf, dormant, covered, place, onFocusItem, grid, enter, sectionKeys}) {
  const control = useRef(null);
  const at = useRef({index: -1, key: null});   // the box that has focus, or had it last
  const letter = useRef(createStore(null)).current;
  const now = useRef({});
  now.current = {items, columns, itemH, rowGap, top, letterOf, keyOf};
  const [shownList, setShownList] = useState(list);
  if (shownList !== list) { setShownList(list); at.current = {index: -1, key: null}; }

  const go = useCallback(index => {
    const {items: all, keyOf: key} = now.current;
    if (!all.length) return false;
    const to = Math.max(0, Math.min(all.length - 1, index));
    return Boolean(control.current?.focusIndex(to, `${prefix}:${key(all[to])}`));
  }, [prefix]);
  /** Back onto the box that had focus, wherever it stands now. */
  const settle = useCallback(() => {
    const {items: all, keyOf: key} = now.current;
    if (at.current.index < 0) return go(0);
    const moved = key(all[at.current.index] || {}) === at.current.key ? at.current.index : all.findIndex(item => key(item) === at.current.key);
    return go(moved < 0 ? at.current.index : moved);
  }, [go]);
  if (grid) grid.current = {focus: settle, go};
  // A list that changed under the focus, and a sheet that closed over it.
  const last = useRef(items);
  useEffect(() => {
    const changed = last.current !== items;
    last.current = items;
    if (covered || place.current !== 'grid' || !items.length) return;
    if (changed || focusedElsewhere(prefix, at.current.key)) settle();
  }, [items, list, covered, settle, prefix, place]);

  const focused = useCallback((item, index) => {
    place.current = 'grid';
    at.current = {index, key: now.current.keyOf(item)};
    onFocusItem?.(item, index);
  }, [onFocusItem, place]);
  const onAction = useCallback(action => {
    if (action !== 'l2' && action !== 'r2') return false;
    const {items: all, columns: across, itemH: h, rowGap: rg, letterOf: letterFor} = now.current;
    const by = action === 'r2' ? 1 : -1, from = Math.max(0, at.current.index);
    if (letterFor) {
      const here = letterFor(all[from]);
      let to = from;
      while (to >= 0 && to < all.length && letterFor(all[to]) === here) to += by;
      if (to >= all.length || to < 0) return from !== 0 && by < 0 ? go(0) : false;
      if (by < 0) { const before = letterFor(all[to]); while (to > 0 && letterFor(all[to - 1]) === before) to -= 1; }
      letter.set({text: letterFor(all[to])});
      return go(to);
    }
    const rows = Math.max(1, Math.floor((HEIGHT - px(now.current.top)) / px(h + rg)));
    const to = Math.max(0, Math.min(all.length - 1, from + by * rows * across));
    if (to === from) return false;
    return go(to);
  }, [go, letter]);
  const renderItem = useCallback(({item, index}) => {
    const key = `${prefix}:${keyOf(item)}`;
    return render({item, index, focusKey: key, nextFocusUp: index < columns ? up : undefined, dormant, autoFocus: Boolean(enter) && index === 0 && place.current === null, onFocus: () => focused(item, index)});
  }, [render, prefix, keyOf, columns, up, dormant, focused, enter, place]);
  return (
    <FocusScope focusKey={`${prefix}-grid`} onAction={sectionKeys ? undefined : onAction}>
      <ScrollView className="absolute bottom-0" style={{top: px(top - LIFT), left: px(left - LIFT), right: 0}} revealInsets={{top: 24, bottom: bottom + 10}}>
        <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
          <VirtualList key={list} data={items} keyExtractor={keyOf} renderItem={renderItem} numColumns={columns} control={control}
            itemHeight={unit(itemH)} rowGap={unit(rowGap)} columnGap={unit(gap)} />
        </View>
        <View style={{height: px(bottom + 30)}} />
      </ScrollView>
      <Letter store={letter} />
    </FocusScope>
  );
});

/** Whether the box `key` should have focus and hasn't. */
function focusedElsewhere(prefix, key) {
  return Boolean(key) && !focusKey.is(`${prefix}:${key}`);
}

/** Columns and their width for a row `width` wide of boxes about `wanted` wide. */
export function columnsFor(width, wanted, gap) {
  const columns = Math.max(1, Math.round((width + gap) / (wanted + gap)));
  return {columns, itemW: Math.floor((width - (columns - 1) * gap) / columns)};
}
