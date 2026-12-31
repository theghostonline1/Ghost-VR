// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What every screen with mods shares: a mod's state icons, what can be done with it on this console (one hook, so the
// Mods tab's banner and the mod's page offer the same), its maker's links as codes for a phone, and the rows a game's
// page lists its mods in.
import {memo, useEffect, useState, useSyncExternalStore} from 'react';
import {View, Text} from '@ps5-react/core';
import {Button, COLOR, Icon} from './kit.jsx';
import {GlassIcon} from './badges.jsx';
import {Dialog} from './dialog.jsx';
import {QrCode} from './qr.jsx';
import {useNav} from './nav.jsx';
import {isConsoleGame} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {KIND, byOf, creditOf, goesIn, hasUpdate, inItsPlace, marksOf, modById, modsFor, stateOf, titleOf} from '../data/community.js';
import {feedVersion, pickMod, pickedMod, refreshFeed, subscribeFeed} from '../data/modfeed.js';
import {applyFix, fixBlocker, sentFix, takeBackFix, undoFix, usedFix} from '../data/sharefix.js';
import {subscribeInstalled} from '../data/console.js';
import {subscribeWorks} from '../data/works.js';
import {consoleFirmware} from '../data/reports.js';
import {enqueue, getJobs, subscribeJobs} from '../data/jobs.js';
import {uevrPack, uevrSetupBehind, uevrSetupLines} from '../data/uevr.js';
import {PM_MISSING, firmwareMismatch, lastSession, lookNewest, modStatus, newerThan, pmState, supports} from '../data/payloadmods.js';
import {appStatus} from '../data/apps.js';
import {NO_SHADOWMOUNT, closesFor, fileModBlocker, fileModIn, gameFiles, hasExtra} from '../data/ps5files.js';
import {modSetFor, removeMods, setIn, setMods} from '../data/titlemods.js';
import {qrOf} from '../data/qr.js';
import {note, subscribe} from '../data/state.js';
import {showToast} from '../app/events.js';
import {playGame} from './play.js';

let firmware;
/** This console's firmware, read once. */
export const hereFirmware = () => (firmware ??= consoleFirmware() || '');

const MARK = {
  here: {icon: 'ps5', color: COLOR.white},
  update: {icon: 'download', color: COLOR.white},
  works: {icon: 'check', color: '#5be39b'},
  warning: {icon: 'warning', color: '#ffc94d'},
};
/** In place here or in place with a newer version out, community tested, and a warning: made for another firmware, or taken off the list. */
export function ModMarks({mod, size = 'md'}) {   // not memo'd: the same mod's marks change with an install
  return <>{marksOf(mod, hereFirmware()).map(mark => <GlassIcon key={mark} {...MARK[mark]} size={size} />)}</>;
}

/** Redraws with whatever changes a mod: installs, the feed, what players say, the app's own settings. */
export function useModUpdates() {
  const [version, setVersion] = useState(0);
  useEffect(() => {
    const bump = () => setVersion(v => v + 1);
    const offs = [subscribeInstalled, subscribeWorks, subscribe, subscribeFeed].map(sub => sub(bump));
    return () => offs.forEach(off => off());
  }, []);
  return version + feedVersion();
}

/** "1,240" */
export const countText = n => String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ',');
const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
export const dayText = day => (day ? `${Number(day.slice(8, 10))} ${MONTHS[Number(day.slice(5, 7)) - 1]} ${day.slice(0, 4)}` : '');
/** Whose it is, for which game, which release, how many got it. */
export function factsOfMod(mod) {
  return [creditOf(mod), titleOf(mod) === mod.game.n ? '' : mod.game.n, mod.tag, mod.pop ? `${countText(mod.pop)} downloads` : '', dayText(mod.updated)]
    .filter(Boolean).join('  ·  ');
}

/**
 * What can be done with a mod here: {game, here, state, job, color, primary, others, lines}. `primary` and each of
 * `others` are {key, icon, label, onPress, lit?, sure?}; `lines` are [text, tone] with tone warn, lit or soft. A press
 * with `sure` asks to be pressed again, in those words if it has any.
 */
