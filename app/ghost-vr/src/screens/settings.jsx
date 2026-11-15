// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings: the Steam and Meta accounts, how the app sounds and feels (sounds, vibration, background motion,
// the controller's light), where downloads go (its own page, as Playden's Games storage), and About.
import {memo, useCallback, useEffect, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, Icon, Switch, px, size} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {GAMES, BUILT} from '../catalog/index.js';
import {addCustomGame, getState, setPref, subscribe} from '../data/state.js';
import {askText} from './keyboard.jsx';
import {osdOn, refreshSound, setOsd} from '../data/tiles.js';
import {handsOn, setHands, setTgovrAutoload, tgovrAutoload} from '../data/tgovr.js';
import {chooseDrive, drives, preferredDrive} from '../data/drives.js';
import {signOutSteam, steamState, subscribeSteam} from '../data/steam.js';
import {metaState, signOutMeta, subscribeMeta} from '../data/meta.js';
import {showToast} from '../app/events.js';
import donateQr from '../../assets/donate-qr.png';
import {BETA, VERSION_LABEL} from '../version.js';
import {fixesVersion} from '../data/fixes.js';
import {pairedHeadsets, streamingGames} from '../data/remote.js';
import {streamFromPc} from '../data/launch.js';

export const LEFT = 56, WIDTH = 820;

export const Row = memo(function Row({icon, label, detail, on, selected, onPress, focusKey: key, autoFocus}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={key} autoFocus={autoFocus} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[64px] px-[20px] gap-[16px] rounded-2xl bg-panel/90 border-2 border-line focused:border-snow focused:bg-raised"
      style={{width: px(WIDTH)}}>
      <Icon name={icon} size={22} color={focused ? COLOR.snow : COLOR.accent} />
      <View className="flex-1 gap-[2px]">
        <Text className="font-semi text-[16px] text-snow">{label}</Text>
        {detail ? <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{detail}</Text> : null}
      </View>
      {on != null ? <Switch on={on} /> : selected != null ? (selected ? <Icon name="check" size={20} color={COLOR.accent} /> : null)
        : <Icon name="chevron" size={18} color={COLOR.muted} />}
    </View>
  );
});

export function Heading({children}) {
  return <Text className="font-heavy text-[14px] text-muted tracking-[2px] mt-[14px] mb-[2px]">{children}</Text>;
}

const freeText = drive => (drive.total ? `${size(drive.free)} free of ${size(drive.total)}` : 'Free space unknown');

