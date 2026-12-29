// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Surprise me (R3, or its button on Home): a game picked at random, out of the ones on this console, the ones players
// say work, or all of them. R3 or Square picks another; the covers along the bottom are more picks of the same kind.
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, Image, FocusScope, motion, transitions} from '@ps5-react/core';
import {Button, COLOR, CONTENT_X, Segmented, Shade, px, unit} from '../ui/kit.jsx';
import {Badges} from '../ui/badges.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {GameCard} from '../ui/card.jsx';
import {playGame} from '../ui/play.js';
import {useLoft, SURPRISE_HEADER, surpriseShelf} from '../ui/loft.js';
import {view} from '../ui/look.js';
import {HintBar} from '../../ui.jsx';
import {cue, sound} from '../../sounds.js';
import {appEvents} from '../app/events.js';
import {coverOf} from '../art.js';
import {allGames, worksList} from '../catalog/index.js';
import {installedGames, installedVersion, isInstalled} from '../data/console.js';
import {typeOf} from '../theme.js';
import {factsOf} from './home.jsx';

const STRIP_W = 88, STRIP_H = 132;
const FROM = {here: ['On this PS5', installedGames], works: ['Tested', () => worksList()], all: ['Any game', () => allGames('popular').slice(0, 3000)]};
const other = (list, not) => {
  const rest = list.length > 1 ? list.filter(game => game !== not) : list;
  return rest[Math.floor(Math.random() * rest.length)] || null;
};

/** `count` different games of a list at random, without the one shown. */
function some(list, not, count) {
  const out = new Set();
  for (let i = 0; i < count * 6 && out.size < Math.min(count, list.length - 1); i++) { const game = list[Math.floor(Math.random() * list.length)]; if (game !== not) out.add(game); }
  return [...out];
}

export const surprise = nav => { if (!appEvents.emit('surprise')) { cue('surprise'); nav.push('surprise'); } };

export const SurpriseScreen = memo(function SurpriseScreen({hide, covered}) {
  const nav = useNav();
  const loft = useLoft();
  const choices = useMemo(() => Object.entries(FROM).filter(([, [, list]]) => list().length).map(([value, [label]]) => ({value, label})), []);
  const [from, setFrom] = useState(choices[0]?.value || 'all');
  const [game, setGame] = useState(() => other(FROM[choices[0]?.value || 'all'][1]()));
  const [turn, setTurn] = useState(0);
  const [more, setMore] = useState(() => some(FROM[from][1](), game, 14));
  const change = useCallback((list, not) => { const next = other(list, not); setGame(next); setMore(some(list, next, 14)); setTurn(n => n + 1); }, []);
  const again = useCallback(() => { sound('surprise'); change(FROM[from][1](), game); }, [from, game, change]);
  const take = useCallback(one => { setGame(one); setTurn(n => n + 1); setMore(now => now.map(was => (was === one ? game : was))); setTimeout(() => focusKey('surprise-go'), 0); }, [game]);
  const pick = useCallback(value => { if (value === from) return; setFrom(value); change(FROM[value][1]()); }, [from, change]);
  useEffect(() => { if (game && !hide) lightFor(game, {bright: true}); }, [game, hide]);
  useEffect(() => (covered ? undefined : appEvents.on('surprise', again)), [covered, again]);
  if (!game) return null;
  const cover = coverOf(game), {color} = typeOf(game), here = installedVersion(game);
  const bodyH = surpriseShelf() - SURPRISE_HEADER;
  const width = loft ? Math.min(290, Math.floor((bodyH - 28) / 1.5)) : 260;
  const stripW = loft ? 104 : STRIP_W, stripH = loft ? 156 : STRIP_H;
  const infoW = loft ? Math.min(690, view.w - width - 190) : 640;
  const height = cover?.square ? width : cover?.aspect >= 1 ? Math.round(width / cover.aspect) : Math.round(width * 1.5);
  const y = loft ? SURPRISE_HEADER : (view.h - 470 - STRIP_H) / 2 + 24, across = Math.floor((view.w - 2 * CONTENT_X + 12) / (stripW + 12));
  return (
    <FocusScope autoFocus trap focusKey="surprise" inert={covered} onBack={() => { nav.pop(); return true; }}
      onAction={action => { if (action !== 'square') return false; cue(null); again(); return true; }}>
      <View className="absolute inset-0">
        {loft ? null : <Shade />}
        <View className="absolute" style={loft ? {left: px((view.w - choices.length * 130 - 10) / 2), top: px(26),
          backgroundColor: COLOR.ink + 'fa', borderRadius: px(16)} : {left: px(CONTENT_X), top: px(40)}}><Segmented options={choices} value={from} onPick={pick} pickOnFocus width={130} keyPrefix="from" /></View>
        <View className="absolute flex-row items-center gap-[44px]" style={{left: px(loft ? (view.w - width - infoW - 44) / 2 : CONTENT_X + 20), top: px(y), height: px(loft ? bodyH : 430)}}>
          <motion.View key={`${game.k}-${turn}`} initial={{opacity: 0, x: unit(-60)}} animate={{opacity: 1, x: 0}} transition={transitions.pop}
            className="rounded-2xl overflow-hidden border-2" style={{width: px(width), height: px(height), borderColor: color, backgroundColor: COLOR.raised}}>
            {cover ? <Image source={{uri: cover.uri}} resizeMode="cover" style={{width: px(width - 4), height: px(height - 4), borderRadius: px(14)}} /> : null}
          </motion.View>
          <View className="gap-[14px]" style={{width: px(infoW), ...(loft ? {padding: px(24), backgroundColor: COLOR.panel + 'fa',
              borderRadius: px(24), borderWidth: 2, borderColor: color + '88'} : {})}}>
            <Badges game={game} here={isInstalled(game)} size="lg" />
            <Text numberOfLines={3} className={loft ? 'font-heavy text-[38px] leading-[43px] text-snow' : 'font-heavy text-[44px] leading-[50px] text-snow tracking-[-0.5px]'}>{game.n}</Text>
            <Text numberOfLines={1} className={loft ? 'font-mid text-[19px] text-soft' : 'font-mid text-[16px] text-soft'}>{factsOf(game)}</Text>
            <View className="flex-row gap-[12px] mt-[8px]">
              {here ? <Button primary color={color} icon="play" label="Play" autoFocus focusKey="surprise-go" onPress={() => { nav.pop(); playGame(here); }} />
                : <Button primary color={color} icon="info" label="Open its page" autoFocus focusKey="surprise-go" onPress={() => nav.replace('game', {key: game.k})} />}
              <Button icon="shuffle" label="Another one" focusKey="surprise-again" onPress={() => { cue(null); again(); }} />
              {here ? <Button icon="info" label="Its page" focusKey="surprise-page" onPress={() => nav.replace('game', {key: game.k})} /> : null}
            </View>
          </View>
        </View>
        {more.length > 2 ? (
          <FocusScope focusKey="surprise-more">
            <View className="absolute flex-row gap-[12px]" style={{left: px(loft ? (view.w - Math.min(across, more.length) * (stripW + 12) + 12) / 2 : CONTENT_X), top: px(loft ? surpriseShelf() + 11 : view.h - stripH - 40)}}>
              {more.slice(0, across).map((one, i) => <GameCard key={one.k} game={one} width={stripW} height={stripH} focusKey={`surprise-more:${i}`} open={take} dormant={hide} />)}
            </View>
          </FocusScope>
        ) : null}
        <HintBar items={[[loft ? 'square' : 'r3', 'Another one'], ['circle', 'Back']]} />
      </View>
    </FocusScope>
  );
});
