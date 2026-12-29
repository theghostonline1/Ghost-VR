// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Ghost VR: every VR game for PS VR2 in one app. The splash, then the shell: a backdrop lit by the focused game, the
// tabs (Home, Catalog, Library, Downloads, Settings) and the pages over them. What the app does on its own at start
// comes after its first screen is up, one thing at a time.
import './src/data/netguard.js';
import {useCallback, useEffect, useRef, useState, useSyncExternalStore} from 'react';
import {AppRegistry, View, AnimatePresence, useController} from '@ps5-react/core';
import {Ground, Splash} from './splash.jsx';
import {applyVolumes, cue, sound, startMusic, useFeedback} from './sounds.js';
import {Navigator, useNav} from './src/ui/nav.jsx';
import {TopBar} from './src/ui/topbar.jsx';
import {followHeadset} from './src/ui/loft.js';
import {FocusBridge} from './src/ui/focus.jsx';
import {Backdrop} from './src/ui/backdrop.jsx';
import {Toast, useToast} from './src/ui/kit.jsx';
import {lookVersion, subscribeLook} from './src/ui/look.js';
import {HomeScreen} from './src/screens/home.jsx';
import {CatalogScreen, ListScreen} from './src/screens/catalog.jsx';
import {SortScreen} from './src/screens/sort.jsx';
import {LibraryScreen} from './src/screens/library.jsx';
import {DownloadsScreen} from './src/screens/downloads.jsx';
import {SearchScreen} from './src/screens/search.jsx';
import {OptionsScreen} from './src/screens/options.jsx';
import {SurpriseScreen, surprise} from './src/screens/surprise.jsx';
import {SettingsScreen} from './src/screens/settings.jsx';
import {NewsScreen} from './src/screens/news.jsx';
import {ShotsScreen} from './src/screens/shots.jsx';
import {CheckScreen} from './src/screens/check.jsx';
import {CustomizeScreen} from './src/screens/customize.jsx';
import {GameScreen} from './src/screens/game.jsx';
import {ModScreen} from './src/screens/mod.jsx';
import {NexusScreen} from './src/screens/nexus.jsx';
import {NexusModScreen} from './src/screens/nexusmod.jsx';
import {MakerScreen} from './src/screens/maker.jsx';
import {KeyboardScreen} from './src/screens/keyboard.jsx';
import {AddScreen} from './src/screens/add.jsx';
import {appEvents, showToast} from './src/app/events.js';
import {getJobs, subscribeJobs} from './src/data/jobs.js';
import {gameByKey, gameByPs5} from './src/catalog/index.js';
import {getState, note, prefs, setPref} from './src/data/state.js';
import {restoreSteam, steamState, subscribeSteam} from './src/data/steam.js';
import {recheckReframeworkBuilds, recheckSteamStubs} from './src/data/install.js';
import {watchWorks} from './src/data/works.js';
import {installedGames, installInfo, refreshInstalled} from './src/data/console.js';
import {gameToConfirm} from './src/data/confirm.js';
import {BetaScreen} from './src/screens/beta.jsx';
import {StreamScreen} from './src/screens/stream.jsx';
import {VERSION} from './src/version.js';
import {refreshFixes} from './src/data/fixes.js';
import {refreshNexus} from './src/data/nexus.js';
import {refreshFeed} from './src/data/modfeed.js';
import {refreshCharts} from './src/data/charts.js';
import {warmNames} from './src/data/find.js';
import {finishFileMods} from './src/data/ps5files.js';
import {modById, pulledHere, titleOf} from './src/data/community.js';
import {checkSent} from './src/data/sharefix.js';
import {resumeEboot, saveCrashes} from './src/data/reports.js';
import {writeTgovrProfiles, applyAutoloadDefault, settleSwapDefaults, tgovrStale, TGOVR_STALE} from './src/data/tgovr.js';
import {applyRuntimeFix, refreshAddon} from './src/data/tiles.js';
import {refreshUpscaling} from './src/data/upscaling.js';
import {refreshFace, updateInBackground} from './src/data/update.js';

// the games with a tile of their own, as upscaling.js looks them over
const tiledGames = () => installedGames().map(game => ({game, title: installInfo(game)?.tile})).filter(one => one.title);

const SCREENS = {
  home: HomeScreen, catalog: CatalogScreen, library: LibraryScreen, downloads: DownloadsScreen, settings: SettingsScreen,
  search: SearchScreen, list: ListScreen, sort: SortScreen, options: OptionsScreen, surprise: SurpriseScreen,
  game: GameScreen, mod: ModScreen, maker: MakerScreen, keyboard: KeyboardScreen, add: AddScreen, beta: BetaScreen, stream: StreamScreen,
  nexus: NexusScreen, nexusMod: NexusModScreen, news: NewsScreen, shots: ShotsScreen, check: CheckScreen, customize: CustomizeScreen,
};

