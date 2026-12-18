// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A mod on Nexus Mods: its picture, whose it is, what it needs, what Ghost VR makes of its files before they're downloaded
// (where they go, the loader, or why it can't go in here), Install, Update and Remove, each of its files, and its own words.
// Everything shown is asked of Nexus as the page opens (data/nexus.js), the code goes to its page there.
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, Icon, Spinner, px, size} from '../ui/kit.jsx';
import {TypeBadge} from '../ui/badges.jsx';
import {Dialog} from '../ui/dialog.jsx';
import {JobPanel} from '../ui/jobpanel.jsx';
import {ActionButton, LinkDialog} from '../ui/modparts.jsx';
import {NEXUS_COLOR, fit, pieces, plural, shortCount, useNexus} from '../ui/nexus.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {gameByKey} from '../catalog/index.js';
import {typeOf} from '../theme.js';
import {getMod, modUrl} from '../data/nexus.js';
import {lookInside, newerFile, nexusGame, nexusModIn, notHere} from '../data/nexusmods.js';
import {installInfo} from '../data/console.js';
import {cancel, enqueue, modJob} from '../data/jobs.js';
import {useJobs} from './downloads.jsx';
import {note} from '../data/state.js';

const LEFT = 56, TEXT_W = 700;
const KIND = ['Main file', 'Update', 'Optional', 'More'];

function Head({children}) {
  return <Text className="font-heavy text-[13px] text-muted tracking-[1.5px]">{children}</Text>;
}

/** What the look inside said, as a line: [text, tone]. */
function lookLine(look, game, file) {
  if (!look) return null;
  if (look.refuse) return [look.refuse, 'warn'];
  if (look.choose) return [fit(`It holds ${look.choose.length} versions to pick from: ${look.choose.join(', ')}`), 'soft'];
  if (look.files) return [`${plural(look.files, 'file')} go${look.files === 1 ? 'es' : ''} in ${game.n}${look.loader ? `, ${look.loader} too` : ''}.`, 'lit'];
  return file ? ['Ghost VR sees where its files go once it’s downloaded.', 'soft'] : null;
}

const FileRow = memo(function FileRow({file, index, state, onPress}) {
  return (
    <View focusKey={`nexusmod-file-${index}`} onPress={() => onPress(file)}
      className="flex-row items-center h-[62px] px-[18px] gap-[14px] rounded-2xl bg-panel/85 border-2 border-line focused:border-snow focused:bg-raised" style={{width: px(760)}}>
      <Icon name={state === 'in' ? 'check' : state === 'newer' ? 'refresh' : 'file'} size={22} color={state ? NEXUS_COLOR : COLOR.soft} />
      <View className="flex-1 gap-[2px]">
        <Text numberOfLines={1} className="font-semi text-[16px] text-snow">{fit(file.name, 120)}</Text>
        <Text numberOfLines={1} className="font-mid text-[13px] text-muted">{fit([KIND[file.kind], file.version && `v${file.version.replace(/^v/i, '')}`, size(file.size),
          state === 'in' ? 'in the game' : state === 'newer' ? 'newer than the one in the game' : ''].filter(Boolean).join('  ·  '), 200)}</Text>
      </View>
      <Icon name="chevron" size={18} color={COLOR.muted} />
    </View>
  );
});

/** A file's own choices: put it in, again or instead of an older one, or take it out. */
function FileDialog({file, inside, look, game, color, onInstall, onRemove, onClose}) {
  const line = lookLine(look, game, file);
  return (
    <Dialog focusKey="nexusmod-file" title={fit(file.name, 100)} color={color} onClose={onClose} width={640}>
      {file.about ? <Text numberOfLines={4} className="font-inter text-[15px] leading-[22px] text-soft">{fit(file.about)}</Text> : null}
      {line ? <Text numberOfLines={3} className={line[1] === 'warn' ? 'font-mid text-[15px] leading-[21px] text-warn' : 'font-mid text-[15px] leading-[21px] text-soft'}>{fit(line[0])}</Text> : <Spinner color={color} />}
      <View className="flex-row gap-[12px]">
        {!look?.refuse ? <Button primary color={color} icon="download" label={inside ? 'Install again' : 'Install'} autoFocus onPress={onInstall} /> : null}
        {inside ? <Button focusKey="nexusmod-file-remove" icon="trash" label="Remove this file" autoFocus={Boolean(look?.refuse)} onPress={onRemove} /> : null}
        <Button focusKey="nexusmod-file-close" icon="close" label="Cancel" autoFocus={Boolean(look?.refuse) && !inside} onPress={onClose} />
      </View>
    </Dialog>
  );
}

