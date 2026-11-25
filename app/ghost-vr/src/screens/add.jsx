// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Getting a PC game onto the console, three ways:
//   steam   sign in with the Steam app on a phone (QR), then Get from Steam on the game page
//   folder  pick the game's folder on the internal drive, an M.2 or a USB drive (copied there by
//           FTP or from a PC); Ghost VR checks the files and puts the VR build in beside them
//           (or the player picks the program to start, when they know better than detection)
//   link    type or paste a direct link to your own zip, 7z or rar of the game
//   meta    sign in to Meta for Quest store games (data/meta.js): Meta's page in the console's browser
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, FocusScope, ScrollView, FileSystem} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {useNav} from '../ui/nav.jsx';
import {Hints} from '../../ui.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {ON_CONSOLE} from '../data/console.js';
import {DATA_DIR} from '../data/state.js';
import {enqueue} from '../data/jobs.js';
import {pollQrSignIn, startQrSignIn, stopQrSignIn} from '../data/steam.js';
import {signInMeta} from '../data/meta.js';
import {showToast} from '../app/events.js';
import {askText} from './keyboard.jsx';
import {LAUNCH_FILE, readLaunchFile} from '../data/launchfile.js';

const LEFT = 56;

// --- Steam ------------------------------------------------------------------------------------

const QR_BOX = 228;   // the code inside the white square, whose margin is its quiet zone

/** The code as one row of runs per line: far fewer views than one per module. */
const QrCode = memo(function QrCode({size, modules}) {
  const cell = Math.floor(QR_BOX / size);
  const rows = useMemo(() => {
    const lines = [];
    for (let y = 0; y < size; y++) {
      const runs = [];
      let start = 0;
      for (let x = 1; x <= size; x++) {
        if (x === size || modules[y * size + x] !== modules[y * size + start]) {
          runs.push({dark: modules[y * size + start] === '1', cells: x - start});
          start = x;
        }
      }
      lines.push(runs);
    }
    return lines;
  }, [size, modules]);
  return (
    <View>
      {rows.map((runs, y) => (
        <View key={y} className="flex-row" style={{height: cell}}>
          {runs.map((run, x) => <View key={x} style={{width: run.cells * cell, height: cell, backgroundColor: run.dark ? '#000000' : '#ffffff'}} />)}
        </View>
      ))}
    </View>
  );
});

function SteamSignIn({game, onDone}) {
  const [code, setCode] = useState(null);
  const [error, setError] = useState(null);
  useEffect(() => {
    let live = true;
    let timer = null;
    const poll = () => {
      if (!live) return;
      let wait = 500;
      try {
        const reply = pollQrSignIn();
        if (reply.done) { showToast(`Signed in to Steam as ${reply.account}`); onDone(); return; }
        if (reply.size) {
          setCode(current => (current?.version === reply.version ? current : reply));
          wait = ON_CONSOLE ? 1500 : 2500;
        }
      } catch (err) { setError(err.message); return; }
      timer = setTimeout(poll, wait);
    };
    startQrSignIn().then(poll, err => live && setError(err.message));
    return () => {
      live = false;
      clearTimeout(timer);
      try { stopQrSignIn(); } catch { /* it had ended */ }
    };
  }, [onDone]);
  return (
    <View className="flex-row gap-[40px] items-start">
      <View className="w-[260px] h-[260px] rounded-2xl bg-snow items-center justify-center" style={{backgroundColor: '#ffffff'}}>
        {code ? <QrCode size={code.size} modules={code.modules} />
          : error ? <Icon name="warning" size={40} color={COLOR.bad} /> : <Spinner color="#16142a" />}
      </View>
      <View className="w-[520px] gap-[14px]">
        <Text className="font-heavy text-[26px] text-snow">Sign in to Steam</Text>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">
          Open the Steam app on your phone, tap the shield, then scan this code. Ghost VR keeps the sign-in on this console only.
        </Text>
        {error ? <Text className="font-semi text-[15px] text-bad">{error}</Text> : null}
        {game ? <Text className="font-mid text-[15px] text-muted">{`After that, ${game.n} downloads from your library.`}</Text> : null}
      </View>
    </View>
  );
}

