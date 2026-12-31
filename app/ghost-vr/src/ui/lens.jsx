// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Library's Lens view: the game in focus stands in the coated lens, large, and the others lie along a curve under it
// that moves as the focus does. Only the boxes near the lens are there; they glide, nothing is scaled, so a move costs
// little to draw.
import {memo, useCallback, useEffect, useRef, useState} from 'react';
import {View, Text, Image, FocusScope, motion} from '@ps5-react/core';
import {COLOR, px, unit} from './kit.jsx';
import {Badges} from './badges.jsx';
import {FocusLight} from '../../ui.jsx';
import {focusKey} from './focus.jsx';
import {view} from './look.js';
import {useLoft} from './loft.js';
import {coverOf, wideOf} from '../art.js';
import {paletteFor, typeOf} from '../theme.js';
import {isInstalled} from '../data/console.js';
import {prefs} from '../data/state.js';
import {factsOf} from '../screens/home.jsx';

const W = 112, H = 168, STEP = 130, NEAR = 7, LENS = 300, HINTS_H = 46;
const CHUNK = 60;   // boxes laid out from one origin: positions stay small however long the list is
const GLIDE = {type: 'tween', duration: 0.18, ease: 'easeOut'};
const curve = (far, room) => Math.min(room, 5.2 * far * far);   // room: what is left above the line of hints

const Box = memo(function Box({game, index, at, left, prefix, onFocus, onOpen, dormant, up, room}) {
  const [broken, setBroken] = useState(false);
  const cover = coverOf(game), type = typeOf(game), focused = index === at;
  const height = cover?.square ? W : cover?.aspect >= 1 ? Math.round(W / cover.aspect) : H;
  return (
    <motion.View focusKey={`${prefix}:${game.k}`} nextFocusUp={up} onPress={() => onOpen(game)} onFocus={() => onFocus(game, index)}
      initial={false} animate={{y: unit(curve(Math.abs(index - at), room) - (focused ? 14 : 0))}} transition={prefs.motion ? GLIDE : {duration: 0}}
      className="absolute justify-end" style={{left: px(left), top: 0, width: px(W), height: px(H)}}>
      <View className="rounded-xl overflow-hidden" style={{width: px(W), height: px(height), backgroundColor: COLOR.raised}}>
        {cover && !broken ? dormant ? null : <Image source={{uri: cover.uri}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(W), height: px(height), borderRadius: px(11)}} />
          : <View className="flex-1 items-center justify-center px-[8px]"><Text numberOfLines={4} className="font-heavy text-[14px] leading-[17px] text-snow text-center">{game.n}</Text></View>}
        {focused ? <><View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: type.color}} /><FocusLight color="#ffffffd0" radius={px(11)} width={3} /></> : null}
      </View>
    </motion.View>
  );
});

export const LensView = memo(function LensView({items, prefix, start, top, up, dormant, onFocusItem, onOpen, grid}) {
  const loft = useLoft();
  const [at, setAt] = useState(() => Math.max(0, items.findIndex(game => game.k === start)));
  const index = Math.min(at, items.length - 1), game = items[index];
  const [failed, setFailed] = useState(null);   // a wide picture that didn't load: the cover stands in the lens then
  const now = useRef({});
  now.current = {items, index};
  const jump = useCallback(to => {
    const next = Math.max(0, Math.min(now.current.items.length - 1, to));
    if (next === now.current.index) return false;
    setAt(next);
    setTimeout(() => focusKey(`${prefix}:${now.current.items[next].k}`), 0);
    return true;
  }, [prefix]);
  if (grid) grid.current = {focus: () => focusKey(`${prefix}:${now.current.items[now.current.index]?.k}`), go: jump};
  const focus = useCallback((one, i) => { setAt(i); onFocusItem(one, i); }, [onFocusItem]);
  useEffect(() => { if (at !== index) setAt(index); }, [at, index]);
  const chunk = Math.floor(index / CHUNK) * CHUNK, middle = (view.w - W) / 2;
  const height = view.h - top, lensY = top + 6, arcY = Math.min(view.h - H - 34, lensY + LENS + 66);
  const room = Math.max(0, Math.min(150, view.h - HINTS_H - H - arcY));
  const wide = wideOf(game), {color} = typeOf(game), ring = paletteFor(game, null), art = (wide !== failed && wide) || coverOf(game)?.uri;
  const colors = ring.map((one, i) => ({color: one, offset: i / (ring.length - 1)}));
  return (
    <FocusScope focusKey={`${prefix}-grid`} onAction={loft ? undefined : action => (action === 'l2' ? jump(index - 6) : action === 'r2' ? jump(index + 6) : false)}>
      <View className="absolute left-0 right-0 overflow-hidden" style={{top: px(top), height: px(height)}} pointerEvents="none">
        <View className="absolute flex-row items-center gap-[40px]" style={{left: px(loft ? 56 : view.w / 2 - 470), top: px(6), width: px(loft ? view.w - 112 : 940), height: px(LENS)}}>
          <View className="rounded-full overflow-hidden items-center justify-center" style={{width: px(LENS), height: px(LENS), backgroundColor: `${COLOR.panel}`, borderGradient: {type: 'conic', width: 6, stops: colors}}}>
            {art && !dormant ? <Image key={art} source={{uri: art}} resizeMode="cover" onError={() => setFailed(art)} style={{position: 'absolute', left: px(8), top: px(8), width: px(LENS - 16), height: px(LENS - 16), borderRadius: px(LENS / 2 - 8)}} /> : null}
            <View className="absolute rounded-full" style={{left: px(8), top: px(8), width: px(LENS - 16), height: px(LENS - 16), backgroundGradient: {type: 'linear', angle: 200, stops: [{color: '#ffffff3d'}, {color: '#ffffff00', offset: 0.35}, {color: `${color}00`, offset: 0.6}, {color: `${color}59`}]}}} />
          </View>
          {loft ? <View className="flex-1" /> : null}
          <View className={loft ? 'w-[435px] p-[22px] rounded-[20px] bg-panel/95 gap-[10px]' : 'flex-1 gap-[10px]'}>
            <Badges game={game} here={isInstalled(game)} />
            <Text numberOfLines={3} className="font-heavy text-[38px] leading-[43px] text-snow">{game.n}</Text>
            <Text numberOfLines={2} className="font-mid text-[15px] leading-[21px] text-soft">{factsOf(game)}</Text>
            <Text className="font-semi text-[13px] text-muted">{`${index + 1} of ${items.length}`}</Text>
          </View>
        </View>
      </View>
      <View className="absolute left-0 right-0" style={{top: px(arcY), height: px(H + 40)}}>
        <motion.View key={chunk} className="absolute top-0" initial={false} animate={{x: unit(middle - (index - chunk) * STEP)}} transition={prefs.motion ? GLIDE : {duration: 0}} style={{left: 0, width: px(10), height: px(H)}}>
          {items.slice(Math.max(0, index - NEAR), index + NEAR + 1).map((one, i) => {
            const here = Math.max(0, index - NEAR) + i;
            return <Box key={one.k} game={one} index={here} at={index} left={(here - chunk) * STEP} prefix={prefix} onFocus={focus} onOpen={onOpen} dormant={dormant} up={up} room={room} />;
          })}
        </motion.View>
      </View>
    </FocusScope>
  );
});
