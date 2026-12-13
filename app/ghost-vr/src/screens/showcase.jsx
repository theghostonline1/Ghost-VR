// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The showcase panel, from a game's page: the clips the player recorded in that game, as pictures.
// Picking one says exactly what sending it does before anything goes (data/showcase.js), then sends it
// to theghostonline.dev, where theghostonline watches it before it's posted on Discord. A clip already
// sent says where it is and can be removed.
import {memo, useCallback, useEffect, useState, useSyncExternalStore} from 'react';
import {View, Text, Image, FocusScope, ScrollView, motion, transitions} from '@ps5-react/core';
import {Button, COLOR, Icon, ProgressBar, Spinner, px, size} from '../ui/kit.jsx';
import {Dialog} from '../ui/dialog.jsx';
import {FocusLight, Hints} from '../../ui.jsx';
import {typeOf} from '../theme.js';
import {MAX_BYTES, MAX_SECONDS, listClips, recordOf, refreshClips, removeClip, sendClip, subscribeShowcase, thumbUrl}
  from '../data/showcase.js';
import {showToast} from '../app/events.js';

const LEFT = 56;
const CARD_W = 272;
const THUMB_H = 153;
const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];

const length = seconds => `${Math.floor(seconds / 60)}:${String(Math.floor(seconds % 60)).padStart(2, '0')}`;
const when = date => (date ? `${date.getDate()} ${MONTHS[date.getMonth()]}, ${String(date.getHours()).padStart(2, '0')}:${
  String(date.getMinutes()).padStart(2, '0')}` : '');
const tooBig = clip => clip.bytes > MAX_BYTES || clip.seconds > MAX_SECONDS;

const STATE = {
  uploading: {label: 'Not finished', tone: 'warn'},
  review: {label: 'Waiting for a check', tone: 'soft'},
  approved: {label: 'Going on Discord', tone: 'soft'},
  public: {label: 'On Discord', tone: 'good'},
  removing: {label: 'Being removed', tone: 'soft'},
};

const ClipCard = memo(function ClipCard({clip, color, autoFocus, onPress, sending}) {
  const [focused, setFocused] = useState(false);
  const [broken, setBroken] = useState(false);
  const record = useSyncExternalStore(subscribeShowcase, () => recordOf(clip));
  const url = !broken && thumbUrl(clip);
  const state = sending != null ? {label: `Sending ${Math.round(sending * 100)}%`, tone: 'soft'} : STATE[record?.state];
  return (
    <motion.View focusKey={`clip-${clip.name}`} autoFocus={autoFocus} onPress={onPress}
      onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
      whileFocus={{y: -6}} transition={transitions.focus}
      className="rounded-xl bg-raised overflow-hidden" style={{width: px(CARD_W)}}>
      <View style={{width: px(CARD_W), height: px(THUMB_H)}} className="items-center justify-center bg-ink">
        {url ? <Image source={{uri: url}} resizeMode="cover" onError={() => setBroken(true)}
          style={{position: 'absolute', left: 0, top: 0, width: px(CARD_W), height: px(THUMB_H)}} />
          : <Icon name="video" size={40} color={COLOR.muted} />}
        <View className="absolute right-[8px] bottom-[8px] h-[24px] px-[8px] justify-center rounded-md bg-ink/85">
          <Text className="font-semi text-[12px] text-snow">{length(clip.seconds)}</Text>
        </View>
        {state ? (
          <View className="absolute left-[8px] top-[8px] h-[26px] px-[10px] justify-center rounded-full bg-ink/85 border"
            style={{borderColor: state.tone === 'good' ? COLOR.good : state.tone === 'warn' ? COLOR.warn : '#3a3657'}}>
            <Text className="font-semi text-[12px]" style={{color: state.tone === 'good' ? COLOR.good
              : state.tone === 'warn' ? COLOR.warn : COLOR.soft}}>{state.label}</Text>
          </View>
        ) : null}
        {sending != null ? <View className="absolute left-0 right-0 bottom-0"><ProgressBar fraction={sending} color={color} /></View> : null}
      </View>
      <View className="px-[12px] py-[10px] gap-[2px]">
        <Text className="font-semi text-[14px] text-snow">{when(clip.when)}</Text>
        <Text className="font-mid text-[12px] text-muted">
          {[size(clip.bytes), clip.edited ? 'Trimmed' : '', tooBig(clip) ? 'Too long to send' : ''].filter(Boolean).join(' · ')}
        </Text>
      </View>
      {focused ? (
        <>
          <View className="absolute inset-0 rounded-xl border-[3px]" style={{borderColor: color}} />
          <FocusLight color="#ffffffd0" radius={px(12)} width={3} />
        </>
      ) : null}
    </motion.View>
  );
});