// --- Meta -------------------------------------------------------------------------------------

const META_STEPS = {
  start: 'Asking Meta for a sign-in…',
  browser: 'Meta’s page is open in the browser. Sign in, or make an account there, then press Continue. ' +
    'The browser then says “This data isn’t supported by the PS5”: that’s the sign-in arriving. Press OK, close the ' +
    'browser and wait here a few seconds.',
  verify: 'Checking the account with Meta…',
};

function MetaSignIn({onDone}) {
  const [step, setStep] = useState(null);
  const [error, setError] = useState(null);
  const [attempt, setAttempt] = useState(0);
  const begin = useCallback(() => { setError(null); setStep('start'); setAttempt(n => n + 1); }, []);
  useEffect(() => {
    if (!attempt) return undefined;
    let live = true;
    signInMeta({onStep: name => live && setStep(name)}).then(({alias}) => {
      if (!live) return;
      showToast(`Signed in to Meta as ${alias}`);
      onDone();
    }, err => { if (live) { setError(err.message); setStep(null); } });
    return () => { live = false; };
  }, [attempt, onDone]);
  return (
    <View className="w-[760px] gap-[16px]">
      <Text className="font-heavy text-[26px] text-snow">Sign in to Meta</Text>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        Quest store games need a Meta account to start, as on a Quest. The sign-in stays on this console and covers every
        Quest game. A game you don’t own on that account may stop at Meta’s ownership check.
      </Text>
      {step ? (
        <View className="flex-row gap-[14px] items-center">
          <Spinner />
          <Text className="flex-1 font-mid text-[16px] leading-[24px] text-snow">{META_STEPS[step]}</Text>
        </View>
      ) : null}
      {error ? <Text className="font-semi text-[15px] text-bad">{error}</Text> : null}
      {!step ? (
        <View className="flex-row gap-[12px]">
          <Button primary icon="globe" label={error ? 'Try again' : 'Open Meta’s page'} onPress={begin} autoFocus />
        </View>
      ) : null}
    </View>
  );
}

// --- folder -----------------------------------------------------------------------------------

function roots() {
  if (!ON_CONSOLE) return [{label: 'Preview data', path: DATA_DIR}];
  const found = [{label: 'Console storage', path: '/data'}];
  for (const i of [0, 1]) if (FileSystem.exists(`/mnt/ext${i}`)) found.push({label: `M.2 drive ${i + 1}`, path: `/mnt/ext${i}`});
  for (let i = 0; i < 8; i++) if (FileSystem.exists(`/mnt/usb${i}`)) found.push({label: `USB drive ${i + 1}`, path: `/mnt/usb${i}`});
  return found;
}

function folders(path) {
  try {
    return FileSystem.readDir(path).filter(entry => entry.isDirectory && !entry.name.startsWith('.'))
      .map(entry => entry.name).sort((a, b) => a.localeCompare(b));
  } catch {
    return [];
  }
}

/** Every .exe under `root` (paths relative to it), shallow ones first, for the player's own pick; with `launchers`,
 * the shortcuts and batch files too (launchfile.js reads the program and arguments out of them). */
function programs(root, launchers = false) {
  const found = [];
  const walk = (dir, depth) => {
    let entries = [];
    try { entries = FileSystem.readDir(dir ? `${root}/${dir}` : root); } catch { return; }
    for (const entry of entries) {
      if (entry.name.startsWith('.') || found.length >= 300) continue;
      const path = dir ? `${dir}/${entry.name}` : entry.name;
      if (entry.isDirectory) {
        if (depth < 5) walk(path, depth + 1);
      } else if (/\.exe$/i.test(entry.name) || (launchers && LAUNCH_FILE.test(entry.name))) {
        found.push(path);
      }
    }
  };
  walk('', 0);
  const depth = path => path.split('/').length;
  return found.sort((a, b) => depth(a) - depth(b) || a.localeCompare(b));
}

