// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A game's page: its hero art across the screen, what it is (VR type, store, whether it works, what
// it needs), how Ghost VR runs it, and what can be done now. A PS4 or PS5 game on the console plays
// (a PS5 game starts as itself, with no tile). A PC game is fetched from Steam, a folder or a pasted
// link; Ghost VR puts its VR build in and makes it a Home tile, then it plays from there. A game with
// several versions (PS5, PC, PS4) opens on the one this console has, and lists the others. Square
// adds it to Favourites.
import {useCallback, useEffect, useMemo, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {useLoft} from '../ui/loft.js';
import {Button, COLOR, CONTENT_X, Icon, Shade, px, size} from '../ui/kit.jsx';
import {GameAbout} from '../ui/gameabout.jsx';
import {goBeside, hasBeside} from '../ui/pageparts.jsx';
import {useStore} from '../ui/store.js';
import {view} from '../ui/look.js';
import {Badges, TypeBadge, EacMark} from '../ui/badges.jsx';
import {Dialog} from '../ui/dialog.jsx';
import {JobPanel} from '../ui/jobpanel.jsx';
import {GameMods, LinkDialog, hereFirmware, useMod, useModUpdates} from '../ui/modparts.jsx';
import {GameNexus} from '../ui/nexus.jsx';
import {ShareFixDialog} from '../ui/sharefix.jsx';
import {VrPanel} from '../ui/vrpanel.jsx';
import {GraphicsPanel} from '../ui/graphicspanel.jsx';
import {engineOf, graphicsWay, graphicsWithout, graphicsWords} from '../data/graphics.js';
import {UpscalePanel, qssrForAny} from '../ui/upscalepanel.jsx';
import {ActionIcon, Panel, SettingRow, Stepping, stepRow} from '../ui/rows.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {askText} from './keyboard.jsx';
import {HintBar} from '../../ui.jsx';
import {familyOf, gameByKey, isConsoleGame, statusOf} from '../catalog/index.js';
import {TYPES, WHY, typeOf} from '../theme.js';
import {installInfo, installedVersion, usesEac} from '../data/console.js';
import {uevrPack, uevrSetupBehind, uevrSetupLines} from '../data/uevr.js';
import {modRecipe} from '../data/mods.js';
import {playdenCopy} from '../data/publisher.js';
import {enqueue, cancel, failedTry, getJobs, subscribeJobs} from '../data/jobs.js';
import {helperProgram} from '../data/detect.js';
import {isFavourite, note, prefs, setPref, toggleFavourite, isSwapped, toggleSwapped, sentReports, rememberReport, forgetReport} from '../data/state.js';
import {handsOn, setHands, staleLine, writeGameProfiles} from '../data/tgovr.js';
import {ASTRO_EXTRAS, ASTRO_ID, ASTRO_OPTIONS, HAND_ANGLE, HAND_TURN, nextTitleSetting, settingLabel, settingWords, titleSetting} from '../data/titlesettings.js';
import {buttonsChanged, gameButtons, takesPad} from '../data/buttons.js';
import {BUTTON_GROUPS, COMFORT_GROUPS, DRIVE_GROUPS, FEEL_GROUPS, TRACK_GROUPS, VR_PRESETS, setVrValues, vrCount, vrHas, vrPlace, vrPreset, vrRow, vrStep, vrValues, vrWords} from '../data/vrset.js';
import {steamState, subscribeSteam} from '../data/steam.js';
import {metaState, subscribeMeta} from '../data/meta.js';
import {sendWorks, sentWorks} from '../data/works.js';
import {answered} from '../data/confirm.js';
import {drives, preferredDrive} from '../data/drives.js';
import {ALWAYS_SENT, INSTALL_PROBLEM, LOG_ABOUT, PROBLEMS, REPORTS_PAGE, collectLogs, deleteReport, ebootInfo, ebootSendingNow, lastRun, sendReport, vrText} from '../data/reports.js';
import {firmwareOf, payloadMod} from '../data/payloadmods.js';
import {appFor} from '../data/apps.js';
import {diskModFor} from '../data/ps5files.js';
import {byOf, hasUpdate, inPlay, modById, modsFor, titleOf} from '../data/community.js';
import {logReader, playedWith} from '../data/modlogs.js';
import {myFix} from '../data/sharefix.js';
import {showToast} from '../app/events.js';
import {CLIENT_NAME, ensurePin, setStreams, streams} from '../data/remote.js';
import {nextPictureSize, pictureScale, pictureSize, pictureWords} from '../data/picture.js';
import {handOffset, handOffsetWords, handTurn, handTurnWords, nextHandOffset, nextHandTurn} from '../data/handangle.js';
import {nextPictureWidth, pictureWidth, pictureWidthWords} from '../data/picturewidth.js';
import {nextTextures, textureWords, texturesOf} from '../data/textures.js';
import {knowUpscalers} from '../data/upscaling.js';
import {upscalingOf, upscalingWords} from '../data/upscalerstate.js';
import {EYE_METHODS, syncEyes} from '../data/eyes.js';
import {hasFirstPerson, syncFirstPerson} from '../data/firstperson.js';
import {directCalls, entryTextOf, isOnline, onlineBlocker, onlineFeature, setOnline} from '../data/steamonline.js';
import {customArgsOf, ownGraphics, PERF_WORDS, perfOverWords, perfView, placeCaptureHelper, setCustomArgs} from '../data/tiles.js';
import {refreshSteamVersions, steamVersions} from '../data/install.js';
import {factsOf} from './home.jsx';
import {ShowcasePanel} from './showcase.jsx';
import {NOTE_MIN, SHOTS_MAX, listEvidence, noteEnough, pick, sendEvidence} from '../data/evidence.js';
import {thumbUrl} from '../data/showcase.js';
import {playGame} from '../ui/play.js';

// The size eboot.txt gives, for the report dialog
const ebootMb = text => `${Math.max(1, Math.round((ebootInfo(text)?.bytes || 0) / 1048576))} MB`;

const LEFT = CONTENT_X;
/** In the loft the room is behind the page, so its words stand on dark panels of their own. */
const loftCard = () => ({padding: px(24), borderRadius: px(22), backgroundColor: COLOR.ink + 'f5'});
const shorter = text => (text.length > 18 ? `${text.slice(0, 17).trimEnd()}…` : text);

// How Ghost VR runs each type, in a sentence or two.
const HOW = {
  psvr: 'PS4 game, played through TGOVR.',
  ps5vr: 'PS VR2 game. Ghost VR adds nothing to it.',
  openvr: 'SteamVR game, through OpenComposite.',
  openxr: 'OpenXR game. It runs as it is.',
  uevr: 'Flat Unreal game, in VR with UEVR.',
  refw: 'Flat RE Engine game, in VR with REFramework.',
  realvr: 'Flat game, with your copy of the R.E.A.L. VR mod.',
  mod: 'Flat game, with a community VR mod.',
  quest: 'Quest game, through Venture. Bring your own APK and OBB files.',
  other: 'Ghost VR doesn’t run this kind of game.',
};

const OTHER_HOW = {
  viveport: 'Viveport game. Add your own copy.',
  libovr: 'It only speaks the Oculus SDK, so it can’t run.',
  quest: 'Quest game, through Venture. Add your own APK and OBB files. Store games need a Meta account.',
  mod: 'Needs a VR mod Ghost VR doesn’t install. Add the game with the mod in place.',
};

// How a game is started and what to try when it doesn't work, by how Ghost VR runs it.
const PC_PLAY = [
  'Press Play, or start it from Home.',
  'The first start can take a minute or two.',
  'Turn both Sense controllers on before the menu.',
];
const STUCK = 'Still not right: Report a problem.';
const PC_FIX = [
  'Back on Home at once: Reinstall VR.',
  'Nothing in the headset: wear it as the game starts.',
  'Controllers do nothing: turn both on, then start it again.',
  STUCK,
];
const PC_EXTRA = {
  uevr: 'UEVR’s menu takes a few seconds to come up.',
  realvr: 'Put R.E.A.L. VR’s files in the game’s folder first.',
  quest: 'The first start converts the game, which takes a while. Keep the OBB files beside the APK.',
};
const GUIDE = {
  psvr: {
    play: [
      'Load TGOVR once after the console starts.',
      'Start the game, then put the headset on: it waits for you.',
      'Sense controllers stand in for PS Move.',
    ],
    fix: [
      'Back on Home: check TGOVR is loaded, then start it again.',
      'Nothing in the headset: wear it and wait a few seconds.',
      'Buttons ignored: put the headset on fully.',
      'Left and right the wrong way round: Swap hands.',
      STUCK,
    ],
  },
  ps5vr: {
    play: ['Press Play, or start it from Home.'],
    fix: ['Ghost VR adds nothing here, so a problem is the game’s own.'],
  },
};
// A PS VR game that found its DualShock 4 by the light bar, through the PS Camera: the PS VR2 headset's own cameras
// follow the hands instead and put the controller in them.
const HANDS_PLAY = 'Hold the controller in both hands in front of you.';
// Off (the default: a few other games took the console down starting it), the controller hangs in front of the
// head and turns by its own motion sensors, whose heading drifts: Statik's player (report 393) recentred every
// two minutes and called it "controller and head position quickly decalibrate".
const HANDS_OFF = 'Hand tracking is off, so the controller drifts. Turn it on below; a few games crash with it.';
// A PS5 game with a payload mod (data/payloadmods.js): how its mod gets in, then the mod's own lines from its recipe.
const logDir = path => path.slice(0, path.lastIndexOf('/'));
function payloadGuide(recipe) {
  const needs = [recipe.firmware?.length ? `firmware ${recipe.firmware.join(' or ')}` : '',
    `the game’s ${recipe.titles.join(' or ')}${recipe.version ? ` version ${recipe.version}` : ''}`].filter(Boolean).join(' and ');
  return {
    play: [`Press Install ${recipe.mod} once. It starts with the console from then on.`, ...(recipe.play || [])],
    fix: [`Flat in the headset: ${recipe.mod} didn’t start. It needs ${needs}.`, ...(recipe.fix || []),
      `${STUCK} ${recipe.mod}’s logs are in ${logDir(recipe.resident.log || recipe.once?.log || '/data/')}.`],
  };
}
/** A mod that's an app of its own (data/apps.js) or comes from its maker's disk (data/diskmods.json): it goes in by itself, and the rest is its maker's. */
const appGuide = recipe => ({play: [`Press Install ${recipe.mod} once.`, ...(recipe.play || [])], fix: [...(recipe.fix || []), STUCK]});
// A game added by hand gives its own steps (catalog gp, gf: tools/catalog/community.json).
const guideFor = game => (game.gp ? {play: game.gp, fix: game.gf || PC_FIX} : appFor(game) || diskModFor(game) ? appGuide(appFor(game) || diskModFor(game)) : payloadMod(game) && game.t === 'ps5vr' ? payloadGuide(payloadMod(game)) : null) || (GUIDE[game.t] && game.f?.includes('h')
  ? {...GUIDE[game.t], play: [...GUIDE[game.t].play, HANDS_PLAY]}
  : GUIDE[game.t]) || (game.t === 'other' ? null
  : {play: PC_EXTRA[game.t] ? [...PC_PLAY, PC_EXTRA[game.t]] : PC_PLAY, fix: PC_FIX});

const PLATFORM = {psvr: 'PS4', ps5vr: 'PS5', quest: 'Quest'};

/** A report of what went wrong, sent with the logs of the run (data/reports.js): first what happened,
 * then the logs that go with it. */
/** A screenshot or clip in the report's evidence strip: lit while picked. */
function EvidenceCard({item, picked, color, onPress, autoFocus}) {
  const [broken, setBroken] = useState(false);
  const url = !broken && thumbUrl(item);
  const W = 176, H = 99;
  return (
    <View focusKey={`evidence-${item.name}`} onPress={onPress} autoFocus={autoFocus}
      className="rounded-lg overflow-hidden bg-ink border-[3px] focused:border-pane/70"
      style={{width: px(W + 6), height: px(H + 6), borderColor: picked ? color : '#ffffff14'}}>
      {url ? <Image source={{uri: url}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(W), height: px(H)}} />
        : <View className="items-center justify-center" style={{width: px(W), height: px(H)}}>
          <Icon name={item.kind === 'clip' ? 'video' : 'image'} size={30} color={COLOR.muted} /></View>}
      <View className="absolute left-[6px] top-[6px] h-[22px] px-[8px] flex-row items-center gap-[4px] rounded-md bg-ink/85">
        <Icon name={item.kind === 'clip' ? 'video' : 'image'} size={14} color={picked ? color : COLOR.soft} />
        <Text className="font-semi text-[11px] text-snow">{item.kind === 'clip'
          ? `${Math.floor(item.seconds / 60)}:${String(Math.floor(item.seconds % 60)).padStart(2, '0')}` : 'Screenshot'}</Text>
      </View>
      {picked ? (
        <View className="absolute right-[6px] top-[6px] w-[24px] h-[24px] rounded-full items-center justify-center" style={{backgroundColor: color}}>
          <Icon name="check" size={16} color={COLOR.white} />
        </View>
      ) : null}
    </View>
  );
}

