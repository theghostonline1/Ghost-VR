// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's own engine draws, from its page (data/graphics.js): the settings its engine has. A UEVR game has one more
// choice, what the rest of its graphics are: its highest (Ghost VR's default) or what the player sets in the game.
import {useState} from 'react';
import {VrPanel} from './vrpanel.jsx';
import {engineOf, graphicsWay, graphicsWithout, syncGraphics} from '../data/graphics.js';
import {ownGraphics, setOwnGraphics, windowsDir} from '../data/tiles.js';

const NEXT = 'Counts from the next start.';

export function GraphicsPanel({info, place, color, onClose}) {
  const way = graphicsWay(info), engine = way ? 'unreal' : engineOf(info.id);
  const [own, setOwn] = useState(() => way === 'uevr' && ownGraphics(info.tile));
  return (
    <VrPanel kind="graphics" place={place} color={color} onClose={onClose} without={graphicsWithout(engine)}
      lead={way ? (way === 'ini' && !windowsDir(info.tile, 'local') ? 'Start the game once, then set them.' : NEXT)
        : engine ? null : 'Start the game once to see which of these it has.'}
      onSaved={way ? () => syncGraphics(info.tile) : null}
      extra={way === 'uevr' ? {label: 'The rest', value: own ? 'set in the game' : 'highest', set: own, hint: NEXT,
        onStep: () => setOwn(setOwnGraphics(info.tile, !own))} : null} />
  );
}
