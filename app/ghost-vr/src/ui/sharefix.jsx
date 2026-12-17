// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Share my fix and Link Discord (data/sharefix.js): what a player's change is, setting by setting and in full before
// anything is sent, what became of it, and the code that puts their name on it.
import {useCallback, useEffect, useRef, useState, useSyncExternalStore} from 'react';
import {View, Text, ScrollView} from '@ps5-react/core';
import {Button, COLOR, px} from './kit.jsx';
import {Dialog} from './dialog.jsx';
import {QrCode} from './qr.jsx';
import {useNav} from './nav.jsx';
import {askText} from '../screens/keyboard.jsx';
import {NOTE_MIN, noteEnough} from '../data/evidence.js';
import {fixLines, linkCode, linkedName, refreshLink, sendFix, takeBackFix} from '../data/sharefix.js';
import {qrOf} from '../data/qr.js';
import {getState, subscribe} from '../data/state.js';
import {showToast} from '../app/events.js';

const INVITE = 'https://discord.gg/PU9Er858Qp';   // theghostonline's server
const LOOK_MS = 4000;

const SMALL = 'font-inter text-[15px] leading-[22px] text-soft';

/** What a fix sets, one setting a line. A long one's lines take focus, so it scrolls: in a box of `rows`, or with the page. */
export function FixSettings({fix, width = 600, rows = 7, box = true}) {
  const lines = fixLines(fix);
  const long = lines.length > rows;
  const list = (
    <View className="gap-[4px]">
      {lines.map(([name, value], index) => (
        <View key={name} focusable={long} focusKey={long ? `fix-line-${index}` : undefined}
          className="flex-row items-center min-h-[30px] px-[12px] py-[4px] gap-[14px] rounded-lg bg-ink/60 border-2 border-transparent focused:border-snow">
          <Text numberOfLines={1} className="font-mid text-[14px] leading-[18px] text-muted" style={{width: px(width * 0.46)}}>{name}</Text>
          <Text numberOfLines={3} className="flex-1 font-semi text-[14px] leading-[18px] text-snow">{value}</Text>
        </View>
      ))}
    </View>
  );
  return long && box ? <ScrollView style={{width: px(width), height: px(rows * 34)}}>{list}</ScrollView> : <View style={{width: px(width)}}>{list}</View>;
}

/** The code that links this console to a Discord name. It closes by itself once the code was typed there. */
export function LinkDiscordDialog({color = COLOR.accent, onClose}) {
  const [code, setCode] = useState(null);   // {code, until}
  const [error, setError] = useState('');
  const [round, setRound] = useState(0);
  const closed = useRef(false);
  const close = useCallback(() => { closed.current = true; onClose(); }, [onClose]);
  useEffect(() => () => { closed.current = true; }, []);
  useEffect(() => {
    let live = true;
    setCode(null);
    setError('');
    linkCode().then(reply => { if (live) setCode({code: reply.code, until: Date.now() + reply.minutes * 60000}); }, problem => { if (live) setError(problem.message); });
    return () => { live = false; };
  }, [round]);
  useEffect(() => {
    if (!code) return undefined;
    const id = setInterval(async () => {
      if (Date.now() > code.until) { clearInterval(id); setError('That code ran out. Get a new one.'); return; }
      try {
        const name = await refreshLink();
        if (!name || closed.current) return;
        showToast(`Linked as ${name}. Fixes you share have your name on them.`);
        close();
      } catch { /* asked again in a moment */ }
    }, LOOK_MS);
    return () => clearInterval(id);
  }, [code, close]);
  const qr = qrOf(INVITE);
  return (
    <Dialog focusKey="link-discord" title="Link Discord" color={color} onClose={close} width={680}>
      <View className="flex-row gap-[26px]">
        <View className="w-[168px] h-[168px] rounded-2xl bg-white items-center justify-center"><QrCode size={qr.size} modules={qr.modules} box={216} /></View>
        <View className="flex-1 gap-[10px] justify-center">
          <Text className={SMALL}>Type this in any channel of theghostonline’s Discord server. Scan the square with your phone to open it.</Text>
          {error ? <Text className="font-semi text-[16px] leading-[22px] text-warn">{error}</Text>
            : <Text className="font-heavy text-[34px] leading-[42px] text-snow">{code ? `/link ${code.code}` : 'Getting a code…'}</Text>}
          <Text className="font-mid text-[14px] leading-[20px] text-muted">This closes by itself once it’s linked. Linking only puts your name on what you share.</Text>
        </View>
      </View>
      <View className="flex-row gap-[12px]">
        <Button focusKey="link-discord-close" icon="close" label="Close" autoFocus onPress={close} />
        {error ? <Button focusKey="link-discord-again" icon="refresh" label="New code" onPress={() => setRound(n => n + 1)} /> : null}
      </View>
    </Dialog>
  );
}

