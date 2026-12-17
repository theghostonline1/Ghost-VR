// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A QR code on the screen, to open on a phone: Steam's sign-in and a mod maker's own pages.
import {memo, useMemo} from 'react';
import {View} from '@ps5-react/core';

const QR_BOX = 228;   // render px of the code inside its white square, whose margin is its quiet zone

/** The code as one row of runs per line: far fewer views than one per module. */
export const QrCode = memo(function QrCode({size, modules, box = QR_BOX}) {
  const cell = Math.floor(box / size);
  const rows = useMemo(() => {
    const lines = [];
    for (let y = 0; y < size; y++) {
      const runs = [];
      let start = 0;
      for (let x = 1; x <= size; x++) {
        if (x === size || modules[y * size + x] !== modules[y * size + start]) {
          runs.push({dark: modules[y * size + start] === '1', cells: x - start});
          start = x;
        }
      }
      lines.push(runs);
    }
    return lines;
  }, [size, modules]);
  return (
    <View>
      {rows.map((runs, y) => (
        <View key={y} className="flex-row" style={{height: cell}}>
          {runs.map((run, x) => <View key={x} style={{width: run.cells * cell, height: cell, backgroundColor: run.dark ? '#000000' : '#ffffff'}} />)}
        </View>
      ))}
    </View>
  );
});
