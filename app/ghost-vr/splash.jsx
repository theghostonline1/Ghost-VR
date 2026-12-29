// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Splash: the night behind the lens is on screen from the first frame (sce_sys/pic1.png is that frame). The lens
// lights up, its colours run round the ring, the headset settles in front of it, one light crosses the shell and
// the name rises. Under two seconds; any button skips.
import {useEffect, useRef} from 'react';
import {View, Text, Image, Animated, Easing, useAnimatedValue, motion, useController} from '@ps5-react/core';
import night from './assets/bg-night.png';
import coat from './assets/bg-coat.png';
import halo from './assets/splash-halo.png';
import ring from './assets/splash-ring.png';
import visor from './assets/splash-visor.png';
import flare from './assets/splash-flare.png';
import word from './assets/splash-word.png';
import {fromHD} from './src/ui/resolution.js';
import {SPLASH} from './art.js';

export const SPLASH_MS = 2000;
const SKIP_AFTER_MS = 150;  // ignore a button still held from launching the title

const {left, top, size, halo: H, word: W} = SPLASH;
const GROOVE = Math.round(size * 0.318) * 2;   // the lit line on the ring's inner edge
const box = (x, y, width, height = width) => ({position: 'absolute', left: fromHD(x), top: fromHD(y), width: fromHD(width), height: fromHD(height)});
const fill = box(0, 0, size);

const ease = (duration, delay) => ({type: 'tween', duration, ease: 'easeOut', delay});
// Leaving, the logo fades where it is: never fade or move the full-screen picture behind it.
const group = {shown: {opacity: 1}, gone: {opacity: 0, transition: {type: 'tween', duration: 0.18, ease: 'easeIn'}}};
const still = {shown: {opacity: 1}, gone: {opacity: 1, transition: {duration: 0.18}}};

// One turn of light round the lens: bright at its head, gone half way round.
const RUN = {type: 'conic', width: fromHD(7), stops: [{color: '#ffffff00', offset: 0}, {color: '#46d4ff00', offset: 0.45},
  {color: '#8e5cffb0', offset: 0.7}, {color: '#fa4aa8e0', offset: 0.88}, {color: '#ffffffff', offset: 0.99}, {color: '#ffffff00', offset: 1}]};

/** The picture behind everything, as the app's backdrop draws it with no game in focus. */
export function Ground() {
  return (
    <View className="absolute inset-0 bg-ink">
      <Image source={night} style={box(0, 0, 1920, 1080)} />
      <Image source={coat} style={box(0, 0, 1920, 1080)} />
    </View>
  );
}

function Runner() {
  const angle = useAnimatedValue(-60);
  useEffect(() => {
    Animated.timing(angle, {toValue: 420, duration: SPLASH_MS - 200, easing: Easing.cubicOut}).start();
  }, []); // eslint-disable-line react-hooks/exhaustive-deps
  return <Animated.View style={{...box((size - GROOVE) / 2, (size - GROOVE) / 2, GROOVE), borderRadius: fromHD(GROOVE / 2),
    borderGradient: RUN, borderGradientAngle: angle}} />;
}

export function Splash({onDone}) {
  const shown = useRef(Date.now());
  useEffect(() => {
    const id = setTimeout(onDone, SPLASH_MS);
    return () => clearTimeout(id);
  }, [onDone]);
  useController(() => {
    if (Date.now() - shown.current > SKIP_AFTER_MS) onDone();
  });

  return (
    <motion.View className="absolute inset-0" variants={still} initial="shown" animate="shown" exit="gone">
      <motion.View variants={group} style={box(0, 0, 1920, 1080)}>
        <motion.View style={box(left + (size - H) / 2, top + (size - H) / 2, H)} initial={{opacity: 0}} animate={{opacity: 1}} transition={ease(0.5, 0.1)}>
          <Image source={halo} style={box(0, 0, H)} />
        </motion.View>
        <View style={box(left, top, size)}>
          <motion.View style={fill} initial={{opacity: 0}} animate={{opacity: 1}} transition={ease(0.35, 0.05)}>
            <Image source={ring} style={fill} />
            <Runner />
          </motion.View>
          <motion.View style={fill} initial={{opacity: 0, y: 34}} animate={{opacity: 1, y: 0}}
            transition={{...ease(0.5, 0.3), opacity: ease(0.16, 0.3)}}>
            <Image source={visor} style={fill} />
          </motion.View>
          <motion.View style={fill} initial={{opacity: 0}} animate={{opacity: 0.8}}
            transition={{type: 'tween', duration: 0.26, ease: 'easeInOut', delay: 0.85, repeat: 1, repeatType: 'reverse'}}>
            <Image source={flare} style={fill} />
          </motion.View>
        </View>
        <motion.View style={box((1920 - W[0]) / 2, top + size + 44, W[0], W[1])} initial={{opacity: 0, y: 12}} animate={{opacity: 1, y: 0}}
          transition={ease(0.4, 0.6)}>
          <Image source={word} style={box(0, 0, W[0], W[1])} />
        </motion.View>
        <motion.View className="absolute bottom-[40px] left-0 right-0 items-center" initial={{opacity: 0}} animate={{opacity: 0.75}} transition={ease(0.4, 0.95)}>
          <Text className="font-semi text-[12px] text-soft tracking-[4px]">THEGHOSTONLINE</Text>
        </motion.View>
      </motion.View>
    </motion.View>
  );
}
