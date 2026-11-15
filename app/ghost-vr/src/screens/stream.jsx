// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Settings > Stream to headset: the console's PIN, who may pair, the paired headsets, the last stream and
// the games set to stream (data/remote.js; the game itself is in PS5XR's remote backend).
import {useEffect, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {COLOR, px} from '../ui/kit.jsx';
import {useNav} from '../ui/nav.jsx';
import {Hints} from '../../ui.jsx';
import {Heading, LEFT, Row, WIDTH} from './settings.jsx';
import {showToast} from '../app/events.js';
import {CLIENT_NAME, PAIR_MINUTES, ago, changePin, closePairing, describeStatus, ensurePin, forgetHeadset, openPairing,
  pairedHeadsets, pairingNow, remoteSettings, setStreams, streamStatus, streamingGames} from '../data/remote.js';

const TONE = {good: COLOR.good, warn: COLOR.warn, bad: COLOR.bad};

// A text node holds at most 255 bytes (screens/beta.jsx): one step per line.
const STEPS = [
  `On the Quest: turn on developer mode and install ${CLIENT_NAME}. The file and how to install it are on each Ghost VR release.`,
  'Here: press Stream to headset on a PC game’s page, then start the game from its tile. It waits for the headset.',
  `On the Quest: open ${CLIENT_NAME}. It finds this PS5 as Ghost VR. Pick it and type the PIN, once per headset.`,
  'Works best with the PS5 on a cable and the Quest on 5 GHz Wi-Fi near the router.',
];

const read = () => {
  try {
    const settings = remoteSettings();
    const headsets = pairedHeadsets();
    return {settings, headsets, rule: pairingNow(settings, headsets), status: describeStatus(streamStatus()), games: streamingGames()};
  } catch (error) {
    return {settings: {pin: '', pairUntil: 0}, headsets: [], rule: 'first', status: null, games: [], error: error.message};
  }
};

function Para({children, color = COLOR.soft}) {
  return <Text className="font-inter text-[15px] leading-[22px]" style={{width: px(WIDTH), color}}>{children}</Text>;
}

export function StreamScreen({hide, covered}) {
  const nav = useNav();
  const [view, setView] = useState(read);
  const [forget, setForget] = useState(null);
  const [newPin, setNewPin] = useState(false);
  const again = () => setView(read());
  // The PIN shows from the first visit; read again whenever the page comes back (a game may have streamed).
  useEffect(() => {
    if (hide || covered) return;
    try { ensurePin(); } catch { /* shown as no PIN */ }
    again();
  }, [hide, covered]);

  const {settings, headsets, rule, status, games} = view;
  const now = Math.floor(Date.now() / 1000);
  const minutes = Math.max(1, Math.ceil((settings.pairUntil - now) / 60));
  return (
    <FocusScope autoFocus trap restoreFocus focusKey="settings-stream" inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0 bg-ink/85'}>
        <ScrollView className="absolute inset-0" style={{left: px(LEFT + 60)}}>
          <View className="gap-[12px] pb-[160px]" style={{paddingTop: px(96)}}>
            <Text className="font-heavy text-[26px] text-snow">Stream to headset</Text>
            <Para>{`Play a PC game on a Quest 3 instead of PS VR2. The PS5 runs the game and sends it over your network to ${CLIENT_NAME} on the headset.`}</Para>

            <View focusKey="stream-pin" autoFocus onPress={() => {}}
              className="flex-row items-center gap-[28px] px-[24px] py-[16px] rounded-2xl bg-panel/90 border-2 border-line focused:border-snow"
              style={{width: px(WIDTH)}}>
              <View className="gap-[2px]">
                <Text className="font-heavy text-[13px] text-muted tracking-[2px]">PIN</Text>
                <Text className="font-heavy text-[48px] leading-[56px] tracking-[8px] text-snow">{settings.pin || '------'}</Text>
              </View>
              <Text className="flex-1 font-inter text-[14px] leading-[20px] text-soft">
                {`${CLIENT_NAME} asks for it once, the first time a headset connects to this PS5.`}
              </Text>
            </View>
            <Row icon="refresh" label={newPin ? 'Press again for a new PIN' : 'New PIN'} focusKey="stream-newpin"
              detail="Headsets already paired keep working; a new headset needs the new one"
              onPress={() => {
                if (!newPin) { setNewPin(true); return; }
                setNewPin(false);
                try { changePin(); } catch (error) { showToast(error.message, {error: true}); }
                again();
              }} />

            <Heading>PAIRING</Heading>
            {rule === 'first' ? (
              <Row icon="lock" label="Open for the first headset" focusKey="stream-pairing" onPress={() => {}} selected={false}
                detail="The first headset to type the PIN pairs. After that, only paired headsets connect" />
            ) : rule === 'window' ? (
              <Row icon="lock" label={`Pairing open for ${minutes} more minutes`} focusKey="stream-pairing"
                detail="Start a game that streams, then type the PIN on the new headset. Press to close it"
                onPress={() => { try { closePairing(); } catch (error) { showToast(error.message, {error: true}); } again(); }} />
            ) : (
              <Row icon="plus" label="Pair another headset" focusKey="stream-pairing"
                detail={`Lets one more headset pair in the next ${PAIR_MINUTES} minutes`}
                onPress={() => {
                  try { openPairing(); showToast('Start a game that streams, then type the PIN on the new headset'); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            )}

            <Heading>PAIRED HEADSETS</Heading>
            {headsets.length ? headsets.map(headset => (
              <Row key={headset.key} icon="vr2" label={headset.name} focusKey={`stream-headset-${headset.key.slice(-12)}`}
                detail={forget === headset.key ? 'Press again to remove it. It can pair again with the PIN'
                  : `Last connected ${headset.last ? ago(headset.last) : 'never'}`}
                onPress={() => {
                  if (forget !== headset.key) { setForget(headset.key); return; }
                  setForget(null);
                  try { forgetHeadset(headset.key); showToast(`${headset.name} removed`); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            )) : <Para color={COLOR.muted}>None yet.</Para>}

            <Heading>LAST STREAM</Heading>
            {status ? status.lines.map((line, i) => (
              <Para key={line} color={i === 0 && status.tone ? TONE[status.tone] : COLOR.soft}>{line}</Para>
            )) : <Para color={COLOR.muted}>No game has streamed on this PS5 yet.</Para>}

            <Heading>GAMES SET TO STREAM</Heading>
            {games.length ? games.map(game => (
              <Row key={game.title} icon="cast" label={game.name} on focusKey={`stream-game-${game.title}`}
                detail="Press to play it on PS VR2 again"
                onPress={() => {
                  try { setStreams(game.title, false); showToast(`${game.name} plays on PS VR2 again from its next start`); } catch (error) { showToast(error.message, {error: true}); }
                  again();
                }} />
            )) : <Para color={COLOR.muted}>None yet. Press Stream to headset on a PC game’s page.</Para>}

            <Heading>HOW IT WORKS</Heading>
            {STEPS.map(step => <Para key={step}>{step}</Para>)}
            {/* Focusable so the list scrolls down to the steps. */}
            <View focusKey="stream-end" onPress={() => {}} className="h-[2px]" style={{width: px(WIDTH)}} />
          </View>
        </ScrollView>
        <View className="absolute right-[56px] bottom-[18px]">
          <Hints items={[['cross', 'Select'], ['circle', 'Back']]} />
        </View>
      </View>
    </FocusScope>
  );
}