const FolderRow = memo(function FolderRow({name, onPress, autoFocus, index, icon = 'folder'}) {
  const [focused, setFocused] = useState(false);
  return (
    <View onPress={onPress} autoFocus={autoFocus} focusKey={`folder-${index}`} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      className="flex-row items-center h-[50px] px-[16px] gap-[14px] rounded-xl bg-panel/85 border-2 border-line focused:border-snow focused:bg-raised w-[760px]">
      <Icon name={icon} size={20} color={focused ? COLOR.snow : COLOR.accent} />
      <Text numberOfLines={1} className="flex-1 font-semi text-[15px] text-snow">{name}</Text>
      <Icon name="chevron" size={18} color={COLOR.muted} />
    </View>
  );
});

function FolderPicker({game, onPicked}) {
  const places = useMemo(roots, []);
  const [path, setPath] = useState(null);
  const [choosing, setChoosing] = useState(false);   // the list of programs, to pick the one to start
  const names = useMemo(() => (path ? folders(path) : []), [path]);
  const exes = useMemo(() => (choosing && path ? programs(path, true) : []), [choosing, path]);
  const pick = useCallback(async (exe = null) => {
    // A shortcut or .bat: the program and arguments in it (Discord suggestion 1572174627155873842)
    if (exe && LAUNCH_FILE.test(exe)) {
      const read = await readLaunchFile(path, exe, exes.filter(item => /\.exe$/i.test(item)));
      if (!read.exe) {
        showToast(read.error);
        return;
      }
      enqueue(game, 'folder', {path, exe: read.exe, args: read.args});
      showToast(`Adding ${game.n} with ${read.exe.slice(read.exe.lastIndexOf('/') + 1)}${read.args ? ` ${read.args}` : ''}`);
      onPicked();
      return;
    }
    enqueue(game, 'folder', exe ? {path, exe} : {path});
    showToast(exe ? `Adding ${game.n} with ${exe.slice(exe.lastIndexOf('/') + 1)}` : `Adding ${game.n} from ${path}`);
    onPicked();
  }, [game, path, onPicked, exes]);
  const up = useCallback(() => {
    if (choosing) {
      setChoosing(false);
      return true;
    }
    if (!path) return false;
    const atRoot = places.some(place => place.path === path);
    setPath(atRoot ? null : path.slice(0, path.lastIndexOf('/')) || null);
    return true;
  }, [path, places, choosing]);
  return (
    <FocusScope onBack={up} restoreFocus={false}>
      <View className="gap-[12px]">
        <Text className="font-heavy text-[26px] text-snow">{choosing ? 'Pick the program' : 'Add from a folder'}</Text>
        <Text className="font-inter text-[16px] leading-[24px] text-soft w-[760px]">
          {choosing ? `The .exe Ghost VR starts for ${game.n}. Its VR files go in beside it. A shortcut or .bat gives its program and launch arguments.`
            : path && game.t === 'quest' ? `Open the folder that holds ${game.n}’s .apk and its OBB files, then pick Use this folder.`
            : path ? `Open the folder that holds ${game.n}’s .exe, then pick Use this folder. To choose the program yourself, pick Pick the .exe.`
              : 'Copy the game’s folder to the console or a drive first, by FTP or from a PC. Then find it here.'}
        </Text>
        {path && !choosing ? (
          <View className="flex-row items-center gap-[14px]">
            <Button primary color={typeOf(game).color} icon="check" label="Use this folder" onPress={() => pick()} autoFocus />
            {/* A Quest game is its APK, there's no program to pick (detect.js questApk). */}
            {game.t === 'quest' ? null : <Button icon="file" label="Pick the .exe" onPress={() => setChoosing(true)} />}
            <Text numberOfLines={1} className="font-mid text-[14px] text-muted w-[300px]">{path}</Text>
          </View>
        ) : null}
        {choosing ? <View className="flex-row"><Button icon="back" label="Back to the folder" onPress={() => setChoosing(false)} autoFocus={!exes.length} /></View> : null}
        <ScrollView key={choosing ? `exe:${path}` : path || 'places'} style={{height: px(330)}}>
          <View className="gap-[8px] pb-[20px]">
            {choosing ? exes.map((exe, i) => (
              <FolderRow key={exe} name={exe} index={i} icon="file" autoFocus={i === 0} onPress={() => pick(exe)} />
            )) : path ? names.map((name, i) => (
              <FolderRow key={name} name={name} index={i} onPress={() => setPath(`${path}/${name}`)} />
            )) : places.map((place, i) => (
              <FolderRow key={place.path} name={place.label} index={i} autoFocus={i === 0} onPress={() => setPath(place.path)} />
            ))}
            {choosing && !exes.length ? <Text className="font-mid text-[15px] text-muted">No .exe, shortcut or .bat in this folder</Text> : null}
            {path && !choosing && !names.length ? <Text className="font-mid text-[15px] text-muted">No folders in here</Text> : null}
          </View>
        </ScrollView>
      </View>
    </FocusScope>
  );
}

