// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Where a Nexus mod's files go in its game, worked out from the paths in its archive and what the game's folder holds. Nexus
// lists those paths without a download, so a mod's page can already say what it needs or that it can't go in. No game has
// code of its own here: a game's line in nexusgames.json names the few facts its folder can't tell.
//
//   planFiles(...) -> {files: [{from, to}], loader?, overrides?, uevr?, plugins?, fomod?, unsure?, left?}
//                   | {choose: [{name, under: [path, ...]}], several?}   the maker put more than one version in
//                   | {refuse: "why not"}
//
// `to` is relative to the game's folder. Nothing is guessed: an archive none of the rules fit is refused, and its page says
// how its maker means it.

const low = text => String(text).toLowerCase();
const dirOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');
export const baseOf = path => path.slice(path.lastIndexOf('/') + 1);
const join = (...parts) => parts.filter(Boolean).join('/');

const JUNK = /(^|\/)(__MACOSX|\.git|\.github|\.vs|\.vscode|\.DS_Store|\._[^/]*|desktop\.ini|thumbs\.db|\.gitignore|\.gitattributes)(\/|$)/i;
const DOC = /\.(usmap|txt|md|pdf|png|jpe?g|gif|webp|bmp|svg|jfif|rtf|html?|url|nfo|docx?|mp4|webm|sha256)$|(^|\/)(licen[cs]es?|readme|copying|changelog|credits|notice)[^/]*$/i;
const PROGRAM = /\.(exe|msi|bat|cmd|ps1|jar|py|sh|reg|vbs|lnk|ahk|dmg|apk)$/i;
const SAVE = /\.(sav|save|savegame|ess|fos)$|(^|\/)(slot_?\d+[^/]*|profile ?\d*\.(sav|json|dat)|savegames?\/.*)$/i;
const TRAINER = /\.(ct|cetrainer)$/i;

/** DLLs a game loads from its own folder in place of Windows's: how most injected mods and loaders get in. Wine only takes
 * them with an override, so one that goes beside the program gets one. */
const PROXY = /^(dinput8|dinput|dxgi|d3d8|d3d9|d3d10|d3d11|d3d12|version|winmm|winhttp|wininet|dwmapi|dsound|xinput1_[1-4]|xinput9_1_0|wsock32|iphlpapi|msimg32|opengl32|bink2w64|hid|uxtheme|cryptbase)\.dll$/i;
export const overrideOf = path => (PROXY.test(baseOf(path)) ? `${low(baseOf(path)).replace(/\.dll$/, '')}=n,b` : null);
// Ghost VR's own parts of a game: OpenComposite, the OpenXR loader, the graphics translation. A mod's copy stays out.
const OURS = /^(openvr_api|openxr_loader|openxr_loader64|vulkan-1|d3dcompiler_47)\.dll$/i;
/** What a VR conversion's download may hold that never goes into a game: Windows scripts and installers, another Steam client,
 * a maker's own working folders. */
export const STAYS_OUT = /^(steam_api(64)?\.dll|\.claude|\.git|\.vs|__MACOSX|.*\.(bat|cmd|ps1|msi|lnk|pdb))$/i;

/** Paths as they're used: forward slashes, no folders, nothing that leaves the game. */
export const cleanPaths = paths => paths.map(path => String(path).replace(/\\/g, '/').replace(/^(\.\/)+/, ''))
  .filter(path => path && !path.endsWith('/') && !path.startsWith('/') && !/^[a-z]:/i.test(path) && !path.split('/').includes('..') && !JUNK.test(path));

const under = (paths, folder) => (folder ? paths.filter(path => path.startsWith(`${folder}/`)) : paths);
const rel = (path, folder) => (folder ? path.slice(folder.length + 1) : path);
const unique = list => [...new Set(list)];

