// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Screenshots, one at a time over the whole screen. Left and Right, or L1 and R1, go through them.
import {memo, useCallback, useEffect, useState} from 'react';
import {View, Text, Image, FocusScope} from '@ps5-react/core';
import {COLOR, CONTENT_X, Spinner, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {HintBar} from '../../ui.jsx';
import {cue, sound} from '../../sounds.js';
import {WIDTH, HEIGHT} from '../ui/resolution.js';

const FULL = {position: 'absolute', left: 0, top: 0, width: WIDTH, height: HEIGHT};

export const ShotsScreen = memo(function ShotsScreen({params, covered}) {
  const {title, shots, at = 0} = params;
  const nav = useNav();
  const [index, setIndex] = useState(at);
  const [ready, setReady] = useState(-1);   // the picture that is in, by number
  const go = useCallback((by, quiet) => {
    const next = index + by;
    if (next < 0 || next >= shots.length) { if (quiet) cue('error'); else sound('error'); return; }
    if (quiet) cue('page'); else sound('page');
    setIndex(next);
  }, [index, shots.length]);
  const close = useCallback(() => { nav.pop(); return true; }, [nav]);
  const wall = by => () => { go(by, true); focusKey('shots-view'); };
  // The ones beside it are fetched behind the one in view, so going on doesn't wait.
  useEffect(() => { for (const shot of [shots[index + 1], shots[index - 1]]) if (shot) Image.prefetch(shot.full, {width: WIDTH, height: HEIGHT, resizeMode: 'contain'}).catch(() => { /* asked for again when it's shown */ }); }, [index, shots]);
  return (
    <FocusScope autoFocus trap focusKey="shots" inert={covered} onBack={close}
      onAction={action => { if (action !== 'l1' && action !== 'r1') return false; go(action === 'r1' ? 1 : -1); return true; }}>
      <View className="absolute inset-0 bg-black">
        {shots[index] ? <Image source={{uri: shots[index].thumb}} resizeMode="contain" style={{...FULL, opacity: 0.5}} /> : null}
        {shots[index] ? <Image key={index} source={{uri: shots[index].full}} resizeMode="contain" onLoad={() => setReady(index)} style={FULL} /> : null}
        {ready === index ? null : <View className="absolute" style={{left: px(CONTENT_X), bottom: px(30)}}><Spinner size={26} /></View>}
        <View focusKey="shots<" focusable className="absolute left-0 top-0 bottom-0 w-[2px]" onFocus={wall(-1)} />
        <View focusKey="shots-view" focusable autoFocus onPress={() => go(1)} nextFocusLeft="shots<" nextFocusRight="shots>" className="absolute left-[4px] right-[4px] top-0 bottom-0" />
        <View focusKey="shots>" focusable className="absolute right-0 top-0 bottom-0 w-[2px]" onFocus={wall(1)} />
        <View className="absolute left-0 right-0 bottom-0 h-[110px] bg-gradient-to-t from-black/80 to-transparent" pointerEvents="none" />
        <View className="absolute flex-row items-center gap-[12px]" style={{left: px(CONTENT_X + 44), bottom: px(30)}} pointerEvents="none">
          <Text className="font-heavy text-[18px] text-white">{title}</Text>
          <Text className="font-semi text-[15px]" style={{color: COLOR.soft}}>{`${index + 1} of ${shots.length}`}</Text>
        </View>
        <HintBar items={[['shoulders', 'Previous and next'], ['circle', 'Back']]} />
      </View>
    </FocusScope>
  );
});
