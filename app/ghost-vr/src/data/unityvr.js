// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Unity's own VR in a game built before boot.config said how it starts (Unity 5): the list of devices the player tries,
// in its order, is in globalgamemanagers as strings with their length in front, padded to 4 bytes.
const DEVICES = /([\x04-\x0d])\0\0\0(None|Oculus|OpenVR|stereo|split|daydream|cardboard|vuforia|HoloLens|WindowsMR|MockHMD|PlayStationVR)\0{0,3}/y;
const START = /[\x04-\x0d]\0\0\0(?:None|Oculus|OpenVR|stereo|split|daydream|cardboard|vuforia|HoloLens|WindowsMR|MockHMD|PlayStationVR)/g;

/** The VR devices named one after the other in a globalgamemanagers's text, [] when there are none. "None" by itself is
 * any list's word, so it counts only next to a device. */
export function devicesIn(text) {
  START.lastIndex = 0;
  for (let at = START.exec(text); at; at = START.exec(text)) {
    const found = [];
    DEVICES.lastIndex = at.index;
    for (let one = DEVICES.exec(text); one; one = DEVICES.exec(text)) {
      if (one[1].charCodeAt(0) !== one[2].length) break;
      found.push(one[2]);
    }
    if (found.some(name => name !== 'None')) return found;
  }
  return [];
}