// The welcome's short card (screens/beta.jsx), over Home on the app's first start only. An update no longer
// brings it back (Discord suggestion 12-12); the whole guide is in Settings > About.
function WelcomeNotice() {
  const nav = useNav();
  const shown = useRef(false);
  useEffect(() => {
    if (shown.current) return;
    shown.current = true;
    const seen = getState().prefs.welcomeSeen;
    if (seen !== VERSION) setPref('welcomeSeen', VERSION);
    if (!seen) nav.push('beta', {brief: true});
  }, [nav]);
  return null;
}

// A mod on this console that was taken off the list since: said once, and on its game's page until it's out
function sayPulled() {
  const seen = prefs.pulledSeen || [];
  const mods = pulledHere().filter(mod => !seen.includes(mod.id));
  if (!mods.length) return;
  setPref('pulledSeen', [...seen, ...mods.map(mod => mod.id)].slice(-50));
  showToast(`${titleOf(mods[0])} for ${mods[0].game.n} was taken off the list. Its page says why.`, {error: true});
}

// A PS5 game's mod that went in while Ghost VR was closed (data/ps5files.js): how it went, or that it's still going in
function sayFileMods(told = false) {
  let busy = null;
  for (const {id, state, text} of finishFileMods()) {
    const game = gameByPs5(id), mod = modById(text), title = mod ? titleOf(mod) : 'The mod';
    if (state === 'ok') showToast(`${title} is in. It’s there from the next time ${game?.n || 'the game'} starts.`);
    else if (state === 'fail') showToast(`The mod for ${game?.n || id} didn’t go in: ${text}`, {error: true});
    else busy = `${title} is still going into ${game?.n || 'the game'}. You can keep using Ghost VR.`;
  }
  if (busy && !told) showToast(busy);
  if (busy) setTimeout(() => sayFileMods(true), 5000);
  else if (told) refreshInstalled();   // its page shows it's in
}

// What became of a fix this console shared (data/sharefix.js): said once; the game's page has the reason too
async function saySent() {
  for (const {key, ok} of await checkSent()) {
    const name = gameByKey(key)?.n || 'a game';
    showToast(ok ? `Your fix for ${name} is in the app for everyone now. Thank you.` : `Your fix for ${name} wasn’t taken. Its page says why.`);
  }
}

// The TGOVR that's running isn't this app's (data/tgovr.js tgovrStale): said once for each TGOVR start it sees
function TgovrCheck() {
  const said = useRef(false);
  useEffect(() => {
    if (said.current) return;
    said.current = true;
    const id = setTimeout(() => {
      try {
        const {running, wanted, stale} = tgovrStale();
        if (!stale) return;
        const seen = `${running}/${wanted}`;
        if (getState().prefs.tgovrStaleSeen === seen) return;
        setPref('tgovrStaleSeen', seen);
        showToast(TGOVR_STALE, {error: true});
      } catch { /* the next start looks again */ }
    }, 3000);
    return () => clearTimeout(id);
  }, []);
  return null;
}

// A game that got a fix and was played since the app last started: its page asks "did it work?" (data/confirm.js)
function FixCheck() {
  const nav = useNav();
  const looked = useRef(false);
  useEffect(() => {
    if (looked.current) return;
    looked.current = true;
    const id = setTimeout(async () => {
      try {
        const installed = installedGames().map(game => ({key: game.k, tile: installInfo(game)?.tile}));
        const due = await gameToConfirm(installed);
        if (due) nav.push('game', {key: due.key, confirm: due.since, fix: due.fix});
      } catch { /* the next start looks again */ }
    }, 4000);
    return () => clearTimeout(id);
  }, [nav]);
  return null;
}

// The buttons the navigator doesn't hear of: R3 picks a game at random, the touchpad searches.
function Shortcuts() {
  const nav = useNav();
  useController(action => {
    const top = nav.top();
    if (top === 'keyboard') return;   // a question is being answered
    if (action === 'touchpad') { if (nav.search()) sound('search'); }
    else if (action === 'r3') { if (top !== 'surprise') sound('surprise'); surprise(nav); cue(undefined); }
  });
  return null;
}

// A finished job chimes once, says so, and makes its game show up as on this console.
function JobWatch() {
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  const seen = useRef(new Set());
  useEffect(() => {
    for (const job of jobs) {
      if (seen.current.has(job.id) || (job.state !== 'done' && job.state !== 'failed')) continue;
      seen.current.add(job.id);
      if (job.state === 'done') {
        sound('done');
        // a job can bring its own words (a payload mod's Install VR and Remove VR, screens/game.jsx)
        showToast(job.detail?.done || (job.source === 'remove' ? `${job.name} is removed` : `${job.name} is ready`));
        refreshInstalled();
      } else if (job.error !== 'Cancelled') {
        showToast(`${job.name}: ${job.error}`, {error: true, quiet: true});
        sound('failed');
      }
    }
  }, [jobs]);
  return null;
}

