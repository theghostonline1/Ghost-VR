// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The welcome: shown over the app once for each new version, and from Settings > About. What Ghost VR
// plays, what it can't run, what a game's icon means, and how to say a game works or doesn't. One press
// closes it. (Until 1.0 this was the beta notice, shown on every start.)
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, px} from '../ui/kit.jsx';
import {GlassIcon, EacMark, STATUS_ICON} from '../ui/badges.jsx';
import {useNav} from '../ui/nav.jsx';
import {Hints} from '../../ui.jsx';
import {VERSION_NAME} from '../version.js';

// A text node holds at most 255 bytes and a styled span 63 (embeddedReact's ER_TEXT_MAX and
// ER_SPAN_TEXT_MAX), so the intro is two paragraphs and each label sits on its own line.
const INTRO = [
  'Ghost VR plays PS4 PS VR games, PC VR games, flat PC games in VR and Quest games on PS VR2, '
    + 'all from one library with cover art for every game.',
  'Thank you to everyone who tested the betas and sent reports and logs. This release is built on them 🙂',
];

const PLAYS = [
  ['PS4 PS VR games, with TGOVR', 'Superhot VR, Batman: Arkham VR, Star Wars: Squadrons, Farpoint, DOOM VFR, Moss, '
    + 'Beat Saber, Tetris Effect, Astro Bot Rescue Mission, Until Dawn: Rush of Blood, The Playroom VR'],
  ['PC VR games', 'Half-Life: Alyx, Beat Saber, Pistol Whip, The Lab, Google Earth VR'],
  ['Flat games in VR', 'Stray (UEVR), Resident Evil 7 and Resident Evil 2 (REFramework)'],
  ['PS5 games with a VR mod', 'Grand Theft Auto VI, with thenayr’s VIVR: Install VR on its page'],
  ['Quest games, through Venture', 'Open Brush. Over 6,500 games from Meta’s Quest store are in the library to try'],
  ['Streaming', 'PC games to a Quest, or PS VR2 as the headset for a game on your PC (WiVRn)'],
];

const CANT = [
  'Oculus Store PC games, and Viveport games with Viveport’s licence check',
  '32-bit games and Windows Vulkan games',
  'Games with a known blocker on their page, like Resident Evil Requiem',
];

const ICONS = [
  ['works', 'Works', 'Someone played it in VR and pressed It works'],
  ['fails', 'Doesn’t work', 'It has a known problem'],
  ['parked', 'On hold', 'Waiting on something, its page says what'],
  ['untested', 'Not tried yet', 'Nobody has said, so give it a go and tell me'],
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
  return <Text className="font-heavy text-[15px] text-snow">{children}</Text>;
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
            <Text className="font-heavy text-[24px] text-snow tracking-[-0.3px]">{`Welcome to Ghost VR ${VERSION_NAME}`}</Text>
          </View>
          <View className="gap-[4px]">
            {INTRO.map(text => (
              <Text key={text} className="font-inter text-[14px] leading-[20px] text-snow" style={{width: px(INNER)}}>{text}</Text>
            ))}
          </View>
          <View className="flex-row gap-[36px]">
            <View className="gap-[7px]" style={{width: px(COL)}}>
              <Heading>What it plays</Heading>
              {PLAYS.map(([title, games]) => <Para key={title} strong={title}>{games}</Para>)}
              <View className="h-[4px]" />
              <Heading>What it can’t run</Heading>
              <View className="flex-row items-center gap-[10px]">
                <EacMark />
                <Text className="font-inter text-[12px] leading-[17px] text-soft" style={{width: px(COL - 40)}}>Easy Anti-Cheat games are marked and never run</Text>
              </View>
              {CANT.map(line => <Para key={line}>{line}</Para>)}
            </View>
            <View className="gap-[7px]" style={{width: px(COL)}}>
              <Heading>What the icons mean</Heading>
              {ICONS.map(([status, title, text]) => (
                <View key={status} className="flex-row items-center gap-[12px]">
                  <GlassIcon {...STATUS_ICON[status]} size="sm" />
                  <Text className="font-inter text-[12px] leading-[17px] text-soft" style={{width: px(COL - 40)}}>
                    <Text className="font-semi text-[12px] text-snow">{`${title}: `}</Text>{text}
                  </Text>
                </View>
              ))}
              <View className="h-[4px]" />
              <Heading>How to tell me about a game</Heading>
              {TELL.map(([title, text]) => <Para key={title} strong={title}>{text}</Para>)}
            </View>
          </View>
          <View className="flex-row items-center justify-between">
            <Text className="font-inter text-[12px] leading-[18px] text-muted" style={{width: px(INNER - 190)}}>
              PS4 games need TGOVR running: it starts with the console unless you turn that off in Settings. The
              manual at theghostonline.dev/manual/ghost-vr has the firmware list and every step.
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