/** Everything sending does, before anything is sent. */
function SendDialog({game, clip, color, onSend, onClose}) {
  const lines = [
    ['What’s sent', `This video exactly as your PS5 recorded it (${length(clip.seconds)}, ${size(clip.bytes)}), with its sound. `
      + 'If your PS5 puts your mic or party chat in clips, that’s in it too, and so is anything on screen, like a notification with your PSN name.'],
    ['With it', `The game’s name (${game.n}) and how Ghost VR runs it, Ghost VR’s version and the random console ID your reports use. `
      + 'Not your PSN account. Your IP address isn’t stored.'],
    ['Where it goes', 'It’s kept on theghostonline.dev. theghostonline watches it first, and if it’s fine it’s posted in #showcase '
      + 'on the theghostonline Discord, where anyone can watch it.'],
    ['Only this game', 'Ghost VR sends a clip only from the page of the game it was recorded in. The PS5 files every clip '
      + 'under its game, and that’s checked before a byte goes.'],
    ['Taking it back', 'Open this panel and pick the clip to remove it. It’s deleted from the server and from Discord.'],
  ];
  return (
    <Dialog focusKey="showcase-send" title="Send this clip to the showcase?" color={color} onClose={onClose} width={720}>
      <View className="gap-[12px]">
        {lines.map(([title, text]) => (
          <View key={title} className="flex-row gap-[14px]">
            <Text className="font-heavy text-[13px] text-muted tracking-[1px] w-[150px] pt-[2px]">{title.toUpperCase()}</Text>
            <Text className="flex-1 font-inter text-[15px] leading-[22px] text-soft">{text}</Text>
          </View>
        ))}
      </View>
      <View className="h-[4px]" />
      <View className="flex-row gap-[12px]">
        <Button focusKey="showcase-back" icon="back" label="Back" onPress={onClose} />
        <Button focusKey="showcase-confirm" primary color={color} icon="share" label="Send the clip" autoFocus onPress={onSend} />
      </View>
    </Dialog>
  );
}

/** A clip that's been sent: where it is, and removing it. */
function SentDialog({clip, color, onClose}) {
  const record = recordOf(clip);
  const [sure, setSure] = useState(false);
  const [busy, setBusy] = useState(false);
  const remove = useCallback(async () => {
    if (!sure) { setSure(true); return; }
    setBusy(true);
    try {
      await removeClip(clip);
      showToast('The clip is removed from the server and Discord.');
      onClose();
    } catch (error) {
      setBusy(false);
      showToast(error.message, {error: true});
    }
  }, [clip, onClose, sure]);
  const text = record?.state === 'public' ? `It’s on the theghostonline Discord in #showcase, and at ${record.page.replace('https://', '')}.`
    : record?.state === 'uploading' ? 'It stopped before it was all sent. Pick it again to carry on from where it stopped.'
      : 'It’s on theghostonline.dev, waiting for theghostonline to watch it. Then it goes on Discord in #showcase.';
  return (
    <Dialog focusKey="showcase-sent" title={STATE[record?.state]?.label || 'Sent'} color={color} onClose={onClose}>
      <Text className="font-inter text-[16px] leading-[24px] text-soft">{text}</Text>
      <View className="flex-row gap-[12px]">
        <Button focusKey="showcase-close" icon="back" label="Back" autoFocus onPress={onClose} />
        <Button focusKey="showcase-remove" icon="trash" label={busy ? 'Removing…' : sure ? 'Press again to remove' : 'Remove it'}
          onPress={remove} onBlur={() => setSure(false)} disabled={busy} />
      </View>
    </Dialog>
  );
}