// --- link -------------------------------------------------------------------------------------

function LinkEntry({game, onDone}) {
  const nav = useNav();
  const [url, setUrl] = useState('');
  const type = async () => {
    const text = await askText(nav, {title: `Link to ${game.n}`, value: url, kind: 'url', placeholder: 'https://'});
    if (text != null) setUrl(text.trim());
  };
  const ok = /^https?:\/\/\S+\.\S+/i.test(url);
  const start = () => {
    enqueue(game, 'link', {url});
    showToast(`Downloading ${game.n}`);
    onDone();
  };
  return (
    <View className="gap-[14px] w-[760px]">
      <Text className="font-heavy text-[26px] text-snow">Paste a link</Text>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">
        A direct link to your own copy of the game as a zip, 7z or rar. Ghost VR downloads it, unpacks it and adds the VR build.
      </Text>
      <View className="h-[56px] px-[18px] justify-center rounded-2xl bg-panel/90 border-2 border-line">
        <Text numberOfLines={1} className={url ? 'font-semi text-[16px] text-snow' : 'font-mid text-[16px] text-muted'}>{url || 'No link yet'}</Text>
      </View>
      {url && !ok ? <Text className="font-semi text-[14px] text-bad">That doesn’t look like a web link</Text> : null}
      <View className="flex-row gap-[12px]">
        <Button icon="globe" label={url ? 'Change the link' : 'Type the link'} onPress={type} autoFocus={!url} />
        {ok ? <Button primary color={typeOf(game).color} icon="download" label="Download" onPress={start} autoFocus /> : null}
      </View>
    </View>
  );
}

// --- screen -----------------------------------------------------------------------------------

export function AddScreen({params, hide, covered}) {
  const nav = useNav();
  const game = gameByKey(params.key);
  const close = useCallback(() => nav.pop(), [nav]);
  const signedIn = useCallback(() => {
    nav.pop();
    if (game && game.i?.steam) enqueue(game, 'steam', {appid: game.i.steam});
  }, [nav, game]);
  return (
    <FocusScope autoFocus trap restoreFocus focusKey={`add-${params.mode}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink/80'}>
        <View className="absolute gap-[24px]" style={{left: px(LEFT + 60), top: px(90)}}>
          {game ? (
            <View className="flex-row items-center gap-[10px]">
              <TypeBadge game={game} />
              <Text numberOfLines={1} className="font-semi text-[17px] text-soft">{game.n}</Text>
            </View>
          ) : null}
          {params.mode === 'steam' ? <SteamSignIn game={game} onDone={signedIn} />
            : params.mode === 'meta' ? <MetaSignIn onDone={close} />
            : params.mode === 'folder' ? <FolderPicker game={game} onPicked={close} />
              : <LinkEntry game={game} onDone={close} />}
        </View>
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Select'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}
