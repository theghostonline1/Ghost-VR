// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Nexus Mods' parts of the app's screens: the sign-in (the player's own key sent from their phone, or Nexus's own page),
// a game's row on its page, a game as a card. The lists and a mod's page are screens/nexus.jsx and screens/nexusmod.jsx.
// Its names, pictures and words are asked for as a screen shows them (data/nexus.js) and aren't kept.
import {memo, useCallback, useEffect, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, Linking, motion, transitions} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px} from './kit.jsx';
import {QrCode} from './qr.jsx';
import {useNav} from './nav.jsx';
import {FocusLight} from '../../ui.jsx';
import {cachedHero, wideOf} from '../art.js';
import {typeOf} from '../theme.js';
import {canSignIn, nexusState, signInNexus, signInWithKey, stopNexusSignIn, subscribeNexus, takeKeyFile} from '../data/nexus.js';
import {nexusGame, nexusModsIn} from '../data/nexusmods.js';
import {installInfo} from '../data/console.js';
import {qrOf} from '../data/qr.js';
import {showToast} from '../app/events.js';

/** Nexus's own orange, for what is theirs: the sign-in, the list's mark. */
export const NEXUS_COLOR = '#d98f40';

export const useNexus = () => useSyncExternalStore(subscribeNexus, nexusState);

// UTF-8's size of a text: the console's JavaScript has no TextEncoder
const bytesOf = text => { let n = 0; for (const char of text) { const code = char.codePointAt(0); n += code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4; } return n; };
/** A text cut to what one Text takes (255 bytes on the console), at a word where it can be. */
export function fit(text, bytes = 250) {
  const value = String(text || '');
  if (bytesOf(value) <= bytes) return value;
  let cut = value;
  while (bytesOf(`${cut}…`) > bytes) cut = cut.slice(0, Math.floor(cut.length * 0.9));
  const word = cut.lastIndexOf(' ');
  return `${(word > cut.length * 0.7 ? cut.slice(0, word) : cut).trimEnd()}…`;
}

/** A long text as pieces that each fit a Text, split between sentences. */
export function pieces(text, bytes = 240) {
  const out = [];
  let now = '';
  for (const sentence of String(text || '').split(/(?<=[.!?])\s+/)) {
    const next = now ? `${now} ${sentence}` : sentence;
    if (bytesOf(next) <= bytes) { now = next; continue; }
    if (now) out.push(now);
    now = bytesOf(sentence) <= bytes ? sentence : fit(sentence, bytes);
  }
  if (now) out.push(now);
  return out;
}

export const plural = (n, one, many = `${one}s`) => `${String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ',')} ${n === 1 ? one : many}`;
export const shortCount = n => (n >= 1e6 ? `${(n / 1e6).toFixed(1).replace(/\.0$/, '')}M` : n >= 1e4 ? `${Math.round(n / 1e3)}K` : n >= 1e3 ? `${(n / 1e3).toFixed(1).replace(/\.0$/, '')}K` : String(n));

// --- signing in -----------------------------------------------------------------------------------

const STEPS = {
  start: 'Getting the code ready…',
  page: 'Scan the code with your phone, or open it here. Then press Authorise.',
  check: 'Checking with Nexus Mods…',
};
// The player's own key, from their phone: short lines, one each
const KEY_STEPS = ['Scan the code. Your phone must be on the PS5’s Wi-Fi.', 'Tap Open my API keys page. Copy your Personal API Key.', 'Paste it and press Send.'];

/** The sign-in as a panel (screens/add.jsx mode nexus). It begins as it opens with a code for the phone: the player's own key
 * sent from there, or Nexus's own page once Nexus has approved Ghost VR. */
