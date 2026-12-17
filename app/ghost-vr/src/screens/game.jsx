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
import {Button, COLOR, Icon, IconButton, px, size} from '../ui/kit.jsx';
import {Badges, TypeBadge, EacMark} from '../ui/badges.jsx';
import {Dialog} from '../ui/dialog.jsx';
import {JobPanel} from '../ui/jobpanel.jsx';
import {GameMods, hereFirmware, useMod, useModUpdates} from '../ui/modparts.jsx';
import {ShareFixDialog} from '../ui/sharefix.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {askText} from './keyboard.jsx';
import {Hints} from '../../ui.jsx';
import {familyOf, gameByKey, isConsoleGame, statusOf} from '../catalog/index.js';
import {TYPES, WHY, typeOf} from '../theme.js';
import {installInfo, installedVersion, usesEac} from '../data/console.js';
import {uevrPack, uevrSetupBehind, uevrSetupLines} from '../data/uevr.js';
import {enqueue, cancel, getJobs, subscribeJobs} from '../data/jobs.js';
import {launch} from '../data/launch.js';
import {isFavourite, note, prefs, setPref, toggleFavourite, isSwapped, toggleSwapped, sentReports, rememberReport, forgetReport} from '../data/state.js';
import {handsOn, setHands, writeGameProfiles} from '../data/tgovr.js';
import {ASTRO_EXTRAS, ASTRO_ID, ASTRO_OPTIONS, HAND_ANGLE, SHARPEN, SMOOTH, nextTitleSetting, settingLabel, titleSetting} from '../data/titlesettings.js';
import {steamState, subscribeSteam} from '../data/steam.js';
import {metaState, subscribeMeta} from '../data/meta.js';
import {sendWorks, sentWorks} from '../data/works.js';
import {answered} from '../data/confirm.js';
import {drives, preferredDrive} from '../data/drives.js';
import {ALWAYS_SENT, INSTALL_PROBLEM, LOG_ABOUT, PROBLEMS, REPORTS_PAGE, collectLogs, deleteReport, ebootInfo, ebootSendingNow, lastRun, sendReport} from '../data/reports.js';
import {firmwareOf, payloadMod} from '../data/payloadmods.js';
import {byOf, hasUpdate, inPlay, modById, modsFor, titleOf} from '../data/community.js';
import {logReader, playedWith} from '../data/modlogs.js';
import {myFix} from '../data/sharefix.js';
import {showToast} from '../app/events.js';
import {CLIENT_NAME, ensurePin, setStreams, streams} from '../data/remote.js';
import {nextPictureSize, pictureLabel, pictureScale, pictureSize} from '../data/picture.js';
import {handOffset, handOffsetLabel, nextHandOffset} from '../data/handangle.js';
import {entryTextOf, isOnline, onlineBlocker, onlineFeature, setOnline} from '../data/steamonline.js';
import {customArgsOf, ownGraphics, placeCaptureHelper, setCustomArgs, setOwnGraphics} from '../data/tiles.js';
import {refreshSteamVersions, steamVersions} from '../data/install.js';
import {factsOf} from './home.jsx';
import {ShowcasePanel} from './showcase.jsx';
import {NOTE_MIN, SHOTS_MAX, listEvidence, noteEnough, pick, sendEvidence} from '../data/evidence.js';
import {thumbUrl} from '../data/showcase.js';
import {launch as launchSound, playLaunch} from '../../sounds.js';

// The size eboot.txt gives, for the report dialog
const ebootMb = text => `${Math.max(1, Math.round((ebootInfo(text)?.bytes || 0) / 1048576))} MB`;

const LEFT = 56;

// How Ghost VR runs each type, in a sentence or two.
const HOW = {
  psvr: 'Plays the PS4 game itself. TGOVR turns its PS VR picture and controls into PS VR2 and Sense.',
  ps5vr: 'A PS5 game made for PS VR2, so Ghost VR adds nothing. Play starts the game itself from here; it needs no Home tile.',
  openvr: 'A SteamVR game. Ghost VR puts OpenComposite in, so it talks to PS VR2 instead of SteamVR.',
  openxr: 'An OpenXR game. It talks to PS VR2 through Ghost VR’s runtime as it is.',
  uevr: 'An Unreal Engine game made for flat screens. Ghost VR adds UEVR, which the Flat2VR community’s VR profiles run on.',
  refw: 'An RE Engine game made for flat screens. Ghost VR adds REFramework, which has the VR mode.',
  realvr: 'A flat game with Luke Ross’s R.E.A.L. VR mod. The mod is yours to bring, in the game’s folder.',
  mod: 'A flat game with a community VR mod. Ghost VR fetches the mod from its maker’s release page and puts it beside the game.',
  quest: 'A Meta Quest game: Ghost VR runs its Android build in Venture, the Quest emulator, on PS VR2. Bring your own copy: the APK and its OBB files, from your Quest or your Meta library.',
  other: 'Ghost VR doesn’t run this kind of game.',
};

const OTHER_HOW = {
  viveport: 'A Viveport game. Add your own copy and Ghost VR runs it like a SteamVR game.',
  libovr: 'This game only speaks the Oculus SDK, which Ghost VR can’t run.',
  quest: 'A Quest game. Add your own APK and its OBB files with Add from a folder, and Ghost VR runs it in Venture, the Quest emulator. Store games also need a Meta account.',
  mod: 'This game needs a community VR mod that Ghost VR doesn’t install. Add the game with the mod in place to try it.',
};