function ReportDialog({game, failed, color, onClose}) {
  const nav = useNav();
  // The mods it's played with; one whose install just failed isn't in place, so it's named by its job.
  const played = useMemo(() => playedWith(game, failed ? modById(failed.detail.mod) : null), [game, failed]);
  const {logs: collected, missing, install} = useMemo(() => collectLogs(game, failed, played), [game, failed, played]);
  const [said, setSaid] = useState({});   // what the game's own code says about SteamVR (read by gv-tool, a moment later)
  const logs = useMemo(() => collected && {...collected, ...said}, [collected, said]);
  useEffect(() => {
    if (install || missing) return undefined;
    let live = true;
    vrText(game).then(text => { if (live) setSaid(text); });
    return () => { live = false; };
  }, [game, install, missing]);
  const [toMaker, setToMaker] = useState(null);   // whose mod's log it is, while the player is asked about it
  const [problem, setProblem] = useState(install ? INSTALL_PROBLEM : null);
  const [sending, setSending] = useState(false);
  // The player's own words: "Plays, but needs a tweak" says nothing about which tweak (report 34). Required since
  // 1.0.12 (user 11-24: "each report needs manual input before sending of the exact issue"): the keyboard opens by
  // itself once the problem is picked, and Send waits for them.
  const [words, setWords] = useState('');
  const [asked, setAsked] = useState(false);
  // Screenshots and clips of this game to send with it (data/evidence.js): null while they're looked for.
  const [items, setItems] = useState(null);
  const [picked, setPicked] = useState([]);
  // Logs the player leaves out (press a log), and the one whose contents are shown
  const [left, setLeft] = useState(() => new Set());
  const [about, setAbout] = useState(null);
  const toggleLog = name => setLeft(now => {
    if (name === ALWAYS_SENT) return now;
    const next = new Set(now);
    if (next.has(name)) next.delete(name); else next.add(name);
    return next;
  });
  const write = useCallback(async () => {
    const text = await askText(nav, {title: `${game.n}: what exactly happened?`, value: words,
      placeholder: 'What you did, what you saw and when'});
    if (text != null) setWords(text.trim().slice(0, 2000));
  }, [nav, game, words]);
  useEffect(() => {
    if (problem && !asked && !missing) {
      setAsked(true);
      write();
    }
  }, [problem, asked, missing, write]);
  useEffect(() => {
    if (install || missing) { setItems([]); return undefined; }
    let live = true;
    listEvidence(game).then(list => { if (live) setItems(list); }).catch(() => { if (live) setItems([]); });
    return () => { live = false; };
  }, [game, install, missing]);
  const send = useCallback(async share => {
    if (sending) return;
    if (!noteEnough(words)) { write(); return; }
    const kept = Object.fromEntries(Object.entries(logs).filter(([name]) => !left.has(name)));
    const reader = logReader(played.mods, kept);
    if (reader && typeof share !== 'boolean') { setToMaker(reader); return; }   // asked every time
    setSending(true);
    try {
      const id = await sendReport(game, problem.key, {...kept, 'note.txt': words}, {mods: played.ids, share: share === true});
      rememberReport(game.k, id);
      const shots = picked.filter(p => p.kind === 'shot').length, clip = picked.some(p => p.kind === 'clip');
      if (picked.length) {
        await sendEvidence(game, id, picked, (fraction, error) => {
          if (fraction === 1) showToast(`Your clip went with report #${id}.`);
          if (fraction < 0) showToast(`The clip for report #${id} stopped: ${error}`, {error: true});
        });
      }
      showToast(`Report sent${shots ? ` with ${shots === 1 ? 'a screenshot' : `${shots} screenshots`}` : ''}${clip
        ? `${shots ? ',' : ''} the clip is on its way` : ''}. It’s on ${REPORTS_PAGE}.${ebootSendingNow()
        ? ' The game’s eboot.bin is still sending: keep Ghost VR open a minute.' : ''}`);
      onClose();
    } catch (error) {
      setSending(false);
      showToast(error.message, {error: true});
    }
  }, [game, problem, logs, words, onClose, sending, left, picked, write, played]);
  if (missing) {
    return (
      <Dialog focusKey="report-dialog" title="No log to send yet" color={color} onClose={onClose}>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">{missing}</Text>
        <View className="flex-row"><Button focusKey="report-close" icon="close" label="Close" autoFocus onPress={onClose} /></View>
      </Dialog>
    );
  }
  if (!problem) {
    return (
      <Dialog focusKey="report-dialog" title="What went wrong?" color={color} onClose={onClose}>
        <Text className="font-inter text-[15px] leading-[22px] text-soft">Pick the one closest to what you saw.</Text>
        <View className="gap-[8px]">
          {PROBLEMS.map((item, i) => (
            <Button key={item.key} focusKey={`problem-${item.key}`} icon="chevron" label={item.label} autoFocus={i === 0}
              onPress={() => setProblem(item)} />
          ))}
        </View>
      </Dialog>
    );
  }
  if (toMaker) {
    return (
      <Dialog focusKey="report-maker" title={`Send ${toMaker.name}’s log to ${toMaker.by}?`} color={color} onClose={() => setToMaker(null)}>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">
          {`${toMaker.by} makes ${toMaker.name}. They would get the mod’s own log, what you wrote, your firmware and the versions, in private on Discord.`}
        </Text>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">Your report goes to theghostonline either way.</Text>
        <View className="h-[4px]" />
        <View className="gap-[10px]">
          <Button focusKey="maker-no" icon="lock" label={sending ? 'Sending…' : 'No, only to theghostonline'} autoFocus disabled={sending} onPress={() => send(false)} />
          <Button focusKey="maker-yes" icon="share" label={sending ? 'Sending…' : `Yes, to ${toMaker.by} too`} disabled={sending} onPress={() => send(true)} />
        </View>
      </Dialog>
    );
  }
  return (
    <Dialog focusKey="report-send" title={problem.label} color={color} onClose={install ? onClose : () => setProblem(null)} width={820}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        {`Public on ${REPORTS_PAGE}. Only theghostonline reads the ${install ? 'install log' : 'logs'}.`}
      </Text>
      {logs['eboot.txt'] && !left.has('eboot.txt') ? (
        <Text className="font-inter text-[15px] leading-[22px] text-soft">
          {`The game’s eboot.bin (${ebootMb(logs['eboot.txt'])}) goes to theghostonline too, the first time this version is reported.`}
        </Text>
      ) : null}
      <View className="flex-row flex-wrap gap-[8px]">
        {Object.keys(logs).map(name => (
          <View key={name} focusKey={`report-log-${name}`} onPress={() => toggleLog(name)} onFocus={() => setAbout(name)}
            className={`h-[30px] px-[12px] justify-center rounded-lg border-2 border-transparent focused:border-pane/70 ${left.has(name) ? 'bg-raised/30' : 'bg-lifted/80'}`}>
            <Text className={`font-semi text-[13px] ${left.has(name) ? 'text-muted' : 'text-soft'}`}>{left.has(name) ? `${name} (left out)` : name}</Text>
          </View>
        ))}
      </View>
      <Text className="font-inter text-[14px] leading-[20px] text-muted" numberOfLines={2}>
        {about ? `${about}: ${LOG_ABOUT[about] || (about.startsWith('mod-') ? 'One of the mod’s own logs.' : 'A log from the run.')}${about === ALWAYS_SENT ? '' : ' Press to leave it out.'}` : 'Press a log to leave it out.'}
      </Text>
      {words ? (
        <Text className="font-inter text-[15px] leading-[22px] text-white" numberOfLines={3}>{`“${words}”`}</Text>
      ) : null}
      {!noteEnough(words) ? (
        <Text className="font-semi text-[14px] leading-[20px]" style={{color: COLOR.warn}}>
          {`Say what you did, what you saw and when (at least ${NOTE_MIN} letters).`}
        </Text>
      ) : null}
      {!install ? (
        <View className="gap-[8px]">
          <Text className="font-mid text-[14px] text-muted">
            {`Screenshots and clips${picked.length ? ` · ${picked.length} picked` : ''}`}
          </Text>
          {items === null ? (
            <Text className="font-inter text-[14px] text-muted">Looking…</Text>
          ) : items.length ? (
            <>
              <ScrollView horizontal showsHorizontalScrollIndicator={false} style={{width: px(760)}}>
                <View className="flex-row gap-[10px] py-[4px]">
                  {items.map(item => (
                    <EvidenceCard key={item.path} item={item} color={color} picked={picked.some(p => p.path === item.path)}
                      onPress={() => setPicked(now => pick(now, item))} />
                  ))}
                </View>
              </ScrollView>
              <Text className="font-inter text-[13px] leading-[19px] text-muted">
                {`Up to ${SHOTS_MAX} screenshots and one clip. Only theghostonline sees them.`}
              </Text>
            </>
          ) : (
            <Text className="font-inter text-[14px] leading-[20px] text-muted">
              {'None yet. Press Create in the game to take one.'}
            </Text>
          )}
        </View>
      ) : null}
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="report-back" icon="back" label="Back" onPress={install ? onClose : () => setProblem(null)} />
        <Button focusKey="report-words" icon="subs" label={words ? 'Change what you wrote' : 'Say what happened'} onPress={write}
          autoFocus={!noteEnough(words)} />
        <Button focusKey="report-confirm" primary color={color} icon="share"
          label={sending ? 'Sending…' : noteEnough(words) ? 'Send the report' : 'Say what happened first'}
          autoFocus={noteEnough(words)} onPress={() => send()} disabled={sending || !noteEnough(words)} />
      </View>
    </Dialog>
  );
}

