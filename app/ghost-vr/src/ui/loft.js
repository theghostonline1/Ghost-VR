// SPDX-License-Identifier: GPL-3.0-or-later
// Share one navigation stack across the TV and headset. Only the backdrop
// and surface boundaries change. The display owner is sampled on the JS thread.
import {useSyncExternalStore} from 'react';
import {onFrame} from '@ps5-react/core/../frame.js';
import {manager} from '@ps5-react/core/../focus/runtime.js';
import {shownIn} from '@ps5-react/core/../focus/frames.js';
import {senseNavigation} from './sensepointer.js';
import {prefs, setPref} from '../data/state.js';
import {settleVrView, vrView} from '../data/vrview.js';
import {showToast} from '../app/events.js';
import {createStore} from './store.js';
import {px, view} from './look.js';

// Ambient colours can outlive a selection on TV. Only a card with focus
// or a page dedicated to one game gets to replace the sky in the loft.
export const windowSelected = createStore(false);
export function hasSelection(page, key) {
  if (['game', 'mod', 'options', 'surprise', 'nexus', 'nexusmod'].includes(page)) return true;
  if (key?.startsWith('cat-box:creator:')) return false;
  return /^(home:(?!(?:makers|genres):).+:[0-9]+$|[^:]+-box:|job:|update:|maker-mod:)/.test(key || '');
}

export const HOME_SPOT = 86, HOME_BAR = 288, HOME_ROWS = 340;
const listeners = new Set();
const subscribe = listener => { listeners.add(listener); return () => listeners.delete(listener); };
let active = false;
const current = () => active;
export const useLoft = () => useSyncExternalStore(subscribe, current);

export function selectGaze(on) {
  setPref('vrGaze', on);
  globalThis.__ghostvr?.loft?.('gaze', on);
}

// The keyboard ends at x=556, the results panel begins at x=572.
export const SEARCH_SPLIT = 564;
export const SURPRISE_HEADER = 94;
export const surpriseShelf = () => view.h - 202;

/** For as long as the app's shell is up. Does nothing more than look at the setting unless this start is for the loft. */
export function followHeadset() {
  if (settleVrView() === 'failed') showToast('The VR view couldn’t start, so it’s off again', {error: true});
  const host = globalThis.__ghostvr;
  if (!host?.loft) return undefined;
  host.loft('gaze', prefs.vrGaze !== false);
  host.loft(vrView() !== 'off');
  const point = senseNavigation(manager, shownIn, screen.width, screen.height);
  return onFrame(elapsed => {
    const next = host.loft();
    if (active !== next) {
      active = next;
      point(null, 0);
      for (const listener of listeners) listener();
    }
    if (active) point(host.pointer(), elapsed);
  });
}

// Keep sheets, game details, alerts and keyboards whole. A seam must never
// run through the middle of a modal, including one opened outside Navigator.
export function setSurfaces(tab, page, focused) {
  const host = globalThis.__ghostvr;
  if (!host?.loft) return;
  windowSelected.set(hasSelection(page, focused?.props?.focusKey));
  const surprise = page === 'surprise', search = page === 'search';
  let modal = Boolean(page) && !surprise && !search;
  for (let scope = focused?.scope; scope; scope = scope.parent) {
    if (scope.props.trap && !((surprise || search) && scope.props.focusKey === page)) modal = true;
  }
  if (search && !modal) {
    host.loft(4, px(SEARCH_SPLIT), 0, 0);
    return;
  }
  if (surprise && !modal) {
    host.loft(3, px(SURPRISE_HEADER), px(surpriseShelf()), 0);
    return;
  }
  const categories = tab === 'library' || tab === 'catalog';
  host.loft(modal ? 0 : tab === 'home' ? 1 : categories ? 5 : 2, px(72), px(HOME_BAR - 4), px(HOME_ROWS - 4));
}

export function bindSurfaces(tab, page) {
  const update = () => setSurfaces(tab, page, manager.focused);
  update();
  return manager.subscribe(update);
}