// How a game is started and what to try when it doesn't work, by how Ghost VR runs it.
const PC_PLAY = [
  'Start it from its tile on Home, or with Play here: Ghost VR closes and the game starts.',
  'The first start sets the game up and can take a minute or two. Later starts are quicker.',
  'Put the headset on and turn both Sense controllers on before the game reaches its menu.',
];
const PC_FIX = [
  'Back on Home straight away: press Reinstall VR here, then start it again.',
  'Nothing in the headset: wear the headset when the game starts, then start it again.',
  'Controllers do nothing: turn both Sense controllers on, then start the game again.',
  'Still not right: Report a problem. It sends the log of the last run so it can be fixed.',
];
const PC_EXTRA = {
  uevr: 'UEVR joins the game once it has started. Give the menu a few seconds to come up in the headset.',
  realvr: 'R.E.A.L. VR’s files have to be in the game’s folder before you add it.',
  quest: 'The first start turns the game’s Java into a form the PS5 can run and copies its data files once, so it can take a while. Keep the OBB files beside the APK or in a folder named after the game’s package, as a Quest and most releases keep them. Store games need a Meta account: Sign in to Meta.',
};
const GUIDE = {
  psvr: {
    play: [
      'Load TGOVR once after the console starts, before any PS VR game.',
      'Start the game from Home or with Play in VR, then put the headset on: the game waits until it is worn.',
      'Use the controller the game asks for. Sense controllers stand in for PS Move.',
    ],
    fix: [
      'Back on Home: close the game, check TGOVR is still loaded, then start it again.',
      'Nothing in the headset: wear it and give the game a few seconds after its logo.',
      'Buttons ignored: put the headset on properly. A PS VR2 notice can hold the controller.',
      'Left hand is the right one in the game: press Swap hands, then start it again.',
      'Still not right: Report a problem. It sends TGOVR’s log of this run so it can be fixed.',
    ],
  },
  ps5vr: {
    play: ['Press Play here or start it from Home. It is a PS VR2 game, so it runs as it is.'],
    fix: ['Ghost VR adds nothing to PS VR2 games, so a problem here is the game’s own.'],
  },
};
// A PS VR game that found its DualShock 4 by the light bar, through the PS Camera.
const HANDS = 'Hand tracking: where PS VR’s camera followed the DualShock 4’s light bar, the PS VR2 headset’s own cameras follow your hands and put the controller in them.';
const HANDS_PLAY = 'When the game shows the controller in VR, hold it in both hands in front of you: the headset finds your hands and the controller follows them.';
// Off (the default: a few other games took the console down starting it), the controller hangs in front of the
// head and turns by its own motion sensors, whose heading drifts: Statik's player (report 393) recentred every
// two minutes and called it "controller and head position quickly decalibrate".
const HANDS_OFF = 'Hand tracking is off, so the controller stays in front of you and its heading drifts. Turn it on below. It starts off because a few other games crashed with it.';
// A PS5 game with a payload mod (data/payloadmods.js): how its mod gets in, then the mod's own lines from its recipe.
const logDir = path => path.slice(0, path.lastIndexOf('/'));
function payloadGuide(recipe) {
  const needs = [recipe.firmware?.length ? `firmware ${recipe.firmware.join(' or ')}` : '',
    `the game’s ${recipe.titles.join(' or ')}${recipe.version ? ` version ${recipe.version}` : ''}`].filter(Boolean).join(' and ');
  return {
    play: [`Press Install ${recipe.mod} once. Ghost VR gets its newest release from ${recipe.by}’s page, sets it up in Payload Manager and starts it. From then on it starts with the console.`,
      ...(recipe.play || [])],
    fix: [`The game stays flat in the headset: ${recipe.mod} didn’t start. It needs ${needs}.`, ...(recipe.fix || []),
      `${recipe.mod}’s own page, below the buttons here, has Update when there’s a newer release, and Remove.`,
      `Still not right: press Report a problem. ${recipe.mod} is ${recipe.by}’s mod${recipe.resident.log ? `, its logs are in ${logDir(recipe.resident.log)}` : ''}, and its own page is ${recipe.page.replace(/^https:\/\//, '')}.`],
  };
}
const guideFor = game => (payloadMod(game) && game.t === 'ps5vr' ? payloadGuide(payloadMod(game)) : null) || (GUIDE[game.t] && game.f?.includes('h')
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
      className="rounded-lg overflow-hidden bg-ink border-[3px] focused:border-snow"
      style={{width: px(W + 6), height: px(H + 6), borderColor: picked ? color : '#2a2740'}}>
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
  const {logs, missing, install} = useMemo(() => collectLogs(game, failed, played), [game, failed, played]);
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
      placeholder: 'What you did, what you saw, and when (at the start, in a level, after a menu...)'});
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
        ? ' Keep Ghost VR open a minute: the game’s eboot.bin is still sending (it carries on next time you open Ghost VR).' : ''}`);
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
          {`${toMaker.by} makes ${toMaker.name}. With your yes they get the mod’s own log, what you wrote, your firmware and the versions, in private on Discord. That’s all they get. Network addresses are taken out.`}
        </Text>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">The report goes to theghostonline either way.</Text>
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
        {`The report goes on ${REPORTS_PAGE} for everyone to see. ${install ? 'The app’s log of the install' : 'These logs from the last run'} go with it, and only theghostonline reads them. Network addresses are taken out.`}
      </Text>
      {logs['eboot.txt'] && !left.has('eboot.txt') ? (
        <Text className="font-inter text-[15px] leading-[22px] text-soft">
          {`The game’s eboot.bin (${ebootMb(logs['eboot.txt'])}) goes too, the first time this version is reported, so a crash can be found in its code. It sends in the background and only theghostonline gets it.`}
        </Text>
      ) : null}
      <View className="flex-row flex-wrap gap-[8px]">
        {Object.keys(logs).map(name => (
          <View key={name} focusKey={`report-log-${name}`} onPress={() => toggleLog(name)} onFocus={() => setAbout(name)}
            className={`h-[30px] px-[12px] justify-center rounded-full border-2 focused:border-snow ${left.has(name) ? 'bg-transparent border-line' : 'bg-raised border-line'}`}>
            <Text className={`font-semi text-[13px] ${left.has(name) ? 'text-muted' : 'text-soft'}`}>{left.has(name) ? `${name} (left out)` : name}</Text>
          </View>
        ))}
      </View>
      <Text className="font-inter text-[14px] leading-[20px] text-muted" numberOfLines={2}>
        {about ? `${about}: ${LOG_ABOUT[about] || 'A log from the run.'}${about === ALWAYS_SENT ? '' : ' Press to leave it out or put it back.'}` : 'Move onto a log to see what it holds; press it to leave it out.'}
      </Text>
      {words ? (
        <Text className="font-inter text-[15px] leading-[22px] text-white" numberOfLines={3}>{`“${words}”`}</Text>
      ) : null}
      {!noteEnough(words) ? (
        <Text className="font-semi text-[14px] leading-[20px]" style={{color: COLOR.warn}}>
          {`Say exactly what happened before it sends (at least ${NOTE_MIN} letters): what you did, what you saw and when.`}
        </Text>
      ) : null}
      {!install ? (
        <View className="gap-[8px]">
          <Text className="font-heavy text-[13px] tracking-[2px] text-muted">
            {`SCREENSHOTS AND CLIPS${picked.length ? ` · ${picked.length} PICKED` : ''}`}
          </Text>
          {items === null ? (
            <Text className="font-inter text-[14px] text-muted">Looking for this game’s screenshots and clips…</Text>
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
                {`Press one to send it with the report: up to ${SHOTS_MAX} screenshots and one clip. Only theghostonline sees them.`}
              </Text>
            </>
          ) : (
            <Text className="font-inter text-[14px] leading-[20px] text-muted">
              {`No screenshots or clips of ${game.n} yet. If it still runs, press Create in the game to take a screenshot or save a clip, then report again: a picture shows the problem best.`}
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
      <Text className="font-inter text-[16px] leading-[24px] text-soft">{`It comes off ${REPORTS_PAGE}, and its logs are deleted on the server.`}</Text>
      <View className="flex-row gap-[12px]">
        <Button focusKey="unreport-keep" icon="back" label="Keep it" autoFocus onPress={onClose} />
        <Button focusKey="unreport-confirm" primary color={color} icon="close" label={busy ? 'Deleting…' : 'Delete it'} onPress={remove} disabled={busy} />
      </View>
    </Dialog>
  );
}

/** Numbered steps under a small heading. */
function Steps({title, steps, color}) {
  return (
    <View className="flex-1 gap-[10px]">
      <Text className="font-heavy text-[13px] text-muted tracking-[1.5px]">{title}</Text>
      {steps.map((step, i) => (
        <View key={step} className="flex-row gap-[10px]">
          <View className="w-[22px] h-[22px] rounded-full items-center justify-center" style={{backgroundColor: `${color}2e`}}>
            <Text className="font-heavy text-[12px]" style={{color}}>{String(i + 1)}</Text>
          </View>
          <Text className="flex-1 font-inter text-[14px] leading-[20px] text-soft">{step}</Text>
        </View>
      ))}
    </View>
  );
}

/** How the game runs, how to start it and what to try when it doesn't work. The ? button on the page
 * shows or hides it, and the choice stays for every game. It takes focus, so Down from the buttons
 * scrolls the page to it: nothing else below them does. */
function PlayGuide({game, color, how, where}) {
  const guide = guideFor(game);
  return (
    <View focusable focusKey="guide" className="gap-[16px] p-[22px] rounded-2xl bg-panel/85 border border-line focused:border-snow w-[740px]">
      <View className="flex-row items-center gap-[10px]">
        <View className="w-[4px] h-[18px] rounded-full" style={{backgroundColor: color}} />
        <Text className="font-heavy text-[16px] text-snow">Playing it</Text>
      </View>
      <Text className="font-inter text-[14px] leading-[21px] text-muted">{where ? `${how} ${where}` : how}</Text>
      {guide ? (
        <View className="flex-row gap-[24px]">
          <Steps title="HOW TO PLAY" steps={guide.play} color={color} />
          <Steps title="IF IT DOESN’T WORK" steps={guide.fix} color={COLOR.warn} />
        </View>
      ) : null}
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
        {fix ? `You used a fix by ${byOf(fix)} for ${game.n}, and you just played it.` : `${game.n} got a fix in Ghost VR ${since}, and you just played it.`}
      </Text>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        If it plays properly now, say so and the fix counts as working for everyone. If not, send a report with this run's log so it gets looked at again.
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
        {`This puts ${game.n} in Community tested for everyone who uses Ghost VR, and other players will get it expecting it to play.`}
      </Text>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        Only confirm if it plays properly in the headset: picture, tracking and controls, from start to playing.
      </Text>
      {mods.length ? (
        <Text numberOfLines={3} className="font-semi text-[15px] leading-[22px]" style={{color}}>
          {`It also counts for ${mods.map(mod => (mod.kind === 'settings' ? `the fix by ${byOf(mod)}` : titleOf(mod) === game.n ? `${mod.by}’s VR profile` : `${titleOf(mod)} by ${mod.by}`)).join(' and ')} on your firmware.`}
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
        {`From its next start, ${game.n} plays on a Quest instead of PS VR2. The PS5 runs it and sends it over your network.`}
      </Text>
      <View className="flex-row items-end gap-[16px]">
        <Text className="font-heavy text-[15px] text-muted tracking-[2px] mb-[8px]">PIN</Text>
        <Text className="font-heavy text-[44px] leading-[50px] tracking-[6px]" style={{color}}>{pin}</Text>
      </View>
      {[`1. On the Quest, install ${CLIENT_NAME} (it comes with each Ghost VR release).`,
        `2. Start ${game.n} from its tile on Home. It waits for the headset.`,
        `3. Open ${CLIENT_NAME} on the Quest, pick Ghost VR and type the PIN. Only the first time.`].map(step => (
        <Text key={step} className="font-inter text-[15px] leading-[22px] text-soft" style={{width: px(644)}}>{step}</Text>
      ))}
      <Text className="font-mid text-[14px] text-muted" style={{width: px(644)}}>The PIN, paired headsets and the last stream are in Settings › Stream to headset.</Text>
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
        {'From AstroBotVR2 by mtp: sharper eyes, adaptive triggers that follow the gadget in hand, the triggers '
          + 'working the touchpad, the headset buzzing when something hits your head, water and fire in both eyes.'}
      </Text>
      <Text className="font-mid text-[14px] text-muted" style={{width: px(724)}}>
        Only ASTRO BOT Rescue Mission 1.00 (CUSA12392). Changes count from its next start.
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

/** Where Get from Steam and Paste a link put the game, set in Settings > Downloads. */
function DownloadsTo() {
  const drive = preferredDrive(drives());
  const free = drive.total ? `, ${size(drive.free)} free` : '';
  return <Text className="font-mid text-[14px] text-muted">{`Downloads to ${drive.label}${free}. Change it in Settings › Downloads.`}</Text>;
}

export function GameScreen({params, hide, covered}) {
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
  // A PS5 game's payload mod, as VIVR for GTA VI: the one thing about its mods the page itself offers is getting it.
  const recipe = game?.t === 'ps5vr' ? payloadMod(game) : null;
  const payload = useMod(recipe ? modsFor(game).find(mod => mod.install === recipe) || null : null);
  useEffect(() => { if (game && !covered) lightFor(game); }, [game, covered]);
  useEffect(() => { note(`game page ${params.key}`); }, [params.key]);

  const job = jobs.find(j => j.key === game?.k && (j.state === 'queued' || j.state === 'running')) || null;
  const failed = jobs.filter(j => j.key === game?.k && j.state === 'failed').pop() || null;
  // How its last run ended, when that wasn't a normal quit (the tile itself only shows CE-108255-1).
  const ended = useMemo(() => (game && game.t !== 'psvr' && !job ? (() => { try { return lastRun(game); } catch { return null; } })() : null), [game, job]);

  const [sure, setSure] = useState(false);
  const [hands, setHandsState] = useState(() => { try { return handsOn(); } catch { return false; } });
  const play = useCallback(async () => {
    try {
      const online = await launch(game);
      playLaunch(launchSound);
      showToast(online || `Starting ${game.n}`, online ? {error: true} : undefined);
    } catch (error) {
      showToast(error.message, {error: true});
    }
  }, [game]);
  const onAction = useCallback(action => {
    if (action === 'square' && game) {
      showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`);
      return true;
    }
    return false;
  }, [game]);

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

  const buttons = [];
  if (job) {
    buttons.push(<Button key="cancel" focusKey="act-cancel" icon="close" label="Stop" onPress={() => cancel(job.id)} autoFocus />);
  } else if (info) {
    // A payload mod that isn't in yet comes first; everything else about it is on its own page.
    const get = payload?.primary?.key === 'install' ? payload.primary : null;
    if (get) buttons.push(<Button key="pmod" focusKey="act-pmod" primary color={type.color} icon="download" label={`Install ${recipe.mod}`} autoFocus onPress={get.onPress} />);
    buttons.push(<Button key="play" focusKey="act-play" primary={!get} color={type.color} icon="play" label={game.t === 'psvr' ? 'Play in VR' : 'Play'} onPress={play} autoFocus={!get} />);
    if (pc) {
      const behind = uevrSetupBehind(uevrPack(game), info) || inPlay(game).some(hasUpdate);
      buttons.push(<Button key="vr" focusKey="act-vr" icon={behind ? 'download' : 'refresh'} label={behind ? 'Update VR' : 'Reinstall VR'}
        lit={behind ? type.color : null} onPress={() => enqueue(game, 'vr', {path: info.path})} />);
      // The player's own launch arguments, after Ghost VR's (Discord suggestion 1572174627155873842, impurfect)
      if (info.tile && game.t !== 'quest') {
        buttons.push(<Button key="args" focusKey="act-args" icon="sliders" label="Launch arguments" onPress={async () => {
          const text = await askText(nav, {title: `Launch arguments for ${game.n}`, value: customArgsOf(info.tile), placeholder: '-vr -force-d3d11'});
          if (text == null) return;
          if (!setCustomArgs(info.tile, text)) { showToast('This game’s tile has no record yet: reinstall its VR first'); return; }
          setStreamTick(tick => tick + 1);
          const now = customArgsOf(info.tile);
          showToast(now ? `${game.n} starts with ${now}` : `${game.n} starts with Ghost VR’s arguments only`);
        }} />);
      }
      buttons.push(<Button key="remove" focusKey="act-remove" icon="close" label={sure ? 'Press again to remove' : 'Remove'}
        onPress={() => {
          if (!sure) { setSure(true); return; }
          setSure(false);
          enqueue(game, 'remove', {path: info.path, tile: info.tile, source: info.source});
        }} onBlur={() => setSure(false)} />);
    }
  } else if (pc && !parked) {
    if (appid && game.t !== 'realvr') {
      buttons.push(steam.signedIn
        ? <Button key="steam" focusKey="act-steam" primary color={type.color} icon="download" label="Get from Steam" autoFocus onPress={() => enqueue(game, 'steam', {appid})} />
        : <Button key="steam" focusKey="act-steam" primary color={type.color} icon="person" label="Sign in to Steam" autoFocus onPress={() => nav.push('add', {key: game.k, mode: 'steam'})} />);
    }
    buttons.push(<Button key="folder" focusKey="act-folder" icon="folder" label="Add from a folder" autoFocus={!buttons.length} onPress={() => nav.push('add', {key: game.k, mode: 'folder'})} />);
    buttons.push(<Button key="link" focusKey="act-link" icon="link" label="Paste a link" onPress={() => nav.push('add', {key: game.k, mode: 'link'})} />);
  }
  // Quest store games start Meta's platform, which needs an account (data/meta.js): one sign-in for all of them.
  if (game.t === 'quest' && !meta) {
    buttons.push(<Button key="meta" focusKey="act-meta" icon="person" label="Sign in to Meta" autoFocus={!buttons.length}
      onPress={() => nav.push('add', {mode: 'meta'})} />);
  }
  // Played here: the player can say it works, and again for a mod or a fix that came in since. A PS VR2 game works on its own,
  // so there it's about the mod in it.
  const modsIn = info && !job ? inPlay(game).map(mod => mod.id) : [];
  if (info && !job && (game.t !== 'ps5vr' || modsIn.length) && !sentWorks(game.k, modsIn)) {
    buttons.push(<Button key="works" focusKey="act-works" icon="check" label="It works" onPress={() => setAsking(true)} />);
  }
  // Something changed here that got the game going: others can have it as a fix (ui/sharefix.jsx).
  if (mine && mine.state !== 'listed') {
    buttons.push(<Button key="share" focusKey="act-share" icon={mine.state === 'sent' ? 'clock' : mine.state === 'refused' ? 'warning' : 'share'} lit={mine.state === 'new' ? type.color : null}
      label={mine.state === 'sent' ? 'My fix: waiting' : mine.state === 'refused' ? 'My fix: not taken' : 'Share my fix'} onPress={() => setSharing(true)} />);
  }
  // A PC game with its own tile can play on a Quest instead of PS VR2 (data/remote.js).
  if (info?.tile && !job && pc) {
    buttons.push(<Button key="stream" focusKey="act-stream" icon="cast" label={streaming ? 'Streams to headset' : 'Stream to headset'}
      onPress={() => {
        try {
          const on = setStreams(info.tile, !streaming);
          setStreamTick(tick => tick + 1);
          if (on) {
            setStreamHelp(true);
            placeCaptureHelper().catch(error => note(`stream: capture helper: ${error?.message || error}`));
          }
          else showToast(`${game.n} plays on PS VR2 again from its next start`);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
  }
  // The size a PC game renders at: Ghost VR's pick, or fixed for a heavy game (data/picture.js).
  if (info?.tile && !job && pc && game.t !== 'quest') {
    const scale = streamTick >= 0 ? pictureScale(info.tile) : null;
    buttons.push(<Button key="picture" focusKey="act-picture" icon="picture" label={pictureLabel(scale)}
      onPress={() => {
        try {
          const next = nextPictureSize(info.tile);
          setStreamTick(tick => tick + 1);
          showToast(next ? `${game.n} renders ${pictureSize(next)} per eye from its next start` : `Ghost VR picks ${game.n}’s picture size again from its next start`);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
  }
  // The angle of the hands and the laser in a PC game (data/handangle.js): Ancient Dungeon's laser pointed too high.
  if (info?.tile && !job && pc && game.t !== 'quest') {
    const offset = streamTick >= 0 ? handOffset(info.tile) : null;
    buttons.push(<Button key="pchandangle" focusKey="act-pchandangle" icon="sliders" label={handOffsetLabel(offset)}
      onPress={() => {
        try {
          const next = nextHandOffset(info.tile);
          setStreamTick(tick => tick + 1);
          showToast(next === null ? `${game.n}’s hands go back to Ghost VR’s angle from its next start`
            : `${game.n}’s hands and laser turn ${Math.abs(next)}° ${next > 0 ? 'up' : 'down'} from its next start`);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
  }
  // A UEVR game's graphics: its highest (Ghost VR's default) or what the player sets in the game (data/tiles.js).
  if (info?.tile && !job && pc && info?.method === 'uevr') {
    const own = streamTick >= 0 && ownGraphics(info.tile);
    buttons.push(<Button key="graphics" focusKey="act-graphics" icon="sliders" label={own ? 'Graphics: game\u2019s own' : 'Graphics: highest'}
      onPress={() => {
        try {
          setOwnGraphics(info.tile, !own);
          setStreamTick(tick => tick + 1);
          showToast(own ? `${game.n} starts at its highest graphics settings again` : `${game.n} keeps the graphics settings you pick in the game from its next start`);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
  }
  // Steam's versions of a game Ghost VR downloaded from Steam (its Properties > Betas): the press steps through
  // them, Get downloads the one picked into the same folder, only the files that differ (data/install.js
  // steamVersions). HL:A's public build stayed on its loading screen (496 525 534 538), previous_release runs.
  if (info?.tile && !job && pc && info.source === 'steam' && game.i?.steam && info.path) {
    const versions = streamTick >= 0 ? steamVersions(info.path) : {branch: 'public', branches: []};
    const shown = wantBranch || versions.branch;
    buttons.push(<Button key="steam-version" focusKey="act-steam-version" icon="layers" label={`Steam version: ${shown}`}
      onPress={async () => {
        try {
          let list = versions.branches;
          if (!list.length) {
            if (!steamState().signedIn) throw new Error('Sign in to Steam to see this game’s versions');
            showToast(`Asking Steam for ${game.n}’s versions…`);
            list = (await refreshSteamVersions(game, info.path)).branches;
            setStreamTick(tick => tick + 1);
            if (!list.length) throw new Error(`Steam lists no other version of ${game.n}`);
          }
          const names = list.map(item => item.name);
          const next = names[(names.indexOf(shown) + 1) % names.length];
          const picked = list.find(item => item.name === next);
          setWantBranch(next === versions.branch ? null : next);
          const when = picked?.updated ? new Date(picked.updated * 1000).toISOString().slice(0, 10) : '';
          showToast(next === versions.branch ? `${game.n} stays on ${next}`
            : `${next}${picked?.description ? `: ${picked.description}` : ''}${when ? ` (${when})` : ''}. Press Get ${next} to download it`);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
    if (wantBranch && wantBranch !== versions.branch) {
      buttons.push(<Button key="steam-version-get" focusKey="act-steam-version-get" icon="download" label={`Get ${wantBranch}`}
        onPress={() => {
          enqueue(game, 'steam', {appid: game.i.steam, path: info.path, branch: wantBranch});
          setWantBranch(null);
          showToast(`${game.n} moves to Steam's ${wantBranch} version: only the files that differ download`);
        }} />);
    }
  }
  // Steam online (G3, data/steamonline.js): Valve's own Steam client beside the game instead of the offline emulator.
  // Offered only with features.txt's online-steam line, for a PC game whose copy names its Steam app.
  if (info?.tile && !job && pc && game.t !== 'quest' && onlineFeature()) {
    const online = streamTick >= 0 && isOnline(game);
    buttons.push(<Button key="steam-online" focusKey="act-steam-online" icon="globe" label={online ? 'Steam: online' : 'Steam: offline'}
      onPress={() => {
        try {
          if (online) {
            setOnline(game, false);
            showToast(`${game.n} uses Steam offline again from its next start`);
          } else {
            const why = onlineBlocker(game, info, entryTextOf(info.tile));
            if (why) throw new Error(why);
            setOnline(game, true);
            showToast(`${game.n} starts with Steam online (experimental): your Steam session is in the game\u2019s own folder while it runs`);
          }
          setStreamTick(tick => tick + 1);
        } catch (error) {
          showToast(error.message, {error: true});
        }
      }} />);
  }
  // PS VR games take Move 0 as either hand; a PS4 player held the wands the other way round, a Sense
  // controller can't be (data/tgovr.js). Offered unless the catalog says the game has no Move: 129 of its
  // 370 PS VR games have no controller list, Vader Immortal among them (reports 123, 124: hands swapped,
  // no button).
  const controllers = game.c || [];
  if (info && !job && game.t === 'psvr' && (!controllers.length || controllers.some(c => c === 'move' || c === 'move_opt'))) {
    buttons.push(<Button key="swap" focusKey="act-swap" icon="repeat" label={isSwapped(game.k) ? 'Hands swapped' : 'Swap hands'}
      onPress={() => {
        const on = toggleSwapped(game.k);
        writeGameProfiles(game);
        showToast(on ? `Left and right swap in ${game.n} from its next start` : `Left and right go back to usual in ${game.n} from its next start`);
      }} />);
  }
  // A light-bar game (catalog f: h): the one setting that puts the controller in the player's hands, here where
  // the player looks, as well as in Settings (report 393).
  if (info && !job && game.t === 'psvr' && game.f?.includes('h')) {
    buttons.push(<Button key="hands" focusKey="act-hands" icon="person" label={hands ? 'Hand tracking: on' : 'Hand tracking: off'}
      onPress={() => {
        let on;
        try { on = setHands(!hands); } catch (error) { showToast(error.message, {error: true}); return; }
        setHandsState(on);
        showToast(on ? 'Hand tracking on from the next PS VR game you start' : 'Hand tracking off');
      }} />);
  }
  // The eye pictures' filter for every PS VR game (TGOVR filter.c, from AstroBotVR2): off unless set here.
  if (info && !job && game.t === 'psvr' && info.id) {
    for (const [setting, key] of [[SHARPEN, 'sharpen'], [SMOOTH, 'smooth'], [HAND_ANGLE, 'handangle']]) {
      const value = settingTick >= 0 ? titleSetting(info.id, setting) : null;
      buttons.push(<Button key={key} focusKey={`act-${key}`} icon="picture" label={settingLabel(setting, value)} lit={value ? type.color : null}
        onPress={() => {
          let now;
          try { now = nextTitleSetting(info.id, setting); } catch (error) { showToast(error.message, {error: true}); return; }
          setSettingTick(t => t + 1);
          showToast(`${settingLabel(setting, now)} in ${game.n} from its next start`);
        }} />);
    }
  }
  // ASTRO BOT 1.00's extras (AstroBotVR2's, user 11-24: the game's own extras on its page).
  if (info && !job && game.t === 'psvr' && info.id === ASTRO_ID) {
    const on = settingTick >= 0 && titleSetting(info.id, ASTRO_EXTRAS) === 'on';
    buttons.push(<Button key="astro" focusKey="act-astro" icon="sliders" label={settingLabel(ASTRO_EXTRAS, on ? 'on' : null)}
      lit={on ? type.color : null} onPress={() => setAstroOpen(true)} />);
  }
  for (const version of familyOf(game).filter(other => other !== game)) {
    buttons.push(<Button key={version.k} focusKey={`act-${version.k}`} icon={installInfo(version) ? 'ps5' : 'layers'}
      label={`${PLATFORM[version.t] || 'PC'} version`} onPress={() => nav.replace('game', {key: version.k, exact: true})} />);
  }
  buttons.push(<IconButton key="fav" focusKey="act-fav" icon="star" lit={isFavourite(game.k) ? COLOR.gold : null} autoFocus={!buttons.length}
    onPress={() => showToast(toggleFavourite(game.k) ? `${game.n} is in Favourites` : `${game.n} left Favourites`)} />);
  // How to play starts closed (user 11-16); the pref was `guide` (open by default) before 1.0.
  buttons.push(<Button key="guide" focusKey="act-guide" icon="question" label={prefs.howTo ? 'Hide how to play' : 'How to play'}
    lit={prefs.howTo ? type.color : null} onPress={() => setPref('howTo', !prefs.howTo)} />);
  // Clips the player recorded in this game, to send to the showcase (screens/showcase.jsx).
  if (info && !job && game.t !== 'ps5vr') {
    buttons.push(<Button key="showcase" focusKey="act-showcase" icon="video" label="Showcase" onPress={() => setShowcasing(true)} />);
  }
  // In the first row so it's seen without scrolling: after a run, or after an install that stopped.
  // For a PS5 game it's the mod that's reported: the one in it, or the one that didn't go in.
  const modFailed = payload?.failed && payload.failed.error !== 'Cancelled' ? payload.failed : null;
  const stopped = !info && !job && failed && failed.error !== 'Cancelled';
  if ((info || stopped) && !job && game.t !== 'other' && (game.t !== 'ps5vr' || modsIn.length || modFailed)) {
    buttons.push(<Button key="report" focusKey="act-report" icon="warning" label="Report a problem" onPress={() => setReporting(true)} />);
  }
  // The player's own newest report of this game can come down again, logs and all (Leonard, 11-06).
  const reported = sentReports(game.k)[0];
  if (reported) {
    buttons.push(<Button key="unreport" focusKey="act-unreport" icon="close" label={`Delete my report #${reported.id}`} onPress={() => setUnreporting(reported.id)} />);
  }

  const how = recipe ? `A PS5 game made for the TV. ${recipe.mod} by ${recipe.by}, a community mod, puts it in PS VR2. Ghost VR installs ${recipe.mod}, keeps it up to date and starts it with the console.`
    : game.t === 'other' ? OTHER_HOW[game.w] || HOW.other
    : game.t === 'uevr' && uevrPack(game) ? `${HOW.uevr} This game’s profile comes with the install.${!info && uevrPack(game).says ? ` ${uevrPack(game).says}` : ''}` : HOW[game.t];
  const ids = game.i?.ps4 || game.i?.ps5 || [];
  // What a mod still needs here: [text, tone]. The rest is on the mod's page.
  const modLines = info && !job && payload ? payload.lines.filter(([, tone]) => tone === 'warn') : [];
  if (game.t === 'uevr' && info && !job) modLines.push(...uevrSetupLines(uevrPack(game), info));
  const where = !pc
    ? info ? `On this console as ${info.id}.` : `Not on this console. Install the ${game.t === 'ps5vr' ? 'PS5' : 'PS4'} game (${ids.slice(0, 3).join(', ') || 'found by its name'}) and it shows up here.`
    : info ? `On this console${info.tile ? ` with its own Home tile (${info.tile})` : ''}.` : null;

  return (
    <FocusScope autoFocus restoreFocus focusKey={`game-${game.k}`} inert={covered} onAction={onAction}
      onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        {/* The showcase panel covers the page: only the game's backdrop stays behind it. */}
        <ScrollView className={showcasing ? 'hidden' : 'absolute inset-0'}>
          <View style={{marginLeft: px(LEFT), width: px(760)}}>
          {/* Focus anywhere up here brings the page back to its top, title and all. */}
          <View scrollAnchor className="gap-[16px]" style={{paddingTop: px(96)}}>
            <Badges game={game} here={Boolean(info)} size="lg"
              extra={other.map(m => <TypeBadge key={m} game={{t: m}} size="lg" />)} />
            <Text numberOfLines={2} className="font-heavy text-[44px] leading-[50px] text-snow tracking-[-0.5px]">{game.n}</Text>
            {facts ? <Text numberOfLines={1} className="font-mid text-[16px] text-soft">{facts}</Text> : null}
            {game.w ? <Text className="font-mid text-[15px] text-warn">{WHY[game.w]}</Text> : null}
            {usesEac(game) ? (
              <View className="flex-row items-center gap-[10px]">
                <EacMark size="lg" />
                <Text className="font-mid text-[15px] text-warn">Can’t run: this version uses Easy Anti-Cheat.</Text>
              </View>
            ) : null}
            {game.drm ? <Text className="font-mid text-[15px] text-warn">{`Has ${game.drm}. Add your own copy.`}</Text> : null}
            {/* research/08-viveport.md: without the Viveport app the SDK's licence check never answers. */}
            {info?.viveport_drm ? <Text className="font-mid text-[15px] text-warn">This copy has Viveport’s licence check, which waits for the Viveport app. A PS5 can’t run that app, so the game may stop before its menu.</Text> : null}
            {/* install.js programOf: Steam's DRM wrapper (SteamStub) where the program starts. install.js unwraps it on a copy downloaded with the player's Steam account (unwrapSteamStub); running Steam's own client in the tile is planned (PLAN G3). */}
            {info?.steamstub ? <Text numberOfLines={3} className="font-mid text-[15px] text-warn">{info.source === 'steam'
              ? 'This copy is wrapped in Steam’s DRM, which needs the Steam client running, so it closes as it starts. Ghost VR couldn’t unwrap it: press Report a problem so the log comes to us.'
              : 'This copy is wrapped in Steam’s DRM, which needs the Steam client running, so it closes as it starts. Sign in to Steam in Ghost VR with the account that owns the game, and Ghost VR unwraps your copy.'}</Text> : null}
            {info?.steamstub && onlineFeature() && !isOnline(game) ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">Or set Steam: online (experimental): Valve’s own Steam client then runs beside the game, as on a PC.</Text> : null}
            {info?.unwrapped ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">Ghost VR unwrapped Steam’s DRM on your own copy so it runs without the Steam client.</Text> : null}
            {game.x?.length && !modsFor(game).length ? <Text numberOfLines={2} className="font-mid text-[15px] text-soft">
              {`VR mod: ${game.x.map(([name, author]) => (author ? `${name} by ${author}` : name)).join(', ')}`}
            </Text> : null}
            {modLines.map(([text, tone]) => (
              <Text key={text} numberOfLines={3} className={tone === 'warn' ? 'font-mid text-[15px] text-warn' : tone === 'soft' ? 'font-mid text-[15px] text-soft' : 'font-semi text-[15px]'}
                style={tone === 'lit' ? {color: type.color} : undefined}>{text}</Text>
            ))}
            {game.f?.includes('h') ? <Text numberOfLines={3} className="font-semi text-[15px]" style={{color: type.color}}>{HANDS}</Text> : null}
            {game.f?.includes('h') && game.t === 'psvr' && !hands ? <Text numberOfLines={3} className="font-mid text-[15px] text-warn">{HANDS_OFF}</Text> : null}
            <View className="h-[6px]" />
            {job ? <JobPanel job={job} color={type.color} /> : null}
            {!job && failed && failed.error !== 'Cancelled' ? (
              <Text numberOfLines={2} className="font-semi text-[15px] text-bad">{`Last try stopped: ${failed.error}`}</Text>
            ) : null}
            {streaming && !job ? (
              <Text numberOfLines={2} className="font-semi text-[15px]" style={{color: type.color}}>
                {`Streams to a headset: start it from its tile, then open ${CLIENT_NAME} on the Quest. PIN ${ensurePin()}.`}
              </Text>
            ) : null}
            {!job && !failed && ended ? (
              <Text numberOfLines={2} className="font-semi text-[15px] text-warn">{`Last time it ended: ${ended.text}`}</Text>
            ) : null}
            <FocusScope focusKey="game-actions" wrap>
              {/* Wider than the text column, so Report a problem stays in this row beside the star. */}
              <View className="flex-row flex-wrap gap-[12px]" style={{width: px(1280 - 2 * LEFT)}}>{buttons}</View>
            </FocusScope>
            {pc && !info && !job && !parked ? <DownloadsTo /> : null}
          </View>
          <View className="gap-[16px]" style={{marginTop: px(26)}}>
            <GameMods game={game} />
            {prefs.howTo ? <PlayGuide game={game} color={type.color} how={how} where={where} /> : null}
            <View className="h-[120px]" />
          </View>
          </View>
        </ScrollView>
        <View className={showcasing ? 'hidden' : 'absolute right-[56px] bottom-[18px]'}>
          <Hints items={[['square', 'Favourite']]} />
        </View>
        {asking ? <WorksDialog game={game} color={type.color} onClose={closeAsking} /> : null}
        {confirming && !reporting ? <ConfirmDialog game={game} since={confirming} fix={confirming === 'fix' ? modById(params.fix) : null} color={type.color} onClose={closeConfirming}
          onBroken={brokenConfirming} /> : null}
        {showcasing ? <ShowcasePanel game={game} onClose={closeShowcase} /> : null}
        {streamHelp ? <StreamDialog game={game} color={type.color} onClose={closeStreamHelp} /> : null}
        {astroOpen ? <AstroExtrasDialog id={info?.id} color={type.color} onClose={() => { closeAstro(); setSettingTick(t => t + 1); }} /> : null}
        {sharing && mine ? <ShareFixDialog game={game} mine={mine} color={type.color} onClose={closeSharing} /> : null}
        {reporting ? <ReportDialog game={game} failed={game.t === 'ps5vr' ? modFailed : info ? null : failed} color={type.color} onClose={closeReporting} /> : null}
        {unreporting ? <UnreportDialog id={unreporting} color={type.color} onClose={closeUnreporting} /> : null}
      </View>
    </FocusScope>
  );
}