/** Takes the player's own report off the list, logs too, after they say so. */
function UnreportDialog({id, color, onClose}) {
  const [busy, setBusy] = useState(false);
  const remove = useCallback(async () => {
    if (busy) return;
    setBusy(true);
    try {
      await deleteReport(id);
      forgetReport(id);
      showToast(`Report #${id} is deleted, with its logs.`);
      onClose();
    } catch (error) {
      setBusy(false);
      showToast(error.message, {error: true});
    }
  }, [id, busy, onClose]);
  return (
    <Dialog focusKey="unreport-dialog" title={`Delete report #${id}?`} color={color} onClose={onClose}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">{'Its logs are deleted from the server too.'}</Text>
      <View className="flex-row gap-[12px]">
        <Button focusKey="unreport-keep" icon="back" label="Keep it" autoFocus onPress={onClose} />
        <Button focusKey="unreport-confirm" primary color={color} icon="close" label={busy ? 'Deleting…' : 'Delete it'} onPress={remove} disabled={busy} />
      </View>
    </Dialog>
  );
}

/** Numbered steps under a small heading. */
function Steps({title, steps, color}) {
  const loft = useLoft();
  return (
    <View className="flex-1 gap-[10px]">
      <Text className="font-mid text-[14px] text-muted">{title}</Text>
      {steps.map((step, i) => (
        <View key={step} className="flex-row gap-[10px]">
          <View className="w-[22px] h-[22px] rounded-full items-center justify-center" style={{backgroundColor: `${color}2e`}}>
            <Text className="font-heavy text-[12px]" style={{color}}>{String(i + 1)}</Text>
          </View>
          <Text className={loft ? 'flex-1 font-mid text-[17px] leading-[24px] text-soft' : 'flex-1 font-inter text-[14px] leading-[20px] text-soft'}>{step}</Text>
        </View>
      ))}
    </View>
  );
}

/** How the game runs, how to start it and what to try when it doesn't work. The ? button on the page
 * shows or hides it, and the choice stays for every game. It takes focus, so Down from the buttons
 * scrolls the page to it: nothing else below them does. */
function PlayGuide({game, color, how, where}) {
  const loft = useLoft();
  const guide = guideFor(game);
  return (
    <View focusable focusKey="guide" className="gap-[16px] p-[22px] rounded-2xl bg-raised/65 border-2 border-transparent focused:border-pane/70 w-[740px]">
      <View className="flex-row items-center gap-[10px]">
        <Text className="font-heavy text-[16px] text-snow">Playing it</Text>
      </View>
      {/* a text each: one holds 255 bytes, and all of it is longer (Ace Combat 7's ended mid-word) */}
      <View className="gap-[4px]">
        {[...how.split('\n'), where].filter(Boolean).map(text => <Text key={text} className={loft ? 'font-mid text-[18px] leading-[26px] text-soft' : 'font-inter text-[14px] leading-[21px] text-muted'}>{text}</Text>)}
      </View>
      {guide ? (
        <View className="flex-row gap-[24px]">
          <Steps title="How to play" steps={guide.play} color={color} />
          <Steps title="IF IT DOESN’T WORK" steps={guide.fix} color={COLOR.warn} />
        </View>
      ) : null}
    </View>
  );
}

/** Everyone behind a community port or mod (catalog cr: role, who, page). Focusable like the guide, so Down from the
 * buttons scrolls the page to it. */
function Credits({credits, color}) {
  const loft = useLoft();
  return (
    <View focusable focusKey="credits" className="gap-[14px] p-[22px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border border-white/10 focused:border-snow w-[740px]">
      <View className="flex-row items-center gap-[10px]">
        <View className="w-[4px] h-[18px] rounded-full" style={{backgroundColor: color}} />
        <Text className="font-heavy text-[16px] text-snow">Credits</Text>
      </View>
      {credits.map(([role, who, page]) => (
        <View key={role} className="gap-[3px]">
          <Text className="font-heavy text-[12px] leading-[18px] text-muted tracking-[1.5px]">{role.toUpperCase()}</Text>
          <Text className={loft ? 'w-[696px] font-mid text-[18px] leading-[26px] text-soft' : 'w-[696px] font-inter text-[14px] leading-[20px] text-soft'}>{who}</Text>
          {page ? <Text className={loft ? 'font-mid text-[17px] leading-[24px]' : 'font-mid text-[13px] leading-[18px]'} style={{color}}>{page}</Text> : null}
        </View>
      ))}
    </View>
  );
}

/** "Did it work?": the game got a fix in `since`, or its player used another's (`fix`), and was played since the app last
 * started (data/confirm.js). It
 * works confirms the fix on /gvr; Still broken goes to Report a problem with this run's logs. Asked once a version. */