/** Share my fix. `mine` is sharefix.js myFix(game): not sent yet, waiting for a check, or not taken. */
export function ShareFixDialog({game, mine, color, onClose}) {
  const nav = useNav();
  useSyncExternalStore(subscribe, getState);   // the name, once it's linked
  const [words, setWords] = useState('');
  const [busy, setBusy] = useState(false);
  const [linking, setLinking] = useState(false);
  const [again, setAgain] = useState(false);
  const stopLinking = useCallback(() => setLinking(false), []);
  const name = linkedName();
  const enough = noteEnough(words);
  const write = async () => {
    const text = await askText(nav, {title: `${game.n}: what does it put right?`, value: words, placeholder: 'What went wrong before, and what it’s like now'});
    if (text == null) return;
    const line = text.trim().replace(/\s+/g, ' ').slice(0, 140);
    setWords(line.charAt(0).toUpperCase() + line.slice(1));   // others read it as a title
  };
  const act = async step => {
    if (busy) return;
    setBusy(true);
    try { await step(); onClose(); } catch (error) { setBusy(false); showToast(error.message, {error: true}); }
  };
  if (linking) return <LinkDiscordDialog color={color} onClose={stopLinking} />;
  if (mine.state === 'sent') {
    return (
      <Dialog focusKey="share-sent" title="Your fix is waiting for a check" color={color} onClose={onClose} width={656}>
        <Text className={SMALL}>{`Someone looks at every fix first. Then everyone with ${game.n} can use it, and Ghost VR tells you.`}</Text>
        <FixSettings fix={mine.fix} />
        <View className="flex-row gap-[12px]">
          <Button focusKey="share-ok" icon="check" label="OK" autoFocus onPress={onClose} />
          <Button focusKey="share-back" icon="close" label={busy ? 'Taking it back…' : 'Take it back'} disabled={busy}
            onPress={() => act(async () => { await takeBackFix(mine.id); showToast('It’s taken back. Your game keeps its settings.'); })} />
        </View>
      </Dialog>
    );
  }
  if (mine.state === 'refused' && !again) {
    return (
      <Dialog focusKey="share-refused" title="Your fix wasn’t taken" color={color} onClose={onClose} width={656}>
        <Text className="font-inter text-[16px] leading-[24px] text-snow">{mine.said || 'The reviewer gave no reason.'}</Text>
        <Text className={SMALL}>Your game keeps its settings. You can change something and share it again.</Text>
        <View className="flex-row gap-[12px]">
          <Button focusKey="share-ok" icon="check" label="OK" autoFocus onPress={onClose} />
          <Button focusKey="share-again" icon="share" label="Share it again" onPress={() => setAgain(true)} />
        </View>
      </Dialog>
    );
  }
  return (
    <Dialog focusKey="share-dialog" title="Share my fix" color={color} onClose={onClose} width={860}>
      <Text className={SMALL}>{`Once someone has checked it, everyone with ${game.n} can use it with one press, and undo it with another. Only these settings go, with what you write, your firmware and Ghost VR’s version.`}</Text>
      <FixSettings fix={mine.fix} width={804} />
      {words ? <Text numberOfLines={3} className="font-inter text-[16px] leading-[23px] text-snow">{`“${words}”`}</Text>
        : <Text className="font-semi text-[14px] leading-[20px] text-warn">{`Say what it puts right first (at least ${NOTE_MIN} letters). Others read it before they use it.`}</Text>}
      <Text className="font-mid text-[14px] leading-[20px] text-muted">{name ? `It has your name on it: ${name}.` : 'Without your Discord name it says “by a player”.'}</Text>
      <View className="flex-row gap-[12px]">
        <Button focusKey="share-close" icon="back" label="Back" onPress={onClose} />
        {name ? null : <Button focusKey="share-link" icon="chat" label="Link Discord" onPress={() => setLinking(true)} />}
        <Button key="words" focusKey="share-words" icon="subs" label={words ? 'Change what you wrote' : 'Say what it puts right'} autoFocus={!enough} onPress={write} />
        <Button focusKey="share-send" primary color={color} icon="share" label={busy ? 'Sending…' : 'Share it'} autoFocus={enough} disabled={busy || !enough}
          onPress={() => act(async () => { await sendFix(game, mine.fix, words); showToast('Thanks. Someone checks it, then it’s in the app for everyone.'); })} />
      </View>
    </Dialog>
  );
}
