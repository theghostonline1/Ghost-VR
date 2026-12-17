// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A maker's page: who they are, their own links as codes for a phone, and every mod of theirs.
import {useCallback, useState} from 'react';
import {View, Text, FocusScope, ScrollView, VirtualList} from '@ps5-react/core';
import {Button, px} from '../ui/kit.jsx';
import {MakerFace, ModCard} from '../ui/modcard.jsx';
import {LinkDialog, linksOf, useModUpdates} from '../ui/modparts.jsx';
import {lightFor} from '../ui/backdrop.jsx';
import {useNav} from '../ui/nav.jsx';
import {iconHere, makerOf} from '../data/community.js';
import {typeOf} from '../theme.js';

const LEFT = 56, LIFT = 10, GAP = 16, COLUMNS = 4;
const W = Math.floor((1280 - 2 * LEFT - (COLUMNS - 1) * GAP) / COLUMNS), H = Math.round(W * 9 / 16);

export function MakerScreen({params, hide, covered}) {
  const nav = useNav();
  useModUpdates();
  const maker = makerOf(params.slug);
  const [link, setLink] = useState(null);
  const closeLink = useCallback(() => setLink(null), []);
  const light = useCallback(mod => lightFor(mod.game, {banner: mod.banner}), []);
  const renderItem = useCallback(({item, index}) => (
    <ModCard mod={item} on={iconHere(item)} width={W} height={H} dormant={hide} autoFocus={index === 0} focusKey={`maker-mod-${index}`} onFocus={light}
      onPress={() => nav.push('mod', {id: item.id})} />
  ), [nav, hide, light]);
  if (!maker) return null;
  // Their own page for mods that only say where the files are (their GitHub), when they've set no links of their own.
  const links = linksOf(maker.links);
  const color = typeOf(maker.mods[0].game).color;
  return (
    <FocusScope autoFocus restoreFocus focusKey={`maker-${maker.slug}`} inert={covered} onBack={() => { nav.pop(); return true; }}>
      <View className={hide ? 'hidden' : 'absolute inset-0'}>
        <View className="absolute flex-row items-center gap-[22px]" style={{left: px(LEFT), top: px(88), right: px(LEFT)}}>
          <MakerFace maker={maker} size={92} />
          <View className="flex-1 gap-[4px]">
            <Text numberOfLines={1} className="font-heavy text-[38px] leading-[46px] text-snow tracking-[-0.5px]">{maker.name}</Text>
            <Text className="font-mid text-[16px] text-soft">{maker.mods.length === 1 ? '1 mod' : `${maker.mods.length} mods`}</Text>
          </View>
          <FocusScope focusKey="maker-links">
            <View className="flex-row gap-[12px]">
              {links.map(({key, icon, label, url}) => (
                <Button key={key} focusKey={`maker-link-${key}`} icon={icon} label={label}
                  onPress={() => setLink({title: key === 'donate' ? `Support ${maker.name}` : `${maker.name}: ${label}`, url})} />
              ))}
            </View>
          </FocusScope>
        </View>
        <ScrollView className="absolute bottom-0" style={{top: px(206), left: px(LEFT - LIFT), right: 0}}>
          <View style={{paddingLeft: px(LIFT), paddingTop: px(LIFT)}}>
            <VirtualList data={maker.mods} keyExtractor={mod => mod.id} renderItem={renderItem} numColumns={COLUMNS} itemHeight={H} rowGap={GAP + 4} columnGap={GAP} />
          </View>
          <View className="h-[120px]" />
        </ScrollView>
        {link ? <LinkDialog title={link.title} url={link.url} color={color} onClose={closeLink} /> : null}
      </View>
    </FocusScope>
  );
}