/** The shortest folders that hold a file or folder whose name fits: each path's first match from the left. */
function foldersWith(paths, test) {
  const found = new Set();
  for (const path of paths) {
    const parts = path.split('/');
    const at = parts.findIndex((part, index) => test(part, index === parts.length - 1, parts, index));
    if (at >= 0) found.add(parts.slice(0, at).join('/'));
  }
  // one inside another goes with it
  return [...found].filter(folder => ![...found].some(other => other !== folder && (other === '' || folder.startsWith(`${other}/`)))).sort();
}

/** Archives often hold everything in one folder named after the mod: that folder, as long as it holds all but documents. */
function wrapper(paths) {
  let folder = '';
  for (;;) {
    const inside = under(paths, folder).filter(path => !DOC.test(rel(path, folder)) || rel(path, folder).includes('/'));
    const tops = unique(inside.map(path => rel(path, folder).split('/')[0]));
    if (tops.length !== 1 || !inside.every(path => rel(path, folder).includes('/'))) return folder;
    folder = join(folder, tops[0]);
  }
}

/** A folder name for a mod whose archive has none. */
export const folderName = name => String(name || 'mod').normalize('NFKD').replace(/[^\w .()-]+/g, '').replace(/\s+/g, ' ').trim().replace(/[. ]+$/, '').slice(0, 48) || 'mod';

const toAll = (paths, from, to) => under(paths, from).map(path => ({from: path, to: join(to, rel(path, from))}));

// --- rules by game (nexusgames.json) --------------------------------------------------------------

/** Games with their own mod folder: each folder in the archive that holds the mark (manifest.json) is a mod. */
function byMark(paths, rule, place, name) {
  const mark = new RegExp(rule.mark, 'i');
  const homes = foldersWith(paths, (part, last) => last && mark.test(part));
  if (!homes.length) return null;
  const to = place(rule.to);
  if (to === null) return {refuse: 'The game’s mod folder isn’t where Ghost VR looks for it. Start the game once, then install the mod.'};
  return {files: homes.flatMap(home => toAll(paths, home, join(to, home ? baseOf(home) : folderName(name))))};
}

const DATA_FOLDERS = new Set(['meshes', 'textures', 'scripts', 'interface', 'sound', 'skse', 'f4se', 'strings', 'seq', 'music', 'video', 'shadersfx', 'materials',
  'lodsettings', 'vis', 'grass', 'dialogueviews', 'calientetools', 'mcm', 'nemesis_engine', 'distantlod', 'fonts', 'netscriptframework', 'dllplugins', 'lightplacer']);
const PLUGIN = /\.(esp|esm|esl)$/i;
const isData = (part, last) => (last ? /\.(esp|esm|esl|bsa|ba2)$/i.test(part) : DATA_FOLDERS.has(low(part)));

/** Skyrim VR and Fallout 4 VR: everything goes in Data, and the game is told which plugins to load. */
function bethesda(paths) {
  const script = paths.find(path => /(^|\/)fomod\/moduleconfig\.xml$/i.test(path));
  if (script) return {fomod: script, files: []};
  // a Data folder in the archive: what's in it goes there, and DLLs beside it (a script extender's) beside the program
  const parents = foldersWith(paths, (part, last) => !last && low(part) === 'data');
  if (parents.length === 1) {
    const [parent] = parents;
    const data = join(parent, rel(under(paths, parent).find(path => low(rel(path, parent)).startsWith('data/')), parent).split('/')[0]);
    const beside = under(paths, parent).filter(path => !rel(path, parent).includes('/') && /\.dll$/i.test(path)).map(path => ({from: path, to: baseOf(path)}));
    const files = [...toAll(paths, data, 'Data'), ...beside];
    return {files, plugins: pluginsOf(files)};
  }
  const homes = foldersWith(paths, isData);
  if (!homes.length) return null;
  if (homes.length > 1) return {choose: homes.map(home => ({name: baseOf(home) || home, under: under(paths, home)})), several: true};
  const files = toAll(paths, homes[0], 'Data').filter(file => !DOC.test(file.from) || rel(file.from, homes[0]).includes('/'));
  return {files, plugins: pluginsOf(files)};
}
export const pluginsOf = files => files.map(file => /^Data\/([^/]+)$/i.exec(file.to)?.[1]).filter(name => name && PLUGIN.test(name));