/** Several versions in one download: the player picks one. */
function ChooseDialog({names, color, onPick, onClose}) {
  return (
    <Dialog focusKey="nexusmod-choose" title="Which one?" color={color} onClose={onClose} width={640}>
      <Text className="font-inter text-[15px] leading-[22px] text-soft">Its maker put several versions in one download. Its page on Nexus Mods says which is which.</Text>
      <ScrollView style={{maxHeight: px(330)}}>
        <View className="gap-[8px]">
          {names.slice(0, 24).map((name, index) => (
            <Button key={name} focusKey={`nexusmod-pick-${index}`} icon="chevron" label={fit(name, 80)} autoFocus={index === 0} onPress={() => onPick(name)} />
          ))}
        </View>
      </ScrollView>
    </Dialog>
  );
}

/** Its own words, in blocks that each take focus, so the page scrolls down through them. */
const About = memo(function About({about}) {
  const blocks = useMemo(() => {
    const out = [];
    let block = [];
    for (const paragraph of about) {
      for (const [n, text] of pieces(paragraph.text).entries()) block.push({text, head: paragraph.head && n === 0});
      if (block.length >= 6) { out.push(block); block = []; }
    }
    if (block.length) out.push(block);
    return out.slice(0, 14);
  }, [about]);
  if (!blocks.length) return null;
  return (
    <View className="gap-[10px]">
      <Head>FROM ITS PAGE ON NEXUS MODS</Head>
      {blocks.map((block, index) => (
        <View key={index} focusable focusKey={`nexusmod-about-${index}`} className="gap-[8px] p-[20px] rounded-2xl bg-panel/85 border border-line focused:border-snow" style={{width: px(760)}}>
          {block.map((one, n) => <Text key={n} className={one.head ? 'font-heavy text-[17px] leading-[24px] text-snow' : 'font-inter text-[15px] leading-[22px] text-soft'}>{one.text}</Text>)}
        </View>
      ))}
    </View>
  );
});

