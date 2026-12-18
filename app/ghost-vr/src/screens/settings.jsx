// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings: the Steam, Meta and Nexus Mods accounts, how the app sounds and feels (sounds, vibration, background motion,
// the controller's light), Downloads (where they go, as Playden's Games storage, and every install with its
// progress: the Downloads tab until the Discord suggestion of 12-12), and About.
// Two panes (user 11-15): the sections down the left, picked as focus lands on one, and that section's
// options on the right, so Quest, Headset and the rest are seen without scrolling past everything else.
import {cloneElement, memo, useCallback, useEffect, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {lightFor} from '../ui/backdrop.jsx';
import {TYPES} from '../theme.js';
import {COLOR, Icon, Shade, Switch, px, size} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {focusKey} from '../ui/focus.jsx';
import {Hints} from '../../ui.jsx';
import {GAMES, BUILT, gameByKey} from '../catalog/index.js';
import {addCustomGame, getState, setPref, subscribe} from '../data/state.js';
import {askText} from './keyboard.jsx';
import {gameTitles, nextRumble, osdOn, refreshSound, rumbleStrength, setOsd, setRumbleStrength} from '../data/tiles.js';
import {clearAllSignIns, onlineFeature} from '../data/steamonline.js';
import {handsOn, setHands, setTgovrAutoload, tgovrAutoload} from '../data/tgovr.js';
import {chooseDrive, drives, preferredDrive} from '../data/drives.js';
import {signOutSteam, steamState, subscribeSteam} from '../data/steam.js';
import {metaState, signOutMeta, subscribeMeta} from '../data/meta.js';
import {nexusState, signOutNexus, subscribeNexus} from '../data/nexus.js';
import {showToast} from '../app/events.js';
import {JobList, useJobs} from './downloads.jsx';
import donateQr from '../../assets/donate-qr.png';
import {VERSION_LABEL, VERSION_NAME} from '../version.js';
import {fixesVersion} from '../data/fixes.js';
import {checkSent, linkedName, refreshLink, sentFixes, unlink} from '../data/sharefix.js';
import {LinkDiscordDialog} from '../ui/sharefix.jsx';
import {pairedHeadsets, streamingGames} from '../data/remote.js';
import {streamFromPc} from '../data/launch.js';

export const LEFT = 56, WIDTH = 820;

export const Row = memo(function Row({icon, label, detail, on, selected, onPress, focusKey: key, autoFocus, width = WIDTH, nextFocusLeft}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={key} autoFocus={autoFocus} nextFocusLeft={nextFocusLeft} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[64px] px-[20px] gap-[16px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 focused:border-snow focused:bg-raised"
      style={{width: px(width)}}>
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
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade />
        <View className="absolute gap-[12px]" style={{left: px(LEFT + 60), top: px(96)}}>
          <Text className="font-heavy text-[26px] text-snow">Downloads</Text>
          <Text className="font-inter text-[16px] leading-[24px] text-soft" style={{width: px(WIDTH)}}>
            For new games. Games already here stay where they are.
          </Text>
          <Heading>DOWNLOAD TO</Heading>
          {list.map(drive => (
            <Row key={drive.key} icon="drive" label={drive.label} detail={freeText(drive)} selected={drive.key === current.key}
              focusKey={`drive-${drive.key}`} autoFocus={drive.key === current.key}
              onPress={() => { chooseDrive(drive); showToast(`New games download to ${drive.label}`); }} />
          ))}
        </View>
      </View>
    </FocusScope>
  );
}

/** Settings' line for Stream to headset: how many games and headsets, or what it is. */
function streamDetail() {
  let games = [], headsets = [];
  try { games = streamingGames(); headsets = pairedHeadsets(); } catch { /* the page itself says */ }
  if (!games.length && !headsets.length) return 'Play PC games on a Quest over Wi-Fi';
  const count = (n, one) => `${n} ${one}${n === 1 ? '' : 's'}`;
  return `${count(games.length, 'game')} set to stream  ·  ${count(headsets.length, 'paired headset')}`;
}

/** Asks for the PC's address and keeps it ('' = let the headset find the PC); null when cancelled. */
async function askPcAddress(nav, value) {
  const text = await askText(nav, {title: 'Your PC’s address', value, kind: 'address',
    placeholder: '192.168.1.20, or empty to find it'});
  if (text === null) return null;
  const address = text.trim();
  setPref('sfpcAddress', address);
  return address;
}

// The left rail. A VR type's section tints the screen in that type's colour, as its Library list does.
const RAIL_W = 230, PANE_X = LEFT + RAIL_W + 26, PANE_W = 1280 - PANE_X - 56, TOP = 100;
const SECTIONS = [
  {key: 'pc', label: 'PC games', icon: 'play', type: 'openvr'},
  {key: 'psvr', label: 'PS VR games', icon: 'play', type: 'psvr'},
  {key: 'quest', label: 'Quest games', icon: 'play', type: 'quest'},
  {key: 'streaming', label: 'Streaming', icon: 'cast'},
  {key: 'view', label: 'In the headset', icon: 'eye'},
  {key: 'feel', label: 'Feel', icon: 'sliders'},
  {key: 'downloads', label: 'Downloads', icon: 'download'},
  {key: 'discord', label: 'Link Discord', icon: 'chat'},
  {key: 'about', label: 'About', icon: 'info'},
];

const RailItem = memo(function RailItem({item, selected, onPick, entry}) {
  const [focused, setFocused] = useState(false);
  const color = item.type ? TYPES[item.type].color : COLOR.accent;
  return (
    <View focusKey={`setside:${item.key}`} nextFocusRight={entry} onFocus={() => { setFocused(true); onPick(item.key); }} onBlur={() => setFocused(false)}
      className={focused ? 'flex-row items-center h-[48px] px-[14px] gap-[12px] rounded-xl bg-raised border-2 border-snow'
        : selected ? 'flex-row items-center h-[48px] px-[14px] gap-[12px] rounded-xl bg-raised/80 border-2 border-transparent'
          : 'flex-row items-center h-[48px] px-[14px] gap-[12px] rounded-xl border-2 border-transparent'}>
      <View className="w-[4px] h-[20px] rounded-full" style={{backgroundColor: color, opacity: selected || focused ? 1 : 0.45}} />
      <Icon name={item.icon} size={18} color={selected || focused ? COLOR.snow : COLOR.muted} />
      <Text numberOfLines={1} className={selected || focused ? 'flex-1 font-semi text-[16px] text-snow' : 'flex-1 font-semi text-[16px] text-soft'}>{item.label}</Text>
    </View>
  );
});

export function SettingsScreen({hide, covered}) {
  const nav = useNav();
  const state = useSyncExternalStore(subscribe, getState);
  const steam = useSyncExternalStore(subscribeSteam, steamState);
  const meta = useSyncExternalStore(subscribeMeta, metaState);
  const nexus = useSyncExternalStore(subscribeNexus, nexusState);
  const [target, setTarget] = useState(null);
  const jobs = useJobs();
  const busy = jobs.some(job => job.state === 'queued' || job.state === 'running');
  // While installs run, the Settings tab enters at Downloads (topbar.jsx), so its pane shows them from the start.
  const [section, setSection] = useState(() => (busy ? 'downloads' : 'pc'));
  useEffect(() => { if (!hide && !covered) setTarget(preferredDrive(drives())); }, [hide, covered, state.prefs.installTo]);
  const toggle = useCallback(key => setPref(key, !state.prefs[key]), [state.prefs]);
  const [linking, setLinking] = useState(false);
  const stopLinking = useCallback(() => setLinking(false), []);
  useEffect(() => {   // the name as the site has it, and what became of the fixes sent from here
    if (section === 'discord' && !covered) refreshLink().then(checkSent).catch(() => { /* what's known stays */ });
  }, [section, covered]);
  const [autoload, setAutoload] = useState(() => { try { return tgovrAutoload(); } catch { return {possible: false, on: false}; } });
  const [osd, setOsdState] = useState(() => { try { return osdOn(); } catch { return false; } });
  const [hands, setHandsState] = useState(() => { try { return handsOn(); } catch { return false; } });
  const [rumble, setRumbleState] = useState(() => { try { return rumbleStrength(); } catch { return 100; } });
  const pick = useCallback(key => {
    setSection(key);
    const type = SECTIONS.find(item => item.key === key)?.type;
    lightFor(type ? {k: `type:${type}`, t: type, n: TYPES[type].section} : null);   // the lens's own colours for the app's own settings
  }, []);
  useEffect(() => { if (!covered) pick(section); }, [covered]); // eslint-disable-line react-hooks/exhaustive-deps
  const {prefs} = state;
  const W = PANE_W;

  const rows = {
    feel: [
      <Row key="sounds" width={W} icon="audio" label="Sounds" on={prefs.sounds}
        focusKey="set-sounds" onPress={() => toggle('sounds')} />,
      <Row key="vibration" width={W} icon="phone" label="Vibration" on={prefs.vibration}
        focusKey="set-vibration" onPress={() => toggle('vibration')} />,
      <Row key="motion" width={W} icon="layers" label="Background fades" on={prefs.motion}
        focusKey="set-motion" onPress={() => toggle('motion')} />,
      <Row key="light" width={W} icon="moon" label="Controller light" detail="The colour of the game you’re on" on={prefs.lightBar}
        focusKey="set-light" onPress={() => toggle('lightBar')} />,
    ],
    psvr: [
      autoload.possible ? (
        <Row key="tgovr" width={W} icon="play" label="Start TGOVR with the console" on={autoload.on}
          focusKey="set-tgovr" onPress={() => {
            const on = !autoload.on;
            try { setTgovrAutoload(on); setPref('tgovrAutoload', on); } catch (error) { showToast(error.message, {error: true}); return; }
            setAutoload(tgovrAutoload());
            showToast(on ? 'TGOVR starts with the console' : 'Load TGOVR by hand from the next start');
          }} />
      ) : null,
      <Row key="hands" width={W} icon="person" label="Hand tracking" detail="A few games crash with it on"
        on={hands} focusKey="set-hands" onPress={() => {
          let on;
          try { on = setHands(!hands); } catch (error) { showToast(error.message, {error: true}); return; }
          setHandsState(on);
          showToast(on ? 'Hand tracking on from the next PS VR game you start' : 'Hand tracking off');
        }} />,
    ],
    quest: [
      meta ? (
        <Row key="meta" width={W} icon="person" label={`Meta: signed in as ${meta.alias}`} detail="Press to sign out"
          focusKey="set-meta" onPress={() => { signOutMeta(); showToast('Signed out of Meta'); }} />
      ) : (
        <Row key="meta" width={W} icon="person" label="Sign in to Meta" detail="Quest store games need it to start" focusKey="set-meta"
          onPress={() => nav.push('add', {mode: 'meta'})} />
      ),
    ],
    pc: [
      steam.signedIn ? (
        <Row key="steam" width={W} icon="person" label={`Steam: signed in as ${steam.account}`} detail="Press to sign out"
          focusKey="set-steam" onPress={() => {
            signOutSteam();
            // Steam online (G3): a sign-out also takes the account out of every game's bottle and Valve's client folder.
            if (onlineFeature()) clearAllSignIns(gameTitles());
            showToast('Signed out of Steam');
          }} />
      ) : (
        <Row key="steam" width={W} icon="person" label="Sign in to Steam" detail="With the Steam app on your phone" focusKey="set-steam"
          onPress={() => nav.push('add', {mode: 'steam'})} />
      ),
      // Steam online (G3, features.txt online-steam): Playden's three choices for Valve's client beside a game.
      ...(onlineFeature() ? [
        <Row key="steam-keep" width={W} icon="home" label="Steam online: sign in from Home too"
          detail="Your Steam session then stays in that game’s folder"
          on={!!prefs.steamKeep} focusKey="set-steam-keep" onPress={() => {
            const on = !prefs.steamKeep;
            setPref('steamKeep', on);
            if (!on) clearAllSignIns(gameTitles());
            showToast(on ? 'Steam online games sign in from Home too' : 'Steam online games sign in only from here');
          }} />,
        <Row key="steam-notice" width={W} icon="person" label="Steam online: say who's signed in"
          on={prefs.steamNotice !== false}
          focusKey="set-steam-notice" onPress={() => setPref('steamNotice', prefs.steamNotice === false)} />,
        <Row key="steam-invisible" width={W} icon="globe" label="Steam online: appear offline"
          on={!!prefs.steamInvisible}
          focusKey="set-steam-invisible" onPress={() => setPref('steamInvisible', !prefs.steamInvisible)} />,
      ] : []),
      nexus ? (
        <Row key="nexus" width={W} icon="addon" label={`Nexus Mods: signed in as ${nexus.name}${nexus.premium ? ' (Premium)' : ''}`}
          detail="Press to sign out" focusKey="set-nexus"
          onPress={() => { signOutNexus(); showToast('Signed out of Nexus Mods'); }} />
      ) : (
        <Row key="nexus" width={W} icon="addon" label="Sign in to Nexus Mods" detail="Mods for your PC games"
          focusKey="set-nexus" onPress={() => nav.push('add', {mode: 'nexus'})} />
      ),
      <Row key="nexus-games" width={W} icon="layers" label="Games with Nexus mods"
        focusKey="set-nexus-games" onPress={() => nav.push('nexus')} />,
      <Row key="tvsound" width={W} icon="audio" label="Game sound on the TV too" on={!!prefs.tvSound}
        focusKey="set-tvsound" onPress={() => {
          const on = !prefs.tvSound;
          setPref('tvSound', on);
          try { refreshSound(undefined, on); } catch (error) { showToast(error.message, {error: true}); return; }
          showToast(on ? 'On the TV too, from the next start' : 'Headset only, from the next start');
        }} />,
      <Row key="custom" width={W} icon="plus" label="Add a game that isn’t listed"
        focusKey="set-custom" onPress={async () => {
          const name = await askText(nav, {title: 'The game’s name', value: '', placeholder: 'As you want it on Home'});
          const game = name ? addCustomGame(name) : null;
          if (game) nav.push('game', {key: game.k});
        }} />,
    ],
    streaming: [
      <Row key="stream" width={W} icon="cast" label="Stream to headset" detail={streamDetail()} focusKey="set-stream" onPress={() => nav.push('stream')} />,
      <Row key="sfpc" width={W} icon="server" label="Stream from PC" detail="PS VR2 as your PC’s headset. Start the WiVRn server on the PC first"
        focusKey="set-stream-from-pc" onPress={async () => {
          let address = prefs.sfpcAddress;
          if (address === undefined) {
            address = await askPcAddress(nav, '');
            if (address === null) return;
          }
          try { await streamFromPc(address); } catch (error) { showToast(error.message, {error: true}); }
        }} />,
      <Row key="sfpc-address" width={W} icon="drive" label="PC to stream from" detail={prefs.sfpcAddress || 'Finds it on its own'}
        focusKey="set-sfpc-address" onPress={() => { askPcAddress(nav, prefs.sfpcAddress || ''); }} />,
    ],
    view: [
      <Row key="osd" width={W} icon="info" label="Show the resolution" detail="With the frame rate, in both eyes"
        on={osd} focusKey="set-osd" onPress={() => {
          let on;
          try { on = setOsd(!osd); } catch (error) { showToast(error.message, {error: true}); return; }
          setOsdState(on);
          showToast(on ? 'PS VR games show it from their next start' : 'Resolution view off');
        }} />,
      <Row key="rumble" width={W} icon="phone" label={`Rumble in games: ${rumble ? `${rumble}%` : 'off'}`}
        detail="Press to change"
        focusKey="set-rumble" onPress={() => {
          let pct;
          try { pct = setRumbleStrength(nextRumble(rumble)); } catch (error) { showToast(error.message, {error: true}); return; }
          setRumbleState(pct);
          showToast(pct ? `Rumble at ${pct}% from the next game you start` : 'Rumble off from the next game you start');
        }} />,
    ],
    downloads: [
      <Row key="downloads" width={W} icon="download" label="Download to" detail={target ? `${target.label} · ${freeText(target)}` : ''}
        focusKey="set-downloads" onPress={() => nav.push('downloadSettings')} />,
      <Heading key="jobs-heading">INSTALLS</Heading>,
      <JobList key="jobs" width={W} after="set-downloads" />,
    ],
    discord: [
      linkedName() ? (
        <Row key="linked" width={W} icon="person" label={`Linked as ${linkedName()}`} detail="Press to unlink"
          focusKey="set-linked" onPress={() => { showToast('Unlinking…'); unlink().then(() => showToast('Unlinked'), error => showToast(error.message, {error: true})); }} />
      ) : (
        <Row key="link" width={W} icon="chat" label="Link this PS5 to your Discord name" detail="Puts your name on the fixes you share"
          focusKey="set-link" onPress={() => setLinking(true)} />
      ),
      <Heading key="fixes-heading">FIXES YOU SHARED</Heading>,
      ...(sentFixes().length ? sentFixes().map(({key, id, state: now}) => (
        <Row key={id} width={W} icon="sliders" label={gameByKey(key)?.n || 'A game'} focusKey={`set-fix-${id}`}
          detail={now === 'listed' ? 'In the app for everyone' : now === 'refused' ? 'Not taken. Its page says why' : 'Waiting for a check'}
          onPress={() => (now === 'listed' ? nav.push('mod', {id}) : nav.push('game', {key}))} />
      )) : [<Text key="none" className="font-inter text-[15px] leading-[22px] text-soft" style={{width: px(W)}}>
        None yet
      </Text>]),
    ],
    about: [
      <Row key="welcome" width={W} icon="star" label="Guide"
        focusKey="set-beta" onPress={() => nav.push('beta')} />,
      // Both cards take focus so the list scrolls down to them.
      <View key="about" focusKey="set-about" onPress={() => {}} className="gap-[8px] p-[20px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 focused:border-snow"
        style={{width: px(W)}}>
        <Text className="font-heavy text-[18px] text-snow">{`Ghost VR ${VERSION_LABEL}`}</Text>
        <Text className="font-inter text-[14px] text-soft">{`${String(GAMES.length).replace(/\B(?=(\d{3})+(?!\d))/g, ',')} VR games  ·  ${BUILT}  ·  fixes ${fixesVersion()}`}</Text>
      </View>,
      <View key="donate" focusKey="set-donate" onPress={() => {}}
        className="flex-row items-center gap-[24px] p-[20px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border-2 border-white/10 focused:border-snow"
        style={{width: px(W)}}>
        <Image source={donateQr} className="w-[88px] h-[88px]" />
        <View className="flex-1 gap-[6px]">
          <Text className="font-heavy text-[18px] text-snow">Buy Me a Coffee</Text>
          <Text className="font-inter text-[14px] text-soft">Scan it with your phone</Text>
          <Text className="font-semi text-[13px] text-muted">buymeacoffee.com/theghostonline</Text>
        </View>
      </View>,
    ],
  };
  const current = SECTIONS.find(item => item.key === section);
  // Right from a section enters its first option; Left from any option goes back to that section, never to
  // whichever section happens to sit level with it (which would switch the pane).
  const shown = rows[section].filter(Boolean).map(row => cloneElement(row, {nextFocusLeft: `setside:${section}`}));
  const entry = shown[0]?.props.focusKey;

  return (
    <FocusScope restoreFocus focusKey="screen-settings" inert={covered} onBack={() => { focusKey('tab:settings'); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade kind="list" />
        <View className="absolute gap-[4px]" style={{left: px(LEFT), top: px(TOP), width: px(RAIL_W)}}>
          <FocusScope focusKey="settings-rail" restoreFocus>
            {SECTIONS.map((item, index) => (
              <View key={item.key}>
                {index === 3 || index === 5 ? <View className="h-[1px] bg-line my-[8px] mx-[10px]" /> : null}
                <RailItem item={item} selected={item.key === section} onPick={pick} entry={item.key === section ? entry : undefined} />
              </View>
            ))}
          </FocusScope>
        </View>
        <Text className="absolute font-heavy text-[22px] text-snow h-[34px]" style={{left: px(PANE_X), top: px(TOP)}}>{current.label}</Text>
        {/* The pane's own scope: Back returns to the section on the left, then to the tabs. */}
        <FocusScope key={section} focusKey="settings-pane" onBack={() => { focusKey(`setside:${section}`); return true; }}>
          <ScrollView className="absolute bottom-0" style={{top: px(TOP + 44), left: px(PANE_X), right: 0}}>
            <View className="gap-[10px] pb-[160px]">
              {shown}
            </View>
          </ScrollView>
        </FocusScope>
        <View className="absolute left-0 bottom-0 w-screen h-[80px] bg-gradient-to-t from-ink/90 to-transparent" />
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={section === 'downloads' && jobs.length
            ? [['square', 'Stop'], ['triangle', 'Clear finished'], ['shoulders', 'Tabs']] : [['shoulders', 'Tabs']]} />
        </View>
        {linking ? <LinkDiscordDialog onClose={stopLinking} /> : null}
      </View>
    </FocusScope>
  );
}