export function ShowcasePanel({game, onClose}) {
  const color = typeOf(game).color;
  const [clips, setClips] = useState(null);
  const [error, setError] = useState(null);
  const [picked, setPicked] = useState(null);
  const [sending, setSending] = useState(null);   // {clip, fraction, job}
  useSyncExternalStore(subscribeShowcase, () => 0);

  useEffect(() => {
    let live = true;
    listClips(game).then(found => {
      if (!live) return;
      setClips(found);
      refreshClips(found);
    }, failure => live && setError(failure.message));
    return () => { live = false; };
  }, [game]);

  const send = useCallback(async clip => {
    setPicked(null);
    const job = {};
    setSending({clip, fraction: 0, job});
    try {
      await sendClip(game, clip, fraction => setSending(now => (now ? {...now, fraction} : now)), job);
      showToast('Sent. It goes on Discord once theghostonline has watched it.');
    } catch (failure) {
      showToast(failure.message === 'Cancelled' ? 'Sending stopped. Pick the clip again to carry on.' : failure.message, {error: true});
    }
    setSending(null);
  }, [game]);

  const pick = useCallback(clip => {
    if (sending) {
      if (sending.clip === clip) sending.job.stop?.();
      return;
    }
    const record = recordOf(clip);
    if (record && record.state !== 'uploading') setPicked({clip, sent: true});
    else if (record) send(clip);
    else if (tooBig(clip)) showToast(`Clips can be up to ${MAX_SECONDS / 60} minutes and ${size(MAX_BYTES)}. Trim it on the PS5 first.`, {error: true});
    else setPicked({clip, sent: false});
  }, [send, sending]);

  return (
    <View className="absolute inset-0 bg-ink/70">
      <FocusScope autoFocus trap focusKey="showcase" inert={Boolean(picked)} onBack={() => {
        if (sending) showToast('The clip is still sending. Pick it to stop it.');
        else onClose();
        return true;
      }}>
        <ScrollView className="absolute inset-0">
          <View style={{marginLeft: px(LEFT), width: px(1280 - 2 * LEFT), paddingTop: px(56), paddingBottom: px(120)}} className="gap-[18px]">
            <View scrollAnchor className="gap-[6px]">
              <View className="flex-row items-center gap-[12px]">
                <Icon name="video" size={30} color={color} />
                <Text className="font-heavy text-[32px] text-snow tracking-[-0.5px]">Showcase</Text>
              </View>
              <Text className="font-mid text-[16px] text-soft">
                {`Clips you recorded in ${game.n}. Pick one to send it to the theghostonline Discord.`}
              </Text>
            </View>
            {error ? <Text className="font-semi text-[15px] text-bad">{`Couldn’t read your clips: ${error}`}</Text>
              : !clips ? (
                <View className="flex-row items-center gap-[12px] h-[60px]">
                  <Spinner size={26} color={color} />
                  <Text className="font-mid text-[15px] text-soft">Reading your clips</Text>
                </View>
              ) : !clips.length ? (
                <View className="gap-[14px] p-[22px] rounded-2xl bg-panel/85 border border-line w-[740px]">
                  <Text className="font-inter text-[15px] leading-[22px] text-soft">
                    {`No clips of ${game.n} yet. While you play, press Create on your controller and save a video clip, then come back here.`}
                  </Text>
                  <View className="flex-row"><Button focusKey="showcase-empty-back" icon="back" label="Back" autoFocus onPress={onClose} /></View>
                </View>
              ) : (
                <View className="flex-row flex-wrap gap-[16px]">
                  {clips.map((clip, i) => (
                    <ClipCard key={clip.path} clip={clip} color={color} autoFocus={i === 0} onPress={() => pick(clip)}
                      sending={sending?.clip === clip ? sending.fraction : null} />
                  ))}
                </View>
              )}
          </View>
        </ScrollView>
        {sending ? (
          <View className="absolute right-[56px] bottom-[18px]">
            <Hints items={[['cross', 'Stop']]} />
          </View>
        ) : null}
      </FocusScope>
      {picked && !picked.sent ? <SendDialog game={game} clip={picked.clip} color={color} onSend={() => send(picked.clip)}
        onClose={() => setPicked(null)} /> : null}
      {picked?.sent ? <SentDialog clip={picked.clip} color={color} onClose={() => setPicked(null)} /> : null}
    </View>
  );
}