export function NexusSignIn({onDone}) {
  const sso = canSignIn();
  const [way, setWay] = useState(sso ? 'sso' : 'key');
  const [step, setStep] = useState(null);
  const [url, setUrl] = useState('');
  const [error, setError] = useState(null);
  const [trouble, setTrouble] = useState(null);   // the last key didn't work: the page stays for another
  const [attempt, setAttempt] = useState(1);
  const keyWay = way === 'key';
  useEffect(() => {
    let live = true;
    setStep('start');
    setUrl('');
    setError(null);
    setTrouble(null);
    (keyWay ? signInWithKey : signInNexus)({onStep: (name, page, why) => {
      if (!live) return;
      setStep(name);
      if (page) setUrl(page);
      setTrouble(why || null);
    }}).then(who => {
      if (!live || !who) return;
      showToast(`Signed in to Nexus Mods as ${who.name}${who.premium ? ' (Premium)' : ''}`);
      onDone();
    }, err => { if (live) { setError(err.message); setStep(null); } });
    return () => { live = false; stopNexusSignIn(); };
  }, [keyWay, attempt, onDone]);
  const code = url && step !== 'start' ? qrOf(url) : null;
  const fromFile = useCallback(() => {
    takeKeyFile().then(who => {
      if (!who) { showToast('No key in ghostvr/nexus/key.txt yet', {error: true}); return; }
      showToast(`Signed in to Nexus Mods as ${who.name}${who.premium ? ' (Premium)' : ''}`);
      onDone();
    }, err => showToast(err.message, {error: true}));
  }, [onDone]);
  const busy = step === 'start' || step === 'check';
  return (
    <View className="flex-row gap-[40px] items-start">
      {code && !error ? (
        <View className="w-[260px] h-[260px] rounded-2xl items-center justify-center" style={{backgroundColor: '#ffffff'}}><QrCode size={code.size} modules={code.modules} /></View>
      ) : (
        <View className="w-[260px] h-[260px] rounded-2xl items-center justify-center bg-raised">
          {error ? <Icon name="warning" size={44} color={COLOR.bad} /> : <Spinner color={NEXUS_COLOR} />}
        </View>
      )}
      <View className="w-[520px] gap-[14px]">
        <Text className="font-heavy text-[26px] text-snow">Sign in to Nexus Mods</Text>
        <Text className="font-inter text-[16px] leading-[24px] text-soft">Your own Nexus Mods account, free or Premium.</Text>
        {keyWay ? (
          <View className="gap-[8px]">
            {KEY_STEPS.map((line, i) => (
              <View key={line} className="flex-row gap-[12px] items-start">
                <Text className="w-[20px] font-heavy text-[16px] leading-[24px]" style={{color: NEXUS_COLOR}}>{String(i + 1)}</Text>
                <Text className="flex-1 font-inter text-[16px] leading-[24px] text-soft">{line}</Text>
              </View>
            ))}
          </View>
        ) : <Text className="font-inter text-[16px] leading-[24px] text-soft">Ghost VR never sees your password. You can take its key back on nexusmods.com.</Text>}
        {busy ? (
          <View className="flex-row gap-[14px] items-center">
            <Spinner />
            <Text className="flex-1 font-mid text-[16px] leading-[24px] text-snow">{STEPS[step]}</Text>
          </View>
        ) : null}
        {!keyWay && step === 'page' ? <Text className="font-mid text-[16px] leading-[24px] text-snow">{STEPS.page}</Text> : null}
        {trouble ? <Text numberOfLines={2} className="font-semi text-[15px] text-bad">{fit(trouble, 200)}</Text> : null}
        {error ? <Text numberOfLines={3} className="font-semi text-[15px] text-bad">{fit(error, 200)}</Text> : null}
        <View className="flex-row gap-[12px]">
          {!keyWay && url && step === 'page' ? <Button primary color={NEXUS_COLOR} icon="globe" label="Open the page here" autoFocus onPress={() => {
            try { if (!Linking.openURL(url)) showToast('The console’s browser didn’t open', {error: true}); } catch (err) { showToast(err.message, {error: true}); }
          }} /> : null}
          {error ? <Button primary color={NEXUS_COLOR} icon="refresh" label="Try again" autoFocus onPress={() => setAttempt(n => n + 1)} /> : null}
          {keyWay ? <Button icon="file" label="Use key.txt" autoFocus={!error} onPress={fromFile} /> : null}
          {sso ? <Button icon={keyWay ? 'globe' : 'phone'} label={keyWay ? 'Nexus’s own page' : 'Paste my API key'} onPress={() => setWay(keyWay ? 'sso' : 'key')} /> : null}
        </View>
        {keyWay ? <Text className="font-mid text-[14px] leading-[20px] text-muted">The key stays on this PS5. No phone? Put it in ghostvr/nexus/key.txt.</Text> : null}
        {!keyWay && url && step === 'page' ? <Text className="font-mid text-[14px] leading-[20px] text-muted">After Authorise, come back with the PS button.</Text> : null}
      </View>
    </View>
  );
}

