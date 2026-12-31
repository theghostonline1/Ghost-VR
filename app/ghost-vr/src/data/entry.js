// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// What a game's Home tile starts: the entry.ini the shell title reads at run time. Everything one
// game does differently from another is data in here, built from the class defaults below (one per
// VR method, COMPAT.md "Per-title data profiles") and the few per-game lines in gamedata.json.
import GAME_DATA from './gamedata.json';
import RELEASE from './runtimes.json';
import {liveFix} from './fixes.js';

/* Wine's own lines in every PC game's log: errors, the DLLs it loads, and each dialog's caption and
 * text (+dialog, and a message box's text: +msgbox). A game that stops at a small window of its own (Borderlands 2 VR 258x108, PAYDAY 2
 * 318x114, reports 37, 42, 50) is at a dialog nobody can press, and the log didn't say which. warn+module adds the DLLs a
 * game asked for and didn't get ("Failed to load module"): Borderlands 2 VR 334/431 said no VR device was there without
 * one call into OpenComposite, and +loaddll lists only what loaded, so what it looked for instead wasn't in the log. */
export const WINEDEBUG = 'err+all,warn+module,+loaddll,+dialog,+msgbox';
export const OLD_WINEDEBUG = ['err+all,+loaddll', 'err+all,+loaddll,+dialog,+msgbox'];

// vulkan-1 from Wine, never a copy beside the game: an old Windows Vulkan loader there was picked first
// (the program's folder) and can't reach the console's driver; SUPERHOT VR's 2017 one crashed at its
// +0xb1e1 when DXVK asked for Vulkan (report 100).
const OVERRIDES = 'd3d8,d3d9,d3d10core,d3d11,d3d12,d3d12core,dxgi=n;vulkan-1=b';
export const OVERRIDES_ADDED = ['vulkan-1=b'];

// REFramework: its VR in RE2/RE3 is made for its first-person mode (user, 11-08: on by default; RE2 in
// third person lost Leon's body in REFramework's normal stereo mode, 11-02). RE7/RE8 are first person
// already and ignore the key.
export const REFW_SETTINGS = ['re2_fw_config.txt VR_ForceAntiAliasing=false', 're2_fw_config.txt FirstPerson_Enabled=true'];
/** Class settings added since a tile was made: put in its [settings] once, unless it names that key. */
export const SETTINGS_ADDED = {refw: ['re2_fw_config.txt FirstPerson_Enabled=true']};

// Quest games run at 60 and the headset shows them at its 120, reprojected, as every game here (user, 12-28). Venture told
// them 120 once, twice the frames to draw. It isn't what brought The Thrill of the Fight 2 down to 2 fps in a match (616):
// its fight has a fixed step of 1/120 s whatever the headset's rate (COMPAT), so 60 only leaves it more of each second.
// Up to 1.4.17 they got a Quest 3's 90, with the headset at 90 Hz too.
// PS5XR starts with this rate and Venture tells the game PS5XR's (asked for later, the headset already runs).
export const QUEST_RATE = 'PW_PS5XR_REFRESH=60';
/** What Ghost VR itself put there before: replaced, where any other rate is the tile's own. */
export const OLD_QUEST_RATE = 'PW_PS5XR_REFRESH=90';

// RE Engine games start at PS VR2's own 2000x2040 per eye, not at the 3400x3468 every other PC game is tried at first.
// RE7 drew 40 fps there, 32 at 2360x2407, and had no memory at 2440x2489 (research/06 7c), and no RE Engine report ever
// rendered above 2441x2489: the first starts only ran the console's memory out (xr_instance.c probe_cap). PS5XR still goes
// smaller when the memory runs out, and a Picture size set on the game's page wins over it.
export const REFW_CAP = 'PW_PS5XR_RENDER_CAP=1';

export const CLASS = {
  quest: {overrides: '', env: [QUEST_RATE], settings: []},
  openvr: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
  openxr: {overrides: '', env: [], settings: []},
  uevr: {overrides: 'version=n,b', env: [], settings: []},
  refw: {overrides: 'dinput8=n,b;mfreadwrite=n', env: [REFW_CAP], settings: REFW_SETTINGS},
  realvr: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
  mod: {overrides: 'openvr_api=n', env: ['DXVK_NO_VR=1'], settings: []},
};

