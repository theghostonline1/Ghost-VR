// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game as a box on a shelf, all art until it has focus. Steam's portrait capsule fills the box; a
// PS4 icon is square and a Viveport or Steam header picture is wide, so they float whole in the
// middle of the slot with nothing around them, and on focus a clear glass panel fills the slot with
// the band above the picture and the name below it. Focus
// lifts the box, rings it in its VR type's colour, runs the light around it, and brings in the band
// across the top (the type, the way PS VR boxes carried their blue band and PS5 boxes their white
// one, with whether it works) and the name along the bottom. A PS5 game's portrait art fills the box
// like a Steam capsule. A game with no art gets its type colour and its name. A box on a screen that
// is hidden lets its picture go (the engine holds 256 at once, and the library has 11,000 games).
import {memo, useCallback, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, motion, transitions} from '@ps5-react/core';
import {coverOf} from '../art.js';
import {bandOf, inkOf, inkOn, typeOf} from '../theme.js';
import {statusOf} from '../catalog/index.js';
import {FocusLight} from '../../ui.jsx';
import {Icon, COLOR, px} from './kit.jsx';
import {EacMark, GlassIcon, Logo, TYPE_LOGO} from './badges.jsx';
import {eacOnCard} from '../data/console.js';
import {isFavourite, subscribe} from '../data/state.js';

export const CARD_W = 150, CARD_H = 225;
const BAND_H = 22;
const RADIUS = 12;

const MARK = {works: 'check', fails: 'close', parked: 'warning'};

function Placeholder({game, width, height, color}) {
  return (
    <View className="absolute items-center justify-center px-[12px]"
      style={{left: 0, top: 0, width: px(width), height: px(height),
        backgroundGradient: {type: 'linear', angle: 160, stops: [{color: `${color}66`}, {color: '#0e1428ff'}]}}}>
      <Text numberOfLines={4} className="font-heavy text-[17px] leading-[21px] text-snow text-center">{game.n}</Text>
    </View>
  );
}

