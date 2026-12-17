// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The welcome. On the app's first start, a short card: what a game's icon means and how to say a game works or
// doesn't. From Settings > About, the guide: also what Ghost VR plays and what it can't run. One press closes
// either. Keep both to a few words a line: everything longer is in the manual.
import {View, Text, FocusScope} from '@ps5-react/core';
import {Button, Shade, px} from '../ui/kit.jsx';
import {GlassIcon, EacMark, STATUS_ICON} from '../ui/badges.jsx';
import {useNav} from '../ui/nav.jsx';
import {TYPES} from '../theme.js';
import {VERSION_NAME} from '../version.js';

const PLAYS = [
  ['psvr', 'PS VR games', 'PS4, with TGOVR'],
  ['openvr', 'PC VR games', 'Steam and your own copies'],
  ['uevr', 'Flat PC games', 'UEVR and REFramework'],
  ['ps5vr', 'PS5 games', 'with a VR mod'],
  ['quest', 'Quest games', 'with Venture'],
];
const CANT = 'Easy Anti-Cheat, Oculus Store and Windows Vulkan games';
const ICONS = [
  ['works', 'Works', 'a player said so'],
  ['fails', 'Doesn’t work', 'a known problem'],
  ['parked', 'On hold', 'its page says why'],
  ['untested', 'Not tried yet', 'try it and tell me'],
];
const TELL = [
  ['check', 'It works', 'once it plays in VR'],
  ['warning', 'Report a problem', 'sends the last run’s log'],
];

const Heading = ({children}) => <Text className="font-semi text-[12px] text-muted tracking-[2px]">{children}</Text>;

/** A mark, a name and a word or two about it. */
function Line({mark, title, text, width}) {
  return (
    <View className="flex-row items-center gap-[12px] h-[34px]">
      {mark}
      <Text numberOfLines={1} className="font-inter text-[16px] text-soft" style={{width: px(width - 44)}}>
        <Text className="font-semi text-[16px] text-snow">{title}</Text>{`  ${text}`}
      </Text>
    </View>
  );
}
const icons = width => ICONS.map(([status, title, text]) => <Line key={status} mark={<GlassIcon {...STATUS_ICON[status]} size="sm" />} title={title} text={text} width={width} />);
const tell = width => TELL.map(([icon, title, text]) => <Line key={title} mark={<GlassIcon icon={icon} size="sm" />} title={title} text={text} width={width} />);

const COL = 410;

export function BetaScreen({params, hide, covered}) {
  const nav = useNav();
  const close = () => { nav.pop(); return true; };
  const brief = Boolean(params?.brief);
  return (
    <FocusScope autoFocus trap focusKey="beta" inert={covered} onBack={close}>
      <View className={hide ? 'hidden' : 'absolute inset-0 items-center justify-center'}>
        <Shade kind="centre" />
        <View className="rounded-3xl bg-gradient-to-b from-lifted/90 to-panel/90 border border-white/20 p-[34px] gap-[22px]">
          <Text className="font-heavy text-[28px] text-snow tracking-[-0.3px]">{brief ? 'Welcome to Ghost VR' : `Ghost VR ${VERSION_NAME}`}</Text>
          <View className="flex-row gap-[40px]">
            {brief ? null : (
              <View className="gap-[6px]" style={{width: px(COL)}}>
                <Heading>PLAYS</Heading>
                {PLAYS.map(([type, title, text]) => (
                  <Line key={type} mark={<View className="w-[4px] h-[18px] rounded-full ml-[12px] mr-[12px]" style={{backgroundColor: TYPES[type].color}} />} title={title} text={text} width={COL} />
                ))}
                <View className="h-[10px]" />
                <Heading>CAN’T RUN</Heading>
                <View className="flex-row items-center gap-[12px] h-[44px]">
                  <EacMark />
                  <Text numberOfLines={2} className="font-inter text-[16px] leading-[22px] text-soft" style={{width: px(COL - 44)}}>{CANT}</Text>
                </View>
              </View>
            )}
            <View className="gap-[6px]" style={{width: px(COL)}}>
              <Heading>ICONS</Heading>
              {icons(COL)}
              <View className="h-[10px]" />
              <Heading>ON A GAME’S PAGE</Heading>
              {tell(COL)}
            </View>
          </View>
          <View className="flex-row items-center justify-between">
            <Text className="font-mid text-[14px] text-muted">{brief ? '' : 'theghostonline.dev/manual/ghost-vr'}</Text>
            <Button focusKey="beta-close" icon="check" label="Got it" primary autoFocus onPress={close} />
          </View>
        </View>
      </View>
    </FocusScope>
  );
}