export function NexusModScreen({params, hide, covered}) {
  const nav = useNav();
  const account = useNexus();
  const game = gameByKey(params.key);
  const rule = game && nexusGame(game);
  const there = useMemo(() => (rule ? {...rule, key: game.k} : null), [rule, game]);
  const [mod, setMod] = useState(undefined);
  const [error, setError] = useState(null);
  const [look, setLook] = useState(null);
  const [open, setOpen] = useState(null);         // a file's dialog
  const [fileLook, setFileLook] = useState(null);
  const [choose, setChoose] = useState(null);     // {file, names}
  const [link, setLink] = useState(false);
  const [broken, setBroken] = useState(false);
  const jobs = useJobs();
  const job = mod ? modJob(game.k, mod.id, jobs) : null;
  const running = job && (job.state === 'queued' || job.state === 'running') ? job : null;
  const settled = jobs.filter(one => one.state === 'done' || one.state === 'failed').length;
  const here = installInfo(game)?.kind === 'pc';
  const inside = useMemo(() => (mod && here ? nexusModIn(game, mod.gid, mod.id) : null), [mod, here, game, settled]); // eslint-disable-line react-hooks/exhaustive-deps
  const color = typeOf(game).color;
  useEffect(() => { if (!covered && game) lightFor(game); }, [game, covered]);
  useEffect(() => {
    if (!there) return undefined;
    let live = true;
    getMod(there, params.id).then(found => { if (live) setMod(found); }, err => { if (live) { setError(err.message); note(`nexus mod ${params.key} ${params.id}: ${err.message}`); } });
    return () => { live = false; };
  }, [there, params.id, params.key]);
  const main = mod?.files.find(file => file.kind === 0) || mod?.files[0] || null;
  const update = inside && mod ? inside.files.map(had => newerFile(had, mod.files)).find(Boolean) || null : null;
  const target = update || main;
  useEffect(() => {
    setLook(null);
    if (!mod || !target || !here) return undefined;
    let live = true;
    lookInside(game, mod, target).then(found => { if (live) setLook(found); }, err => note(`nexus look ${mod.id}: ${err.message}`));
    return () => { live = false; };
  }, [mod, target, here, game]);
  useEffect(() => {
    setFileLook(null);
    if (!open || !mod || !here) return undefined;
    let live = true;
    lookInside(game, mod, open).then(found => { if (live) setFileLook(found); }, () => { if (live) setFileLook({}); });
    return () => { live = false; };
  }, [open, mod, here, game]);

  const install = useCallback((file, seen, choice) => {
    if (!account) { nav.push('add', {mode: 'nexus'}); return; }
    if (seen?.choose && !choice) { setChoose({file, names: seen.choose}); return; }
    setOpen(null);
    setChoose(null);
    enqueue(game, 'nexusmod', {nexus: mod, file, choice});
  }, [account, nav, game, mod]);
  const remove = useCallback(file => {
    setOpen(null);
    enqueue(game, 'nexusmod-remove', {nexus: {id: mod.id, gid: mod.gid, name: mod.name}, ...(file ? {file} : {})});
  }, [game, mod]);

  const back = () => { nav.pop(); return true; };
  if (!rule) return null;
  if (mod === undefined || mod === null) {
    return (
      <FocusScope autoFocus focusKey="nexusmod-wait" inert={covered} onBack={back}>
        <View className={hide ? 'hidden' : 'absolute gap-[16px]'} style={{left: px(LEFT), top: px(120), width: px(TEXT_W)}}>
          {error || mod === null ? (
            <>
              <Text className="font-heavy text-[28px] text-snow">{mod === null ? 'This mod isn’t on Nexus Mods any more' : 'Nexus Mods didn’t answer'}</Text>
              {error ? <Text numberOfLines={3} className="font-mid text-[16px] text-soft">{fit(error)}</Text> : null}
            </>
          ) : <View className="flex-row items-center gap-[12px]"><Spinner color={color} /><Text className="font-mid text-[16px] text-soft">Asking Nexus Mods…</Text></View>}
          <View className="flex-row"><Button focusKey="nexusmod-back" icon="back" label="Back" autoFocus onPress={() => nav.pop()} /></View>
        </View>
      </FocusScope>
    );
  }

  const why = notHere(mod);
  const lines = [
    why ? [why, 'warn'] : null,
    !here ? [`Add ${game.n} to this console to put it in.`, 'soft'] : null,
    here && !why && (!inside || update) ? lookLine(look, game, target) : null,
    inside && inside.files.some(file => !file.whole) ? ['Some of its files are gone: the game was set up again. Install it again.', 'warn'] : null,
    !account && here ? ['Downloading needs your Nexus Mods account, free or Premium.', 'soft'] : null,
    account && !account.premium && here && (!inside || update) ? ['Free account: press Slow download on the page that opens.', 'soft'] : null,
  ].filter(Boolean);
  const actions = [];
  if (here && !why) {
    if (!account) actions.push(<Button key="sign" primary color={NEXUS_COLOR} icon="person" label="Sign in to Nexus Mods" autoFocus onPress={() => nav.push('add', {mode: 'nexus'})} />);
    else if (update) actions.push(<Button key="update" primary color={color} icon="refresh" label={fit(`Update to ${update.version ? `v${update.version.replace(/^v/i, '')}` : update.name}`, 60)} autoFocus onPress={() => install(update, look)} />);
    else if (!inside && main && !look?.refuse) actions.push(<Button key="install" primary color={color} icon="download" label="Install" autoFocus onPress={() => install(main, look)} />);
  }
  if (inside) actions.push(<ActionButton key="remove" prefix="nexusmod" autoFocus={!actions.length} action={{key: 'remove', icon: 'trash', label: 'Remove', sure: true, onPress: () => remove(null)}} />);
  if (!here) actions.push(<Button key="game" primary color={color} icon="library" label="Game page" autoFocus onPress={() => nav.push('game', {key: game.k})} />);
  actions.push(<Button key="page" focusKey="nexusmod-page" icon="globe" label="Its page" autoFocus={!actions.length} onPress={() => setLink(true)} />);
  const facts = [mod.by && `by ${mod.by}`, mod.version && `v${mod.version.replace(/^v/i, '')}`, `${shortCount(mod.likes)} likes`, `${shortCount(mod.downloads)} downloads`, mod.updated && `updated ${mod.updated}`].filter(Boolean).join('  ·  ');
  const state = file => (inside?.files.some(had => had.id === file.id) ? 'in' : update?.id === file.id ? 'newer' : null);
  return (
    <FocusScope autoFocus restoreFocus focusKey={`nexusmod-${mod.id}`} inert={covered} onBack={back}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <ScrollView className="absolute inset-0">
          <View style={{marginLeft: px(LEFT), width: px(1280 - 2 * LEFT)}}>
            {mod.picture && !broken && !hide ? (
              <View className="absolute right-0 rounded-2xl overflow-hidden bg-raised" style={{top: px(104), width: px(400), height: px(225)}}>
                <Image source={{uri: mod.picture}} resizeMode="cover" onError={() => setBroken(true)} style={{width: px(400), height: px(225)}} />
              </View>
            ) : null}
            <View scrollAnchor className="gap-[14px]" style={{paddingTop: px(104), width: px(TEXT_W)}}>
              <View className="flex-row items-center gap-[10px] h-[34px]">
                <TypeBadge game={game} size="lg" />
                <Text numberOfLines={1} className="font-semi text-[16px] text-soft">{fit(game.n, 120)}</Text>
              </View>
              <Text numberOfLines={2} className="font-heavy text-[42px] leading-[48px] text-snow tracking-[-0.5px]">{fit(mod.name, 120)}</Text>
              <Text numberOfLines={1} className="font-mid text-[16px] text-soft">{fit(facts, 200)}</Text>
              {mod.summary ? <Text numberOfLines={3} className="font-mid text-[17px] leading-[24px] text-snow">{fit(mod.summary)}</Text> : null}
              {lines.map(([text, tone]) => (
                <Text key={text} numberOfLines={3} className={tone === 'warn' ? 'font-mid text-[15px] leading-[21px] text-warn' : tone === 'soft' ? 'font-mid text-[15px] leading-[21px] text-soft' : 'font-semi text-[15px] leading-[21px]'}
                  style={tone === 'lit' ? {color} : undefined}>{fit(text)}</Text>
              ))}
              {running ? <JobPanel job={running} color={color} /> : null}
              {!running && job?.state === 'failed' && job.error !== 'Cancelled' ? <Text numberOfLines={3} className="font-semi text-[15px] text-bad">{fit(`Last try stopped: ${job.error}`)}</Text> : null}
              <View className="h-[4px]" />
              <FocusScope focusKey="nexusmod-actions" wrap>
                <View className="flex-row flex-wrap gap-[12px]" style={{width: px(1280 - 2 * LEFT)}}>
                  {running ? <Button focusKey="nexusmod-stop" icon="close" label="Stop" autoFocus onPress={() => cancel(running.id)} /> : actions}
                </View>
              </FocusScope>
            </View>
            <View className="gap-[14px]" style={{marginTop: px(26)}}>
              {mod.needs.length ? (
                <View className="gap-[8px]">
                  <Head>IT NEEDS</Head>
                  {mod.needs.map((need, index) => (
                    <View key={`${need.id}-${index}`} focusKey={`nexusmod-need-${index}`} onPress={need.id && need.here ? () => nav.push('nexusMod', {key: game.k, id: need.id}) : () => {}}
                      className="flex-row items-center h-[56px] px-[18px] gap-[14px] rounded-2xl bg-panel/85 border-2 border-line focused:border-snow focused:bg-raised" style={{width: px(760)}}>
                      <Icon name={need.id && here && nexusModIn(game, mod.gid, need.id) ? 'check' : 'addon'} size={20} color={COLOR.soft} />
                      <Text numberOfLines={1} className="font-semi text-[15px] text-snow">{fit(need.name, 100)}</Text>
                      <Text numberOfLines={1} className="flex-1 font-mid text-[13px] text-muted">{fit(need.id && need.here ? need.why || 'On Nexus Mods' : need.why || 'Not on Nexus Mods', 150)}</Text>
                      {need.id && need.here ? <Icon name="chevron" size={18} color={COLOR.muted} /> : null}
                    </View>
                  ))}
                </View>
              ) : null}
              {mod.files.length ? (
                <View className="gap-[8px]">
                  <Head>{`FILES (${mod.files.length})`}</Head>
                  {mod.files.slice(0, 30).map((file, index) => <FileRow key={file.id} file={file} index={index} state={state(file)} onPress={here && !why ? setOpen : () => setLink(true)} />)}
                </View>
              ) : null}
              <About about={mod.about} />
              <Text className="font-mid text-[13px] leading-[19px] text-muted" style={{width: px(760)}}>The mod, its picture and its words are its maker’s, shown from Nexus Mods. Ghost VR only puts its files in the game.</Text>
              <View className="h-[100px]" />
            </View>
          </View>
        </ScrollView>
        {open ? <FileDialog file={open} inside={state(open) === 'in'} look={fileLook} game={game} color={color} onClose={() => setOpen(null)}
          onInstall={() => install(open, fileLook)} onRemove={() => remove(open)} /> : null}
        {choose ? <ChooseDialog names={choose.names} color={color} onClose={() => setChoose(null)} onPick={name => install(choose.file, null, name)} /> : null}
        {link ? <LinkDialog title={fit(`${mod.name} on Nexus Mods`, 100)} url={modUrl(rule.domain, mod.id)} color={NEXUS_COLOR} onClose={() => setLink(false)} /> : null}
      </View>
    </FocusScope>
  );
}
