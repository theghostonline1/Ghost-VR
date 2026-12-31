// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A mod's page: its art, whose it is, what it needs and has on this console, Install, Update and Remove, its maker's
// own links as codes for a phone, its screenshots, how it goes in, what it was tried on and everyone it credits. The
// same page for every kind of mod, from the Mods tab, the Library and a game's page.
import {memo, useCallback, useEffect, useMemo, useState} from 'react';
import {View, Text, FocusScope, ScrollView} from '@ps5-react/core';
import {Button, COLOR, CONTENT_X, SectionTitle, Shade, px} from '../ui/kit.jsx';
import {StoreBadge, TypeBadge} from '../ui/badges.jsx';
import {ActionButton, LinkDialog, ModMarks, countText, dayText, hereFirmware, linksOf, useMod} from '../ui/modparts.jsx';
import {ModCard} from '../ui/modcard.jsx';
import {Row, Shot, Tile, goBeside, hasBeside} from '../ui/pageparts.jsx';
import {Prose} from '../ui/prose.jsx';
import {JobPanel} from '../ui/jobpanel.jsx';
import {FixSettings} from '../ui/sharefix.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {HintBar} from '../../ui.jsx';
import {isPs5} from '../catalog/index.js';
import {KIND, creditOf, hasMaker, iconHere, makerOf, modById, titleOf} from '../data/community.js';
import {similarMods} from '../data/alikemods.js';
import {aboutNow, loadAbout} from '../data/about.js';
import {pulledWhy} from '../data/modfeed.js';
import {firmwareOf} from '../data/payloadmods.js';
import {cancel} from '../data/jobs.js';
import {note} from '../data/state.js';

const LEFT = CONTENT_X;

function Head({children}) {
  return <Text className="font-mid text-[14px] text-muted">{children}</Text>;
}

/** What players said about it, by firmware: the ones it works on, then the ones it doesn't. */
function Results({mod}) {
  const mine = firmwareOf(hereFirmware());
  return (
    <View className="flex-row flex-wrap gap-[8px]">
      {mod.results.map(row => (
        <View key={row.fw} className="h-[30px] px-[12px] flex-row items-center gap-[7px] rounded-lg"
          style={{backgroundColor: row.fw === mine ? COLOR.glassHi : COLOR.glass}}>
          <Text className="font-semi text-[13px] text-snow">{row.fw}</Text>
          {row.works ? <Text className="font-semi text-[13px]" style={{color: '#5be39b'}}>{`${row.works} work`}</Text> : null}
          {row.fails ? <Text className="font-semi text-[13px]" style={{color: '#ff7a8c'}}>{`${row.fails} don’t`}</Text> : null}
        </View>
      ))}
    </View>
  );
}

/** Who it is by, its game, how many have it and say it works, which release: each on a tile. */
const Facts = memo(function Facts({mod}) {
  const nav = useNav();
  const maker = hasMaker(mod) ? makerOf(mod.maker) : null, title = titleOf(mod);
  const short = text => (text.length > 28 ? `${text.slice(0, 27).trimEnd()}…` : text);
  const wants = [mod.versions.length ? ['Game version', mod.versions.join(', ')] : null, mod.firmware.length ? ['Firmware', mod.firmware.join(', ')] : null].filter(Boolean);
  return (
    <FocusScope focusKey="mod-facts">
      <View className="flex-row flex-wrap gap-[10px]">
        {maker ? <Tile icon="person" color="#a77bff" title={short(maker.name)} line={maker.mods.length === 1 ? 'made it' : `${maker.mods.length} mods here`} name="mod-maker" onPress={() => nav.push('maker', {slug: maker.slug})} /> : null}
        <Tile icon="library" color="#8fb0ff" title={short(mod.game.n)} line={title === mod.game.n ? 'game page' : 'the game it’s for'} name="mod-game" onPress={() => nav.push('game', {key: mod.game.k})} />
        {mod.works ? <Tile icon="check" color="#4cc38a" title={countText(mod.works)} line={mod.works === 1 ? 'player says it works' : 'players say it works'} /> : null}
        {mod.pop ? <Tile icon="download" color="#18c6d0" title={countText(mod.pop)} line="downloads" /> : null}
        {mod.tag || mod.updated ? <Tile icon="clock" color="#ffcb45" title={short(mod.tag || dayText(mod.updated))} line={mod.tag && mod.updated ? dayText(mod.updated) : 'newest version'} /> : null}
        {wants.map(([name, value]) => <Tile key={name} icon="ps5" color="#ff8a5c" title={short(value)} line={name.toLowerCase()} />)}
        {mod.license ? <Tile icon="layers" color="#9aa4c7" title={short(mod.license)} line="licence" /> : null}
      </View>
    </FocusScope>
  );
});

