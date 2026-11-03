// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Where a downloaded game goes: the console's own storage or an M.2 drive, each with a ghostvr folder
// of its own (games in <base>/pc, archives in <base>/downloads), chosen in Settings > Downloads.
// USB drives aren't offered: a game runs from its folder, and nothing has run from one yet.
import {FileSystem} from '@ps5-react/core';
import {ON_CONSOLE} from './console.js';
import {DATA_DIR, prefs, setPref} from './state.js';

function usage(path) {
  try {
    const {free, total} = FileSystem.diskUsage(path);
    return {free, total};
  } catch {
    return null;
  }
}

/** The drives a game can go to now, with their free space. The console's own storage is always first. */
export function drives() {
  const list = [{key: 'data', label: 'Console storage', base: DATA_DIR, ...usage(ON_CONSOLE ? '/data' : DATA_DIR)}];
  if (!ON_CONSOLE) return list;
  const m2 = [0, 1].filter(i => FileSystem.exists(`/mnt/ext${i}`) && usage(`/mnt/ext${i}`));
  for (const i of m2) {
    list.push({key: `ext${i}`, label: m2.length > 1 ? `M.2 drive ${i + 1}` : 'M.2 drive', base: `/mnt/ext${i}/ghostvr`, ...usage(`/mnt/ext${i}`)});
  }
  return list;
}

/** The drive picked in Settings, when it is still there. */
export const preferredDrive = list => list.find(drive => drive.key === prefs.installTo) || list[0];

export function chooseDrive(drive) {
  setPref('installTo', drive.key);
}
