// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Interface sounds for every focus move, press and back, and the controller's vibration with them
// (both can be turned off in Settings). The WAVs are made by app/tools/gen_sounds.py.
import {Controller, Sound, useNavigationEvents} from '@ps5-react/core';
import focus from './assets/sounds/focus.wav';
import confirm from './assets/sounds/confirm.wav';
import back from './assets/sounds/back.wav';
import error from './assets/sounds/error.wav';
import page from './assets/sounds/page.wav';
import {prefs} from './src/data/state.js';

export {default as done} from './assets/sounds/done.wav';
export {default as launch} from './assets/sounds/launch.wav';

// The page tap leans toward the shoulder that was pressed.
const PAN = {l1: -0.4, l2: -0.4, r1: 0.4, r2: 0.4};

// Typing on the keyboard screen: each key press is a light tick, not the full press.
let softPress = false;
export function setSoftPress(on) { softPress = on; }

function buzz(strength, ms) {
  if (!prefs.vibration) return;
  try { Controller.vibrate(strength, ms); } catch { /* vibration is a nicety */ }
}

/** A short tick on a move, two at a wall, a firmer press on Cross. */
export function useFeedback() {
  useNavigationEvents(event => {
    const sounds = prefs.sounds;
    if (event.type === 'move') {
      if (sounds) Sound.play(focus);
      buzz(0.15, 14);
    } else if (event.type === 'blocked') {
      if (sounds) Sound.play(error, {volume: 0.6});
      buzz(0.3, 18);
      setTimeout(() => buzz(0.3, 18), 70);
    } else if (event.type === 'press') {
      if (sounds) Sound.play(event.handled ? confirm : error);
      if (softPress) buzz(0.12, 10);
      else buzz(event.handled ? 0.45 : 0.3, event.handled ? 34 : 22);
    } else if (event.handled && event.type === 'back') {
      if (sounds) Sound.play(back);
      buzz(0.25, 20);
    } else if (event.handled && event.action in PAN) {
      if (sounds) Sound.play(page, {pan: PAN[event.action]});
      buzz(0.2, 16);
    } else if (event.handled) {
      if (sounds) Sound.play(confirm);
    }
  });
}

/** The launch swell: rising sound and a vibration that grows with it. */
export function playLaunch(sound) {
  if (prefs.sounds) Sound.play(sound);
  [0.15, 0.3, 0.5, 0.75].forEach((strength, i) => setTimeout(() => buzz(strength, 90), i * 120));
}