export const GameCard = memo(function GameCard({game, width = CARD_W, height = CARD_H, focusKey, autoFocus,
  onFocus, onPress, installed, dormant, nextFocusUp}) {
  const [focused, setFocused] = useState(false);
  const [broken, setBroken] = useState(null);   // the picture that failed for good
  const [retry, setRetry] = useState(0);
  const type = typeOf(game);
  const ink = inkOf(type);
  const art = coverOf(game);
  const cover = art && broken !== art.uri ? art : null;
  // A square or wide picture floats at the box's width; `gap` is the room above and below it.
  const aspect = cover?.square ? 1 : cover?.aspect || 0;
  const float = aspect >= 1;
  const gap = float ? (height - width / aspect) / 2 : 0;
  const failed = useCallback(event => {
    // A full image table is no fault of the picture: try again once others have gone.
    if (String(event?.nativeEvent?.error).includes('registry is full')) setTimeout(() => setRetry(n => n + 1), 800);
    else setBroken(art?.uri);
  }, [art?.uri]);
  const mark = MARK[statusOf(game)];
  const favourite = useSyncExternalStore(subscribe, () => isFavourite(game.k));
  const box = {position: 'absolute', left: 0, top: 0, width: px(width), height: px(height)};
  return (
    <motion.View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress} nextFocusUp={nextFocusUp}
      onFocus={() => { setFocused(true); onFocus?.(game); }} onBlur={() => setFocused(false)}
      whileFocus={{y: -8}} transition={transitions.focus}
      className={float ? 'rounded-xl overflow-hidden' : 'rounded-xl bg-gradient-to-br from-lifted to-panel overflow-hidden'}
      style={{width: px(width), height: px(height)}}>
      {float && focused ? (
        <View className="absolute inset-0 rounded-xl bg-gradient-to-b from-white/10 via-white/5 to-white/10" />
      ) : null}
      {!cover ? <Placeholder game={game} width={width} height={height} color={type.color} />
        : dormant ? null
          : float ? (
            <Image key={retry} source={{uri: cover.uri}} resizeMode="cover" onError={failed}
              style={{position: 'absolute', left: 0, top: px(gap), width: px(width), height: px(height - 2 * gap),
                borderRadius: px(RADIUS)}} />
          ) : (
            <Image key={retry} source={{uri: cover.uri}} resizeMode="cover" onError={failed}
              style={{...box, backgroundColor: '#18213c', borderRadius: px(RADIUS)}} />
          )}
      {installed ? (
        <View className="absolute right-[7px]" style={{top: px(float ? gap + 7 : focused ? BAND_H + 7 : 7)}}>
          <GlassIcon icon="ps5" size="sm" />
        </View>
      ) : null}
      {favourite ? (
        <View className="absolute" style={{right: px(installed ? 38 : 7), top: px(float ? gap + 7 : focused ? BAND_H + 7 : 7)}}>
          <GlassIcon icon="star" color={COLOR.gold} size="sm" />
        </View>
      ) : null}
      {eacOnCard(game) ? (
        <View className="absolute left-[7px]" style={{top: px(float ? gap + 7 : focused ? BAND_H + 7 : 7)}}>
          <EacMark />
        </View>
      ) : null}
      {focused ? (
        <>
          {cover && float ? (
            <View className="absolute left-0 right-0 bottom-0 px-[9px] justify-center" style={{height: px(gap)}}>
              <Text numberOfLines={2} className="font-semi text-[12px] leading-[15px] text-snow">{game.n}</Text>
            </View>
          ) : cover ? (
            <View className="absolute left-0 right-0 bottom-0 h-[76px] px-[9px] pb-[9px] justify-end rounded-xl bg-gradient-to-t from-ink via-ink/80 to-transparent">
              <Text numberOfLines={2} className="font-semi text-[13px] leading-[16px] text-snow">{game.n}</Text>
            </View>
          ) : null}
          <View className="absolute left-0 right-0 top-0 flex-row items-center px-[8px] gap-[6px]"
            style={{height: px(BAND_H)}}>
            {/* Round at the top like the card, square where the picture starts: a radius here is for all four corners. */}
            <View className="absolute inset-0 rounded-xl" style={{backgroundColor: type.color}} />
            <View className="absolute left-0 right-0 bottom-0" style={{height: px(BAND_H / 2), backgroundColor: type.color}} />
            {TYPE_LOGO[game.t] ? <View className="flex-1"><Logo name={TYPE_LOGO[game.t]} height={px(9)} color={ink} /></View>
              : <Text numberOfLines={1} style={{color: ink}} className={bandOf(game).length > 8 ? 'flex-1 font-heavy text-[10px] tracking-[0.5px]'
                : 'flex-1 font-heavy text-[10px] tracking-[1.5px]'}>{bandOf(game)}</Text>}
            {mark ? <Icon name={mark} size={13} color={ink} /> : null}
          </View>
          <View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: type.color}} />
          <FocusLight color="#ffffffd0" radius={px(RADIUS)} width={3} />
        </>
      ) : null}
    </motion.View>
  );
});

/** The last box on a shelf: opens the whole list in the Library. */
export const MoreCard = memo(function MoreCard({count, noun = 'games', color, focusKey, onPress, width = CARD_W, height = CARD_H}) {
  const [focused, setFocused] = useState(false);
  return (
    <motion.View focusKey={focusKey} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      whileFocus={{y: -8}} transition={transitions.focus}
      className="rounded-xl items-center justify-center gap-[10px] border-2"
      style={{width: px(width), height: px(height), borderColor: focused ? color : '#2c3a60', backgroundColor: `${color}1a`}}>
      <View className="w-[48px] h-[48px] rounded-full items-center justify-center" style={{backgroundColor: color}}>
        <Icon name="chevron" size={24} color={inkOn(color)} />
      </View>
      <Text className="font-heavy text-[15px] text-snow">See all</Text>
      <Text className="font-semi text-[13px] text-muted">{`${count} ${noun}`}</Text>
    </motion.View>
  );
});
