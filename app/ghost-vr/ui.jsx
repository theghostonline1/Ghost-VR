// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR's shared pieces, from Ghost Play: controller hints, the focus light
// and the page motion. The screens' other building blocks are in src/ui/kit.jsx.
import {useEffect} from 'react';
import {View, Text, Image, Animated, Easing, useAnimatedValue, transitions} from '@ps5-react/core';
import btnCross from './assets/btn-cross.png';
import btnCircle from './assets/btn-circle.png';
import btnTriangle from './assets/btn-triangle.png';
import btnSquare from './assets/btn-square.png';
import {fromHD} from './src/ui/resolution.js';
import {BUTTON} from './art.js';
import {BETA} from './src/version.js';
import {px} from './src/ui/look.js';
import {useLoft} from './src/ui/loft.js';

export const rise = {
  hidden: {opacity: 0, y: 12},
  shown: {opacity: 1, y: 0, transition: transitions.panel},
  gone: {opacity: 0, transition: transitions.exit},
};

/** "Beta" in small glass lettering, beside the wordmark while the app is a beta. */
export function BetaTag() {
  if (!BETA) return null;
  return (
    <View className="h-[22px] px-[9px] rounded-md bg-white/10 justify-center">
      <Text className="font-heavy text-[11px] text-snow tracking-[2px]">BETA</Text>
    </View>
  );
}

const shoulder = 'h-[20px] px-[5px] rounded-md bg-white/20 justify-center';
const one = text => <View className={shoulder}><Text className="font-semi text-[11px] text-soft">{text}</Text></View>;
const pair = (a, b) => (
  <View className="flex-row gap-1">{one(a)}{one(b)}</View>
);
const face = source => <Image source={source} style={{width: Math.min(fromHD(BUTTON), px(21)), height: Math.min(fromHD(BUTTON), px(21))}} />;
// made when drawn: the interface's size can change
const GLYPHS = {
  cross: () => face(btnCross), circle: () => face(btnCircle), triangle: () => face(btnTriangle), square: () => face(btnSquare),
  shoulders: () => pair('L1', 'R1'), triggers: () => pair('L2', 'R2'), l2: () => one('L2'), r2: () => one('R2'),
  options: () => one('OPTIONS'), r3: () => one('R3'),
};

// A button's glyph small enough to sit on a key of an on-screen keyboard, so the key says which button does
// the same (Discord suggestion 12-12: Triangle on the delete key instead of in the hints).
const KEY_GLYPH = fromHD(26);   // render px, as BUTTON
const keyPill = 'h-[20px] px-[6px] rounded-md bg-white/15 justify-center';
const KEY_GLYPHS = {
  triangle: btnTriangle, square: btnSquare, cross: btnCross, circle: btnCircle,
};
/** `color`: its own, on a pale key. */
export function KeyGlyph({name, color}) {
  if (KEY_GLYPHS[name]) return <Image source={KEY_GLYPHS[name]} style={color ? {width: KEY_GLYPH, height: KEY_GLYPH, tintColor: color} : {width: KEY_GLYPH, height: KEY_GLYPH}} />;
  return <View className={keyPill} style={color ? {backgroundColor: `${color}24`} : undefined}><Text className="font-semi text-[11px] text-soft" style={color ? {color} : undefined}>{name.toUpperCase()}</Text></View>;
}

/** items: [glyph, label] pairs, glyph one of cross, circle, triangle, square, shoulders, triggers, l2, r2, options, r3. */
export function Hints({items}) {
  return (
    <View className="flex-row items-center gap-[18px]">
      {items.map(([name, label]) => (
        <View key={name} className="flex-row items-center gap-2">
          {GLYPHS[name]()}
          <Text className="font-mid text-[14px] text-soft">{label}</Text>
        </View>
      ))}
    </View>
  );
}

/** What the buttons do on this screen right now, in the bottom right corner over a soft fade. */
export function HintBar({items}) {
  if (useLoft()) return (
    <View pointerEvents="none" className="absolute right-[48px] bottom-[10px] rounded-xl bg-ink/95 px-[12px] py-[6px]">
      <Hints items={items} />
    </View>
  );
  return (
    <>
      <View pointerEvents="none" className="absolute left-0 right-0 bottom-0 h-[84px] bg-gradient-to-t from-ink via-ink/75 to-transparent" />
      <View pointerEvents="none" className="absolute right-[48px] bottom-[14px]"><Hints items={items} /></View>
    </>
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