// DXVK's options for every PC game, in a file (tiles.js refreshDxvk writes it): a profile's env value can't
// hold the ; that DXVK_CONFIG separates options with, nor a backslash. The game and its graphics share the
// console's 12 GiB, but on kit020 DXVK names the card 8 GB and games plan for that much video memory
// beside their own (Half-Life: Alyx: "Have: 8.0 GB"; reports 189/192 ran the console out: DXVK 6 GB, the
// driver 13.8 GB used of 8 GB, then a failed allocation). allowMemoryOvercommit stays: on kit012 a failed
// allocation past DXVK's heap view ended HL:A (N30RYU).
export const DXVK_CONF = 'dxvk.allowMemoryOvercommit = True\ndxgi.maxDeviceMemory = 4096\n';
export const DXVK_ENV = 'DXVK_CONFIG_FILE=Z:/data/ghostvr/dxvk.conf';
export const OLD_DXVK_ENV = 'DXVK_CONFIG=dxvk.allowMemoryOvercommit=True';
const COMMON_ENV = ['MESA_VK_WSI_HEADLESS_SWAPCHAIN=true', DXVK_ENV];

// The PC runtime every method is on: runtimes.json's `current` (engine/release.py writes it from
// pc/upstream.json's kit, the newest prospero-win build Playden ships). Tiles made on an older one move
// to it as the app starts (tiles.js moveRuntimes).
// REFramework games had stayed on pw020 (prospero-win v0.2.0's Wine) since RE2 ended 2 s in on kit020 (console 11-08):
// REFramework's dinput8.dll read its thread-local data on Wine's hosted gamepad driver thread, which had none. kit048's
// Wine gives those threads theirs (prospero-win 1066), and RE7 ran on it on the console (12-28), so they are on the newest
// one like every other PC game: 225 patches later, with the shared event words the game's job threads wake up through.
// Quest games (Venture) stay on kit012: Venture is only verified there and needs its address layout
// (a 384 GiB guest arena below 1 TiB, the Quest session 11-08).
export const RUNTIME = {quest: 'kit012', default: RELEASE.current || 'kit012'};

/** The runtime of a method's games. */
export const runtimeFor = method => RUNTIME[method] || RUNTIME.default;

// G3, Steam online (research/13-steam-host-g3.md): Valve's own Steam client, signed in as the player, runs beside the
// game in a second process of the game's title on the same Wine server, as Playden's Steam features = Online
// (experimental). The title starts Ghost VR's steam.exe (engine/steam-host, Playden's host) from the profile's
// [helper] section and holds the game until it writes the ready file (signed in and the game owned) or 60 s pass.
// Only runtimes whose Wine and shell can run a second process (prospero-win 1011-1015 and the shell's bdj.elf, Playden's
// kit capability helper-process) take it: runtimes.json `helper`. Everything else stays on gbe_fork, offline.
export const STEAM_HOST = {program: 'Z:\\data\\ghostvr\\steam-client\\client\\steam.exe', ready: 'ghostvr/steam-host.ready', wait: 60};
export const HELPER_RUNTIMES = Array.isArray(RELEASE.helper) ? RELEASE.helper : [];
export const runsHelper = runtime => HELPER_RUNTIMES.includes(runtime);

// Direct system calls: a program that makes Windows system calls itself (Denuvo does) instead of through ntdll was ended by
// the PS5 at the first one (klog "directly issued a syscall N", CE-108255-1; Galactic Racer 1/17/29/30/31/87/162/333/432).
// prospero-win 1050/1053 (kit048 has them) hands those calls to Wine for a process with this line, through kstuff-ng's
// Syscall User Dispatch (EchoStretch/kstuff-ng#9); without that in the kernel it changes nothing. Never for every game:
// dispatch hooks each call the process makes (Playden measured Cyberpunk 2077 at 9.2 fps with it, 34.8 without).
// Only the call is carried over. The game's licence check runs as it is, so the line goes with Steam online (Valve's
// client answers it) and only on a copy downloaded with Get from Steam, never on a folder or a link (denuvo-legit-copy-ok).
export const DIRECT_CALLS = 'PW_SYSCALL_DISPATCH=1';
export const makesDirectCalls = (game, source) => source === 'steam' && /denuvo/i.test(game?.drm || '');

