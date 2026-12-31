// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Options (Square on any game or mod): what can be done with it without opening its page. Favourite is first, so Square
// and Cross is all it takes. Params: {key} for a game, {mod} for a mod.
import {memo, useCallback, useEffect, useState} from 'react';
import {FocusScope, ScrollView, Text, View, Image} from '@ps5-react/core';
import {COLOR, px} from '../ui/kit.jsx';
import {view} from '../ui/look.js';
import {useLoft} from '../ui/loft.js';
import {lightFor} from '../ui/backdrop.jsx';
import {coverOf} from '../art.js';
import {KeyGlyph} from '../../ui.jsx';
import {Badges} from '../ui/badges.jsx';
import {SheetRow, SheetTitle, SideSheet} from '../ui/sheet.jsx';
import {useNav} from '../ui/nav.jsx';
import {playGame} from '../ui/play.js';
import {plural} from '../ui/nexus.jsx';
import {cue} from '../../sounds.js';
import {DEVELOPERS, gameByKey, gamesWhere} from '../catalog/index.js';
import {GENRES} from '../catalog/filter.js';
import {creditOf, hasMaker, iconHere, modById, modsFor, titleOf} from '../data/community.js';
import {installedVersion} from '../data/console.js';
import {isFavourite, toggleFavourite} from '../data/state.js';
import {worksCount} from '../data/works.js';
import {typeOf} from '../theme.js';

// Two floating cards. The action list alone scrolls, so the selected
// cover and the back action remain visible even for games with many mods.
function OptionsPanel({loft, game, rows, groups, ...props}) {
  const nav = useNav();
  const close = useCallback(() => { cue('close'); nav.pop(); return true; }, [nav]);
  if (!loft) return <SideSheet {...props} />;
  const {title, line, head, color, covered, children} = props;
  const cover = coverOf(game);
  const height = Math.min(view.h - 108, 204 + rows * 46 + groups * 46);
  const coverH = cover?.square ? 284 : cover?.aspect >= 1 ? 284 / cover.aspect : 426;
  return (
    <FocusScope autoFocus trap inert={covered} focusKey="sheet" onBack={close}
      onAction={action => action === 'square' && close()}>
      <View className="absolute inset-0 flex-row items-center justify-center gap-[32px]">
        {cover ? <Image source={{uri: cover.uri}} resizeMode="cover"
          style={{width: px(284), height: px(coverH), borderRadius: px(21)}} /> : null}
        <View className="rounded-[24px] overflow-hidden border-2" style={{width: px(544), height: px(height),
          backgroundColor: COLOR.panel + 'fa', borderColor: color + '88'}}>
          <View className="pt-[21px] px-[24px] pb-[12px] gap-[7px]">
            {head}
            <Text className="font-heavy text-[26px] leading-[30px] text-snow" numberOfLines={2}>{title}</Text>
            {line ? <Text className="text-[17px] font-mid text-soft" numberOfLines={1}>{line}</Text> : null}
          </View>
          <ScrollView className="flex-1 px-[16px]" revealInsets={{top: 10, bottom: 10}}>{children}</ScrollView>
          <View className="flex-row items-center gap-[8px] px-[24px] h-[48px]">
            <KeyGlyph name="circle" /><Text className="font-mid text-[16px] text-soft">Back</Text>
          </View>
        </View>
      </View>
    </FocusScope>
  );
}

export const OptionsScreen = memo(function OptionsScreen({params, covered}) {
  const nav = useNav();
  const mod = params.mod ? modById(params.mod) : null;
  const game = mod ? mod.game : gameByKey(params.key);
  const loft = useLoft();
  useEffect(() => { if (loft && game && !covered) lightFor(game, {bright: true, banner: mod?.banner || ''}); }, [loft, game, covered, mod]);
  const [favourite, setFavourite] = useState(() => Boolean(game && isFavourite(game.k)));
  // Opening something from here takes the sheet's place, so Circle goes back to the list and not to this.
  const go = useCallback((name, to) => { cue('open'); nav.replace(name, to); }, [nav]);
  if (!game) return null;
  const color = typeOf(game).color, here = installedVersion(game);
  const mods = mod ? [] : modsFor(game), works = worksCount(game.k);
  const genres = (game.g || '').slice(0, 2).split('').filter(letter => GENRES[letter]);
  const studio = game.e === undefined ? null : DEVELOPERS[game.e];
  const more = studio ? gamesWhere(`dev ${game.e}`, one => one.e === game.e && !one.head).length : 0;
  const related = genres.length + Number(more > 1) + Number(Boolean(mod && hasMaker(mod)));
  return (
    <OptionsPanel loft={loft} game={game} rows={2 + Number(Boolean(here)) + Number(Boolean(mod)) + Math.min(mods.length, 5) + related}
      groups={Number(mods.length > 0) + Number(related > 0)} covered={covered} title={mod ? titleOf(mod) : game.n} line={mod ? creditOf(mod) : works ? `${plural(works, 'player')} ${works === 1 ? 'says' : 'say'} it works` : ''} color={color} closeOn="square"
      head={<Badges game={game} here={Boolean(here)} />}>
      <SheetRow icon="star" label={favourite ? 'Remove from Favourites' : mod ? 'Add the game to Favourites' : 'Add to Favourites'} tone={favourite ? COLOR.gold : undefined} autoFocus
        focusKey="opt-favourite" onPress={() => { cue(favourite ? 'off' : 'favourite'); setFavourite(toggleFavourite(game.k)); }} />
      {here ? <SheetRow icon="play" label={here.t === 'psvr' ? 'Play in VR' : 'Play'} focusKey="opt-play" onPress={() => { nav.pop(); playGame(here); }} /> : null}
      {mod ? <SheetRow icon="addon" label="The mod’s page" value={iconHere(mod) ? 'On this PS5' : ''} opens focusKey="opt-mod" onPress={() => go('mod', {id: mod.id})} /> : null}
      <SheetRow icon="info" label="The game’s page" opens focusKey="opt-page" onPress={() => go('game', {key: game.k})} />
      {mods.length ? <SheetTitle>MODS</SheetTitle> : null}
      {mods.slice(0, 5).map(one => <SheetRow key={one.id} icon="addon" label={titleOf(one) === game.n ? 'UEVR profile' : titleOf(one)} value={iconHere(one) ? 'On' : ''} opens focusKey={`opt-mod:${one.id}`} onPress={() => go('mod', {id: one.id})} />)}
      {genres.length || more > 1 || (mod && hasMaker(mod)) ? <SheetTitle>More like it</SheetTitle> : null}
      {genres.map(letter => <SheetRow key={letter} icon={GENRES[letter].icon} label={`${GENRES[letter].label} games`} opens focusKey={`opt-genre:${letter}`}
        onPress={() => go('list', {title: GENRES[letter].label, icon: GENRES[letter].icon, color: GENRES[letter].color, filters: {genre: [letter]}})} />)}
      {more > 1 ? <SheetRow icon="people" label={`By ${studio}`} value={String(more)} opens focusKey="opt-studio" onPress={() => go('list', {title: studio, icon: 'people', filters: {dev: game.e}, order: 'newest'})} /> : null}
      {mod && hasMaker(mod) ? <SheetRow icon="person" label={`Mods by ${mod.by}`} opens focusKey="opt-maker" onPress={() => go('maker', {slug: mod.maker})} /> : null}
    </OptionsPanel>
  );
});
OptionsScreen.overlay = true;