/** No Man's Sky since 5.5 (Worlds Part II): GAMEDATA/MODS/<a folder a mod>, loose files. The .pak mods of before aren't read. */
function noMansSky(paths, name) {
  const loose = paths.filter(path => /\.(exml|mxml|mbin|dds|geometry|pc)$/i.test(path));
  if (!loose.length) return paths.some(path => /\.pak$/i.test(path)) ? {refuse: 'This one is made for an older No Man’s Sky, which read .pak mods. Today’s game doesn’t.'} : null;
  const ROOTS = /^(metadata|models|textures|shaders|audio|music|language|globals|scenes|ui|fonts|materials|tkgraphicssettings|pipelines|input)$|\.global\.(exml|mxml|mbin)$|^gc\w+globals/i;
  const homes = foldersWith(loose, (part, last) => ROOTS.test(part) && (!last || /globals/i.test(part)));
  if (!homes.length) return null;
  if (homes.length > 1) return {choose: homes.map(home => ({name: baseOf(home) || name, under: under(paths, home)}))};
  const wrap = homes[0];
  return {files: toAll(loose, wrap, join('GAMEDATA/MODS', wrap ? baseOf(wrap).replace(/^[~_+! ]+/, '') || folderName(name) : folderName(name)))};
}

/** PAYDAY 2 reads assets/mod_overrides itself; a Lua mod (mod.txt) needs SuperBLT, which makes the mods folder. */
function payday(paths, name, has) {
  const lua = foldersWith(paths, (part, last) => last && low(part) === 'mod.txt');
  const assets = foldersWith(paths, (part, last) => (last ? low(part) === 'main.xml' : /^(units|effects|core|anims|fonts|guis|soundbanks|movies|environments|levels|textures)$/i.test(part)))
    .filter(home => !lua.some(one => one === home || home.startsWith(`${one}/`)));
  if (lua.length && !has('mods/base')) return {refuse: 'This one needs SuperBLT, the game’s mod loader. Put SuperBLT in the game’s folder first, then install it.'};
  const folder = home => folderName(home ? baseOf(home) : name);
  const files = [...lua.flatMap(home => toAll(paths, home, join('mods', folder(home)))), ...assets.flatMap(home => toAll(paths, home, join('assets/mod_overrides', folder(home))))];
  return files.length ? {files} : null;
}

/** RE Engine games with REFramework: scripts in reframework/, changed game files in natives/, which REFramework reads loose once
 * its own setting says so. A download with another REFramework in it keeps that part out: Ghost VR's is the one that runs. */
