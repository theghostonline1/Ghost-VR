// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What the beta is, shown over the app on every start and from Settings: why it's out early, what
// works and what doesn't yet, what a game's icon means, and how to say a game works or doesn't.
// One press closes it.
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, px} from '../ui/kit.jsx';
import {GlassIcon, EacMark, STATUS_ICON} from '../ui/badges.jsx';
import {useNav} from '../ui/nav.jsx';
import {BetaTag, Hints} from '../../ui.jsx';
import {BETA, VERSION_LABEL} from '../version.js';

// A text node holds at most 255 bytes and a styled span 63 (embeddedReact's ER_TEXT_MAX and
// ER_SPAN_TEXT_MAX), so the intro is two paragraphs and each label sits on its own line.
const INTRO = BETA ? [
  'I’ve decided to release an early build of Ghost VR as a beta so games can be tested. Quite a few games '
    + 'already work, and a beta makes it much faster to log errors.',
  'Please assume a game that hasn’t been tested may not work straight away. If you want most games to be '
    + 'playable, please wait for the main release. Thank you very much to the whole community for your understanding 🙂',
] : [
  'Ghost VR plays PS4 PS VR games and PC VR games on PS VR2. The games below are tested on my console, and the '
    + 'list on theghostonline.dev/gvr shows what works for other players.',
  'Anything else in the library may work too: give it a go, then press It works or send a report. The manual '
    + 'is at theghostonline.dev/manual/ghost-vr. Thank you to the whole community 🙂',
];

const WORKING = [
  ['PS4 PS VR, with TGOVR', 'Superhot VR, Batman: Arkham VR, Star Wars: Squadrons, Farpoint, DOOM VFR, Moss, '
    + 'Beat Saber, Tetris Effect, Astro Bot Rescue Mission, Until Dawn: Rush of Blood, The Playroom VR'],
  ['PC VR', 'Half-Life: Alyx, Beat Saber, Pistol Whip, The Lab, Google Earth VR'],
  ['Flat games in VR', 'Stray (UEVR), Resident Evil 7 and Resident Evil 2 (REFramework)'],
  ['Quest games, experimental', 'Open Brush, through Venture'],
];

const NOT_YET = [
  'Oculus Store games, and Viveport games with Viveport’s licence check',
  '32-bit games and Windows Vulkan games',
  'Games with a known blocker on their page, like Resident Evil Requiem',
  'Flat2VR packs and VR mods, which haven’t been tested yet',
];

const ICONS = [
  ['works', 'Works', 'Someone played it in VR and pressed It works'],
  ['fails', 'Doesn’t work', 'It has a known problem'],
  ['parked', 'On hold', 'Waiting on something, its page says what'],
  ['untested', 'Not tested', 'Nobody has tried it yet, so expect anything'],
];

const TELL = [
  ['It works', 'Press it on the game’s page once the game really plays in VR. It shows as working for everyone.'],
  ['Report a problem', 'Play the game once, then press it on the game’s page. It sends that run’s log with it. '
    + 'Both land on theghostonline.dev/gvr.'],
  ['Cracked games', 'If a game is cracked, the crack may be why it doesn’t work. A legit copy may work.'],
  ['Fixes', 'Anyone can add one to the Ghost VR repo on theghostonline.dev. Merged fixes reach the app the next '
    + 'time it starts, no update needed.'],
];

function Heading({children}) {
  return <Text className="font-heavy text-[11px] text-muted tracking-[2.2px]">{children}</Text>;
}

// Text is measured at the width it's given: each paragraph gets its column's exact width, so long
// lines wrap instead of being cut.
const INNER = 1120, COL = (INNER - 36) / 2;

function Para({children, strong, width = COL}) {
  return (
    <View className="gap-[1px]">
      {strong ? <Text className="font-semi text-[12px] leading-[17px] text-snow">{strong}</Text> : null}
      <Text className="font-inter text-[12px] leading-[17px] text-soft" style={{width: px(width)}}>{children}</Text>
    </View>
  );
}

export function BetaScreen({hide, covered}) {
  const nav = useNav();
  const close = () => { nav.pop(); return true; };
  return (
    <FocusScope autoFocus trap focusKey="beta" inert={covered} onBack={close}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink/90 items-center justify-center'}>
        <View className="rounded-3xl bg-panel/95 border border-white/20 px-[30px] py-[22px] gap-[13px]" style={{width: px(1180)}}>
          <View className="flex-row items-center gap-[14px]">
            <Text className="font-heavy text-[24px] text-snow tracking-[-0.3px]">{BETA ? 'Ghost VR is in beta' : 'About Ghost VR'}</Text>
            <BetaTag big />
            <View className="flex-1" />
            <Text className="font-semi text-[13px] text-muted">{VERSION_LABEL}</Text>
          </View>
          <View className="gap-[4px]">
            {INTRO.map(text => (
              <Text key={text} className="font-inter text-[14px] leading-[20px] text-snow" style={{width: px(INNER)}}>{text}</Text>
            ))}
          </View>
          <View className="flex-row gap-[36px]">
            <View className="gap-[7px]" style={{width: px(COL)}}>
              <Heading>WORKING NOW</Heading>
              {WORKING.map(([title, games]) => <Para key={title} strong={title}>{games}</Para>)}
              <View className="h-[4px]" />
              <Heading>NOT YET</Heading>
              <View className="flex-row items-center gap-[10px]">
                <EacMark />
                <Text className="font-inter text-[12px] leading-[17px] text-soft" style={{width: px(COL - 40)}}>Easy Anti-Cheat games are marked and never run</Text>
              </View>
              {NOT_YET.map(line => <Para key={line}>{line}</Para>)}
            </View>
            <View className="gap-[7px]" style={{width: px(COL)}}>
              <Heading>WHAT THE ICONS MEAN</Heading>
              {ICONS.map(([status, title, text]) => (
                <View key={status} className="flex-row items-center gap-[12px]">
                  <GlassIcon {...STATUS_ICON[status]} size="sm" />
                  <Text className="font-inter text-[12px] leading-[17px] text-soft" style={{width: px(COL - 40)}}>
                    <Text className="font-semi text-[12px] text-snow">{`${title}: `}</Text>{text}
                  </Text>
                </View>
              ))}
              <View className="h-[4px]" />
              <Heading>HOW TO TELL US</Heading>
              {TELL.map(([title, text]) => <Para key={title} strong={title}>{text}</Para>)}
            </View>
          </View>
          <View className="flex-row items-center justify-between">
            <Text className="font-inter text-[12px] leading-[18px] text-muted" style={{width: px(INNER - 190)}}>
              PS4 games need TGOVR loaded once after each console start. Tested on firmware 13.60. PS4 games should
              also run on 5.50 to 13.42, and PC games on other firmware haven’t been tried yet.
            </Text>
            <Button focusKey="beta-close" icon="check" label="Got it" primary autoFocus onPress={close} />
          </View>
        </View>
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Got it'], ['circle', 'Close']]} />
        </View>
      </View>
    </FocusScope>
  );
}