/** Settings > Downloads: the drive new games download to, each with its free space. */
export function DownloadSettingsScreen({hide, covered}) {
  const nav = useNav();
  useSyncExternalStore(subscribe, getState);   // a new choice draws its check mark
  const list = drives();
  const current = preferredDrive(list);
  return (
    <FocusScope autoFocus trap restoreFocus focusKey="settings-downloads" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink/80'}>
        <View className="absolute gap-[12px]" style={{left: px(LEFT + 60), top: px(96)}}>
          <Text className="font-heavy text-[26px] text-snow">Downloads</Text>
          <Text className="font-inter text-[16px] leading-[24px] text-soft" style={{width: px(WIDTH)}}>
            Where games from Steam and from links go. A game plays from the drive it’s on; games already here stay where they are.
          </Text>
          <Heading>DOWNLOAD TO</Heading>
          {list.map(drive => (
            <Row key={drive.key} icon="drive" label={drive.label} detail={freeText(drive)} selected={drive.key === current.key}
              focusKey={`drive-${drive.key}`} autoFocus={drive.key === current.key}
              onPress={() => { chooseDrive(drive); showToast(`New games download to ${drive.label}`); }} />
          ))}
          {list.length === 1 ? <Text className="font-mid text-[14px] text-muted">An M.2 drive shows up here once the console has one.</Text> : null}
        </View>
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Select'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}

/** Settings' line for Stream to headset: how many games and headsets, or what it is. */
function streamDetail() {
  let games = [], headsets = [];
  try { games = streamingGames(); headsets = pairedHeadsets(); } catch { /* the page itself says */ }
  if (!games.length && !headsets.length) return 'Play PC games on a Quest over your network, instead of PS VR2';
  const count = (n, one) => `${n} ${one}${n === 1 ? '' : 's'}`;
  return `${count(games.length, 'game')} set to stream, ${count(headsets.length, 'paired headset')}. PIN and pairing here`;
}

/** Asks for the PC's address and keeps it ('' = let the headset find the PC); null when cancelled. */
async function askPcAddress(nav, value) {
  const text = await askText(nav, {title: 'Your PC’s address', value, kind: 'address',
    placeholder: 'As the WiVRn server on the PC shows it, like 192.168.1.20 (empty: find it)'});
  if (text === null) return null;
  const address = text.trim();
  setPref('sfpcAddress', address);
  return address;
}

export function SettingsScreen({hide, covered}) {
  const nav = useNav();
  const state = useSyncExternalStore(subscribe, getState);
  const steam = useSyncExternalStore(subscribeSteam, steamState);
  const meta = useSyncExternalStore(subscribeMeta, metaState);
  const [target, setTarget] = useState(null);
  useEffect(() => { if (!hide && !covered) setTarget(preferredDrive(drives())); }, [hide, covered, state.prefs.installTo]);
  const toggle = useCallback(key => setPref(key, !state.prefs[key]), [state.prefs]);
  const [autoload, setAutoload] = useState(() => { try { return tgovrAutoload(); } catch { return {possible: false, on: false}; } });
  const [osd, setOsdState] = useState(() => { try { return osdOn(); } catch { return false; } });
  const [hands, setHandsState] = useState(() => { try { return handsOn(); } catch { return false; } });
  const {prefs} = state;
  return (
    <FocusScope restoreFocus focusKey="screen-settings" inert={covered} onBack={() => { focusKey('tab:settings'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <ScrollView className="absolute bottom-0" style={{top: px(96), left: px(LEFT), right: 0}}>
          <View className="gap-[10px] pb-[160px]">
            <Heading>STEAM</Heading>
            {steam.signedIn ? (
              <Row icon="person" label={`Signed in as ${steam.account}`} detail="Press to sign out of Steam on this console"
                focusKey="set-steam" onPress={() => { signOutSteam(); showToast('Signed out of Steam'); }} />
            ) : (
              <Row icon="person" label="Sign in to Steam" detail="With the Steam app on your phone" focusKey="set-steam"
                onPress={() => nav.push('add', {mode: 'steam'})} />
            )}
            <Heading>FEEL</Heading>
            <Row icon="audio" label="Sounds" detail="A tick on every move, a chime when a game is ready" on={prefs.sounds}
              focusKey="set-sounds" onPress={() => toggle('sounds')} />
            <Row icon="phone" label="Vibration" detail="The controller taps as you move around" on={prefs.vibration}
              focusKey="set-vibration" onPress={() => toggle('vibration')} />
            <Row icon="layers" label="Background motion" detail="The glow behind the games drifts when you move" on={prefs.motion}
              focusKey="set-motion" onPress={() => toggle('motion')} />
            <Row icon="moon" label="Controller light" detail="The light bar takes the colour of the game you’re on" on={prefs.lightBar}
              focusKey="set-light" onPress={() => toggle('lightBar')} />
            <Heading>PS VR GAMES</Heading>
            {autoload.possible ? (
              <>
                <Row icon="play" label="Start TGOVR with the console" detail="Payload Manager loads it once at start-up; off: load it by hand" on={autoload.on}
                  focusKey="set-tgovr" onPress={() => {
                    const on = !autoload.on;
                    try { setTgovrAutoload(on); setPref('tgovrAutoload', on); } catch (error) { showToast(error.message, {error: true}); return; }
                    setAutoload(tgovrAutoload());
                    showToast(on ? 'TGOVR loads on its own from the next console start' : 'Load TGOVR by hand again from the next console start');
                  }} />
              </>
            ) : null}
            <Row icon="person" label="Hand tracking" detail="For games that followed the DualShock 4’s light bar. Some games crash the console with it on"
              on={hands} focusKey="set-hands" onPress={() => {
                let on;
                try { on = setHands(!hands); } catch (error) { showToast(error.message, {error: true}); return; }
                setHandsState(on);
                showToast(on ? 'Hand tracking on from the next PS VR game you start' : 'Hand tracking off');
              }} />
            <Heading>QUEST GAMES</Heading>
            {meta ? (
              <Row icon="person" label={`Meta: signed in as ${meta.alias}`} detail="Press to sign out of Meta on this console"
                focusKey="set-meta" onPress={() => { signOutMeta(); showToast('Signed out of Meta'); }} />
            ) : (
              <Row icon="person" label="Sign in to Meta" detail="Store games like Batman: Arkham Shadow need it to start" focusKey="set-meta"
                onPress={() => nav.push('add', {mode: 'meta'})} />
            )}
            <Heading>PC GAMES</Heading>
            <Row icon="audio" label="Game sound on the TV too" detail="Off: only in the headset (or the controller with nothing plugged in)" on={!!prefs.tvSound}
              focusKey="set-tvsound" onPress={() => {
                const on = !prefs.tvSound;
                setPref('tvSound', on);
                try { refreshSound(undefined, on); } catch (error) { showToast(error.message, {error: true}); return; }
                showToast(on ? 'PC games play on the TV and the headset from their next start' : 'PC games play in the headset only from their next start');
              }} />
            <Row icon="plus" label="Add a game that isn’t listed" detail="Name it, then add its folder or a link, as for any PC game"
              focusKey="set-custom" onPress={async () => {
                const name = await askText(nav, {title: 'The game’s name', value: '', placeholder: 'As you want it on Home'});
                const game = name ? addCustomGame(name) : null;
                if (game) nav.push('game', {key: game.k});
              }} />
            <Heading>HEADSET</Heading>
            <Row icon="cast" label="Stream to headset" detail={streamDetail()} focusKey="set-stream" onPress={() => nav.push('stream')} />
            <Row icon="server" label="Stream from PC" detail={`Use PS VR2 as a headset for a PC VR game over the network (WiVRn). Start the WiVRn server on the PC first${prefs.sfpcAddress ? `, then this connects to ${prefs.sfpcAddress}` : ''}`}
              focusKey="set-stream-from-pc" onPress={async () => {
                let address = prefs.sfpcAddress;
                if (address === undefined) {
                  address = await askPcAddress(nav, '');
                  if (address === null) return;
                }
                try { await streamFromPc(address); } catch (error) { showToast(error.message, {error: true}); }
              }} />
            <Row icon="drive" label="PC to stream from" detail={prefs.sfpcAddress || 'None set: the headset lists the WiVRn servers it finds'}
              focusKey="set-sfpc-address" onPress={() => { askPcAddress(nav, prefs.sfpcAddress || ''); }} />
            <Row icon="info" label="Show the resolution" detail="In both eyes: the size the game draws, what goes to the headset, frames a second"
              on={osd} focusKey="set-osd" onPress={() => {
                let on;
                try { on = setOsd(!osd); } catch (error) { showToast(error.message, {error: true}); return; }
                setOsdState(on);
                showToast(on ? 'PC games show it at once, PS VR games from their next start' : 'Resolution view off');
              }} />
            <Heading>DOWNLOADS</Heading>
            <Row icon="download" label="Download to" detail={target ? `${target.label} · ${freeText(target)}` : ''}
              focusKey="set-downloads" onPress={() => nav.push('downloadSettings')} />
            <Heading>ABOUT</Heading>
            <Row icon="info" label={BETA ? 'About this beta' : 'About Ghost VR'} detail="What works, what doesn’t yet, and how to tell us"
              focusKey="set-beta" onPress={() => nav.push('beta')} />
            {/* Both cards take focus so the list scrolls down to them. */}
            <View focusKey="set-about" onPress={() => {}} className="gap-[8px] p-[20px] rounded-2xl bg-panel/90 border-2 border-line focused:border-snow"
              style={{width: px(WIDTH)}}>
              <Text className="font-heavy text-[18px] text-snow">{`Ghost VR ${VERSION_LABEL}`}</Text>
              <Text className="font-inter text-[14px] text-soft">{`${String(GAMES.length).replace(/\B(?=(\d{3})+(?!\d))/g, ',')} VR games in the list, updated ${BUILT}.`}</Text>
              <Text className="font-inter text-[14px] text-soft">{`Community fixes: ${fixesVersion()}`}</Text>
            </View>
            <View focusKey="set-donate" onPress={() => {}}
              className="flex-row items-center gap-[24px] p-[20px] rounded-2xl bg-panel/90 border-2 border-line focused:border-snow"
              style={{width: px(WIDTH)}}>
              <Image source={donateQr} className="w-[88px] h-[88px]" />
              <View className="flex-1 gap-[6px]">
                <Text className="font-heavy text-[18px] text-snow">Buy Me a Coffee</Text>
                <Text className="font-inter text-[14px] text-soft">If Ghost VR got a game into your headset, scan this with your phone.</Text>
                <Text className="font-semi text-[13px] text-muted">buymeacoffee.com/theghostonline</Text>
              </View>
            </View>
          </View>
        </ScrollView>
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Change'], ['shoulders', 'Tabs']]} />
        </View>
      </View>
    </FocusScope>
  );
}