export function useMod(mod, {look = false} = {}) {
  const nav = useNav();
  const updates = useModUpdates();
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  const [busy, setBusy] = useState(false);
  const [tick, setTick] = useState(0);
  const [newest, setNewest] = useState(null);
  const recipe = mod?.kind === 'payload' || mod?.kind === 'app' ? mod.install : null;
  useEffect(() => {
    setNewest(null);
    if (!recipe || !look) return undefined;
    let live = true;
    lookNewest(recipe).then(release => { if (live) setNewest(release); });
    return () => { live = false; };
  }, [recipe, look]);
  // What a PS5 game is here (a folder, an image, a package; its version): asked when the mod's page opens, and after a job.
  const [files, setFiles] = useState(null);
  const title5 = mod?.kind === 'ps5files' && look ? stateOf(mod).here?.id : null;
  const settled = jobs.filter(one => one.state === 'done' || one.state === 'failed').length;
  useEffect(() => {
    if (!title5) { setFiles(null); return undefined; }
    let live = true;
    gameFiles(title5).then(found => { if (live) setFiles(found); }, error => note(`modinfo ${title5}: ${error.message}`));
    return () => { live = false; };
  }, [title5, settled]);
  const play = playGame;
  if (!mod || updates < 0 || tick < 0) return null;

  const {game, here, state} = stateOf(mod);
  const color = typeOf(game).color;
  const job = jobs.find(j => j.key === game.k && (j.state === 'queued' || j.state === 'running')) || null;
  const last = jobs.filter(j => j.detail.mod === mod.id && (j.state === 'failed' || j.state === 'done')).pop();
  const failed = last?.state === 'failed' ? last : null;   // this mod's own last try, not another's of the same game
  const others = [], lines = [];
  let primary = null;
  const title = titleOf(mod);
  const replaces = here && mod.kind !== 'settings' ? inItsPlace(mod) : null;
  const pick = () => pickMod(mod.kind, game.k, mod.own ? null : mod.id);
  // Picked for this install; when it fails, the mod that was picked before is again.
  const pickFor = detail => {
    const was = pickedMod(mod.kind, game.k);
    pick();
    return {...detail, mod: mod.id, undo: () => pickMod(mod.kind, game.k, was)};
  };
  const playButton = {key: 'play', icon: 'play', label: game.t === 'psvr' ? 'Play in VR' : 'Play', onPress: () => play(game)};
  const installLabel = replaces ? `Use instead of ${titleOf(replaces) === game.n ? 'the UEVR profile' : titleOf(replaces)}` : 'Install';
  if (replaces) lines.push([`${titleOf(replaces) === game.n ? `${replaces.by}’s UEVR profile` : titleOf(replaces)} is in now and comes out first.`, 'warn']);

  if (mod.kind === 'app') {   // it doesn't go in a game: it is the game
    const install = () => enqueue(game, 'appmod', {mod: mod.id});
    const has = appStatus(recipe), update = newerThan(has, newest);
    if (!here) {
      primary = {key: 'install', icon: 'download', label: 'Install', onPress: install};
      if (recipe.needs) lines.push([recipe.needs, 'soft']);
    } else {
      primary = playButton;
      if (has.installed) others.push({key: 'update', icon: update ? 'download' : 'refresh', label: update ? `Update to ${update.tag}` : 'Reinstall', lit: update ? color : null, onPress: install});
      if (has.ours) others.push({key: 'remove', icon: 'close', label: 'Remove', sure: true, onPress: () => enqueue(game, 'appmod-remove', {mod: mod.id, fresh: here.fresh, done: `${mod.name} is removed.`})});
      lines.push([`${mod.name}${has.tag ? ` ${has.tag}` : ''} is installed.`, 'lit']);
    }
  } else if (!here) {
    const pc = !isConsoleGame(game), fix = mod.kind === 'settings';
    primary = {key: 'game', icon: pc ? 'download' : 'info', label: pc ? `Get ${title === game.n ? 'the game' : game.n}` : 'See the game',
      onPress: () => { pick(); nav.push('game', {key: game.k}); }};
    lines.push([pc ? fix ? `Add ${game.n} first, then use the fix.` : `The mod goes in when you add ${game.n}.`
      : `Install your own ${game.n} first${(game.i?.ps5 || game.i?.ps4 || []).length ? ` (${(game.i?.ps5 || game.i?.ps4).slice(0, 3).join(', ')})` : ''}.`, 'soft']);
  } else if (mod.kind === 'payload') {
    const on = state === 'on';
    const done = `${mod.name} is running. Turn the PS VR2 on, then start ${game.n}.`;
    const install = () => enqueue(game, 'payloadmod', pickFor({id: here.id, done}));
    const pm = pmState(recipe);
    if (!supports(recipe, here.id)) {
      lines.push([`${mod.name} works with ${recipe.titles.join(', ')}${recipe.version ? ` version ${recipe.version}` : ''} only. This console has ${here.id}.`, 'warn']);
      primary = playButton;
    } else {
      const wrong = firmwareMismatch(recipe, hereFirmware());
      if (wrong) lines.push([`Made for firmware ${recipe.firmware.join(' or ')}. This console is on ${wrong}, so VR stays off.`, 'warn']);
      if (!pm.present) lines.push([PM_MISSING, 'warn']);
      if (on) {
        const has = modStatus(recipe);
        const update = newerThan(has, newest);
        primary = playButton;
        others.push({key: 'update', icon: update ? 'download' : 'refresh', label: update ? `Update to ${update.tag}` : 'Reinstall', lit: update ? color : null, onPress: install});
        others.push({key: 'remove', icon: 'close', label: 'Remove', sure: true, onPress: () => enqueue(game, 'payloadmod-remove', {id: here.id,
          done: `${mod.name} is removed. Restart the console to end it.`})});
        lines.push([`${mod.name}${has.tag ? ` ${has.tag}` : ''} is installed${pm.autoload ? ' and starts with the console' : '. Load it from Payload Manager after each start'}.`, 'lit']);
        const session = lastSession(recipe);
        if (session) lines.push([`Last time with ${mod.name}: ${session}.`, 'soft']);
      } else {
        primary = {key: 'install', icon: 'download', label: installLabel, onPress: install};
      }
    }
  } else if (mod.kind === 'ps5files') {
    const recipe5 = mod.install, put = state === 'none' ? null : fileModIn(here.id);
    const why = fileModBlocker(title, recipe5, here.id, files);
    const closes = closesFor(recipe5, files);
    const {extra} = recipe5, extraIn = hasExtra(recipe5, put);   // a part of it the player chooses: the Russian voices
    const install = (wants = extraIn) => enqueue(game, 'filemod', pickFor({id: here.id, name: title, closes, extra: wants, done: `${title} is in from the next start.`}));
    const sure = closes ? 'Press again to close Ghost VR and install' : undefined;
    const remove = {key: 'remove', icon: 'close', label: 'Remove', sure: true, onPress: () => enqueue(game, 'filemod-remove', {id: here.id, mod: mod.id,
      done: `${title} is out. ${game.n} is as it was made.`})};
    if (state === 'off') {
      lines.push(['It didn’t finish going in. Install it again or remove it before you play.', 'warn']);
      primary = why ? playButton : {key: 'install', icon: 'download', label: 'Install again', sure, onPress: () => install()};
      others.push(remove);
    } else if (state === 'on') {
      const newer = hasUpdate(mod);
      primary = playButton;
      if (files?.version && put.version && files.version !== put.version) {
        lines.push([`Made for ${put.version}, and the game is ${files.version} now. ${newer && !why ? 'Update' : 'Remove'} it before you play.`, 'warn']);
      } else lines.push([`${title} is in.`, 'lit']);
      if (why) lines.push([why, 'warn']);
      else others.push({key: 'update', icon: newer ? 'download' : 'refresh', label: newer ? mod.tag ? `Update to ${mod.tag}` : 'Update' : 'Reinstall', lit: newer ? color : null, sure, onPress: () => install()});
      if (extra && !why && !newer) others.push({key: 'extra', icon: 'audio', label: `${extraIn ? 'Take out' : 'Add'} ${extra.label}`, onPress: () => install(!extraIn)});
      others.push(remove);
    } else {
      if (why) lines.push([why, 'warn']);
      primary = why ? playButton : {key: 'install', icon: 'download', label: installLabel, sure, onPress: () => install()};
      if (extra && !why) others.push({key: 'extra', icon: 'audio', label: `Install with ${extra.label}`, sure, onPress: () => install(true)});
      if (!why && files?.backport && !replaces) lines.push(['Goes in beside the backport you have.', 'soft']);
    }
    if (files?.shadowmount === false && (state === 'on' || !why)) lines.push([NO_SHADOWMOUNT, 'warn']);
    if (closes && !why) lines.push(['Ghost VR closes while it goes in, then opens again.', 'soft']);
  } else if (mod.kind === 'ps4files') {
    const set = modSetFor(here.id, {[mod.id]: mod.install});
    const apply = async on => {
      if (busy || !set) return;
      setBusy(true);
      if (on && state === 'none') showToast(`Downloading ${title} for ${game.n}`);
      try {
        if (on) pick();
        const now = await setMods(set, on);
        showToast(now === 'on' ? `${title} is on from the next start` : `${title} is off from the next start`);
      } catch (error) { showToast(error.message, {error: true}); } finally { setBusy(false); setTick(t => t + 1); }
    };
    if (!set) {
      lines.push([`Works with ${mod.install.titles.join(', ')}. This console has ${here.id}.`, 'warn']);
      primary = playButton;
    } else if (state === 'none') {
      primary = {key: 'install', icon: 'download', label: busy ? 'Downloading…' : installLabel, onPress: () => apply(true)};
    } else {
      const old = setIn(here.id)?.sha256 !== mod.install.sha256;
      primary = playButton;
      if (old) others.push({key: 'update', icon: 'download', label: busy ? 'Downloading…' : 'Update', lit: color, onPress: () => apply(true)});
      others.push({key: 'switch', icon: 'sliders', label: state === 'on' ? 'On' : 'Off', lit: state === 'on' ? color : null, onPress: () => apply(state !== 'on')});
      others.push({key: 'remove', icon: 'close', label: 'Remove', sure: true, onPress: () => {
        removeMods(here.id);
        setTick(t => t + 1);
        showToast(`${title} is removed`);
      }});
    }
  } else if (mod.kind === 'pcfiles' || mod.kind === 'uevr') {
    const install = () => enqueue(game, 'vr', pickFor({path: here.path}));
    if (state === 'on') {
      const newer = hasUpdate(mod), behind = newer || (mod.kind === 'uevr' && uevrSetupBehind(mod.install, here));
      primary = playButton;
      others.push({key: 'update', icon: behind ? 'download' : 'refresh', label: newer && mod.tag ? `Update to ${mod.tag}` : behind ? 'Update VR' : 'Reinstall VR', lit: behind ? color : null, onPress: install});
      const own = here.source === 'folder';
      others.push({key: 'remove', icon: 'close', label: own ? 'Remove' : 'Remove with the game', sure: true,
        onPress: () => enqueue(game, 'remove', {path: here.path, tile: here.tile, source: here.source})});
      if (here.version) lines.push([`${title === game.n ? 'The profile' : title} is in${mod.kind === 'pcfiles' ? ` (${here.version})` : ''}.`, 'lit']);
      if (mod.kind === 'uevr' && !newer) lines.push(...uevrSetupLines(mod.own ? mod.install : uevrPack(game), here));
    } else {
      primary = {key: 'install', icon: 'download', label: installLabel, onPress: install};
    }
  }
  if (mod.kind === 'settings' && here) {
    // Set at once, or by an install when it's another program or Steam version (data/sharefix.js).
    const other = usedFix(game, here);
    const theirs = other && other.id !== mod.id ? modById(other.id) : null;
    const run = (step, said) => {
      try {
        const next = step();
        if (next) enqueue(game, next.source, {...next.detail, mod: mod.id, done: said});
        else showToast(said);
      } catch (error) { showToast(error.message, {error: true}); }
      setTick(t => t + 1);
    };
    const why = state === 'on' ? '' : fixBlocker(mod.install, game, here);
    if (state === 'on') {
      lines.push([`${game.n} has these settings now.`, 'lit']);
      others.push({key: 'undo', icon: 'back', label: 'Undo', onPress: () => run(() => undoFix(game, here, mod.install), 'The fix is undone from the next start')});
    } else if (why) lines.push([why, 'warn']);
    else if (theirs) lines.push([`Takes the place of the fix ${theirs.maker === mod.maker ? 'in use' : `by ${byOf(theirs)}`}.`, 'soft']);
    primary = state === 'on' || why ? playButton : {key: 'use', icon: 'check', label: theirs ? 'Use this one instead' : 'Use this fix',
      onPress: () => run(() => applyFix(mod, game, here), 'The fix counts from the next start')};
  }
  if (mod.kind === 'settings' && !mod.pulled && sentFix(mod.id)) {
    others.push({key: 'takeback', icon: 'close', label: busy ? 'Taking it off…' : 'Take it off the list', sure: 'Press again to take it off', onPress: async () => {
      if (busy) return;
      setBusy(true);
      try {
        await takeBackFix(mod.id);
        showToast('Your fix is off the list');
        refreshFeed();
      } catch (error) { showToast(error.message, {error: true}); } finally { setBusy(false); }
    }});
  }
  if (mod.pulled) {   // it can be played or taken out, not put in again
    return {game, here, state, job, failed, color, primary: playButton, others: others.filter(one => ['remove', 'switch', 'undo'].includes(one.key)),
      lines: [[`${title} was taken off the list. ${mod.pulled}`, 'warn']], busy};
  }
  return {game, here, state, job, failed, color, primary, others, lines, busy};
}