function ConfirmDialog({game, since, fix, color, onClose, onBroken}) {
  const [sending, setSending] = useState(false);
  const seen = useCallback(() => { if (!fix) answered(game.k); }, [game, fix]);   // a shared fix is asked about once anyway
  const done = useCallback(() => { seen(); onClose(); }, [seen, onClose]);
  const works = useCallback(async () => {
    if (sending) return;
    setSending(true);
    try {
      await sendWorks(game, inPlay(game).map(mod => mod.id), firmwareOf(hereFirmware()));
      seen();
      showToast(fix ? 'Thanks. The fix counts as working on your firmware.' : `Thanks. The fix for ${game.n} counts as working now.`);
      onClose();
    } catch (error) {
      setSending(false);
      showToast(error.message, {error: true});
    }
  }, [game, onClose, sending, seen, fix]);
  const broken = useCallback(() => { seen(); onBroken(); }, [seen, onBroken]);
  return (
    <Dialog focusKey="confirm-dialog" title="Did it work?" color={color} onClose={done}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        {fix ? `You played ${game.n} with ${byOf(fix)}’s fix.` : `${game.n} got a fix in Ghost VR ${since}.`}
      </Text>
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="confirm-later" icon="close" label="Not now" onPress={done} />
        <Button focusKey="confirm-broken" icon="warning" label="Still broken" onPress={broken} />
        <Button focusKey="confirm-works" primary color={color} icon="check" label={sending ? 'Sending…' : 'It works'} autoFocus
          onPress={works} disabled={sending} />
      </View>
    </Dialog>
  );
}

/** The warning before It works: one press puts the game in everyone's Community tested list, so it has to be true. */
function WorksDialog({game, color, onClose}) {
  const [sending, setSending] = useState(false);
  const mods = inPlay(game);
  const confirm = useCallback(async () => {
    if (sending) return;
    setSending(true);
    try {
      await sendWorks(game, inPlay(game).map(mod => mod.id), firmwareOf(hereFirmware()));
      showToast(`Thanks. ${game.n} now shows as working for everyone.`);
      onClose();
    } catch (error) {
      setSending(false);
      showToast(error.message, {error: true});
    }
  }, [game, onClose, sending]);
  return (
    <Dialog focusKey="works-dialog" title="Does it really work?" color={color} onClose={onClose}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        {`${game.n} goes in Community tested for everyone.`}
      </Text>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        Confirm only if picture, tracking and controls all work.
      </Text>
      {mods.length ? (
        <Text numberOfLines={3} className="font-semi text-[15px] leading-[22px]" style={{color}}>
          {`Counts for ${mods.map(mod => (mod.kind === 'settings' ? `the fix by ${byOf(mod)}` : titleOf(mod) === game.n ? `${mod.by}’s VR profile` : `${titleOf(mod)} by ${mod.by}`)).join(' and ')} on your firmware.`}
        </Text>
      ) : null}
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="works-cancel" icon="close" label="Not yet" autoFocus onPress={onClose} />
        <Button focusKey="works-confirm" primary color={color} icon="check" label={sending ? 'Sending…' : 'It works, show everyone'}
          onPress={confirm} disabled={sending} />
      </View>
    </Dialog>
  );
}

/** Stream to headset, just turned on: what happens now, the PIN, and the three steps (data/remote.js). */
function StreamDialog({game, color, onClose}) {
  const pin = ensurePin();
  return (
    <Dialog focusKey="stream-dialog" title="Stream to headset" color={color} onClose={onClose} width={700}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft" style={{width: px(644)}}>
        {`${game.n} plays on a Quest from its next start.`}
      </Text>
      <View className="flex-row items-end gap-[16px]">
        <Text className="font-heavy text-[15px] text-muted tracking-[2px] mb-[8px]">PIN</Text>
        <Text className="font-heavy text-[44px] leading-[50px] tracking-[6px]" style={{color}}>{pin}</Text>
      </View>
      {[`1. Install ${CLIENT_NAME} on the Quest (it comes with each release).`,
        `2. Start ${game.n} from its tile on Home.`,
        `3. Open ${CLIENT_NAME}, pick Ghost VR and type the PIN once.`].map(step => (
        <Text key={step} className="font-inter text-[15px] leading-[22px] text-soft" style={{width: px(644)}}>{step}</Text>
      ))}
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="stream-ok" primary color={color} icon="check" label="OK" autoFocus onPress={onClose} />
      </View>
    </Dialog>
  );
}

/** ASTRO BOT Rescue Mission 1.00's extras from AstroBotVR2 (data/titlesettings.js, TGOVR's payload astrobot.c). */
function AstroExtrasDialog({id, color, onClose}) {
  const [tick, setTick] = useState(0);
  const value = setting => (tick >= 0 ? titleSetting(id, setting) : null);
  const on = value(ASTRO_EXTRAS) === 'on';
  const step = setting => {
    try { nextTitleSetting(id, setting); } catch (error) { showToast(error.message, {error: true}); }
    setTick(t => t + 1);
  };
  return (
    <Dialog focusKey="astro-dialog" title="Astro Bot extras" color={color} onClose={onClose} width={780}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft" style={{width: px(724)}}>
        {'By mtp: sharper eyes, adaptive triggers, headset rumble, and water and fire in both eyes.'}
      </Text>
      <Text className="font-mid text-[14px] text-muted" style={{width: px(724)}}>
        Version 1.00 (CUSA12392) only. Counts from its next start.
      </Text>
      <View className="flex-row flex-wrap gap-[12px]" style={{width: px(724)}}>
        <Button focusKey="astro-on" primary={!on} color={color} icon="sliders" label={settingLabel(ASTRO_EXTRAS, on ? 'on' : null)}
          lit={on ? color : null} autoFocus onPress={() => step(ASTRO_EXTRAS)} />
        {on ? ASTRO_OPTIONS.map((option, i) => (
          <Button key={option.file} focusKey={`astro-${i}`} icon="settings" label={settingLabel(option, value(option))}
            onPress={() => step(option)} />
        )) : null}
      </View>
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="astro-close" icon="check" label="Done" onPress={onClose} />
      </View>
    </Dialog>
  );
}

/** L1 and R1 change a setting while one has focus, and go to the next game everywhere else. */
function PageHints({beside}) {
  const setting = useStore(stepRow);
  return <HintBar items={[...(setting ? [['shoulders', 'Change']] : beside ? [['shoulders', 'Previous and next game']] : []), ['square', 'Favourite'], ['circle', 'Back']]} />;
}

/** Where Get from Steam and Paste a link put the game, set in Settings > Downloads. */
function DownloadsTo() {
  const drive = preferredDrive(drives());
  const free = drive.total ? `, ${size(drive.free)} free` : '';
  return <Text className="font-mid text-[14px] text-muted">{`Downloads to ${drive.label}${free}`}</Text>;
}

