// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings > In the headset > VR view: the room Ghost VR is in when you put on PS VR2 (engine/psvr2). Off until somebody
// picks one. It is a choice for a whole start of the app: the bigger picture, the memory and the PS VR2 libraries are
// there or not from the first instruction on, so a room counts from the next start and with it off nothing of it is
// loaded. The native side reads the choice from a file of its own (engine/psvr2/mode.h), which `loftMode` of the bridge
// writes; the player's setting is what counts, and this keeps the two the same.
import {note, prefs, setPref} from './state.js';

/** What there is to pick. A room's value is the name of its file, data/loft/<value>.bin, and of its picture in Settings;
 * what else a new one needs is in engine/psvr2/README.md. */
export const VR_VIEWS = [
  {value: 'off', label: 'Off', about: 'Ghost VR stays on the TV. Pick a room and it’s around you when you put on PS VR2.'},
  {value: 'twilight', label: 'Twilight Loft', about: 'A loft in the evening, made by JohninNL.'},
];

const host = () => globalThis.__ghostvr;
const UP_MS = 3000;   // the menu is up and drew for this long: the start worked

/** Whether this app could start for a room at all. */
export const vrViewPossible = () => typeof host()?.loftMode === 'function';
/** The room this start is for, null on a start for the TV. */
export const roomRunning = () => (typeof host()?.loft === 'function' ? host().loftRoom || null : null);
/** What the player picked. A room this version doesn't have (a newer one's) counts as off, and stays picked. */
export const vrView = () => (VR_VIEWS.some(view => view.value === prefs.vrView) ? prefs.vrView : 'off');
/** Whether what was picked only comes with the next start. */
export const waitsForStart = () => vrViewPossible() && vrView() !== 'off' && vrView() !== roomRunning();

/** Picks one. Off counts at once, a room from the next start unless this one is for it; until then the headset keeps the
 * room it has. false: it couldn't be kept, and nothing changed. */
export function setVrView(value) {
  const on = value !== 'off';
  if (!vrViewPossible() || !host().loftMode(on && value)) return false;
  setPref('vrView', value);
  if (roomRunning()) host().loft(on);
  return true;
}

/**
 * Once at every start: the file and the setting say the same again. 'on' (running), 'off', 'waiting' (from the next
 * start) or 'failed': it was to start and didn't, twice in a row or for want of memory, and is off now.
 */
export function settleVrView(later = setTimeout) {
  if (!vrViewPossible()) return 'off';
  const tries = host().loftMode();
  if (vrView() === 'off') {
    if (tries >= 0) host().loftMode(false);
    return 'off';
  }
  if (roomRunning()) {
    later(() => { if (vrView() !== 'off') host().loftMode(vrView()); }, UP_MS);
    return 'on';
  }
  if (tries < 0 && host().loftMode(vrView())) return 'waiting';   // the app's own storage was emptied since
  host().loftMode(false);
  note(`vr view: ${vrView()} didn't start (${tries}), off again`);
  setPref('vrView', 'off');
  return 'failed';
}