// --- a game -----------------------------------------------------------------------------------------

/** A game's row on its page: its mods on Nexus Mods, and how many are in it here. */
export const GameNexus = memo(function GameNexus({game}) {
  const nav = useNav();
  const rule = nexusGame(game);
  if (!rule) return null;
  const here = installInfo(game)?.kind === 'pc';
  const inside = here ? nexusModsIn(game) : [];
  return (
    <View className="gap-[10px]">
      <Text className="font-heavy text-[13px] text-muted tracking-[1.5px]">NEXUS MODS</Text>
      <View focusKey="game-nexus" onPress={() => nav.push('nexus', {key: game.k})}
        className="flex-row items-center h-[62px] w-[620px] px-[18px] gap-[14px] rounded-2xl bg-panel/85 border-2 border-line focused:border-snow focused:bg-raised">
        <Icon name="addon" size={24} color={inside.length ? NEXUS_COLOR : COLOR.soft} />
        <Text numberOfLines={1} className="font-semi text-[17px] text-snow">{rule.vr ? 'VR mods on Nexus Mods' : 'Mods on Nexus Mods'}</Text>
        <Text numberOfLines={1} className="flex-1 font-mid text-[15px] text-muted">{inside.length ? `${plural(inside.length, 'mod')} in it` : here ? 'Weapons, maps, fixes and more' : 'Add the game to use them'}</Text>
        <Icon name="chevron" size={18} color={COLOR.muted} />
      </View>
    </View>
  );
});

/** A game as a wide card, all picture until it has focus (as ModCard). `count` is how many of its mods are in it. */
export const NexusGameCard = memo(function NexusGameCard({game, count, label, width = 250, height = 141, focusKey, autoFocus, onFocus, onPress, dormant}) {
  const [focused, setFocused] = useState(false);
  const [broken, setBroken] = useState(0);
  const type = typeOf(game);
  const uri = [wideOf(game), cachedHero(game)?.hero].filter(Boolean)[broken];
  return (
    <motion.View focusKey={focusKey} autoFocus={autoFocus} onPress={onPress} onFocus={() => { setFocused(true); onFocus?.(game); }} onBlur={() => setFocused(false)}
      whileFocus={{y: -8}} transition={transitions.focus} className="rounded-xl bg-raised overflow-hidden" style={{width: px(width), height: px(height)}}>
      {uri ? dormant ? null : (
        <Image key={broken} source={{uri}} resizeMode="cover" onError={() => setBroken(n => n + 1)}
          style={{position: 'absolute', left: 0, top: 0, width: px(width), height: px(height), backgroundColor: '#1f1c36', borderRadius: px(12)}} />
      ) : (
        <View className="absolute inset-0 items-center justify-center px-[16px]"
          style={{backgroundGradient: {type: 'linear', angle: 160, stops: [{color: `${type.color}66`}, {color: '#16142aff'}]}}}>
          <Text numberOfLines={2} className="font-heavy text-[17px] leading-[21px] text-snow text-center">{fit(game.n, 120)}</Text>
        </View>
      )}
      {count ? <View className="absolute right-[8px] top-[8px] h-[26px] px-[10px] justify-center rounded-full bg-ink/70"><Text className="font-heavy text-[12px]" style={{color: NEXUS_COLOR}}>{String(count)}</Text></View> : null}
      {focused ? (
        <>
          <View className="absolute left-0 right-0 bottom-0 h-[72px] px-[12px] pb-[10px] justify-end bg-gradient-to-t from-ink via-ink/80 to-transparent">
            <Text numberOfLines={1} className="font-semi text-[13px] text-snow">{fit(label || game.n, 120)}</Text>
          </View>
          <View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: type.color}} />
          <FocusLight color="#ffffffd0" radius={px(12)} width={3} />
        </>
      ) : null}
    </motion.View>
  );
});
