// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Screens as a stack (Ghost Play's). Pages under the top one stay mounted (hidden, focus inert), so
// Back lands on the same game with the same scroll. The root sections are the top bar's tabs; Home
// stays mounted under the others so returning to it is instant.
import {createContext, useCallback, useContext, useLayoutEffect, useMemo, useRef, useState} from 'react';
import {View, FocusScope} from '@ps5-react/core';
import {focusKey} from './focus.jsx';

const NavContext = createContext(null);
export const useNav = () => useContext(NavContext);

// Search lives in the Library and Downloads in Settings (Discord suggestion 12-12).
export const TABS = ['home', 'library', 'mods', 'settings'];

/** Opens one of the Library's lists. Through the Library tab's own focus, which selects it (topbar.jsx): switching the
 * tab first dropped focus into the bar as Home went, and the tab it landed on selected itself (minjushka 11-08: Settings
 * opened, then the card did nothing). The side item is focused once the Library has drawn it. */
export function openList(nav, key) {
  if (!focusKey('tab:library')) nav.selectTab('library');
  const until = Date.now() + 2000;
  const step = () => { if (!focusKey(`side:${key}`) && Date.now() < until) setTimeout(step, 30); };
  setTimeout(step, 30);
}

export function Navigator({screens, initialTab = 'home', onTabChange, chrome, children}) {
  const ids = useRef(0);
  const [tab, setTab] = useState(initialTab);
  const [pages, setPages] = useState([]);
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
  const selectTab = useCallback(next => {
    setPages([]);
    setTab(next);
    onTabChange?.(next);
  }, [onTabChange]);

  const nav = useMemo(() => ({push, pop, replace, popTo, selectTab, tab, depth: pages.length}),
    [push, pop, replace, popTo, selectTab, tab, pages.length]);

  useLayoutEffect(() => {
    if (!restore.current) return;
    restore.current = false;
    focusKey(`layer-${pages.length}`);
  }, [pages]);

  const covered = pages.length > 0;
  const Tab = screens[tab];
  const Home = screens.home;
  // L1/R1 move between the tabs from anywhere on a main screen (focusing a tab opens it).
  const onAction = useCallback(action => {
    if (covered || (action !== 'l1' && action !== 'r1')) return false;
    const next = TABS[(TABS.indexOf(tab) + (action === 'r1' ? 1 : TABS.length - 1)) % TABS.length];
    return focusKey(`tab:${next}`);
  }, [covered, tab]);
  return (
    <NavContext.Provider value={nav}>
      <View className="absolute inset-0">
        <FocusScope focusKey="layer-0" onAction={onAction}>
          {/* Home under the other tabs keeps its rows, art and focus. */}
          <Home hide={tab !== 'home' || covered} covered={tab !== 'home' || covered} active={tab === 'home'} />
          {tab !== 'home' ? <Tab hide={covered} covered={covered} active /> : null}
          {!covered && chrome ? chrome(tab, selectTab) : null}
        </FocusScope>
        {pages.map((page, index) => {
          const Page = screens[page.name];
          const top = index === pages.length - 1;
          return Page ? (
            <FocusScope key={page.key} focusKey={`layer-${index + 1}`}>
              <Page params={page.params} hide={!top} covered={!top} depth={index + 1} />
            </FocusScope>
          ) : null;
        })}
        {children}
      </View>
    </NavContext.Provider>
  );
}