function reEngine(paths, name, facts) {
  const homes = unique([...foldersWith(paths, (part, last) => !last && low(part) === 'reframework'), ...foldersWith(paths, (part, last) => !last && low(part) === 'natives')]);
  if (homes.length > 1) return {choose: homes.map(home => ({name: baseOf(home) || name, under: under(paths, home)}))};
  if (homes.length) {
    const files = toAll(paths, homes[0], facts.home).filter(file => /^(reframework|natives)\//i.test(rel(file.from, homes[0])));
    return {files, ...(files.some(file => /^natives\//i.test(rel(file.from, homes[0]))) ? {settings: ['re2_fw_config.txt LooseFileLoader_Enabled=true']} : {})};
  }
  const auto = foldersWith(paths, (part, last) => !last && low(part) === 'autorun');
  if (auto.length === 1) return {files: toAll(paths, auto[0], join(facts.home, 'reframework')).filter(file => /^(autorun|data|plugins|images|fonts)\//i.test(rel(file.from, auto[0])))};
  const lua = paths.filter(path => /\.lua$/i.test(path));
  return lua.length && unique(lua.map(dirOf)).length === 1 ? {files: lua.map(path => ({from: path, to: join(facts.home, 'reframework/autorun', baseOf(path))}))} : null;
}

/** Games that list whatever folder is in their mods folder: the archive's own folders go there as they are, loose files as well. */
function asFolders(paths, rule, place, name) {
  const to = place(rule.to);
  if (to === null) return null;
  const tail = `${low(to)}/`, deep = paths.find(path => `/${low(path)}`.includes(`/${tail}`));
  // its folders already start at the game's: from there on
  const at = deep ? deep.slice(0, `/${low(deep)}`.indexOf(`/${tail}`) + to.length) : low(baseOf(wrapper(paths))) === low(baseOf(to)) ? wrapper(paths) : '';
  const files = toAll(paths, at, to).filter(file => rel(file.from, at).includes('/') || !DOC.test(file.from));
  const loose = files.filter(file => !rel(file.from, at).includes('/'));
  return {files: loose.length && rule.loose !== true ? files.map(file => ({...file, to: join(to, folderName(name), rel(file.from, at))})) : files};
}

// --- rules by engine ------------------------------------------------------------------------------

/** A UEVR profile: UEVR's own files, or a folder of them named after the game's program. */
export function uevrProfileHome(paths) {
  const marks = part => /^(cameras\.txt|cvars_(standard|data)\.txt|user_script\.txt|bindings_.+\.json|actions\.json)$/i.test(part);
  const homes = foldersWith(paths, (part, last) => (last ? marks(part) || low(part) === 'config.txt' : low(part) === 'uobjecthook'));
  if (homes.length === 1) return homes[0];
  if (homes.length) return null;
  // scripts alone (a HUD or motion control script for a profile)
  const scripts = foldersWith(paths, (part, last) => !last && low(part) === 'scripts');
  return scripts.length === 1 && under(paths, scripts[0]).some(path => /^scripts\/.+\.lua$/i.test(rel(path, scripts[0]))) ? scripts[0] : null;
}

const PAK = /\.(pak|ucas|utoc|sig)$/i;
function unreal(paths, name, facts) {
  if (facts.project == null) return null;
  // UE4SS itself, or a mod with it in: beside the program
  const loader = foldersWith(paths, (part, last) => (last ? low(part) === 'dwmapi.dll' : low(part) === 'ue4ss'));
  const lua = foldersWith(paths, (part, last, parts, index) => !last && low(part) === 'scripts' && low(parts[index + 1] || '') === 'main.lua' && index === parts.length - 2);
  const paks = paths.filter(path => PAK.test(path));
  const files = [];
  let needs;
  // with its own way in (dwmapi.dll) it's whole; without one, its launcher's job, it takes Ghost VR's UE4SS
  const whole = loader.length === 1 && paths.some(path => /(^|\/)ue4ss\.dll$/i.test(path)) && under(paths, loader[0]).some(path => !rel(path, loader[0]).includes('/') && PROXY.test(path));
  if (whole) {
    files.push(...toAll(paths, loader[0], facts.home).filter(file => !PAK.test(file.from)));
  } else if (lua.length) {
    needs = 'ue4ss';
    for (const home of lua) {
      const to = join(facts.home, 'ue4ss/Mods', home ? baseOf(home) : folderName(name));
      files.push(...toAll(paths, home, to), ...(under(paths, home).some(path => low(rel(path, home)) === 'enabled.txt') ? [] : [{text: '1\n', to: `${to}/enabled.txt`}]));
    }
  } else if (loader.length === 1 && loader[0] !== undefined && under(paths, loader[0]).some(path => /^ue4ss\/mods\//i.test(rel(path, loader[0])))) {
    needs = 'ue4ss';
    files.push(...toAll(paths, loader[0], facts.home).filter(file => !PAK.test(file.from) && /^ue4ss\/mods\//i.test(rel(file.from, loader[0]))));
  }
  const content = join(facts.project, 'Content/Paks');
  if (paks.length) {
    // <name>.pak, .ucas and .utoc are one mod; several, each in a folder of its own, are versions to pick from
    const sets = unique(paks.map(path => path.replace(/\.\w+$/, '')));
    const homes = unique(paks.map(dirOf));
    if (homes.length > 1 && homes.length === sets.length && !files.length && !homes.some(home => /logicmods/i.test(home)) && unique(sets.map(set => low(baseOf(set)).replace(/[\d.x%_ -]+/g, ''))).length < sets.length) {
      return {choose: homes.map(home => ({name: baseOf(home) || baseOf(sets.find(set => dirOf(set) === home)), under: paks.filter(path => dirOf(path) === home)}))};
    }
    for (const path of paks) files.push({from: path, to: join(content, /(^|\/)logicmods\//i.test(path) ? 'LogicMods' : '~mods', baseOf(path))});
  }
  return files.length ? {files, loader: needs} : null;
}

const LOADERS = {bepinex: /^bepinex$/i, melon: /^(melonloader|userlibs|userdata)$/i};

/** A Unity mod: a folder tree of its loader's, or libraries whose own list of what they need (facts.words) says which. */
function unity(paths, name, facts) {
  if (!facts.data) return null;
  const root = facts.home;
  const bep = foldersWith(paths, (part, last) => !last && LOADERS.bepinex.test(part));
  const dlls = paths.filter(path => /\.dll$/i.test(path) && !PROXY.test(baseOf(path)));
  const words = facts.words;   // null before the download
  // MelonLoader gets an IL2CPP game's libraries from a second program it starts, which a tile can't do; ones made on a PC are fine
  const noMelon = facts.il2cpp && !facts.has(join(root, 'MelonLoader/Il2CppAssemblies')) ? {refuse: 'This one needs MelonLoader, which can’t set itself up for this game on a PS5. Copy the game’s MelonLoader folder over from a PC where it ran once, then install it.'} : null;
  const says = word => Boolean(words?.includes(word));
  if (says('QModManager') && !says('BepInEx')) return {refuse: 'This one is made for QModManager, which the game as it is today doesn’t run any more.'};
  if (bep.length === 1) {
    const inside = toAll(paths, bep[0], root).filter(file => rel(file.from, bep[0]).includes('/') || !DOC.test(file.from));
    const whole = inside.some(file => /(^|\/)bepinex\/core\/bepinex[\w.]*\.dll$/i.test(file.to));
    return {files: inside, loader: whole ? undefined : 'bepinex'};
  }
  const info = foldersWith(paths, (part, last) => last && low(part) === 'info.json');
  if (facts.umm && info.length && dlls.length + paths.filter(path => /\.(assetbundle|png|json)$/i.test(path)).length) {
    return {files: info.flatMap(home => toAll(paths, home, join(root, 'Mods', home ? baseOf(home) : folderName(name)))), loader: 'umm'};
  }
  if (!dlls.length) return null;
  const tree = foldersWith(paths, (part, last) => !last && (/^(mods|plugins)$/i.test(part) || LOADERS.melon.test(part)));
  const at = tree.length === 1 ? tree[0] : wrapper(paths);
  const tops = unique(under(paths, at).filter(path => rel(path, at).includes('/')).map(path => low(rel(path, at).split('/')[0])));
  const melon = says('MelonLoader') || (!says('BepInEx') && (tops.some(top => LOADERS.melon.test(top)) || tops.includes('mods')));
  if (melon && noMelon) return noMelon;
  if (!words && !melon && !tops.includes('plugins')) return {files: [], unsure: true};
  if (!melon && !says('BepInEx') && !tops.includes('plugins')) return null;
  const spell = {mods: 'Mods', plugins: 'Plugins', userlibs: 'UserLibs', userdata: 'UserData', melonloader: 'MelonLoader'};
  const files = under(paths, at).filter(path => rel(path, at).includes('/') || !DOC.test(path)).map(path => {
    const inner = rel(path, at), top = low(inner.split('/')[0]), rest = inner.split('/').slice(1).join('/');
    if (melon) return {from: path, to: spell[top] && rest ? join(root, spell[top], rest) : join(root, 'Mods', inner)};
    if (top === 'plugins' && rest) return {from: path, to: join(root, 'BepInEx/plugins', rest)};
    return {from: path, to: join(root, 'BepInEx/plugins', at && baseOf(at) && !tree.length ? baseOf(at) : inner.includes('/') ? '' : folderName(name), inner)};
  });
  return {files, loader: melon ? 'melon' : 'bepinex'};
}

/** The folders of the game a mod's own folders may start in. */
const basesOf = (facts, rule) => unique([facts.home, '', ...(facts.project == null ? [] : [facts.project, join(facts.project, 'Content')]),
  ...(facts.data ? [dirOf(facts.data), facts.data, join(facts.data, 'Managed')] : []), ...(rule.bases || []).map(facts.place).filter(Boolean)]);

/** A tree that follows the game's own folders: the part of the archive whose folders the game has. */
function byFolders(paths, facts, bases) {
  const payload = paths.filter(path => !DOC.test(path) && !PROGRAM.test(path));
  const spots = unique(payload.flatMap(path => {
    const parts = path.split('/').slice(0, -1);
    return parts.slice(0, 4).map((_, index) => parts.slice(0, index).join('/'));
  }));
  let best = null;
  for (const spot of spots) {
    for (const base of bases) {
      const inside = under(payload, spot).filter(path => rel(path, spot).includes('/'));
      const known = inside.filter(path => facts.has(join(base, rel(path, spot).split('/')[0])));
      // how far its folders go along with the game's: "Content" alone is in many places
      const depth = known.length ? Math.max(...known.slice(0, 40).map(path => {
        const parts = rel(path, spot).split('/').slice(0, -1);
        let deep = 0;
        while (deep < parts.length && facts.has(join(base, parts.slice(0, deep + 1).join('/')))) deep += 1;
        return deep;
      })) : 0;
      const score = known.length * 100 + depth * 10 - spot.split('/').length;
      if (known.length && known.length >= payload.length * 0.6 && (!best || score > best.score)) best = {spot, base, score};
    }
  }
  if (!best) {
    // files alone, each in place of one the game has
    const at = wrapper(paths);
    const loose = payload.filter(path => dirOf(path) === at);
    const base = loose.length && loose.length === payload.length ? bases.find(one => loose.every(path => facts.has(join(one, baseOf(path))))) : undefined;
    return base === undefined ? null : {files: loose.map(path => ({from: path, to: facts.spelled(join(base, baseOf(path)))}))};
  }
  const files = under(paths, best.spot).filter(path => (rel(path, best.spot).includes('/')
    ? facts.has(join(best.base, rel(path, best.spot).split('/')[0])) || !DOC.test(path) : !DOC.test(path)) && !PROGRAM.test(path))
    .map(path => ({from: path, to: join(best.base, facts.spelled(join(best.base, dirOf(rel(path, best.spot)))).slice(best.base ? best.base.length + 1 : 0), baseOf(path))}));
  return files.length ? {files} : null;
}

/** An injected mod: a Windows DLL's stand-in, with what's beside it, next to the game's program. */
function byProxy(paths, facts) {
  const homes = foldersWith(paths, (part, last) => last && PROXY.test(part));
  if (!homes.length) return null;
  if (homes.length > 1) return {choose: homes.map(home => ({name: baseOf(home) || 'The main one', under: under(paths, home)}))};
  if (paths.some(path => /reshade/i.test(path)) && !paths.some(path => /openvr|openxr|vr\.(dll|ini|cfg)$/i.test(path))) return RESHADE;
  return {files: toAll(paths, homes[0], facts.home).filter(file => !PROGRAM.test(file.from) && (rel(file.from, homes[0]).includes('/') || !DOC.test(file.from)))};
}

const RESHADE = {refuse: 'This one is a ReShade preset. Ghost VR doesn’t run ReShade in the headset.'};

/** The plan for an archive's paths. facts: {home, data, project, umm, uevr, il2cpp, words, has(path), spelled(path), place(text)};
 * rule: the game's line in nexusgames.json. */
export function planFiles({paths: given, name, facts, rule = {}}) {
  const paths = cleanPaths(given);
  const payload = paths.filter(path => !DOC.test(path));
  if (!paths.length) return {refuse: 'The download is empty.'};
  if (rule.why) return {refuse: rule.why};
  const first = (rule.mark && byMark(paths, rule, facts.place, name))
    || (rule.kind === 'bethesda' && bethesda(paths)) || (rule.kind === 'nms' && noMansSky(paths, name)) || (rule.kind === 'payday' && payday(paths, name, facts.has))
    || (rule.kind === 're' && reEngine(paths, name, facts)) || (rule.kind === 'folders' && asFolders(paths, rule, facts.place, name));
  if (first) return finish(first, facts);
  // a UEVR profile is mostly .txt files: before the check for texts
  if (facts.uevr) {
    const home = uevrProfileHome(paths);
    if (home !== null) return finish({uevr: true, files: toAll(paths, home, '').filter(file => !PROGRAM.test(file.to) && !/^log\.txt$/i.test(file.to))}, facts);
  }
  if (!payload.length) return {refuse: 'There’s nothing in it for the game, only texts and pictures.'};
  const real = payload.filter(path => !PROGRAM.test(path));
  if (!real.length) return {refuse: 'This one is a Windows program to run on a PC, not files for the game.'};
  if (payload.every(path => TRAINER.test(path))) return {refuse: 'This one is for Cheat Engine, a PC program.'};
  if (payload.every(path => SAVE.test(path) || PROGRAM.test(path))) return {refuse: 'This one is a save file. Ghost VR leaves your saves alone.'};
  if (paths.some(path => /(^|\/)reshade-shaders\//i.test(path) || /reshade[\w ]*\.ini$|(^|\/)sweetfx\//i.test(path)) && !paths.some(path => /(openvr|openxr)/i.test(path))) return RESHADE;
  if (paths.some(path => /(^|\/)fomod\/moduleconfig\.xml$/i.test(path))) return {refuse: 'This one is put in by a mod manager’s own steps, which this game doesn’t have here.'};
  const plan = unreal(paths, name, facts) || unity(paths, name, facts) || byFolders(paths, facts, basesOf(facts, rule)) || byProxy(paths, facts);
  return plan ? finish(plan, facts) : {refuse: 'Ghost VR can’t tell where its files go in this game. Its page on Nexus Mods says how its maker means it.'};
}

/** What every plan goes through: Ghost VR's own DLLs stay, programs stay out, stand-in DLLs get their override. */
function finish(plan, facts) {
  if (plan.refuse || plan.choose || plan.fomod || plan.unsure) return plan;
  const files = [], left = [];
  const seen = new Set();
  for (const file of plan.files) {
    const name = baseOf(file.to);
    if (OURS.test(name) || (PROGRAM.test(name) && !plan.keepPrograms)) { left.push(file.to); continue; }
    if (seen.has(low(file.to))) continue;
    seen.add(low(file.to));
    files.push(file);
  }
  if (!files.length) return {refuse: 'There’s nothing in it that can go in the game here.'};
  const overrides = plan.uevr ? [] : unique(files.filter(file => dirOf(file.to) === facts.home).map(file => overrideOf(file.to)).filter(Boolean));
  return {...plan, files, ...(left.length ? {left} : {}), ...(overrides.length ? {overrides} : {})};
}

// --- FOMOD, the install script of Bethesda mods -----------------------------------------------------

const attr = (tag, name) => new RegExp(`\\b${name}\\s*=\\s*"([^"]*)"`, 'i').exec(tag)?.[1]?.replace(/&amp;/g, '&').replace(/&apos;/g, '\'').replace(/&quot;/g, '"') ?? '';
const blocks = (text, name) => [...text.matchAll(new RegExp(`<${name}\\b([^>]*?)(?:/>|>([\\s\\S]*?)</${name}>)`, 'gi'))].map(found => ({tag: found[1], body: found[2] || ''}));

/** What a FOMOD script installs with its maker's own choices: the required files, in every group the options marked Required
 * or Recommended, else the first of a group that wants one, then what those choices call for. [{source, to, folder}] */
export function fomodDefaults(xml) {
  const text = String(xml || '').replace(/<!--[\s\S]*?-->/g, '');
  const items = body => [...blocks(body, 'file').map(one => ({...one, folder: false})), ...blocks(body, 'folder').map(one => ({...one, folder: true}))]
    .map(one => ({source: attr(one.tag, 'source').replace(/\\/g, '/').replace(/\/$/, ''), to: attr(one.tag, 'destination').replace(/\\/g, '/').replace(/\/$/, ''), folder: one.folder,
      order: Number(attr(one.tag, 'priority')) || 0})).filter(one => one.source);
  const out = blocks(text, 'requiredInstallFiles').flatMap(one => items(one.body));
  const flags = new Map();
  const picked = [];
  const holds = deps => {   // flag conditions only: what other mods are there isn't asked
    const any = /operator\s*=\s*"or"/i.test(deps.tag);
    const tests = blocks(deps.body, 'flagDependency').map(one => (flags.get(attr(one.tag, 'flag')) || '') === attr(one.tag, 'value'));
    return tests.length > 0 && (any ? tests.some(Boolean) : tests.every(Boolean));
  };
  for (const step of blocks(text, 'installStep')) {
    const visible = blocks(step.body, 'visible')[0];
    if (visible && blocks(visible.body, 'flagDependency').length && !holds(visible)) continue;
    for (const group of blocks(step.body, 'group')) {
      const type = low(attr(group.tag, 'type'));
      const options = blocks(group.body, 'plugin').map(one => ({...one, name: attr(one.tag, 'name'), kind: low(attr(blocks(one.body, 'type')[0]?.tag || blocks(one.body, 'defaultType')[0]?.tag || '', 'name'))}));
      let chosen = options.filter(one => type === 'selectall' || one.kind === 'required' || one.kind === 'recommended');
      if (!chosen.length && (type === 'selectexactlyone' || type === 'selectatleastone')) chosen = options.filter(one => one.kind !== 'notusable').slice(0, 1);
      if (type === 'selectexactlyone' || type === 'selectatmostone') chosen = chosen.slice(0, 1);
      for (const one of chosen) {
        picked.push(one.name);
        for (const flag of blocks(one.body, 'flag')) flags.set(attr(flag.tag, 'name'), flag.body.trim());
        out.push(...blocks(one.body, 'files').flatMap(files => items(files.body)));
      }
    }
  }
  for (const pattern of blocks(blocks(text, 'conditionalFileInstalls')[0]?.body || '', 'pattern')) {
    const deps = blocks(pattern.body, 'dependencies')[0];
    if (deps && holds(deps)) out.push(...blocks(pattern.body, 'files').flatMap(files => items(files.body)));
  }
  return {items: out.sort((a, b) => a.order - b.order), picked: picked.filter(Boolean).slice(0, 12)};
}

/** A FOMOD's files as a plan: its items found among the archive's paths, whatever the case. Later items win over earlier. */
export function fomodPlan(given, script, xml) {
  const paths = cleanPaths(given);
  const base = dirOf(dirOf(script));
  const {items, picked} = fomodDefaults(xml);
  const byTarget = new Map();
  for (const item of items) {
    const source = low(join(base, item.source));
    for (const path of paths) {
      const here = low(path);
      if (item.folder ? !here.startsWith(`${source}/`) : here !== source) continue;
      const to = join('Data', item.folder ? join(item.to, path.slice(source.length + 1)) : item.to || baseOf(path));
      byTarget.set(low(to), {from: path, to});
    }
  }
  const files = [...byTarget.values()].filter(file => !PROGRAM.test(file.to));
  return files.length ? {files, plugins: pluginsOf(files), picked} : {refuse: 'Its installer needs choices Ghost VR can’t make for you.'};
}
