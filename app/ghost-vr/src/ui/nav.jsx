// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Screens as a stack (Ghost Play's). The tabs stay mounted once they were opened, and so do the pages under the top
// one, all with their focus and scroll, so going back lands where it was left. Hidden ones let their pictures go.
// The buttons that mean the same everywhere live here: L1/R1 change tabs, Triangle searches, Options opens Downloads.
import {createContext, memo, useCallback, useContext, useLayoutEffect, useMemo, useRef, useState} from 'react';
import {View, FocusScope, ReleaseImages, motion} from '@ps5-react/core';
import {focusKey} from './focus.jsx';
import {cue} from '../../sounds.js';
import {bindSurfaces, useLoft} from './loft.js';
import {prefs} from '../data/state.js';
import {px} from './look.js';

const NavContext = createContext(null);
export const useNav = () => useContext(NavContext);

export const TABS = ['home', 'catalog', 'library', 'downloads', 'settings'];

const FILL = {position: 'absolute', left: 0, top: 0, right: 0, bottom: 0};
const SLIDE = {type: 'tween', duration: 0.2, ease: 'easeOut'};
const STILL = {duration: 0};

/** A layer that glides into place when it is shown; what it covers doesn't move, so only it is drawn. */
const Layer = memo(function Layer({shown, from, children}) {
  return (
    <motion.View style={{...FILL, display: shown ? 'flex' : 'none'}} initial={{x: from}} animate={{x: shown ? 0 : from}}
      transition={shown && prefs.motion ? SLIDE : STILL}>
      <ReleaseImages when={!shown}>{children}</ReleaseImages>
    </motion.View>
  );
});