export function GameScreen({params, hide, covered}) {
  const loft = useLoft();
  const nav = useNav();
  const requested = gameByKey(params.key);
  const game = params.exact ? requested : installedVersion(requested) || requested;
  const jobs = useSyncExternalStore(subscribeJobs, getJobs);
  const updates = useModUpdates();   // installs, settings, what players say and the community's list
  const steam = useSyncExternalStore(subscribeSteam, steamState);
  const meta = useSyncExternalStore(subscribeMeta, metaState);
  const [asking, setAsking] = useState(false);
  const closeAsking = useCallback(() => setAsking(false), []);
  const [reporting, setReporting] = useState(Boolean(params.report));
  const [confirming, setConfirming] = useState(() => (params.fix ? inPlay(gameByKey(params.key)).some(mod => mod.id === params.fix) && 'fix' : params.confirm) || '');
  const [sharing, setSharing] = useState(false);
  const closeSharing = useCallback(() => setSharing(false), []);
  const closeConfirming = useCallback(() => setConfirming(''), []);
  const brokenConfirming = useCallback(() => { setConfirming(''); setReporting(true); }, []);
  const [unreporting, setUnreporting] = useState(0);
  const closeUnreporting = useCallback(() => setUnreporting(0), []);
  const closeReporting = useCallback(() => setReporting(false), []);
  const [showcasing, setShowcasing] = useState(false);
  const closeShowcase = useCallback(() => setShowcasing(false), []);
  const [streamHelp, setStreamHelp] = useState(false);
  const closeStreamHelp = useCallback(() => setStreamHelp(false), []);
  const [streamTick, setStreamTick] = useState(0);
  const [wantBranch, setWantBranch] = useState(null);   // a Steam version picked, not yet downloaded
  // A PS4 game's own settings for TGOVR (data/titlesettings.js); the tick re-reads them after a press.
  const [settingTick, setSettingTick] = useState(0);
  const [astroOpen, setAstroOpen] = useState(false);
  const closeAstro = useCallback(() => setAstroOpen(false), []);
  const [vrOpen, setVrOpen] = useState(null);   // the panel that is open (ui/vrpanel.jsx's kinds)
  const closeVr = useCallback(() => { setVrOpen(null); setSettingTick(t => t + 1); }, []);
  // A PS5 game's payload mod, as VIVR for GTA VI, the app that is the game, as MCVR, or the files its maker hands out, as
  // Resident Evil 7's VR mode: the one thing about its mods the page itself offers is getting it.
  const app = appFor(game), disk = diskModFor(game);
  const recipe = app || disk || (game?.t === 'ps5vr' ? payloadMod(game) : null);
  const payload = useMod(recipe ? modsFor(game).find(mod => mod.install === recipe) || null : null, {look: Boolean(disk) && !covered});
  const [link, setLink] = useState(null);   // a maker's page, as a code for a phone
  const closeLink = useCallback(() => setLink(null), []);
  useEffect(() => { if (game && !covered) lightFor(game, {bright: true}); }, [game, covered]);
  useEffect(() => { note(`game page ${params.key}`); }, [params.key]);

  const job = jobs.find(j => j.key === game?.k && (j.state === 'queued' || j.state === 'running')) || null;
  const failed = failedTry(game?.k, jobs);
  // How its last run ended, when that wasn't a normal quit (the tile itself only shows CE-108255-1).
  const ended = useMemo(() => (game && game.t !== 'psvr' && !job ? (() => { try { return lastRun(game); } catch { return null; } })() : null), [game, job]);

  // Whether a PC game has DLSS, FSR or XeSS of its own: its folder is looked through once, for the AI upscaling row.
  useEffect(() => {
    const at = game && !job && isConsoleGame(game) === false && game.t !== 'quest' ? installInfo(game) : null;
    if (!at?.tile || !at.path || upscalingOf(at.tile).has) return;
    knowUpscalers(at).then(now => { if (now.has?.length) setStreamTick(t => t + 1); }).catch(error => note(`upscaling: ${error.message}`));
  }, [game, job]);

  const [sure, setSure] = useState(false);
  const [older] = useState(() => { try { return game.t === 'psvr' ? staleLine() : null; } catch { return null; } });   // an older TGOVR than the app's
  const [hands, setHandsState] = useState(() => { try { return handsOn(); } catch { return false; } });
  const play = useCallback(() => playGame(game), [game]);
  const onAction = useCallback(action => {
    if (action === 'square' && game) {
      showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`);
      return true;
    }
    return goBeside(nav, 'game', params, 'key', action);   // the games beside this one in the list it was opened from
  }, [game, nav, params]);

  const info = game ? installInfo(game) : null;
  // What the player changed here that another could use (data/sharefix.js): read again after a press and after a visit elsewhere.
  const mine = useMemo(() => { try { return game && info && !job ? myFix(game, info) : null; } catch { return null; } },
    [game, info, job, covered, updates, streamTick, settingTick]); // eslint-disable-line react-hooks/exhaustive-deps

  if (!game) return null;
  const type = typeOf(game);
  // Its tile's entry.ini says it (data/remote.js); streamTick re-reads it after the button.
  const streaming = Boolean(streamTick >= 0 && info?.tile) && streams(info.tile);
  const status = statusOf(game);
  const facts = factsOf(game);
  const pc = !isConsoleGame(game);
  const parked = status === 'parked' && game.w !== 'viveport';
  const appid = game.i?.steam;
  const other = (game.m || []).filter(m => TYPES[m] && m !== game.t);

  // The page's controls: what to do now (`main`), what's about the game (`about`, icons with their names), and its
  // settings as rows in three panels. A row's change counts from the game's next start unless it says otherwise.
  const WIDE = view.w - 2 * LEFT;
  const main = [], about = [], picture = [], playing = [], copy = [];
  const here = info && !job;
  const tiled = Boolean(here && info.tile && pc);
  const reread = () => { setStreamTick(tick => tick + 1); setSettingTick(tick => tick + 1); };
  const change = (act, said) => {   // act's answer goes into said's words, null for none
    try {
      const now = act();
      reread();
      const words = said === undefined ? 'From the next start' : typeof said === 'function' ? said(now) : said;
      if (words) showToast(words);
    } catch (error) {
      showToast(error.message, {error: true});
    }
  };
  const row = (list, key, props) => list.push(<SettingRow key={key} focusKey={`act-${key}`} color={type.color} {...props} />);

  // a tile made with a program that only comes with the game (684: Unreal's prerequisites installer, picked by hand):
  // Update VR makes it again with the game's own
  const behind = tiled && (uevrSetupBehind(uevrPack(game), info) || inPlay(game).some(hasUpdate) || helperProgram(info?.exe));
  const setUpAgain = () => enqueue(game, 'vr', {path: info.path});
  // A mod that isn't in yet comes first; everything else about it is on its own page.
  const get = payload?.primary?.key === 'install' ? payload.primary : null;
  const getMod = get ? <Button key="pmod" focusKey="act-pmod" primary color={type.color} icon="download" label={`Install ${recipe.mod}`} autoFocus onPress={get.onPress} /> : null;
  if (job) {
    main.push(<Button key="cancel" focusKey="act-cancel" icon="close" label="Stop" onPress={() => cancel(job.id)} autoFocus />);
  } else if (info) {
    if (getMod) main.push(getMod);
    main.push(<Button key="play" focusKey="act-play" primary={!get} color={type.color} icon="play" label={game.t === 'psvr' ? 'Play in VR' : 'Play'} onPress={play} autoFocus={!get} />);
    if (behind) main.push(<Button key="vr" focusKey="act-vr" icon="download" label="Update VR" lit={type.color} onPress={setUpAgain} />);
  } else if (getMod) {
    main.push(getMod);
  } else if (pc && !parked) {
    // A game that asks its publisher for the licence plays from the copy Playden signed in (data/publisher.js), never from a download here.
    const signedIn = modRecipe(game)?.publisher;
    if (signedIn) {
      main.push(<Button key="playden" focusKey="act-playden" primary color={type.color} icon="check" label="Use Playden’s copy" autoFocus onPress={() => {
        const path = playdenCopy(modRecipe(game).exe);
        if (path) enqueue(game, 'folder', {path});
        else showToast(`No signed-in copy found. Install it in Playden, sign in to ${signedIn} and start it once.`, {error: true});
      }} />);
    } else if (appid && game.t !== 'realvr') {
      main.push(steam.signedIn
        ? <Button key="steam" focusKey="act-steam" primary color={type.color} icon="download" label="Get from Steam" autoFocus onPress={() => enqueue(game, 'steam', {appid})} />
        : <Button key="steam" focusKey="act-steam" primary color={type.color} icon="person" label="Sign in to Steam" autoFocus onPress={() => nav.push('add', {key: game.k, mode: 'steam'})} />);
    }
    main.push(<Button key="folder" focusKey="act-folder" icon="folder" label="Add from a folder" autoFocus={!main.length} onPress={() => nav.push('add', {key: game.k, mode: 'folder'})} />);
    if (!signedIn) main.push(<Button key="link" focusKey="act-link" icon="link" label="Paste a link" onPress={() => nav.push('add', {key: game.k, mode: 'link'})} />);
  }
  // Quest store games start Meta's platform, which needs an account (data/meta.js): one sign-in for all of them.
  if (game.t === 'quest' && !meta) {
    main.push(<Button key="meta" focusKey="act-meta" icon="person" label="Sign in to Meta" autoFocus={!main.length}
      onPress={() => nav.push('add', {mode: 'meta'})} />);
  }
  // Something changed here that got the game going: others can have it as a fix (ui/sharefix.jsx).
  if (mine && mine.state !== 'listed') {
    main.push(<Button key="share" focusKey="act-share" icon={mine.state === 'sent' ? 'clock' : mine.state === 'refused' ? 'warning' : 'share'} lit={mine.state === 'new' ? type.color : null}
      label={mine.state === 'sent' ? 'My fix: waiting' : mine.state === 'refused' ? 'My fix: not taken' : 'Share my fix'} onPress={() => setSharing(true)} />);
  }

  // Played here: the player can say it works, and again for a mod or a fix that came in since. A PS VR2 game works on its own,
  // so there it's about the mod in it.
  const modsIn = here ? inPlay(game).map(mod => mod.id) : [];
  if (here && (game.t !== 'ps5vr' || modsIn.length) && !sentWorks(game.k, modsIn)) {
    about.push(<ActionIcon key="works" focusKey="act-works" icon="check" label="It works" onPress={() => setAsking(true)} />);
  }
  // After a run, or after an install that stopped. For a PS5 game it's the mod that's reported: the one in it, or the
  // one that didn't go in.
  const modFailed = payload?.failed && payload.failed.error !== 'Cancelled' ? payload.failed : null;
  const stopped = !info && !job && failed && failed.error !== 'Cancelled';
  if ((info || stopped) && !job && game.t !== 'other' && (game.t !== 'ps5vr' || modsIn.length || modFailed)) {
    about.push(<ActionIcon key="report" focusKey="act-report" icon="warning" label="Report" onPress={() => setReporting(true)} />);
  }
  // The player's own newest report of this game can come down again, logs and all (Leonard, 11-06).
  const reported = sentReports(game.k)[0];
  if (reported) {
    about.push(<ActionIcon key="unreport" focusKey="act-unreport" icon="trash" label="Take back" onPress={() => setUnreporting(reported.id)} />);
  }
  about.push(<ActionIcon key="fav" focusKey="act-fav" icon="star" label="Favourite" lit={isFavourite(game.k) ? COLOR.gold : null} autoFocus={!main.length}
    onPress={() => showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`)} />);
  // Clips the player recorded in this game, to send to the showcase (screens/showcase.jsx).
  if (here && game.t !== 'ps5vr') {
    about.push(<ActionIcon key="showcase" focusKey="act-showcase" icon="video" label="Showcase" onPress={() => setShowcasing(true)} />);
  }
  // How to play starts closed (user 11-16); the pref was `guide` (open by default) before 1.0.
  about.push(<ActionIcon key="guide" focusKey="act-guide" icon="question" label="Guide" lit={prefs.howTo ? type.color : null} onPress={() => setPref('howTo', !prefs.howTo)} />);

  // PICTURE. The game's picture settings (data/vrset.js): sharpening, smooth edges, upscaling, colours; the same on every track.
  const vrAt = here ? vrPlace(game, info) : null;
  if (vrAt) {
    const set = settingTick >= 0 ? vrCount(vrValues(vrAt)) : 0;
    row(picture, 'vrset', {icon: 'picture', label: 'Picture settings', value: set ? `${set} set` : 'as it is', set: Boolean(set), opens: true, onPress: () => setVrOpen('picture')});
  }
  // The size a PC or Quest game renders at: Ghost VR's pick, or fixed for a heavy game (data/picture.js).
  if (tiled) {
    const scale = streamTick >= 0 ? pictureScale(info.tile) : null;
    row(picture, 'picture', {icon: 'eye', label: 'Picture size', value: pictureWords(scale), set: Boolean(scale),
      onStep: by => change(() => nextPictureSize(info.tile, by), next => (next ? `${pictureSize(next, game.t === 'quest')} per eye from the next start` : 'From the next start'))});
  }
  // How much of the headset's width a PC game draws (data/picturewidth.js): lines up Borderlands 2 VR's crosshair.
  if (tiled && game.t !== 'quest') {
    const width = streamTick >= 0 ? pictureWidth(info.tile) : null;
    row(picture, 'picturewidth', {icon: 'space', label: 'Picture width', value: pictureWidthWords(width), set: width !== null,
      onStep: by => change(() => nextPictureWidth(info.tile, by), () => 'From the next start')});
  }
  // Texture filtering: a PC or Quest game's slanted surfaces kept sharp (data/textures.js).
  if (tiled) {
    const textures = streamTick >= 0 ? texturesOf(info.tile) : null;
    row(picture, 'textures', {icon: 'layers', label: 'Texture filtering', value: textureWords(textures), set: textures.aniso > 0,
      onStep: by => change(() => nextTextures(info.tile, by))});
  }
  // AI upscaling: for a game with DLSS, FSR or XeSS of its own (data/upscaling.js), put in and set in a window of its own; for any
  // other, QSSR on the pictures it hands to the headset (PS5XR's xr_qssr.c).
  const upscaling = tiled && streamTick >= 0 ? upscalingOf(info.tile) : null;
  if (upscaling && vrAt && !upscaling.on && qssrForAny(game, info)) {
    const qssr = settingTick >= 0 ? vrValues(vrAt).qssr : 0;
    row(picture, 'upscale', {icon: 'upscale', label: 'AI upscaling', value: qssr ? `QSSR, ${vrWords('qssr', qssr)}` : 'off', set: qssr > 0, opens: true, onPress: () => setVrOpen('upscale')});
  } else if (upscaling?.has?.length) {
    const picked = upscaling.on && vrAt ? vrValues(vrAt).upscaler : 0;
    row(picture, 'upscale', {icon: 'upscale', label: 'AI upscaling', value: picked ? vrWords('upscaler', picked) : upscalingWords(upscaling), set: upscaling.on, opens: true, onPress: () => setVrOpen('upscale')});
  }
  // What the game's own engine draws: shadows, reflections, far detail (data/graphics.js), for Unreal and Unity on PS4 and
  // Unreal on PC. With UEVR the rest is its highest (Ghost VR's default) or what the player sets in the game.
  const inTile = tiled ? graphicsWay(info) : null, engine = vrAt && game.t === 'psvr' && here ? engineOf(info.id) : inTile ? 'unreal' : 'other';
  if (vrAt && vrHas('horizon', vrAt.side)) {   // DRIVECLUB's own (ps4/agent/dc128_look.c)
    const set = settingTick >= 0 ? vrCount(vrValues(vrAt), TRACK_GROUPS) : 0;
    row(picture, 'graphics', {icon: 'image', label: 'Graphics', value: set ? `${set} set` : 'as they are', set: Boolean(set), opens: true, onPress: () => setVrOpen('track')});
  } else if (vrAt && engine !== 'other') {
    const own = inTile === 'uevr' && ownGraphics(info.tile), words = settingTick >= 0 ? graphicsWords(vrValues(vrAt), vrAt.side, graphicsWithout(engine)) : '';
    row(picture, 'graphics', {icon: 'image', label: 'Graphics', value: words || (inTile !== 'uevr' ? 'as they are' : own ? 'set in the game' : 'highest'), set: own || Boolean(words), opens: true,
      onPress: () => setVrOpen('graphics')});
  }
  // ASTRO BOT 1.00's extras (AstroBotVR2's, user 11-24: the game's own extras on its page).
  if (here && game.t === 'psvr' && info.id === ASTRO_ID) {
    const on = settingTick >= 0 && titleSetting(info.id, ASTRO_EXTRAS) === 'on';
    row(picture, 'astro', {icon: 'addon', label: ASTRO_EXTRAS.label, value: settingWords(ASTRO_EXTRAS, on ? 'on' : null), set: on, opens: true, onPress: () => setAstroOpen(true)});
  }

  // PLAYING. The settings menu inside the headset (core/vrmenu.h): opened with L1 + R1 + touchpad, off for a game that
  // needs those buttons itself.
  if (vrAt) {
    const on = settingTick >= 0 && vrValues(vrAt).menu !== 0;
    row(playing, 'vrmenu', {icon: 'vr2', label: vrRow('menu').label, value: vrWords('menu', on ? 1 : 0), set: !on,
      onStep: () => change(() => { setVrValues(vrAt, {...vrValues(vrAt), menu: on ? 0 : 1}); return !on; },
        next => (next ? 'In the headset: L1 + R1 + touchpad, or both grips and both sticks' : 'Off for this game'))});
    // Turning with the stick, blinders, the height of the view (core/comfort.h).
    const eased = settingTick >= 0 ? vrCount(vrValues(vrAt), COMFORT_GROUPS) : 0, preset = vrPreset(vrValues(vrAt));
    row(playing, 'comfort', {icon: 'seat', label: 'Comfort', value: !eased ? 'as it is' : preset > 0 ? VR_PRESETS[preset][0] : `${eased} set`, set: Boolean(eased), opens: true,
      onPress: () => setVrOpen('comfort')});
    // What each button does, left-handed play, grips that stay on, the sticks (core/buttons.h).
    const mapped = settingTick >= 0 ? vrCount(vrValues(vrAt), BUTTON_GROUPS) + buttonsChanged(gameButtons(vrAt)) : 0;
    row(playing, 'buttons', {icon: 'pad', label: 'Buttons', value: mapped ? `${mapped} set` : 'as they are', set: Boolean(mapped), opens: true, onPress: () => setVrOpen('buttons')});
    // The game's rumble in the headset and the triggers, its strength, and rumble that got stuck (core/haptics.h).
    const felt = settingTick >= 0 ? vrCount(vrValues(vrAt), FEEL_GROUPS) : 0;
    row(playing, 'feel', {icon: 'rumble', label: 'Rumble and triggers', value: felt ? `${felt} set` : 'as it is', set: Boolean(felt), opens: true, onPress: () => setVrOpen('feel')});
    // DRIVECLUB: the seat, the horizon, the HUD, Sense steering and wheels (ps4/agent/dc128.c).
    if (vrHas('horizon', vrAt.side)) {
      const driven = settingTick >= 0 ? vrCount(vrValues(vrAt), DRIVE_GROUPS) : 0;
      row(playing, 'driving', {icon: 'wheel', label: 'Driving', value: driven ? `${driven} set` : 'as it is', set: Boolean(driven), opens: true, onPress: () => setVrOpen('driving')});
    }
    // Pictures between the game's own (xr_frames.c; made.c for PS4 games), and quad views (core/quads.h).
    const gen = settingTick >= 0 ? vrValues(vrAt) : {}, made = vrHas('frames', vrAt.side) ? 'frames' : 'double';
    const faster = [gen.rate ? `${gen.rate} a second` : null, gen.later ? 'less delay' : null, gen[made] ? `${vrWords(made, gen[made])} made` : null, gen.eyes ? 'eyes in turns' : null, gen.turbo ? 'turbo' : null, gen.quads ? 'quad views' : null].filter(Boolean);
    row(picture, 'frames', {icon: 'frames', label: 'Frame rate', value: !faster.length ? 'as it is' : faster.join(', ').length > 18 ? `${faster.length} set` : faster.join(', '),
      set: faster.length > 0, opens: true, onPress: () => setVrOpen('frames')});
    // Frames, GPU time and temperatures in front of the player (core/perf.h), in a running game too.
    // Settings > In the headset > Performance view shows it in every game, over this game's own when that's less (w28).
    const perf = settingTick >= 0 ? vrValues(vrAt).perf : 0, every = settingTick >= 0 ? (() => { try { return perfView(); } catch { return 0; } })() : 0;
    const over = perfOverWords(perf, every);
    row(picture, 'perf', {icon: 'speed', label: vrRow('perf').label, value: over || vrWords('perf', perf), set: Boolean(perf || over),
      onStep: by => change(() => { const next = vrStep('perf', perf, by); setVrValues(vrAt, {...vrValues(vrAt), perf: next}); return next; },
        next => (perfOverWords(next, every) ? `This game: ${vrWords('perf', next)}. Settings > In the headset shows it in every game (${PERF_WORDS[every]})` : null))});
  }
  // The angle of the hands and the laser in a PC or Quest game (data/handangle.js): Ancient Dungeon's laser pointed too
  // high; Quest games through the same PS5XR (w28); and to the side (VR Worlds w29: "a bit to the left").
  if (tiled) {
    const offset = streamTick >= 0 ? handOffset(info.tile) : null, turn = streamTick >= 0 ? handTurn(info.tile) : null;
    row(playing, 'pchandangle', {icon: 'sliders', label: 'Hand angle', value: handOffsetWords(offset), set: offset !== null,
      onStep: by => change(() => nextHandOffset(info.tile, by))});
    row(playing, 'pchandturn', {icon: 'sliders', label: 'Hand turn', value: handTurnWords(turn), set: turn !== null,
      onStep: by => change(() => nextHandTurn(info.tile, by))});
  }
  if (here && game.t === 'psvr' && info.id && !vrHas('horizon', vrAt?.side)) {   // (DRIVECLUB has no Moves)
    // The Move controllers' angle in the hand (Creed 477), up or down and to the side (w29).
    for (const setting of [HAND_ANGLE, HAND_TURN]) {
      const value = settingTick >= 0 ? titleSetting(info.id, setting) : null;
      row(playing, setting === HAND_ANGLE ? 'handangle' : 'handturn', {icon: 'sliders', label: setting.label,
        value: value === null ? 'as it is' : settingWords(setting, value), set: Boolean(value),
        onStep: by => change(() => nextTitleSetting(info.id, setting, by))});
    }
  }
  // PS VR games take Move 0 as either hand; a PS4 player held the wands the other way round, a Sense
  // controller can't be (data/tgovr.js). Offered unless the catalog says the game has no Move: 129 of its
  // 370 PS VR games have no controller list, Vader Immortal among them (reports 123, 124: hands swapped,
  // no button).
  const controllers = game.c || [];
  if (here && game.t === 'psvr' && (!controllers.length || controllers.some(c => c === 'move' || c === 'move_opt'))) {
    const swapped = isSwapped(game.k);
    row(playing, 'swap', {icon: 'repeat', label: 'Swap hands', value: swapped ? 'on' : 'off', set: swapped,
      onStep: () => change(() => { toggleSwapped(game.k); writeGameProfiles(game); })});
  }
  // A light-bar game (catalog f: h): the one setting that puts the controller in the player's hands, here where
  // the player looks, as well as in Settings (report 393).
  if (here && game.t === 'psvr' && game.f?.includes('h')) {
    row(playing, 'hands', {icon: 'person', label: 'Hand tracking', value: hands ? 'on' : 'off', set: hands,
      onStep: () => change(() => setHandsState(setHands(!hands)), 'For every PS VR game, from the next start')});
  }
  // A PC game with its own tile can play on a Quest instead of PS VR2 (data/remote.js).
  if (tiled) {
    row(playing, 'stream', {icon: 'cast', label: 'Stream to headset', value: streaming ? 'on' : 'off', set: streaming, onStep: () => change(() => {
      const on = setStreams(info.tile, !streaming);
      if (on) {
        setStreamHelp(true);
        placeCaptureHelper().catch(error => note(`stream: capture helper: ${error?.message || error}`));
      }
      return on;
    }, on => (on ? null : 'On PS VR2 again from the next start'))});
  }

  // THIS COPY. Steam's versions of a game Ghost VR downloaded from Steam (its Properties > Betas): the press steps through
  // them, Get downloads the one picked into the same folder, only the files that differ (data/install.js
  // steamVersions). HL:A's public build stayed on its loading screen (496 525 534 538), previous_release runs.
  if (tiled && info.source === 'steam' && game.i?.steam && info.path) {
    const versions = streamTick >= 0 ? steamVersions(info.path) : {branch: 'public', branches: []};
    const shown = wantBranch || versions.branch;
    row(copy, 'steam-version', {icon: 'layers', label: 'Steam version', value: shown, set: shown !== 'public', onStep: async by => {
      try {
        let list = versions.branches;
        if (!list.length) {
          if (!steamState().signedIn) throw new Error('Sign in to Steam to see this game’s versions');
          showToast('Asking Steam');
          list = (await refreshSteamVersions(game, info.path)).branches;
          reread();
          if (!list.length) throw new Error('Steam lists no other version');
        }
        const names = list.map(item => item.name);
        const next = names[(names.indexOf(shown) + by + names.length) % names.length];
        const picked = list.find(item => item.name === next);
        setWantBranch(next === versions.branch ? null : next);
        const when = picked?.updated ? new Date(picked.updated * 1000).toISOString().slice(0, 10) : '';
        const says = [picked?.description, when].filter(Boolean).join(', ');
        if (next !== versions.branch && says) showToast(says);
      } catch (error) {
        showToast(error.message, {error: true});
      }
    }});
    if (wantBranch && wantBranch !== versions.branch) {
      row(copy, 'steam-version-get', {icon: 'download', label: `Get ${wantBranch}`, set: true, onPress: () => {
        enqueue(game, 'steam', {appid: game.i.steam, path: info.path, branch: wantBranch});
        setWantBranch(null);
        showToast('Only the files that differ download');
      }});
    }
  }
  // Steam online (G3, data/steamonline.js): Valve's own Steam client beside the game instead of the offline emulator.
  // Offered only with features.txt's online-steam line, for a PC game whose copy names its Steam app.
  if (tiled && game.t !== 'quest' && onlineFeature()) {
    const online = streamTick >= 0 && isOnline(game);
    row(copy, 'steam-online', {icon: 'globe', label: 'Steam', value: online ? 'online' : 'offline', set: online, onStep: () => change(() => {
      const why = online ? '' : onlineBlocker(game, info, entryTextOf(info.tile));
      if (why) throw new Error(why);
      setOnline(game, !online);
    }, online ? undefined : 'Experimental: your Steam session is in the game\u2019s folder while it runs')});
  }
  // The player's own launch arguments, after Ghost VR's (Discord suggestion 1572174627155873842, impurfect)
  if (tiled && game.t !== 'quest') {
    const args = streamTick >= 0 ? customArgsOf(info.tile) : '';
    row(copy, 'args', {icon: 'settings', label: 'Launch arguments', value: args ? shorter(args) : 'none', set: Boolean(args), opens: true, onPress: async () => {
      const text = await askText(nav, {title: `Launch arguments for ${game.n}`, value: args, placeholder: '-vr -force-d3d11'});
      if (text == null) return;
      change(() => { if (!setCustomArgs(info.tile, text)) throw new Error('This game’s tile has no record yet: reinstall its VR first'); });
    }});
  }
  if (here && pc && !behind) row(copy, 'vr', {icon: 'refresh', label: 'Reinstall VR', onPress: setUpAgain});
  // The game's other versions: in the panel, or beside the ways to get it while nothing else is there.
  for (const version of familyOf(game).filter(one => one !== game)) {
    const key = version.k, icon = installInfo(version) ? 'ps5' : 'layers', label = `${PLATFORM[version.t] || 'PC'} version`;
    const open = () => nav.replace('game', {key: version.k, exact: true});
    if (here && game.t !== 'ps5vr') row(copy, key, {icon, label, opens: true, onPress: open});
    else main.push(<Button key={key} focusKey={`act-${key}`} icon={icon} label={label} onPress={open} />);
  }
  if (here && pc) {
    row(copy, 'remove', {icon: 'trash', label: sure ? 'Press again to remove' : 'Remove', tone: sure ? COLOR.bad : undefined, onBlur: () => setSure(false), onPress: () => {
      if (!sure) { setSure(true); return; }
      setSure(false);
      enqueue(game, 'remove', {path: info.path, tile: info.tile, source: info.source});
    }});
  }
  const panels = [['Picture', picture], ['Playing', playing], ['This copy', copy]].filter(([, rows]) => rows.length);

  const how = game.ab ? game.ab   // a game added by hand says how it runs itself (tools/catalog/community.json)
    : app ? `A PS5 app, ${app.mod} by ${app.by}.`
    : recipe ? `PS5 game, in VR with ${recipe.mod} by ${recipe.by}.`
    : game.t === 'other' ? OTHER_HOW[game.w] || HOW.other
    : game.t === 'uevr' && uevrPack(game) ? `${HOW.uevr}${!info && uevrPack(game).says ? `\n${uevrPack(game).says}` : ''}` : HOW[game.t];
  const ids = game.i?.ps4 || game.i?.ps5 || [];
  // What a mod still needs here: [text, tone]. The rest is on the mod's page.
  const modLines = info && !job && payload ? payload.lines.filter(([, tone]) => tone === 'warn') : [];
  if (game.t === 'uevr' && info && !job) modLines.push(...uevrSetupLines(uevrPack(game), info));
  const where = app || disk ? (info ? null : recipe.needs) : !pc
    ? info ? null : `Install your own ${game.t === 'ps5vr' ? 'PS5' : 'PS4'} copy${ids.length ? ` (${ids.slice(0, 3).join(', ')})` : ''} and it shows up here.`
    : null;

  return (
    <FocusScope autoFocus restoreFocus focusKey={`game-${game.k}`} inert={covered} onAction={onAction}
      onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        {/* The showcase panel covers the page: only the game's backdrop stays behind it. */}
        {loft ? null : <Shade />}
        <ScrollView className={showcasing ? 'hidden' : 'absolute inset-0'} revealInsets={{top: 90, bottom: 74}}>
          <View style={{marginLeft: px(LEFT), width: px(760)}}>
          {/* Focus anywhere up here brings the page back to its top, title and all. */}
          <View scrollAnchor className="gap-[16px]" style={{paddingTop: px(70)}}>
            <View className="gap-[16px]" style={loft ? loftCard() : undefined}>
            <Badges game={game} here={Boolean(info)} size="lg"
              extra={other.map(m => <TypeBadge key={m} game={{t: m}} size="lg" />)} />
            <Text numberOfLines={2} className="font-heavy text-[44px] leading-[50px] text-snow tracking-[-0.5px]">{game.n}</Text>
            {facts ? <Text numberOfLines={1} className={loft ? 'font-mid text-[20px] text-soft' : 'font-mid text-[16px] text-soft'}>{facts}</Text> : null}
            {game.w ? <Text className="font-mid text-[15px] text-warn">{WHY[game.w]}</Text> : null}
            {usesEac(game) ? (
              <View className="flex-row items-center gap-[10px]">
                <EacMark size="lg" />
                <Text className="font-mid text-[15px] text-warn">Can’t run: this version uses Easy Anti-Cheat.</Text>
              </View>
            ) : null}
            {game.drm ? <Text className="font-mid text-[15px] text-warn">{`Has ${game.drm}. Add your own copy.`}</Text> : null}
            {/* entry.js DIRECT_CALLS: only a copy from the player's Steam account, with Steam online, on kstuff-ng's dispatch. */}
            {directCalls(game, info) && onlineFeature() ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">{`${isOnline(game) ? '' : 'Turn on Steam: online for its licence check. '}Experimental: needs kstuff-ng with Syscall User Dispatch.`}</Text> : null}
            {/* research/08-viveport.md: without the Viveport app the SDK's licence check never answers. */}
            {info?.viveport_drm ? <Text className="font-mid text-[15px] text-warn">This copy has Viveport’s licence check, so it may stop before its menu.</Text> : null}
            {/* install.js programOf: Steam's DRM wrapper (SteamStub) where the program starts. install.js unwraps it on a copy downloaded with the player's Steam account (unwrapSteamStub); running Steam's own client in the tile is planned (PLAN G3). */}
            {info?.steamstub ? <Text numberOfLines={3} className="font-mid text-[15px] text-warn">{info.source === 'steam'
              ? 'Steam’s DRM closes this copy as it starts, and it couldn’t be unwrapped. Please report it.'
              : 'Steam’s DRM closes this copy as it starts. Sign in to Steam with the account that owns it.'}</Text> : null}
            {info?.steamstub && onlineFeature() && !isOnline(game) ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">Or turn on Steam: online (experimental).</Text> : null}
            {game.x?.length && !modsFor(game).length ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">
              {`VR mod: ${game.x.map(([name, author]) => (author ? `${name} by ${author}` : name)).join(', ')}`}
            </Text> : null}
            {modLines.map(([text, tone]) => (
              <Text key={text} numberOfLines={3} className={tone === 'warn' ? 'font-mid text-[15px] text-warn' : tone === 'soft' ? 'font-mid text-[15px] text-soft' : 'font-semi text-[15px]'}
                style={tone === 'lit' ? {color: type.color} : undefined}>{text}</Text>
            ))}
            {older ? <Text numberOfLines={2} className="font-semi text-[15px] text-warn">{older}</Text> : null}
            {game.f?.includes('h') && game.t === 'psvr' && !hands ? <Text numberOfLines={3} className="font-mid text-[15px] text-warn">{HANDS_OFF}</Text> : null}
            <View className="h-[6px]" />
            {job ? <JobPanel job={job} color={type.color} /> : null}
            {!job && failed && failed.error !== 'Cancelled' ? (
              <Text numberOfLines={2} className="font-semi text-[15px] text-bad">{`Last try stopped: ${failed.error}`}</Text>
            ) : null}
            {streaming && !job ? (
              <Text numberOfLines={2} className="font-semi text-[15px]" style={{color: type.color}}>
                {`Streams to ${CLIENT_NAME} on the Quest. PIN ${ensurePin()}`}
              </Text>
            ) : null}
            {!job && !failed && ended ? (
              <Text numberOfLines={2} className="font-semi text-[15px] text-warn">{`Last time it ended: ${ended.text}`}</Text>
            ) : null}
            </View>
            <FocusScope focusKey="game-actions" wrap>
              <View className="flex-row flex-wrap gap-x-[12px] gap-y-[14px]" style={{width: px(WIDE)}}>
                {main}
                {main.length ? <View className="w-[8px]" /> : null}
                {about}
              </View>
            </FocusScope>
            {panels.length ? (
              <Stepping focusKey="game-settings">
                <View className="flex-row gap-[16px]" style={{width: px(WIDE), marginTop: px(8)}}>
                  {panels.map(([title, rows]) => <Panel key={title} title={title} width={(WIDE - 2 * 16) / 3}>{rows}</Panel>)}
                </View>
              </Stepping>
            ) : null}
            {pc && !info && !job && !parked ? (loft ? <View className="self-start rounded-xl bg-ink/95 px-[24px] py-[10px]"><DownloadsTo /></View> : <DownloadsTo />) : null}
          </View>
          <View className="gap-[16px]" style={{marginTop: px(26), ...(loft ? {...loftCard(), width: px(WIDE)} : null)}}>
            <GameMods game={game} onLink={setLink} />
            <GameNexus game={game} />
            {prefs.howTo ? <PlayGuide game={game} color={type.color} how={how} where={where} /> : null}
            {/* shown with the guide on or off: the people behind a community port are always named */}
            {game.cr?.length ? <Credits credits={game.cr} color={type.color} /> : null}
            <GameAbout game={game} head={game.head || game} color={type.color} hide={hide} />
            <View className="h-[90px]" />
          </View>
          </View>
        </ScrollView>
        {showcasing ? null : <PageHints beside={hasBeside(params, 'key')} />}
        {link ? <LinkDialog title={link.title} url={link.url} color={type.color} onClose={closeLink} /> : null}
        {asking ? <WorksDialog game={game} color={type.color} onClose={closeAsking} /> : null}
        {confirming && !reporting ? <ConfirmDialog game={game} since={confirming} fix={confirming === 'fix' ? modById(params.fix) : null} color={type.color} onClose={closeConfirming}
          onBroken={brokenConfirming} /> : null}
        {showcasing ? <ShowcasePanel game={game} onClose={closeShowcase} /> : null}
        {streamHelp ? <StreamDialog game={game} color={type.color} onClose={closeStreamHelp} /> : null}
        {astroOpen ? <AstroExtrasDialog id={info?.id} color={type.color} onClose={() => { closeAstro(); setSettingTick(t => t + 1); }} /> : null}
        {vrOpen === 'upscale' && vrAt ? <UpscalePanel game={game} info={info} place={vrAt} color={type.color} onClose={closeVr}
          onJob={source => { closeVr(); enqueue(game, source); }} />
          : vrOpen === 'graphics' && vrAt ? <GraphicsPanel info={info} place={vrAt} color={type.color} onClose={closeVr} />
          : vrOpen && vrAt ? <VrPanel key={vrOpen} kind={vrOpen} place={vrAt} pad={takesPad(game)} color={type.color} onClose={closeVr}
            without={[...(EYE_METHODS.includes(info.method) ? [] : ['eyes']), ...(hasFirstPerson(game.k, info.method) ? [] : ['firstperson'])]}
            onSaved={(now, before) => { if (now.eyes !== before.eyes) syncEyes(info.tile); if (now.firstperson !== before.firstperson) syncFirstPerson(info.tile); }}
            hint={(key, value) => (key === 'eyes' && value && upscalingOf(info.tile).on ? 'AI upscaling smears with this on.' : null)} /> : null}
        {sharing && mine ? <ShareFixDialog game={game} mine={mine} color={type.color} onClose={closeSharing} /> : null}
        {reporting ? <ReportDialog game={game} failed={game.t === 'ps5vr' ? modFailed : info ? null : failed} color={type.color} onClose={closeReporting} /> : null}
        {unreporting ? <UnreportDialog id={unreporting} color={type.color} onClose={closeUnreporting} /> : null}
      </View>
    </FocusScope>
  );
}

