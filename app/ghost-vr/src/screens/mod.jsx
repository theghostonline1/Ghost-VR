// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A mod's page: its art, whose it is, what it needs and has on this console, Install, Update and Remove, its maker's
// own links as codes for a phone, its screenshots, how it goes in, what it was tried on and everyone it credits. The
// same page for every kind of mod, from the Mods tab, the Library and a game's page.
import {memo, useCallback, useEffect, useState} from 'react';
import {View, Text, Image, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, px} from '../ui/kit.jsx';
import {StoreBadge, TypeBadge} from '../ui/badges.jsx';
import {ActionButton, LinkDialog, ModMarks, factsOfMod, hereFirmware, linksOf, useMod} from '../ui/modparts.jsx';
import {JobPanel} from '../ui/jobpanel.jsx';
import {FixSettings} from '../ui/sharefix.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {isPs5} from '../catalog/index.js';
import {KIND, hasMaker, modById, titleOf} from '../data/community.js';
import {pulledWhy} from '../data/modfeed.js';
import {firmwareOf} from '../data/payloadmods.js';
import {cancel} from '../data/jobs.js';
import {note} from '../data/state.js';

const LEFT = 56;

const Shot = memo(function Shot({uri, index}) {
  const [gone, setGone] = useState(false);
  if (gone) return null;
  return (
    <View focusable focusKey={`mod-shot-${index}`} className="rounded-xl overflow-hidden bg-raised border-2 border-white/10 focused:border-snow"
      style={{width: px(368), height: px(209)}}>
      <Image source={{uri}} resizeMode="cover" onError={() => setGone(true)} style={{width: px(364), height: px(205)}} />
    </View>
  );
});

function Head({children}) {
  return <Text className="font-heavy text-[13px] text-muted tracking-[1.5px]">{children}</Text>;
}

/** What players said about it, by firmware: the ones it works on, then the ones it doesn't. */
function Results({mod}) {
  const mine = firmwareOf(hereFirmware());
  return (
    <View className="flex-row flex-wrap gap-[8px]">
      {mod.results.map(row => (
        <View key={row.fw} className="h-[30px] px-[12px] flex-row items-center gap-[7px] rounded-full bg-ink/60 border"
          style={{borderColor: row.fw === mine ? COLOR.snow : '#ffffff1f'}}>
          <Text className="font-semi text-[13px] text-snow">{row.fw}</Text>
          {row.works ? <Text className="font-semi text-[13px]" style={{color: '#5be39b'}}>{`${row.works} work`}</Text> : null}
          {row.fails ? <Text className="font-semi text-[13px]" style={{color: '#ff7a8c'}}>{`${row.fails} don’t`}</Text> : null}
        </View>
      ))}
    </View>
  );
}

/** How it goes in, what it's for and who it credits. It takes focus, so Down from the buttons scrolls to it. */
function About({mod}) {
  const facts = [
    mod.versions.length ? ['GAME VERSION', mod.versions.join(', ')] : null,
    mod.firmware.length ? ['FIRMWARE', mod.firmware.join(', ')] : null,
    mod.license ? ['LICENCE', mod.license] : null,
  ].filter(Boolean);
  return (
    <View focusable focusKey="mod-about" className="gap-[18px] p-[22px] rounded-2xl bg-gradient-to-b from-raised/90 to-panel/90 border border-white/10 focused:border-snow w-[760px]">
      <Text className="font-inter text-[15px] leading-[22px] text-soft">{KIND[mod.kind].how}</Text>
      {facts.length ? (
        <View className="flex-row gap-[36px]">
          {facts.map(([name, value]) => <View key={name} className="gap-[6px]"><Head>{name}</Head><Text className="font-semi text-[15px] text-snow">{value}</Text></View>)}
        </View>
      ) : null}
      {mod.results.length ? <View className="gap-[10px]"><Head>PLAYERS SAY</Head><Results mod={mod} /></View> : null}
      {mod.credits.length ? (
        <View className="gap-[8px]">
          <Head>THANKS TO</Head>
          {mod.credits.map(credit => (
            <View key={credit.name + credit.for} className="flex-row gap-[8px]">
              <Text className="font-semi text-[15px] leading-[21px] text-snow">{credit.name}</Text>
              {credit.for ? <Text numberOfLines={2} className="flex-1 font-inter text-[15px] leading-[21px] text-soft">{credit.for}</Text> : null}
            </View>
          ))}
        </View>
      ) : null}
    </View>
  );
}