// Installed PC games' programs checked for Steam's DRM again (install.js recheckSteamStubs): a little after
// start, when no install is running, and whenever a Steam sign-in begins, since that can show a copy from a
// folder is the player's own. No Reinstall VR press needed after an update.
function useStubChecks() {
  useEffect(() => {
    let running = false, stopped = false, was = steamState().signedIn, timer = null;
    const run = async () => {
      if (running || stopped) return;
      if (getJobs().some(job => job.state === 'running' || job.state === 'queued')) { timer = setTimeout(run, 15000); return; }
      running = true;
      try { if ((await recheckSteamStubs()).length) refreshInstalled(); } catch { /* the next start looks again */ }
      // A copy moved to REFramework's TDB49 build loses RE7 VR Reloaded before its next run, not at the app's next start (364).
      try { const moved = await recheckReframeworkBuilds(); if (moved.length) { refreshAddon(moved); refreshInstalled(); } } catch { /* the next start looks again */ }
      running = false;
    };
    timer = setTimeout(run, 8000);
    const off = subscribeSteam(() => { const now = steamState().signedIn; if (now && !was) run(); was = now; });
    return () => { stopped = true; clearTimeout(timer); off(); };
  }, []);
}

// What the app does on its own once its first screen is up, in this order and one after the other, each starting when the
// app has had a moment to draw. One that fails is written down and the next goes on.
const CHORES = [
  ['music', () => startMusic()],
  ['crashes', async () => { await saveCrashes(); await applyRuntimeFix(); await refreshUpscaling(tiledGames()); }],
  ['steam', () => restoreSteam()],
  ['works', () => watchWorks()],
  ['names', () => warmNames()],
  ['swap', () => settleSwapDefaults()],
  ['profiles', () => writeTgovrProfiles()],
  ['autoload', () => applyAutoloadDefault()],
  ['fixes', async () => { await refreshFixes(); writeTgovrProfiles(); }],
  ['feed', () => refreshFeed()],
  ['mods', () => { sayFileMods(); sayPulled(); }],
  ['charts', () => refreshCharts()],
  ['sent', () => saySent()],
  ['nexus', () => refreshNexus()],
  // The app updates itself out of the way (data/update.js); an eboot.bin a report was sending goes on (data/reports.js).
  ['update', async () => { await refreshFace(); await updateInBackground(); }],
  ['eboot', () => resumeEboot()],
];
const FIRST_MS = 900, BETWEEN_MS = 60;

function useChores() {
  useEffect(() => {
    let stopped = false;
    const wait = ms => new Promise(resolve => { setTimeout(resolve, ms); });
    (async () => {
      await wait(FIRST_MS);
      for (const [name, run] of CHORES) {
        if (stopped) return;
        try { await run(); } catch (error) { note(`start ${name}: ${error?.message || error}`); }
        await wait(BETWEEN_MS);
      }
    })();
    return () => { stopped = true; };
  }, []);
}

const START_TABS = new Set(['home', 'catalog', 'library']);

function Shell() {
  useEffect(followHeadset, []);
  const [toast, showToast] = useToast();
  useStubChecks();
  useChores();
  useEffect(() => appEvents.on('toast', ({message, ...options}) => {
    if (!options.quiet) sound(options.error ? 'warn' : 'notice');
    showToast(message, options);
  }), [showToast]);
  const chrome = useCallback((tab, select) => <TopBar tab={tab} onSelect={select} />, []);
  // A new theme or size draws everything again from here, back where it was.
  const look = useSyncExternalStore(subscribeLook, lookVersion);
  const last = useRef(START_TABS.has(prefs.startTab) ? prefs.startTab : 'home');
  const keep = useCallback(tab => { last.current = tab; }, []);
  return (
    <View key={look} className="absolute inset-0">
      <Backdrop />
      <FocusBridge />
      <Navigator screens={SCREENS} chrome={chrome} initialTab={last.current} onTabChange={keep}>
        <Shortcuts />
        {look ? null : <WelcomeNotice />}
        <JobWatch />
        <FixCheck />
        <TgovrCheck />
      </Navigator>
      <Toast toast={toast} />
    </View>
  );
}

function App() {
  useFeedback();
  const [phase, setPhase] = useState('splash');
  const [ground, setGround] = useState(true);   // until the shell's own backdrop is up
  const done = useCallback(() => setPhase('main'), []);
  useEffect(() => { applyVolumes(0); sound('welcome'); }, []);
  useEffect(() => {
    if (phase !== 'main') return undefined;
    const id = setTimeout(() => setGround(false), 600);
    return () => clearTimeout(id);
  }, [phase]);
  return (
    <View className="w-screen h-screen bg-ink">
      {ground ? <Ground /> : null}
      <AnimatePresence mode="wait">
        {phase === 'splash' ? <Splash key="splash" onDone={done} /> : <Shell key="main" />}
      </AnimatePresence>
    </View>
  );
}

AppRegistry.registerComponent('ghost-vr', () => App);
