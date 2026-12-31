// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings: the sections down the left, the lines of the one picked beside them, and a card on the right that says what
// the line in focus does. Look and sound come first; what belongs to one kind of game has that kind's colour.
import {memo, useCallback, useEffect, useMemo, useState, useSyncExternalStore} from 'react';
import {BackHandler, View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {lightFor} from '../ui/backdrop.jsx';
import {Button, COLOR, CONTENT_X, Icon, Shade, Switch, px, size} from '../ui/kit.jsx';
import {SIDE_W, SideCards} from '../ui/sidecards.jsx';
import {OptionRow, ROW_H} from '../ui/optionrows.jsx';
import {ACCENTS, PANE_INK, SIZES, THEMES, accentKey, setLook, sizeKey, themeKey, view} from '../ui/look.js';
import {useNav} from '../ui/nav.jsx';
import {openCatalog} from './catalog.jsx';
import {focusKey} from '../ui/focus.jsx';
import {selectGaze, useLoft} from '../ui/loft.js';
import {HintBar, KeyGlyph} from '../../ui.jsx';
import {applyVolumes, sound, startMusic} from '../../sounds.js';
import {yourGames} from '../data/homerows.js';
import {GAMES, BUILT, gameByKey} from '../catalog/index.js';
import {TYPES} from '../theme.js';
import {getState, setPref, subscribe} from '../data/state.js';
import {getJobs} from '../data/jobs.js';
import {roomRunning, setVrView, VR_VIEWS, vrView, vrViewPossible, waitsForStart} from '../data/vrview.js';
import {askText} from './keyboard.jsx';
import {gameTitles, PERF_WORDS, perfView, refreshSound, RUMBLE_STEPS, rumbleStrength, setPerfView, setRumbleStrength} from '../data/tiles.js';
import {clearAllSignIns, onlineFeature} from '../data/steamonline.js';
import {handsOn, setHands, setTgovrAutoload, tgovrAutoload} from '../data/tgovr.js';
import {chooseDrive, drives, preferredDrive} from '../data/drives.js';
import {signOutSteam, steamState, subscribeSteam} from '../data/steam.js';
import {metaState, signOutMeta, subscribeMeta} from '../data/meta.js';
import {nexusState, signOutNexus, subscribeNexus} from '../data/nexus.js';
import {showToast} from '../app/events.js';
import donateQr from '../../assets/donate-qr.png';
import roomTwilight from '../../assets/room-twilight.png';
import {VERSION_LABEL} from '../version.js';
import {fixesVersion} from '../data/fixes.js';
import {checkSent, linkedName, refreshLink, sentFixes, unlink} from '../data/sharefix.js';
import {LinkDiscordDialog} from '../ui/sharefix.jsx';
import {pairedHeadsets, streamingGames} from '../data/remote.js';
import {streamFromPc} from '../data/launch.js';

const TOP = 78, HINTS_H = 62, CARD_W = 330, GAP = 26;
const ROOM_PICTURES = {twilight: roomTwilight};   // tools/loft/picture.c

// The pages Settings opens draw their own lines with these.
export const LEFT = CONTENT_X, WIDTH = 820;
export const Row = memo(function Row({icon, label, detail, on, selected, onPress, focusKey: key, autoFocus, width = WIDTH, nextFocusLeft}) {
  const [focused, setFocused] = useState(false);
  return (
    <View focusKey={key} autoFocus={autoFocus} nextFocusLeft={nextFocusLeft} onPress={onPress} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[58px] px-[18px] gap-[14px] rounded-xl bg-raised/65 border-2 border-transparent focused:border-pane/70 focused:bg-lifted/90"
      style={{width: px(width)}}>
      <Icon name={icon} size={20} color={focused ? COLOR.snow : COLOR.accentHi} />
      <View className="flex-1 gap-[2px]">
        <Text className="font-semi text-[16px] text-snow">{label}</Text>
        {detail ? <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{detail}</Text> : null}
      </View>
      {on != null ? <Switch on={on} /> : selected != null ? (selected ? <Icon name="check" size={20} color={COLOR.accentHi} /> : null)
        : <Icon name="chevron" size={18} color={COLOR.muted} />}
    </View>
  );
});
export function Heading({children}) {
  return <Text className="font-mid text-[14px] text-muted mt-[14px] mb-[2px]">{children}</Text>;
}

const viewNow = () => VR_VIEWS.find(view => view.value === vrView());
const count = (n, one) => `${n} ${one}${n === 1 ? '' : 's'}`;
/** Settings' line for Stream to headset: how many games and headsets, or nothing. */
function streamDetail() {
  let games = [], headsets = [];
  try { games = streamingGames(); headsets = pairedHeadsets(); } catch { /* the page itself says */ }
  return !games.length && !headsets.length ? '' : `${count(games.length, 'game')}, ${count(headsets.length, 'headset')}`;
}

/** Asks for the PC's address and keeps it ('' = let the headset find the PC); null when cancelled. */
export async function askPcAddress(nav, value) {
  const text = await askText(nav, {title: 'Your PC’s address', value, kind: 'address', placeholder: '192.168.1.20, or empty to find it'});
  if (text === null) return null;
  const address = text.trim();
  setPref('sfpcAddress', address);
  return address;
}
/** Starts Stream from PC, asking for the PC once. */
export async function streamFromPcNow(nav) {
  let address = getState().prefs.sfpcAddress;
  if (address === undefined) {
    address = await askPcAddress(nav, '');
    if (address === null) return;
  }
  try { await streamFromPc(address); } catch (error) { showToast(error.message, {error: true}); }
}

const GROUPS = [
  [{key: 'look', label: 'Look', icon: 'palette', color: '#c08bff'}, {key: 'sound', label: 'Sound and feel', icon: 'audio', color: '#ff8a5c'}, {key: 'accounts', label: 'Accounts', icon: 'person', color: '#8fb0ff'}],
  [{key: 'pc', label: 'PC games', icon: 'tv', type: 'openvr'}, {key: 'psvr', label: 'PS VR games', icon: 'vr2', type: 'psvr'}, {key: 'quest', label: 'Quest games', icon: 'vr2', type: 'quest'}]
    .map(item => ({...item, color: TYPES[item.type].color})),
  [{key: 'streaming', label: 'Streaming', icon: 'cast', color: '#18c6d0'}, {key: 'view', label: 'In the headset', icon: 'eye', color: '#ffcb45'}, {key: 'storage', label: 'Storage', icon: 'drive', color: '#93a1c4'}, {key: 'fixes', label: 'Your fixes', icon: 'share', color: '#4cc38a'}],
  [{key: 'about', label: 'About', icon: 'info', color: '#8fb0ff'}],
];
const SECTIONS = GROUPS.flat();
const isFlat = {psvr: game => game.t === 'psvr', quest: game => game.t === 'quest', pc: game => !['psvr', 'ps5vr', 'quest'].includes(game.t)};

/** What each section is set to now, for its line in the list. */
function standing({steam, meta, nexus, space, helper}) {
  const {prefs} = getState(), here = yourGames(), signed = [steam.signedIn && 'Steam', meta && 'Meta', nexus && 'Nexus Mods', linkedName() && 'Discord'].filter(Boolean);
  const games = kind => { const n = here.filter(isFlat[kind]).length; return n ? `${n} on this PS5` : 'None yet'; };
  const perf = PERF_WORDS[helper.perf] || PERF_WORDS[0], drive = space.length ? preferredDrive(space) : null, sent = sentFixes().length;
  return {
    look: `${THEMES[themeKey()].label}, ${SIZES[sizeKey()].label.toLowerCase()}`,
    sound: prefs.menuMusic ? `Music at ${prefs.musicVolume}%` : prefs.sounds ? 'Music off' : 'Silent',
    accounts: signed.length > 2 ? `${signed.length} signed in` : signed.join(', ') || 'Not signed in',
    pc: games('pc'), psvr: games('psvr'), quest: games('quest'),
    streaming: streamDetail() || 'No headset yet',
    view: vrView() !== 'off' ? viewNow().label : helper.perf ? perf[0].toUpperCase() + perf.slice(1) : 'Performance view off',
    storage: drive?.total ? `${size(drive.free)} free` : '',
    fixes: sent ? `${sent} shared` : 'None yet',
    about: `Version ${VERSION_LABEL}`,
  };
}

// Where the player was, kept while a new theme or size draws the app again from its root.
const last = {section: 'look', row: null};

/** Opens Settings at one of its sections (screens/check.jsx). */
export function openSettings(nav, section) {
  last.section = section;
  last.row = null;
  for (const listener of asked) listener(section);
  nav.enterTab('settings');
}
const asked = new Set();

/** What the line in focus is about, with a picture of it where there is one. */
const About = memo(function About({row}) {
  if (!row) return null;
  return (
    <View className="p-[22px] gap-[12px] rounded-2xl" style={{width: px(CARD_W), backgroundColor: COLOR.glass}}>
      <View className="w-[54px] h-[54px] rounded-2xl items-center justify-center" style={{backgroundColor: `${COLOR.accent}40`}}><Icon name={row.icon} size={28} color={COLOR.accentHi} /></View>
      <Text numberOfLines={2} className="font-heavy text-[20px] leading-[24px] text-snow">{row.label}</Text>
      {row.about ? <Text numberOfLines={5} className="font-mid text-[15px] leading-[22px] text-soft">{row.about}</Text> : null}
      {row.card || null}
    </View>
  );
});

function Swatches({theme}) {
  const {colors} = THEMES[theme];
  return <View className="flex-row gap-[8px]">{['ink', 'panel', 'raised', 'lifted', 'accent', 'accentHi'].map(key => <View key={key} className="w-[38px] h-[38px] rounded-lg border border-white/20" style={{backgroundColor: colors[key]}} />)}</View>;
}

export const SettingsScreen = memo(function SettingsScreen({hide, covered}) {
  const nav = useNav();
  const {prefs} = useSyncExternalStore(subscribe, getState);
  const steam = useSyncExternalStore(subscribeSteam, steamState), meta = useSyncExternalStore(subscribeMeta, metaState), nexus = useSyncExternalStore(subscribeNexus, nexusState);
  const loft = useLoft();
  const [section, setSection] = useState(last.section);
  const [about, setAbout] = useState(null);
  const [linking, setLinking] = useState(false);
  const stopLinking = useCallback(() => setLinking(false), []);
  const [space, setSpace] = useState([]);
  useEffect(() => { if (!hide && !covered) setSpace(drives()); }, [hide, covered, prefs.installTo]);
  useEffect(() => {   // the name as the site has it, and what became of the fixes sent from here
    if ((section === 'accounts' || section === 'fixes') && !covered) refreshLink().then(checkSent).catch(() => { /* what's known stays */ });
  }, [section, covered]);
  const [tick, setTick] = useState(0);   // after a change this screen reads back from a file
  const read = (get, none) => { try { return get(); } catch { return none; } };
  const helper = useMemo(() => ({autoload: read(tgovrAutoload, {possible: false, on: false}), hands: read(handsOn, false), perf: read(perfView, 0), rumble: read(rumbleStrength, 100)}), [tick, hide]); // eslint-disable-line react-hooks/exhaustive-deps
  const attempt = useCallback((change, said) => {
    try { const result = change(); setTick(t => t + 1); if (said) showToast(said(result)); } catch (error) { showToast(error.message, {error: true}); }
  }, []);

  const pick = useCallback(key => {
    setSection(key);
    last.section = key;
    last.row = null;
    const type = SECTIONS.find(item => item.key === key)?.type;
    lightFor(type ? {k: `type:${type}`, t: type, n: TYPES[type].section} : null);   // the lens's own colours for the app's own settings
  }, []);
  useEffect(() => { if (!covered) pick(section); }, [covered]); // eslint-disable-line react-hooks/exhaustive-deps
  useEffect(() => { asked.add(pick); return () => asked.delete(pick); }, [pick]);
  const onRow = useCallback(row => { last.row = row.key; setAbout(row); }, []);
  // Back where the player was after a new look drew the app again
  useEffect(() => { if (last.redraw) { const key = last.redraw; last.redraw = null; setTimeout(() => focusKey(`set:${key}`), 60); } }, []);
  const look = (key, value) => { last.redraw = last.row; setLook(key, value); };
  const pickView = value => { if (!setVrView(value)) showToast('Ghost VR couldn’t keep that. Try again after a restart of the console.', {error: true}); };
  // What is downloading would stop with the app, and the setting is on disk only half a second after it was made.
  const restart = () => {
    if (getJobs().some(job => job.state === 'queued' || job.state === 'running')) showToast('Something is still downloading or installing. Restart after that.', {error: true});
    else { showToast('Ghost VR opens again in a moment'); setTimeout(() => BackHandler.exitApp({relaunch: true}), 1200); }
  };
  const flip = (key, more) => () => { setPref(key, !getState().prefs[key]); more?.(); };
  const signOut = (run, name) => () => { run(); showToast(`Signed out of ${name}`); };

  const rows = {
    look: () => [
      {key: 'theme', icon: 'palette', label: 'Theme', choices: Object.entries(THEMES).map(([value, {label, colors}]) => ({value, label, color: colors.accent})), at: themeKey(), onSet: value => look('theme', value),
        about: themeKey() === 'black' ? 'True black, for OLED screens.' : 'Black is true black, for OLED screens.', card: <Swatches theme={themeKey()} />},
      {key: 'accent', icon: 'star', label: 'Accent', choices: Object.entries(ACCENTS).map(([value, {label, color}]) => ({value, label, color})), at: accentKey(), onSet: value => look('accent', value), about: 'The top bar’s colour. It can follow the game you’re on.'},
      {key: 'size', icon: 'layers', label: 'Interface size', choices: Object.entries(SIZES).map(([value, {label}]) => ({value, label})), at: sizeKey(), onSet: value => look('uiSize', value), about: 'Smaller fits more on the screen.'},
      {key: 'home', icon: 'sliders', label: 'Customize Home', about: 'Which rows Home has, and their order.', onPress: () => nav.push('customize')},
      {key: 'start', icon: 'home', label: 'Start on', choices: [['home', 'Home'], ['catalog', 'Catalog'], ['library', 'Library']].map(([value, label]) => ({value, label})), at: prefs.startTab, onSet: value => setPref('startTab', value), about: 'The tab Ghost VR opens with.'},
      {key: 'art', icon: 'picture', label: 'Game art behind the screens', on: prefs.art !== false, onPress: () => setPref('art', prefs.art === false), about: 'Off leaves only the game’s colours in the lens.'},
      {key: 'motion', icon: 'layers', label: 'Motion', on: prefs.motion, onPress: flip('motion'), about: 'Fades and slides between screens.'},
      {key: 'keys', icon: 'file', label: 'Keyboard', choices: [{value: 'abc', label: 'A to Z'}, {value: 'qwerty', label: 'QWERTY'}], at: prefs.keys === 'qwerty' ? 'qwerty' : 'abc', onSet: value => setPref('keys', value), about: 'The order of the letters when you type.'},
    ],
    sound: () => [
      {key: 'music', icon: 'music', label: 'Menu music', on: prefs.menuMusic, onPress: flip('menuMusic', () => { if (getState().prefs.menuMusic) startMusic(1); applyVolumes(); }), about: 'It fades out when a game starts.'},
      {key: 'music-volume', icon: 'music', label: 'Music volume', slider: {value: prefs.musicVolume, step: 5}, onSet: value => { setPref('musicVolume', value); applyVolumes(0.1); }, about: 'Left and Right change it.'},
      {key: 'sounds', icon: 'audio', label: 'Interface sounds', on: prefs.sounds, onPress: flip('sounds'), about: 'A sound for each thing you do.'},
      {key: 'sounds-volume', icon: 'audio', label: 'Sounds volume', slider: {value: prefs.effectsVolume, step: 10}, onSet: value => { setPref('effectsVolume', value); applyVolumes(0.1); sound('confirm'); }, about: 'Left and Right change it.'},
      {key: 'vibration', icon: 'rumble', label: 'Vibration', on: prefs.vibration, onPress: flip('vibration'), about: 'A short tick as you move and press.'},
      {key: 'light', icon: 'moon', label: 'Controller light', on: prefs.lightBar, onPress: flip('lightBar'), about: 'The colour of the game you’re on.'},
    ],
    accounts: () => [
      steam.signedIn ? {key: 'steam', icon: 'person', label: 'Steam', value: steam.account, about: 'Press to sign out. Steam online games are signed out too.', onPress: signOut(() => { signOutSteam(); if (onlineFeature()) clearAllSignIns(gameTitles()); }, 'Steam')}
        : {key: 'steam', icon: 'person', label: 'Sign in to Steam', about: 'With the Steam app on your phone. Your games then download straight to this PS5.', onPress: () => nav.push('add', {mode: 'steam'})},
      meta ? {key: 'meta', icon: 'person', label: 'Meta', value: meta.alias, about: 'Press to sign out.', onPress: signOut(signOutMeta, 'Meta')}
        : {key: 'meta', icon: 'person', label: 'Sign in to Meta', about: 'Quest store games need it to start.', onPress: () => nav.push('add', {mode: 'meta'})},
      nexus ? {key: 'nexus', icon: 'addon', label: 'Nexus Mods', value: `${nexus.name}${nexus.premium ? ' (Premium)' : ''}`, about: 'Press to sign out.', onPress: signOut(signOutNexus, 'Nexus Mods')}
        : {key: 'nexus', icon: 'addon', label: 'Sign in to Nexus Mods', about: 'Mods for your PC games.', onPress: () => nav.push('add', {mode: 'nexus'})},
      linkedName() ? {key: 'discord', icon: 'chat', label: 'Discord', value: linkedName(), about: 'Press to unlink.', onPress: () => { showToast('Unlinking…'); unlink().then(() => showToast('Unlinked'), error => showToast(error.message, {error: true})); }}
        : {key: 'discord', icon: 'chat', label: 'Link your Discord name', about: 'Puts your name on the fixes you share.', onPress: () => setLinking(true)},
    ],
    pc: () => [
      {key: 'custom', icon: 'plus', label: 'Add a game that isn’t listed', about: 'By its name, then from a folder or a link.', onPress: () => nav.push('add', {mode: 'custom'})},
      {key: 'nexus-games', icon: 'addon', label: 'Games with Nexus mods', about: 'Weapons, maps and fixes from Nexus Mods, put in from here.', onPress: () => openCatalog(nav, {section: 'mods', part: 'nexus'})},
      {key: 'tvsound', icon: 'tv', label: 'Game sound on the TV too', on: Boolean(prefs.tvSound), about: 'From the next start of a game.', onPress: () => { const on = !prefs.tvSound; setPref('tvSound', on); attempt(() => refreshSound(undefined, on)); }},
      // Steam online (G3, features.txt online-steam): Playden's three choices for Valve's client beside a game.
      ...(onlineFeature() ? [
        {key: 'steam-keep', icon: 'home', label: 'Steam online: sign in from Home too', on: Boolean(prefs.steamKeep), about: 'Your Steam session then stays in that game’s folder.', onPress: () => { const on = !prefs.steamKeep; setPref('steamKeep', on); if (!on) clearAllSignIns(gameTitles()); }},
        {key: 'steam-notice', icon: 'person', label: 'Steam online: say who’s signed in', on: prefs.steamNotice !== false, about: 'The account’s name as a game starts.', onPress: () => setPref('steamNotice', prefs.steamNotice === false)},
        {key: 'steam-invisible', icon: 'eyeoff', label: 'Steam online: appear offline', on: Boolean(prefs.steamInvisible), about: 'Friends don’t see you playing.', onPress: flip('steamInvisible')},
      ] : []),
    ],
    psvr: () => [
      helper.autoload.possible ? {key: 'tgovr', icon: 'play', label: 'Start TGOVR with the console', on: helper.autoload.on, about: 'TGOVR runs PS4 PS VR games on PS VR2.',
        onPress: () => attempt(() => { const on = !helper.autoload.on; setTgovrAutoload(on); setPref('tgovrAutoload', on); return on; }, on => (on ? 'TGOVR starts with the console' : 'Load TGOVR by hand from the next start'))} : null,
      {key: 'hands', icon: 'person', label: 'Hand tracking', on: helper.hands, about: 'From the next game you start. A few games crash with it on.', onPress: () => attempt(() => setHands(!helper.hands), on => (on ? 'Hand tracking on' : 'Hand tracking off'))},
    ],
    quest: () => [
      meta ? {key: 'quest-meta', icon: 'person', label: 'Meta', value: meta.alias, about: 'Quest store games start with this account.', onPress: () => focusKey('setside:accounts')}
        : {key: 'quest-meta', icon: 'person', label: 'Sign in to Meta', about: 'Quest store games need it to start.', onPress: () => nav.push('add', {mode: 'meta'})},
    ],
    streaming: () => [
      {key: 'stream', icon: 'cast', label: 'Stream to a headset', value: streamDetail(), about: 'Play this PS5’s PC games on a Quest over Wi-Fi.', onPress: () => nav.push('stream')},
      {key: 'sfpc', icon: 'server', label: 'Stream from PC', about: 'PS VR2 as your PC’s headset. Start the WiVRn server on the PC first.', onPress: () => streamFromPcNow(nav)},
      {key: 'sfpc-address', icon: 'globe', label: 'PC to stream from', value: prefs.sfpcAddress || 'Finds it on its own', about: 'Only needed when it isn’t found.', onPress: () => { askPcAddress(nav, prefs.sfpcAddress || ''); }},
    ],
    view: () => [
      ...(vrViewPossible() ? [
        {key: 'vrview', icon: 'vr2', label: 'VR view', choices: VR_VIEWS, at: vrView(), onSet: pickView,
          about: viewNow().about + (waitsForStart() ? ' It’s around you from the next start, once you put on PS VR2.' : roomRunning() && vrView() !== 'off' ? ' Hold OPTIONS on a Sense controller to face it again.' : ''),
          card: ROOM_PICTURES[vrView()] ? <Image source={ROOM_PICTURES[vrView()]} className="w-[286px] h-[161px] rounded-xl" /> : null},
        vrView() !== 'off' ? {key: 'vrview-gaze', icon: 'eye', label: 'Eye-tracked detail', on: prefs.vrGaze !== false, about: 'The room is sharpest where you look. Your eyes never press anything.', onPress: () => selectGaze(prefs.vrGaze === false)} : null,
      ] : []),
      {key: 'perf', icon: 'speed', label: 'Performance view', choices: PERF_WORDS.map((label, value) => ({value, label: label[0].toUpperCase() + label.slice(1)})), at: helper.perf, onSet: value => attempt(() => setPerfView(value)), about: 'In every game.'},
      {key: 'rumble', icon: 'rumble', label: 'Rumble in games', choices: [...RUMBLE_STEPS].reverse().map(value => ({value, label: value ? `${value}%` : 'Off'})), at: helper.rumble, onSet: value => attempt(() => setRumbleStrength(value)), about: 'From the next game you start.'},
    ],
    storage: () => space.map(drive => ({key: `drive-${drive.key}`, icon: 'drive', label: drive.label, value: drive.total ? `${size(drive.free)} free` : '', on: drive.key === preferredDrive(space).key,
      about: `New games go here when it’s on. ${drive.total ? `${size(drive.free)} free of ${size(drive.total)}.` : ''}`, onPress: () => { chooseDrive(drive); showToast(`New games go to ${drive.label}`); }})),
    fixes: () => {
      const sent = sentFixes();
      return sent.length ? sent.map(({key, id, state}) => ({key: `fix-${id}`, icon: 'sliders', label: gameByKey(key)?.n || 'A game', value: state === 'listed' ? 'In the app' : state === 'refused' ? 'Not taken' : 'Being checked',
        about: state === 'refused' ? 'Its page says why.' : 'What you shared from the game’s page.', onPress: () => (state === 'listed' ? nav.push('mod', {id}) : nav.push('game', {key}))}))
        : [{key: 'no-fixes', icon: 'share', label: 'None yet', about: 'Change a game’s settings until it plays well, then share them from its page.', onPress: () => nav.enterTab('library')}];
    },
    about: () => [
      {key: 'version', icon: 'vr2', label: `Ghost VR ${VERSION_LABEL}`, about: `${String(GAMES.length).replace(/\B(?=(\d{3})+(?!\d))/g, ',')} VR games. List of ${BUILT}, fixes ${fixesVersion()}.`, onPress: () => nav.push('news')},
      {key: 'news', icon: 'bell', label: 'What’s new', about: 'What each version changed.', onPress: () => nav.push('news')},
      {key: 'check', icon: 'shield', label: 'Check this PS5', about: 'Whether everything VR needs is here.', onPress: () => nav.push('check')},
      {key: 'guide', icon: 'note', label: 'Guide', about: 'How each kind of game gets on this PS5.', onPress: () => nav.push('beta')},
      {key: 'coffee', icon: 'heart', label: 'Buy me a coffee', about: 'Scan it with your phone.', onPress: () => {}, card: (
        <View className="gap-[8px]"><Image source={donateQr} className="w-[120px] h-[120px]" /><Text className="font-semi text-[13px] text-muted">buymeacoffee.com/theghostonline</Text></View>)},
    ],
  };
  const values = useMemo(() => standing({steam, meta, nexus, space, helper}), [steam, meta, nexus, space, helper, prefs]);
  const current = SECTIONS.find(item => item.key === section);
  const shown = rows[section]().filter(Boolean);
  const card = shown.find(row => row.key === about?.key) || shown[0];
  const waiting = waitsForStart();   // a room picked in VR view: the button that restarts Ghost VR for it, whichever section is open
  const paneX = CONTENT_X + SIDE_W + GAP, paneW = view.w - paneX - CONTENT_X - CARD_W - GAP;
  const side = `setside:${section}`;
  return (
    <FocusScope restoreFocus focusKey="screen-settings" inert={covered} onBack={() => { focusKey('tab:settings'); return true; }}
      onAction={action => { if (action !== 'square' || !waiting) return false; restart(); return true; }}>
      <View className="absolute inset-0">
        {loft ? <>
          <View pointerEvents="none" className="absolute rounded-[22px] bg-ink/95" style={{left: px(CONTENT_X - 9), top: px(TOP - 4), width: px(SIDE_W + 18), bottom: px(HINTS_H - 8)}} />
          <View pointerEvents="none" className="absolute rounded-[22px] bg-panel/95" style={{left: px(paneX - 10), top: px(TOP - 4), width: px(paneW + 20), height: px(Math.min(view.h - TOP, 58 + shown.length * (ROW_H + 8)))}} />
        </> : <Shade kind="list" />}
        <FocusScope focusKey="settings-rail" restoreFocus>
          <View className="absolute" style={{left: px(CONTENT_X), top: px(TOP)}}>
            <SideCards groups={GROUPS} values={values} selected={section} onPick={pick} prefix="setside" entry={shown[0] ? `set:${shown[0].key}` : undefined} room={view.h - TOP - HINTS_H} />
          </View>
        </FocusScope>
        <Text className="absolute font-heavy text-[22px] text-snow" style={{left: px(paneX), top: px(TOP)}}>{current.label}</Text>
        <FocusScope key={section} focusKey="settings-pane" onBack={() => { focusKey(side); return true; }}>
          <ScrollView className="absolute bottom-0" style={{top: px(TOP + 40), left: px(paneX), width: px(paneW + 4)}}>
            <View className="gap-[8px] pb-[120px]">{shown.map((row, i) => <OptionRow key={row.key} row={row} width={paneW} left={side} down={waiting && i === shown.length - 1 ? 'settings-restart' : undefined} onFocus={onRow} />)}</View>
          </ScrollView>
        </FocusScope>
        <View className="absolute" style={{right: px(CONTENT_X), top: px(TOP + 40), ...(loft ? {borderRadius: px(16), backgroundColor: `${COLOR.ink}f5`} : null)}} pointerEvents="none"><About row={card} /></View>
        {loft ? null : <HintBar items={[['shoulders', 'Tabs'], ['triangle', 'Search']]} />}
        {waiting ? (
          <View className="absolute" style={{right: px(CONTENT_X), bottom: px(loft ? 14 : HINTS_H)}}>
            <Button primary icon="play" label="Restart Ghost VR" focusKey="settings-restart" onPress={restart} glyph={<KeyGlyph name="square" color={PANE_INK} />}
              nextFocusUp={`set:${last.row || shown.at(-1)?.key}`} nextFocusLeft={`set:${last.row || shown.at(-1)?.key}`} />
          </View>
        ) : null}
        {linking ? <LinkDiscordDialog onClose={stopLinking} /> : null}
      </View>
    </FocusScope>
  );
});
export {ROW_H};