export function ModScreen({params, hide, covered}) {
  const nav = useNav();
  const mod = modById(params.id);
  const have = useMod(mod, {look: !covered});
  const [link, setLink] = useState(null);
  const closeLink = useCallback(() => setLink(null), []);
  useEffect(() => { if (mod && !covered) lightFor(mod.game, {banner: mod.banner, bright: true}); }, [mod, covered]);
  useEffect(() => { note(`mod page ${params.id}`); }, [params.id]);
  if (!mod || !have || (mod.pulled && have.state === 'none' && !have.job)) {
    // Taken off the list while its page was open, or opened from an old link.
    return (
      <FocusScope autoFocus focusKey="mod-gone" inert={covered} onBack={() => { nav.pop(); return true; }}>
        <View className={hide ? 'hidden' : 'absolute gap-[16px]'} style={{left: px(LEFT), top: px(120)}}>
          <Text className="font-heavy text-[30px] text-snow">This mod isn’t on the list any more</Text>
          <Text className="font-mid text-[16px] text-soft">{pulledWhy(params.id) || ' '}</Text>
          <View className="flex-row"><Button focusKey="mod-gone-back" icon="back" label="Back" autoFocus onPress={() => nav.pop()} /></View>
        </View>
      </FocusScope>
    );
  }
  const {game, here, state, color, job, failed, primary, others, lines} = have;
  const title = titleOf(mod);
  const links = linksOf(mod.links);
  return (
    <FocusScope autoFocus restoreFocus focusKey={`mod-${mod.id}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <ScrollView className="absolute inset-0">
          <View style={{marginLeft: px(LEFT), width: px(1280 - 2 * LEFT)}}>
            <View scrollAnchor className="gap-[14px]" style={{paddingTop: px(104)}}>
              <View className="flex-row items-center gap-[10px] h-[34px]">
                <TypeBadge game={game} size="lg" />
                <StoreBadge game={game} size="lg" />
                <ModMarks mod={mod} size="lg" />
              </View>
              <Text numberOfLines={2} className="font-heavy text-[46px] leading-[52px] text-snow tracking-[-0.5px] w-[760px]">{title}</Text>
              <Text numberOfLines={1} className="font-mid text-[16px] text-soft w-[760px]">{factsOfMod(mod)}</Text>
              {mod.summary ? <Text numberOfLines={2} className="font-mid text-[17px] leading-[24px] text-snow w-[700px]">{mod.summary}</Text> : null}
              {lines.map(([text, tone]) => (
                <Text key={text} numberOfLines={3} className={tone === 'warn' ? 'font-mid text-[15px] leading-[21px] text-warn w-[700px]'
                  : tone === 'soft' ? 'font-mid text-[15px] leading-[21px] text-soft w-[700px]' : 'font-semi text-[15px] w-[700px]'}
                  style={tone === 'lit' ? {color} : undefined}>{text}</Text>
              ))}
              {job ? <JobPanel job={job} color={color} /> : null}
              {!job && failed && failed.error !== 'Cancelled' ? <Text numberOfLines={2} className="font-semi text-[15px] text-bad w-[700px]">{`Last try stopped: ${failed.error}`}</Text> : null}
              <View className="h-[4px]" />
              <FocusScope focusKey="mod-actions" wrap>
                <View className="flex-row flex-wrap gap-[12px]">
                  {job ? <Button focusKey="mod-stop" icon="close" label="Stop" autoFocus onPress={() => cancel(job.id)} />
                    : [<ActionButton key={primary.key} action={primary} main color={color} autoFocus />,
                      ...others.map(action => <ActionButton key={action.key} action={action} color={color} />)]}
                  {here ? <Button focusKey="mod-game" icon="library" label="Game page" onPress={() => nav.push('game', {key: game.k})} /> : null}
                  {here && !job && (!isPs5(game) || state === 'on' || failed) ? <Button focusKey="mod-report" icon="warning" label="Report a problem" onPress={() => nav.push('game', {key: game.k, report: true})} /> : null}
                </View>
              </FocusScope>
              <FocusScope focusKey="mod-links" wrap>
                <View className="flex-row flex-wrap gap-[12px]">
                  {hasMaker(mod) ? <Button focusKey="mod-maker" icon="person" label={mod.by} onPress={() => nav.push('maker', {slug: mod.maker})} /> : null}
                  {links.map(({key, icon, label, url}) => (
                    <Button key={key} focusKey={`mod-link-${key}`} icon={icon} label={label} onPress={() => setLink({title: key === 'donate' ? `Support ${mod.by}` : `${title}: ${label}`, url})} />
                  ))}
                </View>
              </FocusScope>
            </View>
            <View className="gap-[18px]" style={{marginTop: px(22)}}>
              {mod.shots.length ? (
                <ScrollView horizontal className="flex-row gap-[14px]" style={{height: px(213)}}>
                  {mod.shots.map((uri, index) => <Shot key={uri} uri={uri} index={index} />)}
                </ScrollView>
              ) : null}
              {mod.kind === 'settings' ? <View className="gap-[8px]"><Head>WHAT IT SETS</Head><FixSettings fix={mod.install} width={760} rows={6} box={false} /></View> : null}
              <About mod={mod} />
              <View className="h-[100px]" />
            </View>
          </View>
        </ScrollView>
        {link ? <LinkDialog title={link.title} url={link.url} color={color} onClose={closeLink} /> : null}
      </View>
    </FocusScope>
  );
}