/** The entry with Steam online on or off: `steam = online` (the shell puts the game's own steam_api back in place of
 * gbe_fork and writes steam_appid.txt) and the [helper] that starts the Steam host. Off is the entry as made. A runtime
 * that can't run a helper never gets it. direct: the game makes its own system calls (makesDirectCalls); first in
 * [env], because the shell keeps at most 12 lines and drops the rest. */
export function withSteamOnline(entry, on, direct = false) {
  const online = Boolean(on && entry.steam_appid && entry.method !== 'quest' && runsHelper(entry.runtime));
  const env = online && direct ? [DIRECT_CALLS, ...entry.env.filter(line => line !== DIRECT_CALLS)] : entry.env;
  return {...entry, env, steam: online ? 'online' : '', helper: online ? STEAM_HOST : null};
}

// Quest games run in Venture (github.com/Villagers654/Venture, GPL-3.0), patched for the console
// (quest/: its guest arena, the jitmap shim, the APK's Java converted in the game's JVM), shared by
// every Quest tile the way Wine is: <data>/runtime/<VENTURE>, from runtimes.json like the PC runtime.
export const VENTURE = 'venture-0341';
export const VENTURE_EXE = 'venture-runtime.exe';
const windowsPath = path => `Z:${path.replace(/\//g, '\\')}`;
const folderOf = path => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');

/** Venture's arguments for a Quest game: its folder (the APK, its OBBs and plan.json) and a log beside
 * them. --runtime-worker: Venture's supervisor would start the game as a child process, which a title
 * can't. */
export function questArgs(found) {
  const home = [found.dir, folderOf(found.exe || '')].filter(Boolean).join('/');
  const win = windowsPath(home);
  return `--runtime-worker --game "${win}" --log "${win}\\venture.log"`;
}

export const gameData = key => liveFix('gamedata', key) || GAME_DATA[key] || {};

/** Where a tile starts an RE Engine program: its own folder. RE Engine reads its data from the working
 * directory, and the tile shell sets that to the entry's dir (pc/vrtitle 0001: working_directory = dir). A
 * Steam install has the program at its top, so the two are one folder; a copy whose program is a level
 * down started in the folder above it: RE2 313 (dir .../RE2, exe RESIDENT EVIL 2 DX12/re2.exe) and RE3 314
 * wrote re2_config.ini / re3_config.ini there, never loaded their sound (no mmdevapi.dll, where the working
 * copy loads it 2 s after the D3D12 hook) and REFramework logged "Failed to get primary camera!" for good: a
 * black headset. REFramework, MFReadWrite and gbe_fork already sit beside the program (install.js), so
 * steam_dir follows it. Returns {dir, exe, steam_dir} or null (other methods, a launcher, gbe_fork outside). */
export function programHome(method, dir, exe, steamDir, launcher) {
  const folder = folderOf(exe || '');
  if (method !== 'refw' || !folder || launcher || !dir) return null;
  const inside = !steamDir || steamDir === folder ? '' : steamDir.startsWith(`${folder}/`) ? steamDir.slice(folder.length + 1) : null;
  if (inside === null) return null;
  return {dir: `${dir}/${folder}`, exe: exe.slice(folder.length + 1), steam_dir: inside};
}

/** The game's add-on (gamedata addon), unless REFramework there is the stable release's build for an older type
 * database (install.js legacyReframework, version "<tag> RE7_TDB49.zip"): RE7 VR Reloaded is made for the game's
 * current build and REFramework's nightly. On a TDB49 copy its scripts logged "missing method
 * PlayerGun.reload(Inventory)" and "Invalid number of arguments ... via.murmur_hash.calc32", and RE7 crashed 16 s
 * into a new game inside a function REFramework had hooked for it (report 364: c0000005 at re7.exe+0x245ae9d,
 * RCX 0, DINPUT8.dll+0x697b5 in the stack). With no [addon] the shell takes the add-on's files out again. */