export function Navigator({screens, initialTab = 'home', initialPages = [], onTabChange, chrome, children}) {
  const ids = useRef(0);
  const [tab, setTab] = useState(initialTab);
  const [opened, setOpened] = useState([initialTab]);
  const [pages, setPages] = useState(() => initialPages.map(({name, params = {}}) => ({name, params, key: `${name}-${++ids.current}`})));
  const now = useRef(null);
  now.current = {tab, pages};
  // Going back focuses what the uncovered layer last had focused. The focus engine's own fallback
  // (nearest element to the closed page's focus) runs later and then finds focus already placed.
  const restore = useRef(false);

  const push = useCallback((name, params = {}) => {
    setPages(stack => [...stack, {name, params, key: `${name}-${++ids.current}`}]);
  }, []);
  const pop = useCallback(() => {
    restore.current = true;
    setPages(stack => stack.slice(0, -1));
    return true;
  }, []);
  const replace = useCallback((name, params = {}) => {
    setPages(stack => [...stack.slice(0, -1), {name, params, key: `${name}-${++ids.current}`}]);
  }, []);
  const popTo = useCallback(predicate => {
    restore.current = true;
    setPages(stack => {
      for (let i = stack.length - 1; i >= 0; i--) if (predicate(stack[i])) return stack.slice(0, i + 1);
      return [];
    });
  }, []);
  // Where a jump to another tab is going. Until focus has landed there it can pass over the bar, whose tabs open
  // themselves on focus: any but the one meant is ignored.
  const landing = useRef(null);
  const selectTab = useCallback(next => {
    if (landing.current && landing.current !== next) return;
    setPages(stack => (stack.length ? [] : stack));
    setOpened(list => (list.includes(next) ? list : [...list, next]));
    setTab(next);
    onTabChange?.(next);
  }, [onTabChange]);
  /** Opens a tab with focus on its page, not on the bar. */
  const enterTab = useCallback(next => {
    landing.current = next;
    selectTab(next);
    enter(`screen-${next}`, () => { if (landing.current === next) landing.current = null; });
  }, [selectTab]);
  /** Opens Search, in place of any sheet that's open; false when it already is. */
  const search = useCallback((params = {}) => {
    if (now.current.pages.some(page => page.name === 'search')) return false;
    cue('search');
    setPages(stack => [...stack.filter(page => !screens[page.name]?.overlay), {name: 'search', params, key: `search-${++ids.current}`}]);
    return true;
  }, [screens]);
  const top = useCallback(() => now.current.pages.at(-1)?.name || now.current.tab, []);

  // Only the active main screen registers its secondary navigation.
  const sections = useRef(null);
  const nav = useMemo(() => ({sections, push, pop, replace, popTo, selectTab, enterTab, search, top, tab, depth: pages.length}),
    [push, pop, replace, popTo, selectTab, enterTab, search, top, tab, pages.length]);

  useLayoutEffect(() => {
    if (!restore.current) return;
    restore.current = false;
    focusKey(`layer-${pages.length}`);
  }, [pages]);

  // The same for a tab: the tab that closes would otherwise hand its focus to whatever is nearest on the new one, which
  // then forgets where it was.
  useLayoutEffect(() => { if (landing.current === tab && focusKey(`screen-${tab}`)) landing.current = null; }, [tab, pages]);

  // A sheet (a screen with `overlay`) leaves what is under it on screen; anything else covers it.
  let from = pages.length;
  const loft = useLoft();
  while (from > 0 && screens[pages[from - 1].name]?.overlay) {
    if (loft && pages[from - 1].name === 'options') break;
    from -= 1;
  }
  const covered = pages.length > 0;
  const page = pages.at(-1)?.name;
  useLayoutEffect(() => loft ? bindSurfaces(tab, page) : undefined, [loft, tab, page]);
  // L1/R1 move between the tabs from anywhere on a main screen (focusing a tab opens it).
  const onTabs = useCallback(action => {
    if (action === 'l2' || action === 'r2') return sections.current?.(action === 'r2' ? 1 : -1) ?? false;
    if (action !== 'l1' && action !== 'r1') return false;
    const next = TABS[(TABS.indexOf(tab) + (action === 'r1' ? 1 : TABS.length - 1)) % TABS.length];
    enterTab(next);
    return true;
  }, [tab, enterTab]);
  const onAction = useCallback(action => {
    if (action === 'triangle') return search();
    if (action !== 'options') return false;
    if (!now.current.pages.length && now.current.tab === 'downloads') return false;
    enterTab('downloads');
    return true;
  }, [search, enterTab]);
  return (
    <NavContext.Provider value={nav}>
      <FocusScope onAction={onAction}>
        <View className="absolute inset-0">
          <FocusScope focusKey="layer-0" onAction={onTabs} inert={covered}>
            {TABS.filter(key => opened.includes(key)).map(key => {
              const Tab = screens[key];
              const shown = key === tab && from === 0;
              return (
                <Layer key={key} shown={shown} from={px(TABS.indexOf(key) < TABS.indexOf(tab) ? -48 : 48)}>
                  <Tab hide={!shown} covered={!shown || covered} active={key === tab} />
                </Layer>
              );
            })}
            {from === 0 && chrome ? chrome(tab, selectTab) : null}
          </FocusScope>
          {pages.map((page, index) => {
            const Page = screens[page.name];
            const shown = index + 1 >= from, last = index === pages.length - 1;
            return Page ? (
              <FocusScope key={page.key} focusKey={`layer-${index + 1}`} inert={!last}>
                <Layer shown={shown} from={Page.overlay ? 0 : px(64)}><Page params={page.params} hide={!shown} covered={!last} depth={index + 1} /></Layer>
              </FocusScope>
            ) : null;
          })}
          {children}
        </View>
      </FocusScope>
    </NavContext.Provider>
  );
}

/** Focuses a key as soon as it's on screen: what a tab or a page draws a moment after it opens. */
export function enter(key, done) {
  const until = Date.now() + 2000;
  const step = () => { if (focusKey(key) || Date.now() > until) done?.(); else setTimeout(step, 30); };
  setTimeout(step, 16);
}