/** How it goes in, what players said by firmware and who it credits. It takes focus, so Down scrolls to it. */
function About({mod}) {
  return (
    <View focusable focusKey="mod-about" className="gap-[16px] p-[18px] rounded-2xl bg-raised/65 border-2 border-transparent focused:border-pane/70 w-[820px]">
      <Text className="font-mid text-[15px] leading-[22px] text-soft">{KIND[mod.kind].how}</Text>
      {mod.results.length ? <View className="gap-[10px]"><Head>Players say</Head><Results mod={mod} /></View> : null}
      {mod.credits.length ? (
        <View className="gap-[8px]">
          <Head>Thanks to</Head>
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

const Mods = memo(function Mods({title, mods, prefix, color, hide}) {
  const nav = useNav();
  const open = useCallback(mod => nav.push('mod', {id: mod.id, from: mods.map(one => one.id)}), [nav, mods]);
  if (!mods.length) return null;
  return (
    <Row title={title} count={prefix === 'by' ? mods.length : undefined} color={color} name={`mod-${prefix}`}>
      {mods.map(mod => <ModCard key={mod.id} mod={mod} on={iconHere(mod)} focusKey={`mod-${prefix}:${mod.id}`} open={open} dormant={hide} />)}
    </Row>
  );
});

export function ModScreen({params, hide, covered}) {
  const nav = useNav();
  const mod = modById(params.id);
  const have = useMod(mod, {look: !covered});
  const [link, setLink] = useState(null);
  const closeLink = useCallback(() => setLink(null), []);
  useEffect(() => { if (mod && !covered) lightFor(mod.game, {banner: mod.banner, bright: true}); }, [mod, covered]);
  useEffect(() => { note(`mod page ${params.id}`); }, [params.id]);
  const [late, setLate] = useState(false);   // the rows of other mods, once the page has settled
  useEffect(() => { const id = setTimeout(() => setLate(true), 260); return () => clearTimeout(id); }, []);
  const like = useMemo(() => (late && mod ? similarMods(mod) : []), [late, mod]);
  const theirs = useMemo(() => (late && mod && hasMaker(mod) ? (makerOf(mod.maker)?.mods || []).filter(one => one.id !== mod.id).slice(0, 16) : []), [late, mod]);
  const [about, setAbout] = useState(() => aboutNow(mod?.game));   // the game's own pictures, for a mod without any
  useEffect(() => {
    if (!mod || mod.shots.length) return undefined;
    let there = true;
    loadAbout(mod.game).then(next => { if (there) setAbout(next); });
    return () => { there = false; };
  }, [mod]);
  const shots = useMemo(() => (mod?.shots.length ? mod.shots.map(uri => ({thumb: uri, full: uri})) : about?.shots || []), [mod, about]);
  const look = useCallback(index => nav.push('shots', {title: titleOf(mod), shots, at: index}), [nav, mod, shots]);
  if (!mod || !have || (mod.pulled && have.state === 'none' && !have.job)) {
    // Taken off the list while its page was open, or opened from an old link.
    return (
      <FocusScope autoFocus focusKey="mod-gone" inert={covered} onBack={() => { nav.pop(); return true; }}>
        <View className={hide ? 'hidden' : 'absolute gap-[16px]'} style={{left: px(LEFT), top: px(96)}}>
          <Text className="font-heavy text-[30px] text-snow">This mod isn’t on the list any more</Text>
          <Text className="font-mid text-[16px] text-soft">{pulledWhy(params.id) || ' '}</Text>
          <View className="flex-row"><Button focusKey="mod-gone-back" icon="back" label="Back" autoFocus onPress={() => nav.pop()} /></View>
        </View>
      </FocusScope>
    );
  }
  const {game, here, state, color, job, failed, primary, others, lines} = have;
  const title = titleOf(mod);
  const links = linksOf({...mod.links, ...mod.makerLinks});
  return (
    <FocusScope autoFocus restoreFocus focusKey={`mod-${mod.id}`} inert={covered} onBack={() => { nav.pop(); return true; }}
      onAction={action => goBeside(nav, 'mod', params, 'id', action)}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <Shade />
        <ScrollView className="absolute inset-0" revealInsets={{top: 90, bottom: 74}}>
          <View className="gap-[22px]" style={{marginLeft: px(LEFT), width: px(820)}}>
            <View scrollAnchor className="gap-[14px]" style={{paddingTop: px(70)}}>
              <View className="flex-row items-center gap-[10px] h-[34px]">
                <TypeBadge game={game} size="lg" />
                <StoreBadge game={game} size="lg" />
                <ModMarks mod={mod} size="lg" />
              </View>
              <Text numberOfLines={2} className="font-heavy text-[44px] leading-[50px] text-snow tracking-[-0.5px] w-[760px]">{title}</Text>
              <Text numberOfLines={1} className="font-mid text-[16px] text-soft w-[760px]">{title === game.n ? creditOf(mod) : `${creditOf(mod)}  ·  ${game.n}`}</Text>
              {mod.summary ? <View style={{width: px(760)}}><Prose text={mod.summary} /></View> : null}
              {lines.map(([text, tone]) => (
                <Text key={text} numberOfLines={3} className={tone === 'warn' ? 'font-mid text-[15px] leading-[21px] text-warn w-[700px]'
                  : tone === 'soft' ? 'font-mid text-[15px] leading-[21px] text-soft w-[700px]' : 'font-semi text-[15px] w-[700px]'}
                  style={tone === 'lit' ? {color} : undefined}>{text}</Text>
              ))}
              {job ? <JobPanel job={job} color={color} /> : null}
              {!job && failed && failed.error !== 'Cancelled' ? <Text numberOfLines={2} className="font-semi text-[15px] text-bad w-[700px]">{`Last try stopped: ${failed.error}`}</Text> : null}
              <FocusScope focusKey="mod-actions" wrap>
                <View className="flex-row flex-wrap gap-[12px]">
                  {job ? <Button focusKey="mod-stop" icon="close" label="Stop" autoFocus onPress={() => cancel(job.id)} />
                    : [<ActionButton key={primary.key} action={primary} main color={color} autoFocus />,
                      ...others.map(action => <ActionButton key={action.key} action={action} color={color} />)]}
                  {here && !job && (!isPs5(game) || state === 'on' || failed) ? <Button focusKey="mod-report" icon="warning" label="Report a problem" onPress={() => nav.push('game', {key: game.k, report: true})} /> : null}
                  {links.map(({key, icon, label, url}) => (
                    <Button key={key} focusKey={`mod-link-${key}`} icon={icon} label={label} onPress={() => setLink({title: key === 'donate' ? `Support ${mod.by}` : `${title}: ${label}`, url})} />
                  ))}
                </View>
              </FocusScope>
            </View>
            <Facts mod={mod} />
            {shots.length ? <Row title={mod.shots.length ? 'Screenshots' : 'Screenshots of the game'} count={shots.length} color={color} name="mod-shots">{shots.map((shot, i) => <Shot key={shot.thumb} shot={shot} index={i} color={color} onPress={look} dormant={hide} />)}</Row> : null}
            {mod.kind === 'settings' ? <View className="gap-[10px]"><SectionTitle title="What it sets" color={color} /><FixSettings fix={mod.install} width={760} rows={6} box={false} /></View> : null}
            {mod.results.length || mod.credits.length ? <View className="gap-[12px]"><SectionTitle title="About it" color={color} /><About mod={mod} /></View>
              : <Text className="font-mid text-[15px] text-muted">{KIND[mod.kind].how}</Text>}
            <Mods title="More like this" mods={like} prefix="like" color={color} hide={hide} />
            <Mods title={`More by ${mod.by}`} mods={theirs} prefix="by" color={color} hide={hide} />
            <View className="h-[90px]" />
          </View>
        </ScrollView>
        <HintBar items={[...(hasBeside(params, 'id') ? [['shoulders', 'Previous and next mod']] : []), ['circle', 'Back']]} />
        {link ? <LinkDialog title={link.title} url={link.url} color={color} onClose={closeLink} /> : null}
      </View>
    </FocusScope>
  );
}