export const onLegacyReframework = version => /_TDB\d+\.zip$/i.test(String(version || ''));
export const addonFor = (data, version) => (data?.addon && !onLegacyReframework(version) ? data.addon : null);

/** The [addon] section's lines for an entry.ini, or none. */
export function addonLines(addon) {
  return addon ? ['', '[addon]', ...['dir', 'mark', 'name', 'kit'].map(key => `${key} = ${clean(addon[key])}`)] : [];
}

/** What a game reads in the registry and its store or launcher writes there on a PC ("HKCU\\Key\\Name = text", gamedata
 * registry; pc/vrtitle/patches/0027 sets them in the prefix). {dir} is the game's folder with a backslash at its end, as
 * EA's installer writes it, {locale} its language; a line without its value stays out. */
export function registryLines(lines, found) {
  const values = {dir: found.dir ? `${windowsPath(found.dir)}\\` : '', locale: found.locale || ''};
  return (lines || []).filter(line => !/\{(\w+)\}/.test(line) || values[/\{(\w+)\}/.exec(line)[1]]).map(line => line.replace(/\{(\w+)\}/, (_, name) => values[name]));
}

/** One game's entry from what the install found: dir, exe, method, source, tile. */
export function makeEntry(game, found, runtimes = '/data/ghostvr/runtime') {
  const data = gameData(game.k);
  const klass = CLASS[found.method];
  const quest = found.method === 'quest';
  const overrides = [OVERRIDES, klass.overrides, found.overrides, data.overrides, found.publisher_overrides, found.addon_overrides].filter(Boolean).join(';');   // addon_: the game's Nexus mods (nexusmods.js)
  const entry = {
    id: found.tile,
    profile: data.profile || found.tile.toLowerCase(),
    name: game.n,
    // A Quest tile starts Venture from its shared folder; the game's folder is in its arguments.
    dir: quest ? `${runtimes}/${VENTURE}` : found.dir,
    exe: quest ? VENTURE_EXE : data.exe || found.exe,
    launcher: data.launcher || '',
    method: found.method,
    runtime: data.runtime || runtimeFor(found.method),
    overrides,
    // the player's own (custom_args: a picked shortcut or .bat, or the game page's Launch arguments) after Ghost VR's
    args: quest ? questArgs(found) : [data.args || found.args || '', found.custom_args].filter(Boolean).join(' '),
    graphics: data.graphics || found.graphics || '',
    winedebug: WINEDEBUG,
    // steam_api 'own': the Steam emulator only for a copy with Steam's DLL of its own. EA's copy of Titanfall 2 has none, and
    // the one that comes with its VR mod is for a tool of the mod's.
    steam_appid: !quest && game.i?.steam && !(data.steam_api === 'own' && !found.steam_dir) ? String(game.i.steam) : '',
    steam_dir: data.steam_dir || found.steam_dir || '',
    dlc_prefix: data.dlc_prefix || '',
    // The offline emulator's networking on (the shell writes disable_networking=0): Source 2 joins its own local
    // server over a Steam socket pair, which gbe_fork drops with networking off (Half-Life: Alyx: a black headset).
    steam_net: quest ? '' : data.steam_net || '',
    env: [...COMMON_ENV, ...klass.env, ...(data.env || [])],
    settings: [...klass.settings, ...(data.settings || []), ...(found.addon_settings || [])],
    addon: addonFor(data, found.version),
    registry: registryLines(data.registry, found),
  };
  const home = !quest && programHome(entry.method, entry.dir, entry.exe, entry.steam_dir, entry.launcher);
  if (home) Object.assign(entry, home);
  return entry;
}

/** An existing tile's entry.ini with Steam online on or off, the rest of its text left as it is (other refreshes
 * changed lines since it was made): the `steam` line, the [helper] section and DIRECT_CALLS. The last one is taken out
 * only of an entry that was online: on an offline one it is the player's own line. */
