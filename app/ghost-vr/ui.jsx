// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's shared pieces, from Ghost Play: the mark and wordmark, controller hints, the focus light
// and the page motion. The screens' other building blocks are in src/ui/kit.jsx.
import {useEffect} from 'react';
import {View, Text, Image, Animated, Easing, useAnimatedValue, transitions} from '@ps5-react/core';
import markSmall from './assets/mark-small.png';
import btnCross from './assets/btn-cross.png';
import btnCircle from './assets/btn-circle.png';
import btnTriangle from './assets/btn-triangle.png';
import btnSquare from './assets/btn-square.png';
import {BUTTON, SMALL_MARK} from './art.js';
import {BETA} from './src/version.js';

export const rise = {
  hidden: {opacity: 0, y: 12},
  shown: {opacity: 1, y: 0, transition: transitions.panel},
  gone: {opacity: 0, transition: transitions.exit},
};

export function Mark() {
  return <Image source={markSmall} style={{width: SMALL_MARK, height: SMALL_MARK}} />;
}

/** "Beta" in small glass lettering, beside the wordmark while the app is a beta. */
export function BetaTag({big}) {
  if (!BETA) return null;
  return (
    <View className={big ? 'h-[28px] px-[12px] rounded-full bg-white/10 border border-white/25 justify-center'
      : 'h-[22px] px-[9px] rounded-full bg-white/10 border border-white/25 justify-center'}>
      <Text className={big ? 'font-heavy text-[13px] text-snow tracking-[2.5px]' : 'font-heavy text-[11px] text-snow tracking-[2px]'}>BETA</Text>
    </View>
  );
}

export function Wordmark({big}) {
  return big
    ? <View className="flex-row items-center gap-[14px]"><Text className="font-heavy text-[44px] text-snow tracking-[-0.5px]">Ghost VR</Text><BetaTag big /></View>
    : <View className="flex-row items-center gap-[10px]"><Text className="font-heavy text-[20px] text-snow">Ghost VR</Text><BetaTag /></View>;
}

const shoulder = 'h-[22px] px-[5px] rounded-md border-2 border-soft justify-center';
const pair = (a, b) => (
  <View className="flex-row gap-1">
    <View className={shoulder}><Text className="font-semi text-[11px] text-soft">{a}</Text></View>
    <View className={shoulder}><Text className="font-semi text-[11px] text-soft">{b}</Text></View>
  </View>
);
const GLYPHS = {
  cross: <Image source={btnCross} style={{width: BUTTON, height: BUTTON}} />,
  circle: <Image source={btnCircle} style={{width: BUTTON, height: BUTTON}} />,
  triangle: <Image source={btnTriangle} style={{width: BUTTON, height: BUTTON}} />,
  square: <Image source={btnSquare} style={{width: BUTTON, height: BUTTON}} />,
  shoulders: pair('L1', 'R1'),
  r2: <View className={shoulder}><Text className="font-semi text-[11px] text-soft">R2</Text></View>,
  options: <View className={shoulder}><Text className="font-semi text-[11px] text-soft">OPTIONS</Text></View>,
  r3: <View className={shoulder}><Text className="font-semi text-[11px] text-soft">R3</Text></View>,
};

// A button's glyph small enough to sit on a key of an on-screen keyboard, so the key says which button does
// the same (Discord suggestion 12-12: Triangle on the delete key instead of in the hints).
const KEY_GLYPH = 26;   // render px, as BUTTON
const keyPill = 'h-[18px] px-[4px] rounded-[5px] border-[1.5px] border-soft justify-center';
const KEY_GLYPHS = {
  triangle: btnTriangle, square: btnSquare, cross: btnCross, circle: btnCircle,
};
export function KeyGlyph({name}) {
  if (KEY_GLYPHS[name]) return <Image source={KEY_GLYPHS[name]} style={{width: KEY_GLYPH, height: KEY_GLYPH}} />;
  return <View className={keyPill}><Text className="font-semi text-[10px] text-soft">{name.toUpperCase()}</Text></View>;
}

/** items: [glyph, label] pairs, glyph one of cross, circle, triangle, square, shoulders, r2, options, r3. */
export function Hints({items}) {
  return (
    <View className="flex-row items-center gap-7">
      {items.map(([name, label]) => (
        <View key={name} className="flex-row items-center gap-2">
          {GLYPHS[name]}
          <Text className="font-inter text-[14px] text-soft">{label}</Text>
        </View>
      ))}
    </View>
  );
}

// The PS5-style light running around a focused element's border. Mount it only on the focused
// element, so one light runs at a time; radius is in render px.
export function FocusLight({color, radius, width = 4}) {
  const phase = useAnimatedValue(0);
  useEffect(() => {
    const run = Animated.loop(Animated.timing(phase, {toValue: 1, duration: 2400, easing: Easing.linear}));
    run.start();
    return () => run.stop();
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <Animated.View pointerEvents="none" style={{position: 'absolute', left: 0, top: 0, right: 0, bottom: 0,
      borderRadius: radius, borderSweepColor: color, borderSweepWidth: width, borderSweepLength: 0.35,
      borderSweepPhase: phase}} />
  );
}