/** One of a mod's actions as a button; one that can't be undone asks for a second press. */
export function ActionButton({action, main, color, autoFocus, prefix = 'mod'}) {
  const [sure, setSure] = useState(false);
  const press = () => {
    if (action.sure && !sure) { setSure(true); return; }
    setSure(false);
    action.onPress();
  };
  return <Button focusKey={`${prefix}-${main ? 'main' : action.key}`} primary={main} color={color} icon={action.icon} lit={action.lit} autoFocus={autoFocus}
    label={sure ? action.sure === true ? 'Press again to remove' : action.sure : action.label} onPress={press} onBlur={action.sure ? () => setSure(false) : undefined} />;
}

/** A maker's own page as a code for a phone: the PS5 has no browser to open it in. */
export function LinkDialog({title, url, color, onClose}) {
  const code = qrOf(url);
  return (
    <Dialog focusKey="link-dialog" title={title} color={color} onClose={onClose} width={420}>
      <View className="self-center w-[252px] h-[252px] rounded-2xl bg-white items-center justify-center">
        {code ? <QrCode size={code.size} modules={code.modules} box={320} /> : <Icon name="warning" size={40} color={COLOR.bad} />}
      </View>
      <Text numberOfLines={2} className="font-mid text-[14px] leading-[20px] text-soft text-center">{url.replace(/^https:\/\//, '')}</Text>
      <View className="flex-row justify-center"><Button focusKey="link-close" icon="check" label="Done" autoFocus onPress={onClose} /></View>
    </Dialog>
  );
}

const LINKS = [['discord', 'chat', 'Discord'], ['telegram', 'plane', 'Telegram'], ['vk', 'people', 'VK'], ['youtube', 'video', 'YouTube'], ['donate', 'star', 'Support'], ['source', 'layers', 'Source'], ['page', 'globe', 'Web page']];
/** The maker's links that are there, as buttons that show their code: [key, icon, label, url]. */
export const linksOf = links => LINKS.filter(([key]) => links?.[key]).map(([key, icon, label]) => ({key, icon, label, url: links[key]}));

/** A game's mods and shared fixes on its page: one row each, which opens its own page; with several mods, the one that goes
 * in is marked. Under them the pages of a maker who has some (modabout.json `makerLinks`): `onLink` shows one's code. */
export const GameMods = memo(function GameMods({game, onLink}) {
  const nav = useNav();
  useModUpdates();
  const mods = modsFor(game);
  if (!mods.length) return null;
  const fixes = mods.filter(mod => mod.kind === 'settings').sort((a, b) => b.works - a.works).slice(0, 6), real = mods.filter(mod => mod.kind !== 'settings').slice(0, 8);
  return (
    <View className="gap-[10px]">
      {[[real, 'Mod', 'Mods'], [fixes, 'Fix from a player', 'Fixes from players']].filter(([list]) => list.length).flatMap(([list, one, many]) => [
        <Text key={one} className="font-mid text-[14px] text-muted">{list.length === 1 ? one : many}</Text>,
        ...list.map(mod => <ModRow key={mod.id} mod={mod} choice={list === real && real.length > 1} onPress={() => nav.push('mod', {id: mod.id})} />)])}
      {real.filter(mod => mod.makerLinks).map(mod => (
        <View key={`links-${mod.id}`} className="gap-[10px] pt-[6px]">
          <Text className="font-mid text-[14px] text-muted">{`More from ${mod.by}`}</Text>
          <View className="flex-row flex-wrap gap-[12px]">
            {linksOf(mod.makerLinks).map(({key, icon, label, url}) => (
              <Button key={key} focusKey={`gamemod-link-${key}`} icon={icon} label={label} onPress={() => onLink({title: key === 'donate' ? `Support ${mod.by}` : `${mod.by}: ${label}`, url})} />
            ))}
          </View>
        </View>
      ))}
    </View>
  );
});

// A fix's row is what its player said it puts right, cut so there's room for whose it is.
const shorter = text => (text.length > 36 ? `${text.slice(0, 35).trimEnd()}…` : text);
const ROW_ICON = {payload: 'vr2', app: 'vr2', ps5files: 'layers', ps4files: 'layers', pcfiles: 'vr2', uevr: 'vr2', settings: 'sliders'};
const ModRow = memo(function ModRow({mod, choice, onPress}) {
  const color = typeOf(mod.game).color;
  const {state} = stateOf(mod);
  return (
    <View focusKey={`gamemod-${mod.id}`} onPress={onPress}
      className="flex-row items-center h-[62px] w-[620px] px-[18px] gap-[14px] rounded-2xl bg-raised/65 border-2 border-transparent focused:border-pane/70 focused:bg-lifted/90">
      {choice ? (
        // Which of several goes in with the game
        <View className="w-[22px] h-[22px] rounded-full border-2 items-center justify-center" style={{borderColor: goesIn(mod) ? color : '#6f6a92'}}>
          {goesIn(mod) ? <View className="w-[10px] h-[10px] rounded-full" style={{backgroundColor: color}} /> : null}
        </View>
      ) : <Icon name={ROW_ICON[mod.kind]} size={24} color={state === 'on' ? color : COLOR.soft} />}
      <Text numberOfLines={1} className="font-semi text-[17px] text-snow">{mod.kind === 'uevr' && mod.name === 'VR profile' ? KIND.uevr.label : mod.kind === 'settings' ? shorter(mod.summary) || mod.name : mod.name}</Text>
      <Text numberOfLines={1} className="flex-1 font-mid text-[15px] text-muted">{`by ${byOf(mod)}`}</Text>
      <ModMarks mod={mod} size="sm" />
      <Icon name="chevron" size={18} color={COLOR.muted} />
    </View>
  );
});