export function steamOnlineIni(text, on, direct = false) {
  const lines = String(text || '').replace(/\n+$/, '').split('\n');
  const value = key => new RegExp(`^${key}[ \\t]*=[ \\t]*(.*)$`, 'm').exec(text || '')?.[1]?.trim() || '';
  const entry = withSteamOnline({steam_appid: value('steam_appid'), method: value('method'), runtime: value('runtime'), env: []}, on, direct);
  const ours = value('steam') === 'online' || entry.env.length > 0;
  const out = [];
  let section = '';
  for (const line of lines) {
    const head = /^\[([^\]]*)\]/.exec(line);
    if (head) section = head[1];
    if (section === 'helper') continue;
    if (section === 'game' && /^steam[ \t]*=/.test(line)) continue;
    if (section === 'env' && ours && line.trim() === DIRECT_CALLS) continue;
    out.push(line);
    if (head && section === 'env') out.push(...entry.env);
  }
  while (out.length && out[out.length - 1] === '') out.pop();
  if (entry.steam) {
    const at = out.findIndex(line => /^dlc_prefix[ \t]*=/.test(line));
    out.splice(at >= 0 ? at + 1 : out.length, 0, `steam = ${entry.steam}`);
    out.push('', '[helper]', ...['program', 'ready', 'wait'].map(key => `${key} = ${entry.helper[key]}`));
  }
  return `${out.join('\n')}\n`;
}

const clean = value => String(value ?? '').replace(/[\r\n]+/g, ' ').trim();

/** The ini text; the shell's reader takes one "key = value" per line, in sections. */
export function entryIni(entry) {
  const lines = ['[game]'];
  for (const key of ['id', 'profile', 'name', 'dir', 'exe', 'launcher', 'method', 'runtime', 'overrides', 'args',
    'graphics', 'winedebug', 'steam_appid', 'steam_dir', 'dlc_prefix']) {
    lines.push(`${key} = ${clean(entry[key])}`);
  }
  if (entry.steam) lines.push(`steam = ${clean(entry.steam)}`);
  if (entry.steam_net) lines.push(`steam_net = ${clean(entry.steam_net)}`);
  lines.push('', '[env]', ...entry.env.map(clean));
  lines.push('', '[settings]', ...entry.settings.map(clean));
  lines.push(...addonLines(entry.addon));
  if (entry.registry?.length) lines.push('', '[registry]', ...entry.registry.map(clean));
  if (entry.helper) {
    lines.push('', '[helper]');
    for (const key of ['program', 'ready', 'wait']) lines.push(`${key} = ${clean(entry.helper[key])}`);
  }
  return `${lines.join('\n')}\n`;
}

/** The tile's param.json, from prospero-win's as PS5XR's titles need it (attribute values taken from
 * a PS VR2 game: without them Hmd2 reports the headset as not worn). */
export function paramJson(game, id) {
  const label = id.slice(4);
  const content = `UP9000-${id}_00-${(`GHOSTVR${label}${'0'.repeat(16)}`).slice(0, 16)}`;
  return `${JSON.stringify({
    ageLevel: {default: 0},
    applicationCategoryType: 0,
    applicationDrmType: 'free',
    attribute: 0x62000000,
    attribute2: 0,
    attribute3: 0x4080c40,
    conceptId: label,
    contentBadgeType: 1,
    contentId: content,
    contentVersion: '01.000.000',
    downloadDataSize: 256,
    gameIntent: {permittedIntents: [{intentType: 'launchActivity'}]},
    localizedParameters: {defaultLanguage: 'en-US', 'en-US': {titleName: game.n}},
    masterVersion: '01.00',
    pubtools: {creationDate: '2026-09-08 00:00:00', toolVersion: '2.00'},
    requiredSystemSoftwareVersion: '0x0000000000000000',
    sdkVersion: '0x0000000000000000',
    titleId: id,
    versionFileUri: '',
  }, null, 2)}\n`;
}
