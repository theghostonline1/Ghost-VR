// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Nexus Mods in the app, with its real modules over a console that's a folder, the real gv-tool and sign-in line built for this
// Mac, and a stand-in for Nexus (nexus_stub.py): signing in, the lists, a free account's and a Premium account's download, a
// mod in each kind of game, two mods with the same file, a failure halfway, updates, and every game as it was once they're out.
import {spawn, spawnSync} from 'node:child_process';
import {chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, renameSync, rmSync, rmdirSync, statSync, unlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {createInterface} from 'node:readline';
import {dirname, join, relative} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '../..');
const src = join(root, 'app/ghost-vr/src');
for (const [name, build, from] of [['gv-tool', ['bash', 'engine/build_tool.sh', 'mac'], 'gv_tool.c'], ['gv-nexus', ['bash', 'engine/build_nexus.sh'], 'gv_nexus.cpp']]) {
  const made = join(root, 'engine/out', name);
  if (!existsSync(made) || statSync(made).mtimeMs < statSync(join(root, 'engine', from)).mtimeMs) spawnSync(build[0], build.slice(1), {cwd: root, stdio: 'ignore'});
}
const temp = mkdtempSync(join(tmpdir(), 'gv-nexus-'));
const out = join(temp, 'app/src'), disk = join(temp, 'disk'), shelf = join(temp, 'shelf');
let failed = 0, passed = 0;
const expect = (name, ok, seen) => { if (ok) passed += 1; else { failed += 1; console.log(`FAIL ${name}${seen === undefined ? '' : `: ${JSON.stringify(seen)?.slice(0, 900)}`}`); } };
const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// --- what's on Nexus ------------------------------------------------------------------------------
mkdirSync(shelf, {recursive: true});
/** An archive with these files: {path: text}. */
function pack(name, files) {
  const dir = join(temp, 'pack');
  rmSync(dir, {recursive: true, force: true});
  for (const [path, body] of Object.entries(files)) { const to = join(dir, path); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, body); }
  rmSync(join(shelf, name), {force: true});
  const made = spawnSync('zip', ['-qr', join(shelf, name), '.'], {cwd: dir});
  if (made.status) throw new Error(`zip ${name}: ${made.stderr}`);
  return name;
}
const utf16 = text => Buffer.concat([Buffer.from([0xff, 0xfe]), Buffer.from(text, 'utf16le')]);
let fileId = 1000;
const day = n => 1765000000 + n * 86400;
const file = (name, zip, more = {}) => ({fileId: ++fileId, name, version: '1.0', category: 'MAIN', date: day(fileId - 1000), primary: 1, description: '', zip, ...more});
const mod = (modId, name, files, more = {}) => ({modId, name, summary: `${name} [b]sums[/b] it up`, version: '1.0', author: 'a maker', endorsements: modId, downloads: modId * 10, createdAt: '2026-01-02T00:00:00Z',
  updatedAt: '2026-02-03T00:00:00Z', status: 'published', adultContent: false, pictureUrl: null, thumbnailLargeUrl: null, uploader: {name: 'a maker'}, description: `[size=5]About[/size]\n${name} [url=https://x.y]does[/url] things.\n[img]https://a/b.png[/img]`, files, ...more});
const FOMOD = `<config><moduleName>Hands</moduleName><requiredInstallFiles><file source="Core\\Hands.esp" destination="Hands.esp"/></requiredInstallFiles><installSteps><installStep name="a"><optionalFileGroups><group name="Size" type="SelectExactlyOne"><plugins>
<plugin name="Big"><files><folder source="Big" destination="meshes\\hands"/></files><typeDescriptor><type name="Optional"/></typeDescriptor></plugin>
<plugin name="Small"><files><folder source="Small" destination="meshes\\hands"/></files><typeDescriptor><type name="Recommended"/></typeDescriptor></plugin></plugins></group></optionalFileGroups></installStep></installSteps></config>`;
const GAMES_THERE = {
  subnautica: {id: 1155, mods: [
    mod(1, 'Better Scanner', [file('Better Scanner v1.0', pack('scan1.zip', {'BepInEx/plugins/Scan/Scan.dll': 'BepInEx scan 1', 'BepInEx/config/shared.cfg': 'one', 'readme.txt': 'x'}))]),
    mod(2, 'Louder Reefbacks', [file('Louder Reefbacks', pack('loud.zip', {'plugins/Loud/Loud.dll': 'x BepInEx x', 'plugins/Loud/a.wav': 'w'})), file('Extra sounds', pack('loud2.zip', {'BepInEx/plugins/Loud/extra.wav': 'e'}), {category: 'OPTIONAL'})]),
    mod(3, 'Same Config', [file('Same Config', pack('cfg.zip', {'BepInEx/config/shared.cfg': 'two', 'BepInEx/plugins/Same.dll': 'BepInEx'}))]),
    mod(4, 'A vest for bHaptics', [file('vest', pack('vest.zip', {'BepInEx/plugins/v.dll': 'BepInEx'}))]),
    mod(5, 'Not for here', [file('adult', pack('no.zip', {'a.dll': 'x'}))], {adultContent: true}),
    mod(6, 'A trainer', [file('table', pack('ct.zip', {'a.ct': 'x'}))]),
    mod(7, 'Old loader', [file('old', pack('qmod.zip', {'Old/Old.dll': ' QModManager '}))]),
    mod(8, 'Retexture', [file('Retexture', pack('tex.zip', {'Subnautica_Data/sharedassets0.assets': 'modded'}))]),
  ]},
  bladeandsorcery: {id: 2673, mods: [mod(11, 'Sword', [file('Sword', pack('sword.zip', {'Sword/manifest.json': '{}', 'Sword/blade.bundle': 'b'}))]), mod(12, 'Shields', [file('Shields', pack('shields.zip', {'manifest.json': '{}', 'a.bundle': 'a'}))])]},
  metroawakening: {id: 9261, mods: [mod(21, 'Cleaner Mask', [file('Cleaner Mask', pack('mask.zip', {'Cleaner_P.pak': 'p', 'Cleaner_P.ucas': 'u', 'Cleaner_P.utoc': 't'}))]),
    mod(22, 'Two sizes', [file('Two sizes', pack('sizes.zip', {'50 percent/Size50_P.pak': '50', '75 percent/Size75_P.pak': '75'}))]),
    mod(23, 'Hands script', [file('Hands script', pack('lua.zip', {'HandsMod/Scripts/main.lua': 'print(1)'}))]),
    mod(24, 'Packed twice', [file('Packed twice', pack('twice.zip', {'inner.zip': readFileSync(join(shelf, 'mask.zip'))}))])]},
  groundbranch: {id: 4269, mods: [mod(31, 'GroundBranch VR profile', [file('GroundBranch-Win64-Shipping', pack('gb.zip', {'GroundBranch-Win64-Shipping/config.txt': 'VR_WorldScale=1.1\n', 'GroundBranch-Win64-Shipping/cvars_data.txt': 'Engine_r.AllowOcclusionQueries=0\n', 'GroundBranch-Win64-Shipping/scripts/hands.lua': 'x', 'GroundBranch-Win64-Shipping/uobjecthook/a.json': '{}'}))]),
    mod(32, 'Less VRAM use', [file('vram', pack('vram.zip', {'a.pak': 'x'}))]), mod(33, 'UEVR sights', [file('sights', pack('sights.zip', {'scripts/sight.lua': 's'}))])]},
  residentevilvillage: {id: 3669, mods: [mod(41, 'VR Hands model', [file('VR Hands', pack('re.zip', {'VR Hands/modinfo.ini': 'name=x', 'VR Hands/natives/stm/hands.mesh': 'm', 'VR Hands/reframework/autorun/hands.lua': 'l', 'VR Hands/dinput8.dll': 'another'}))])]},
  skyrimspecialedition: {id: 1704, mods: [mod(51, 'VR Hands FOMOD', [file('Hands', pack('fomod.zip', {'Hands/fomod/ModuleConfig.xml': utf16(FOMOD), 'Hands/Core/Hands.esp': 'TES4', 'Hands/Big/a.nif': 'big', 'Hands/Small/a.nif': 'small'}))]),
    mod(52, 'Light patch VR', [file('Light', pack('light.zip', {'Light.esl': 'TES4'}))]), mod(53, 'Masters VR', [file('Master', pack('master.zip', {'Data/Master.esm': 'TES4', 'Data/textures/a.dds': 'd'}))])]},
  bonelab: {id: 4832, mods: [mod(61, 'Crowbar', [file('Crowbar', pack('crowbar.zip', {'maker.Crowbar/pallet.json': '{}', 'maker.Crowbar/a.bundle': 'x'}))])]},
  derailvalley: {id: 2750, mods: [mod(71, 'Steam whistle', [file('Whistle', pack('whistle.zip', {'Whistle/Info.json': '{"Id":"Whistle"}', 'Whistle/Whistle.dll': 'UnityModManager'}))])]},
  site: {id: 2295, mods: [mod(21, 'Unity Mod Manager', [file('Unity Mod Manager', pack('umm.zip', {'UnityModManagerInstaller/UnityModManager.exe': 'MZ', 'UnityModManagerInstaller/UnityModManagerConfig.xml':
    '<Config><GameInfo Name="Other"><Folder>x</Folder></GameInfo><GameInfo Name="Derail Valley"><Folder>Derail Valley</Folder><HarmonyVersion>2.2</HarmonyVersion></GameInfo></Config>',
    ...Object.fromEntries(['0Harmony.dll', 'Harmony/1.2/0Harmony.dll', 'Harmony/2.2/0Harmony.dll', 'dnlib.dll', 'System.Xml.dll', 'UnityModManager.dll', 'UnityModManager.xml', 'winhttp_x64.dll', 'winhttp_x86.dll'].map(name => [`UnityModManagerInstaller/${name}`, name]))}))])]},
  lunacid: {id: 5865, mods: [mod(23, 'LUNACID VR', [file('LUNACID VR', pack('lunacid.zip', {'LUNACID VR/BepInEx/plugins/LunacidVR/LunacidVR.dll': 'BepInEx', 'LUNACID VR/LUNACID_Data/Plugins/x86_64/openvr_api.dll': 'OVR', 'LUNACID VR/steam_api64.dll': 'no'}))])]},
  nomanssky: {id: 1634, mods: [mod(81, 'Old pak', [file('Old', pack('old.zip', {'_old.pak': 'x'}))])]},
};
pack('BepInEx_win_x64_5.4.23.6.zip', {'BepInEx/core/BepInEx.dll': 'core', 'winhttp.dll': 'proxy', 'doorstop_config.ini': 'd', '.doorstop_version': '4', 'changelog.txt': 'c'});
pack('UE4SS_v4.0.0.zip', {'dwmapi.dll': 'proxy', 'ue4ss/UE4SS.dll': 'u', 'ue4ss/Mods/mods.txt': 'm'});
const account = {name: 'Tester', is_premium: false, email: 'nobody@example.com', user_id: 1};
writeFileSync(join(shelf, 'nexus.json'), JSON.stringify({account, games: GAMES_THERE}));
let stub, port;
async function nexus() {
  stub?.kill();
  stub = spawn('python3', ['-I', join(root, 'tests/app/nexus_stub.py'), '--data', shelf], {stdio: ['ignore', 'pipe', 'inherit']});
  port = Number((await new Promise(resolve => { createInterface({input: stub.stdout}).once('line', resolve); })).split(' ')[1]);
  mkdirSync(join(disk, 'data/ghostvr/nexus'), {recursive: true});
  writeFileSync(join(disk, 'data/ghostvr/nexus/server.txt'), `http://127.0.0.1:${port}\n`);
}
const remake = () => writeFileSync(join(shelf, 'nexus.json'), JSON.stringify({account, games: GAMES_THERE}));
await nexus();
const signIn = spawn(join(root, 'engine/out/gv-nexus'), ['--server', `ws://127.0.0.1:${port}`, '--lan', '127.0.0.1'], {stdio: ['pipe', 'pipe', 'inherit']});
const heard = createInterface({input: signIn.stdout})[Symbol.asyncIterator]();
process.on('exit', () => { stub?.kill(); signIn.kill(); rmSync(temp, {recursive: true, force: true}); });

// --- the app's modules, as they are ---------------------------------------------------------------
const write = (rel, body) => { const to = join(out, rel); mkdirSync(dirname(to), {recursive: true}); writeFileSync(to, body); };
mkdirSync(join(temp, 'app'), {recursive: true});
writeFileSync(join(temp, 'app/package.json'), '{"type": "module"}');
copyFileSync(join(src, '../app.json'), join(temp, 'app/app.json'));
write('core.js', `const g = globalThis;
  export const FileSystem = g.__fs, Http = g.__http, Downloads = g.__downloads, Archives = g.__archives, Linking = g.__linking, BackHandler = {}, Platform = {OS: 'macos'}, DeviceInfo = {get: () => ({})}, Power = {keepAwake() {}};
  export const Network = {}, Video = {}, Image = {}, Sound = {};`);
for (const rel of [...readdirSync(join(src, 'data')).map(name => `data/${name}`), ...readdirSync(join(src, 'catalog')).map(name => `catalog/${name}`), 'theme.js', 'art.js', 'version.js', 'app/events.js']) {
  if (!/\.(js|json)$/.test(rel)) continue;
  let body = readFileSync(join(src, rel), 'utf8');
  if (rel.endsWith('nexusapp.json')) body = '{"app": {"slug": "ghost-vr-test"}}';
  if (rel.endsWith('.json')) { write(rel, body); continue; }
  const up = relative(dirname(join(out, rel)), join(out, 'core.js'));
  body = body.replace(/'@ps5-react\/core'/g, `'${up.startsWith('.') ? up : `./${up}`}'`).replace(/(import \w+ from '[^']+\.json')/g, "$1 with {type: 'json'}");
  // Making a Home tile needs the kit's runtime: the install's record and a tile's entry.ini are what these tests read.
  if (rel === 'data/tiles.js') body = body.replace('export async function publishTile(', 'export const publishTile = (game, record) => globalThis.__tile(game, record);\nasync function realPublishTile(').replace('export async function removeTile(', 'export async function removeTile(title) { globalThis.__untile(title); }\nasync function realRemoveTile(');
  if (rel === 'data/install.js') body = body.replace('async function putOpenComposite(', `async function putOpenComposite(job, game, root, {openvr}, placed) { for (const dir of openvr) { FileSystem.writeFile(\`\${root}/\${dir}/openvr_api.dll\`, 'ours'); placed.push({path: \`\${dir}/openvr_api.dll\`, original: false}); } }\nasync function realPutOpenComposite(`);
  write(rel, body);
}
const at = path => { if (!path.startsWith('/')) throw new Error(`a path that isn't whole: ${path}`); return path.startsWith(temp) ? path : join(disk, path); };
const walls = [];   // [from, to] prefixes on different drives: a rename between them fails, as on a console
const fs = globalThis.__fs = {
  dataDir: '/data', exists: path => existsSync(at(path)), readFile: path => { const bytes = readFileSync(at(path)); if (bytes.length > 8 << 20) throw new Error('too large'); return bytes.toString('utf8'); },
  remove: path => (statSync(at(path)).isDirectory() ? rmdirSync(at(path)) : unlinkSync(at(path))), removeTree: path => rmSync(at(path), {recursive: true}),
  writeFile: (path, body) => writeFileSync(at(path), body), appendFile: (path, body) => writeFileSync(at(path), body, {flag: 'a'}),
  mkdir: (path, {recursive} = {}) => { mkdirSync(at(path), {recursive: Boolean(recursive)}); }, chmod: (path, mode) => chmodSync(at(path), mode),
  rename: (a, b) => { if (walls.some(wall => a.startsWith(wall) !== b.startsWith(wall))) throw new Error(`EXDEV ${a} ${b}`); renameSync(at(a), at(b)); },
  stat: path => (existsSync(at(path)) ? statSync(at(path)) : null), diskUsage: () => ({free: 1e12, total: 2e12}),
  readDir: path => readdirSync(at(path)).map(name => { const info = statSync(at(`${path}/${name}`)); return {name, isDirectory: info.isDirectory(), size: info.size, modified: info.mtimeMs}; }),
};
let github = true;
const asked = [];
const releases = {'BepInEx/BepInEx': ['v5.4.23.6', 'BepInEx_win_x64_5.4.23.6.zip'], 'UE4SS-RE/RE-UE4SS': ['v4.0.0', 'UE4SS_v4.0.0.zip']};
const answer = body => ({ok: true, status: 200, json: async () => body});
globalThis.__http = {request: async (url, init = {}) => {
  asked.push({url, ...init});
  // The framework's own limits (ps5-react native/shared/network_api.cpp): past them the call throws on the console too.
  if (init.maxBytes !== undefined && !(init.maxBytes >= 1 && init.maxBytes <= 4 * 1024 * 1024)) throw new TypeError('network.request: invalid method/body/maxBytes');
  if (init.body !== undefined && init.body.length > 1024 * 1024) throw new TypeError('network.request: invalid method/body/maxBytes');
  if (init.method && !['GET', 'HEAD', 'POST', 'PUT', 'PATCH', 'DELETE'].includes(init.method)) throw new TypeError('network.request: unsupported HTTP method');
  if (url === 'http://127.0.0.1:9787/nexus') {
    const {name, args} = JSON.parse(init.body);
    signIn.stdin.write(`${name} ${JSON.stringify(args)}\n`);
    return answer(JSON.parse((await heard.next()).value));
  }
  const repo = /^https:\/\/api\.github\.com\/repos\/([^/]+\/[^/]+)\/releases/.exec(url)?.[1];
  if (repo) {
    if (!github || !releases[repo]) return {ok: false, status: 503, json: async () => ({})};
    const [tag, name] = releases[repo];
    return answer({tag_name: tag, assets: [{name, size: statSync(join(shelf, name)).size, browser_download_url: `http://127.0.0.1:${port}/cdn/${name}`}]});
  }
  if (!url.startsWith(`http://127.0.0.1:${port}/`)) throw new Error(`a request that shouldn't be: ${url}`);
  const got = await fetch(url, {method: init.method, body: init.body, headers: init.headers});
  return {ok: got.ok, status: got.status, json: () => got.json()};
}};
globalThis.__downloads = {enqueue: ({url, destination, expectedBytes}) => {
  const heardBy = new Set();
  const done = (async () => {
    const got = await fetch(url);
    if (!got.ok) throw new Error(`${url} said ${got.status}`);
    const bytes = Buffer.from(await got.arrayBuffer());
    if (expectedBytes && expectedBytes !== bytes.length) throw new Error('not all of it');
    writeFileSync(at(destination), bytes); writeFileSync(at(`${destination}.complete`), '{}');
    for (const one of heardBy) one({written: bytes.length, total: bytes.length});
    return destination;
  })();
  done.catch(() => {});
  return {done, cancel() {}, subscribe: one => { heardBy.add(one); return () => heardBy.delete(one); }};
}};
globalThis.__archives = {
  inspect: ([path]) => { const head = readFileSync(at(path)).subarray(0, 4).toString('latin1'); if (head.startsWith('PK')) return {kind: 'zip', refusal: ''}; throw new Error('not an archive'); },
  extract: ({sources: [source], destination}) => ({cancel() {}, subscribe: () => () => {}, done: (async () => {
    if (existsSync(at(destination))) throw new Error(`${destination} is there already`);
    mkdirSync(at(destination));
    const made = spawnSync('unzip', ['-q', at(source), '-d', at(destination)]);
    if (made.status) throw new Error(`unzip: ${made.stderr}`);
    writeFileSync(at(`${destination}/.ps5-react-receipt`), '{}');
  })()}),
};
const opened = [];
let press = true;   // whether the player presses Slow download on the page
globalThis.__linking = {openURL: url => { opened.push(url); return true; }};
const answers = new Map();
globalThis.__ghostvr = {start: text => {
  const id = answers.size + 1, given = Object.fromEntries(text.split('\n').filter(line => line.includes('=')).map(line => [line.slice(0, line.indexOf('=')), line.slice(line.indexOf('=') + 1)]));
  if (text.startsWith('GVT1\nnxm\n')) {
    // what gv-tool finds in the browser once the page's button is pressed (tests/engine/test_nexus_sso.sh has the real scan)
    answers.set(id, press ? `ok ${JSON.stringify({url: `${given.want}?key=pagekey&expires=${Math.floor(Date.now() / 1000) + 600}&user_id=1`})}` : 'fail nxm: no link');
    return id;
  }
  const real = text.replace(/^((?:path|from|to|file|list)=)(\/.*)$/gm, (_, key, path) => `${key}${at(path)}`);
  answers.set(id, spawnSync(join(root, 'engine/out/gv-tool'), {input: real, encoding: 'utf8'}).stdout);
  return id;
}, poll: id => JSON.stringify({done: true, lines: (answers.get(id) || '').split('\n').filter(Boolean)})};

const DATA = '/data/ghostvr', PREFIX = '/data/prospero-win/prefixes';
const put = (path, body = 'x') => { mkdirSync(dirname(at(path)), {recursive: true}); writeFileSync(at(path), body); };
const read = path => readFileSync(at(path), 'utf8');
const there = path => existsSync(at(path));
const ini = (title, dir, exe) => `[game]\nid = ${title}\nname = x\ndir = ${dir}\nexe = ${exe}\nargs = \nmethod = x\noverrides = openvr_api=n\nprofile = ${title.toLowerCase()}\n\n[env]\nA=1\n`;
globalThis.__tile = async (game, record) => {
  const title = record.tile || 'FAKE79050';
  put(`${DATA}/games/${title}/game.json`, JSON.stringify({...record, tile: title}));
  put(`${DATA}/games/${title}/entry.ini`, ini(title, record.dir, record.exe).replace('openvr_api=n', record.overrides || ''));
  return title;
};
globalThis.__untile = title => rmSync(at(`${DATA}/games/${title}`), {recursive: true, force: true});

/** Every file under a folder with what's in it, to tell that nothing changed. */
const tree = (path, skip = /^ghostvr\.json$/) => Object.fromEntries((function walk(inner) {
  return readdirSync(at(join(path, inner))).sort().flatMap(name => {
    const rel = join(inner, name);
    return statSync(at(join(path, rel))).isDirectory() ? [[`${rel}/`, ''], ...walk(rel)] : skip.test(rel) ? [] : [[rel, read(join(path, rel))]];
  });
}(''))); 
let tiles = 0;
/** A game of the catalogue on the pretend console. */
function game(key, dir, exe, files, {method = 'openvr', ours = [], started = true, source = 'folder'} = {}) {
  const title = `FAKE7900${++tiles}`;
  put(`${dir}/${exe}`, 'MZ');
  for (const [path, body] of Object.entries(files)) put(`${dir}/${path}`, body);
  const record = {key, name: key, exe, method, source, dir, tile: title, files: ours.map(path => ({path}))};
  put(`${DATA}/games/${title}/game.json`, JSON.stringify(record)); put(`${dir}/ghostvr.json`, JSON.stringify(record));
  put(`${DATA}/games/${title}/entry.ini`, ini(title, dir, exe));
  if (started) mkdirSync(at(`${PREFIX}/${title.toLowerCase()}/drive_c/users/prospero/AppData/Local`), {recursive: true});
  return {key, dir, title, user: `${PREFIX}/${title.toLowerCase()}/drive_c/users/prospero`};
}
const SUB = game('steam:264710', '/mnt/ext1/subnautica', 'Subnautica.exe', {'Subnautica_Data/sharedassets0.assets': 'the game’s', 'Subnautica_Data/Managed/a.dll': 'a', 'UnityPlayer.dll': 'u'}, {source: 'steam'});
const BLADE = game('steam:629730', '/mnt/ext1/blade', 'BladeAndSorcery.exe', {'BladeAndSorcery_Data/StreamingAssets/Mods/Official/manifest.json': '{}', 'GameAssembly.dll': 'x'});
const METRO = game('steam:2669410', '/mnt/ext1/metro', 'Metro/Binaries/Win64/Metro-Win64-Shipping.exe', {'Metro/Content/Paks/pakchunk0.pak': 'p', 'Engine/a.txt': 'a'}, {method: 'openxr'});
const BRANCH = 'GroundBranch/Binaries/Win64';
const GROUND = game('steam:16900', '/mnt/ext1/gb', `${BRANCH}/GroundBranch-Win64-Shipping.exe`, {'GroundBranch/Content/Paks/a.pak': 'p', [`${BRANCH}/uevr/UEVRBackend.dll`]: 'u', [`${BRANCH}/version.dll`]: 'v', [`${BRANCH}/uevr-profile/config.txt`]: 'VR_WorldScale=1.0\n', [`${BRANCH}/uevr-profile/user_script.txt`]: 'x\n'},
  {method: 'uevr', ours: [`${BRANCH}/uevr`, `${BRANCH}/version.dll`, `${BRANCH}/uevr-profile`]});
const LIVE = `${GROUND.user}/AppData/Roaming/UnrealVRMod/GroundBranch-Win64-Shipping`;
put(`${LIVE}/config.txt`, 'VR_WorldScale=0.9\n'); put(`${LIVE}/data/kept.json`, '{}');
const VILLAGE = game('steam:1196590', '/mnt/ext1/re8', 're8.exe', {'re_chunk_000.pak': 'p', 'dinput8.dll': 'REFramework', 're2_fw_config.txt': 'a=1\n', 'reframework/autorun/ps5vr_settings.lua': 'ours'}, {method: 'refw', ours: ['dinput8.dll', 'reframework/autorun/ps5vr_settings.lua']});
const SKYRIM = game('steam:611670', '/mnt/ext1/skyrimvr', 'SkyrimVR.exe', {'Data/Skyrim.esm': 's', 'Data/Meshes/x.nif': 'n', 'openvr_api.dll': 'ours'}, {ours: ['openvr_api.dll']});
put(`${SKYRIM.user}/AppData/Local/Skyrim VR/plugins.txt`, '# a list\r\n*Own.esp\r\n');
const LAB = game('steam:1592190', '/mnt/ext1/bonelab', 'BONELAB.exe', {'BONELAB_Data/a.dat': 'a', 'GameAssembly.dll': 'g'});
const DERAIL = game('steam:588030', '/mnt/ext1/derail', 'DerailValley.exe', {'DerailValley_Data/Managed/Assembly-CSharp.dll': 'x', 'DerailValley_Data/Managed/System.Xml.dll': 'own'});
const SKY = game('steam:275850', '/mnt/ext1/nms', 'Binaries/NMS.exe', {'GAMEDATA/PCBANKS/a.pak': 'p'});
walls.push('/mnt/ext1');

const load = rel => import(pathToFileURL(join(out, rel)).href);
const nx = await load('data/nexus.js');
const mods = await load('data/nexusmods.js');
const queue = await load('data/jobs.js');
const {gameByKey} = await load('catalog/index.js');
const {refreshInstalled, installInfo} = await load('data/console.js');
const feed = await load('data/modfeed.js');
refreshInstalled();
const g = one => gameByKey(one.key);
const line = domain => Object.values(mods.nexusGames()).find(one => one.there.domain === domain).there;
/** Queues an install and waits for its end: the job. */
async function put1(one, id, {file: name, choice} = {}) {
  const rule = mods.nexusGame(g(one));
  const found = await nx.getMod(rule, id);
  const job = queue.enqueue(g(one), 'nexusmod', {nexus: found, file: name ? found.files.find(item => item.name === name) : found.files[0], choice});
  return over(job);
}
async function over(job) {
  while (job.state === 'queued' || job.state === 'running') await new Promise(resolve => { setTimeout(resolve, 10); });
  return job;
}
const out1 = (one, id, file) => over(queue.enqueue(g(one), 'nexusmod-remove', {nexus: {id, gid: mods.nexusGame(g(one)).gid, name: 'x'}, file}));
const entry = one => read(`${DATA}/games/${one.title}/entry.ini`);
const before = new Map([SUB, BLADE, METRO, GROUND, VILLAGE, SKYRIM, LAB, DERAIL, SKY].map(one => [one, {tree: tree(one.dir), user: tree(one.user), ini: entry(one)}]));
const asItWas = (name, one) => { const was = before.get(one); expect(`${name}: the game's folder is as it was`, same(tree(one.dir), was.tree), {now: Object.keys(tree(one.dir)).filter(key => tree(one.dir)[key] !== was.tree[key]), was: Object.keys(was.tree).filter(key => tree(one.dir)[key] !== was.tree[key])});
  expect(`${name}: its Windows folders are as they were`, same(tree(one.user), was.user), Object.keys(tree(one.user)).filter(key => tree(one.user)[key] !== was.user[key])); expect(`${name}: its tile is as it was`, entry(one) === was.ini, entry(one)); };

// --- which games, and the lists -------------------------------------------------------------------
const all = mods.nexusGames();
expect('every game of the list is in the catalogue', all.length > 110 && all.every(({game: one, there: rule}) => one && rule.domain && rule.gid), all.length);
const page = await nx.listMods(line('subnautica'));
expect('a list leaves out adult mods and haptic vests', same(page.mods.map(one => one.id), [8, 7, 6, 3, 2, 1]), page.mods.map(one => one.name));
expect('a mod reads as plain words', page.mods.at(-1).summary === 'Better Scanner sums it up' && page.mods.at(-1).updated === '2026-02-03', page.mods.at(-1));
expect('a flat game lists its VR mods only', same((await nx.listMods(line('groundbranch'))).mods.map(one => one.id), [33, 31]));
expect('what says VR', ['VR Hands', 'VHVR', 'ServoVR Fix', 'UEVR profile', 'A Skyrim VR patch', 'VRIK Player Avatar'].every(nx.saysVr) && !['Less VRAM', 'OVRlay', 'SVRs', 'Overhaul', 'Servers'].some(nx.saysVr));
const one = await nx.getMod(line('subnautica'), 2);
expect('a mod’s page has its files and text', one.files.length === 2 && one.files[0].name === 'Louder Reefbacks' && one.files[1].kind === 2 && same(one.about[0], {text: 'About', head: true}) && one.about[1].text === 'Louder Reefbacks does things.', one);
expect('what a file would do is told before it’s downloaded', same(await mods.lookInside(g(SUB), page.mods.at(-1), (await nx.getMod(line('subnautica'), 1)).files[0]), {files: 2, loader: 'BepInEx'}));
expect('and what can’t go in', /Cheat Engine/.test((await mods.lookInside(g(SUB), {...one, id: 6, name: 'A trainer'}, (await nx.getMod(line('subnautica'), 6)).files[0])).refuse));
expect('or what there is to pick from', same((await mods.lookInside(g(METRO), {gid: 9261, id: 22, name: 'Two sizes'}, (await nx.getMod(line('metroawakening'), 22)).files[0])).choose, ['50 percent', '75 percent']));

// --- signing in -----------------------------------------------------------------------------------
let job = await put1(SUB, 1);
expect('without an account a download says to sign in', job.state === 'failed' && /Sign in to Nexus Mods/.test(job.error), job.error);
expect('and one can', nx.canSignIn() && nx.nexusState() === null);
// The player's own key, sent from their phone to the page this console shows (engine/gv_nexus.cpp, tests/engine/test_nexus_sso.sh)
const GOOD = `stub-key-${'k'.repeat(40)}`, phone = [], keySteps = [];
let phoneDone;
const sendKey = async (url, key) => (await fetch(url, {method: 'POST', body: new URLSearchParams({key})})).text();
const byPhone = await nx.signInWithKey({pollMs: 20, onStep: (step, url, trouble) => {
  keySteps.push([step, trouble || '']);
  if (step === 'page' && !trouble) phoneDone = (async () => {
    phone.push(await (await fetch(url)).text());
    phone.push(await sendKey(url, `stub-key-${'x'.repeat(40)}`));
    phone.push(await sendKey(url, ` ${GOOD.slice(0, 20)}\n${GOOD.slice(20)} `));
  })();
}});
await phoneDone;
expect('the player’s own key from their phone signs in, with no approval from Nexus needed', same(byPhone, {name: 'Tester', premium: false}), [byPhone, keySteps]);
expect('the phone gets the form, hears a wrong key didn’t work, then that it did', phone.length === 3 && /Personal API Key/.test(phone[0]) && /didn’t take that key/.test(phone[1]) && /Signed in/.test(phone[2]) && /as Tester/.test(phone[2]), phone.map(page => page.slice(-200)));
expect('the panel hears the same', same(keySteps.map(([step, trouble]) => [step, Boolean(trouble)]), [['page', false], ['check', false], ['page', true], ['check', false]]), keySteps);
expect('the key is kept like any other, and not in the log', JSON.parse(read(`${DATA}/nexus/session.json`)).key === GOOD && !read(`${DATA}/app.log`).includes(GOOD));
nx.signOutNexus();
put(`${DATA}/nexus/key.txt`, 'stub-key-wrong');
let fromFile = await nx.takeKeyFile().catch(error => error.message);
expect('a wrong key.txt says so and stays', /didn’t take the key in key\.txt/.test(fromFile) && there(`${DATA}/nexus/key.txt`) && nx.nexusState() === null, fromFile);
put(`${DATA}/nexus/key.txt`, `${GOOD}\n`);
fromFile = await nx.takeKeyFile();
expect('a good one signs in and goes', same(fromFile, {name: 'Tester', premium: false}) && !there(`${DATA}/nexus/key.txt`));
nx.signOutNexus();
const steps = [];
const signed = await nx.signInNexus({pollMs: 20, onStep: (step, url) => { steps.push(step); if (url) fetch(`http://127.0.0.1:${port}/authorise?id=${new URL(url).searchParams.get('id')}`); if (url) steps.push(url); }});
expect('the sign-in gives a page, then the account', same(signed, {name: 'Tester', premium: false}) && steps[0] === 'page' && /^https:\/\/www\.nexusmods\.com\/sso\?id=[\w-]+&application=ghost-vr-test$/.test(steps[1]) && steps[2] === 'check', steps);
const kept = read(`${DATA}/nexus/session.json`);
expect('only the key and the name are kept, for this app alone', !/example\.com|user_id/.test(kept) && (statSync(at(`${DATA}/nexus/session.json`)).mode & 0o777) === 0o600);
const KEY = JSON.parse(kept).key;
expect('the key never goes in a log or a report', !read(`${DATA}/app.log`).includes(KEY) && nx.withoutNexusKey(`x ${KEY} y`) === 'x (nexus key) y');

// --- a Unity game: a loader that comes and goes ---------------------------------------------------
job = await put1(SUB, 1);
expect('a free account’s download goes through the mod’s page', job.state === 'done' && same(opened, [`https://www.nexusmods.com/subnautica/mods/1?tab=files&file_id=${GAMES_THERE.subnautica.mods[0].files[0].fileId}&nmm=1`]), [job.error, opened]);
expect('the mod and its loader are in', read(`${SUB.dir}/BepInEx/plugins/Scan/Scan.dll`) === 'BepInEx scan 1' && read(`${SUB.dir}/winhttp.dll`) === 'proxy' && read(`${SUB.dir}/BepInEx/core/BepInEx.dll`) === 'core' && !there(`${SUB.dir}/readme.txt`) && !there(`${SUB.dir}/changelog.txt`), Object.keys(tree(SUB.dir)));
expect('the tile loads it', /^overrides = openvr_api=n;winhttp=n,b$/m.test(entry(SUB)), entry(SUB));
expect('so does the next tile made for it', JSON.parse(read(`${SUB.dir}/ghostvr.json`)).addon_overrides === 'winhttp=n,b');
expect('the download is gone and nothing is left over', !there(`${DATA}/nexus/files/1155-1-${GAMES_THERE.subnautica.mods[0].files[0].fileId}`) && !Object.keys(tree(SUB.dir)).some(path => /stage/.test(path)));
job = await put1(SUB, 2);
expect('a second one uses the same loader', job.state === 'done' && read(`${SUB.dir}/BepInEx/plugins/Loud/a.wav`) === 'w', job.error);
job = await put1(SUB, 2, {file: 'Extra sounds'});
expect('another file of a mod goes beside the first', job.state === 'done' && there(`${SUB.dir}/BepInEx/plugins/Loud/Loud.dll`) && there(`${SUB.dir}/BepInEx/plugins/Loud/extra.wav`), job.error);
job = await put1(SUB, 3);
expect('the last one in has a shared file', job.state === 'done' && read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'two', job.error);
expect('what’s in is listed, newest first', same(mods.nexusModsIn(g(SUB)).map(mod => [mod.id, mod.files.length, mod.files.every(file => file.whole)]), [[3, 1, true], [2, 2, true], [1, 1, true]]), mods.nexusModsIn(g(SUB)));
job = await out1(SUB, 1);
expect('the one under it leaves without a trace', job.state === 'done' && read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'two' && !there(`${SUB.dir}/BepInEx/plugins/Scan`), job.error);
await put1(SUB, 1);
expect('back on top, its own counts', read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'BepInEx' || read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'one');
await out1(SUB, 1);
expect('and the other’s comes back', read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'two');
job = await put1(SUB, 8);
expect('a file of the game’s own is kept beside the mod’s', job.state === 'done' && read(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`) === 'modded', job.error);

// Steam brings the game up to date with mods in it
mods.holdMods(SUB.dir, SUB.title);
expect('for an update the game’s own file is back in place', read(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`) === 'the game’s');
put(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`, 'the game’s, newer');
mods.releaseMods(SUB.dir, SUB.title);
expect('then the mod’s again', read(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`) === 'modded');
await out1(SUB, 8);
expect('and the newer one once it’s out', read(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`) === 'the game’s, newer');
put(`${SUB.dir}/Subnautica_Data/sharedassets0.assets`, 'the game’s');

// a newer version
const had = mods.nexusModIn(g(SUB), 1155, 3).files[0];
GAMES_THERE.subnautica.mods[2].files.unshift(file('Same Config v1.1', pack('cfg2.zip', {'BepInEx/config/shared.cfg': 'three', 'BepInEx/plugins/Same2.dll': 'BepInEx'}), {version: '1.1'}));
remake(); await nexus(); nx.forgetAnswers();
const files3 = await nx.getFiles(1155, 3);
expect('a newer version of a file is offered', mods.newerFile(had, files3)?.version === '1.1' && mods.newerFile({...had, id: files3[0].id, date: files3[0].date}, files3) === null, files3);
expect('a different file of the same mod isn’t', mods.newerFile({id: 1, name: 'Map pack 1', version: '1.0', date: 1}, [{id: 2, name: 'Map pack 2', version: '1.0', date: 2, kind: 0}, {id: 1, name: 'Map pack 1', version: '1.0', date: 1, kind: 0}]) === null);
await put1(SUB, 3, {file: 'Same Config v1.1'});
expect('it takes the old one’s place', read(`${SUB.dir}/BepInEx/config/shared.cfg`) === 'three' && !there(`${SUB.dir}/BepInEx/plugins/Same.dll`) && there(`${SUB.dir}/BepInEx/plugins/Same2.dll`) && mods.nexusModIn(g(SUB), 1155, 3).files.length === 1);

// what isn't for here
job = await put1(SUB, 7);
expect('a mod for a loader the game left behind is refused', job.state === 'failed' && /QModManager/.test(job.error), job.error);
expect('a refused one changes nothing', mods.nexusModsIn(g(SUB)).length === 2);
await out1(SUB, 2, {id: GAMES_THERE.subnautica.mods[1].files[1].fileId});
expect('one file of a mod can go alone', there(`${SUB.dir}/BepInEx/plugins/Loud/Loud.dll`) && !there(`${SUB.dir}/BepInEx/plugins/Loud/extra.wav`));
await out1(SUB, 2); 
expect('the loader stays for the mod that needs it', there(`${SUB.dir}/winhttp.dll`));
await out1(SUB, 3);
asItWas('a Unity game with all its mods out', SUB);

// a failure halfway
github = false;
job = await put1(SUB, 1);
expect('a loader that can’t be had fails the install', job.state === 'failed' && /GitHub/.test(job.error), job.error);
asItWas('after a failure', SUB);
github = true;
press = false;
job = await put1(SUB, 2);
expect('so does a page nobody pressed the button on', job.state === 'failed' && /Slow download/.test(job.error), job.error);
press = true;

// --- the other kinds of game ----------------------------------------------------------------------
job = await put1(BLADE, 11); const shields = await put1(BLADE, 12);
expect('Blade and Sorcery’s go in its Mods folder', job.state === 'done' && there(`${BLADE.dir}/BladeAndSorcery_Data/StreamingAssets/Mods/Sword/blade.bundle`) && there(`${BLADE.dir}/BladeAndSorcery_Data/StreamingAssets/Mods/Shields/manifest.json`), [job.error, shields.error]);
await out1(BLADE, 11); await out1(BLADE, 12); asItWas('Blade and Sorcery', BLADE);

job = await put1(METRO, 21);
expect('an Unreal game’s paks go in ~mods', job.state === 'done' && ['pak', 'ucas', 'utoc'].every(kind => there(`${METRO.dir}/Metro/Content/Paks/~mods/Cleaner_P.${kind}`)), job.error);
job = await put1(METRO, 22);
expect('several versions have to be picked from', job.state === 'failed' && /50 percent, 75 percent/.test(job.error), job.error);
job = await put1(METRO, 22, {choice: '75 percent'});
expect('the picked one goes in alone', job.state === 'done' && there(`${METRO.dir}/Metro/Content/Paks/~mods/Size75_P.pak`) && !there(`${METRO.dir}/Metro/Content/Paks/~mods/Size50_P.pak`), job.error);
job = await put1(METRO, 23);
expect('a script mod brings UE4SS', job.state === 'done' && there(`${METRO.dir}/Metro/Binaries/Win64/ue4ss/Mods/HandsMod/Scripts/main.lua`) && there(`${METRO.dir}/Metro/Binaries/Win64/ue4ss/Mods/HandsMod/enabled.txt`) && read(`${METRO.dir}/Metro/Binaries/Win64/dwmapi.dll`) === 'proxy' && /dwmapi=n,b/.test(entry(METRO)), [job.error, entry(METRO)]);
job = await put1(METRO, 24);
expect('an archive in an archive is opened', job.state === 'done' && mods.nexusModIn(g(METRO), 9261, 24).files[0].whole, job.error);
for (const id of [23, 21, 24, 22]) await out1(METRO, id);
asItWas('an Unreal game', METRO);

job = await put1(GROUND, 31);
const PROFILE = `${GROUND.dir}/${BRANCH}/uevr-profile`;
expect('a UEVR profile goes beside the game and where UEVR reads it', job.state === 'done' && [PROFILE, LIVE].every(dir => there(`${dir}/scripts/hands.lua`) && /VR_WorldScale=1\.1/.test(read(`${dir}/config.txt`)) && /VR_DPadShiftingMethod=4/.test(read(`${dir}/config.txt`))) && there(`${LIVE}/data/kept.json`), job.error);
// w20: a profile's frozen CVars keep their lines and get r.OneFrameThreadLag 0, which stops the world shaking with the head
expect('w20: a UEVR profile\'s cvars_data.txt gets r.OneFrameThreadLag 0', [PROFILE, LIVE].every(dir => read(`${dir}/cvars_data.txt`) === 'Engine_r.AllowOcclusionQueries=0\nEngine_r.OneFrameThreadLag=0\n'), [PROFILE, LIVE].map(dir => read(`${dir}/cvars_data.txt`)));
expect('and UEVR’s own files aren’t touched', read(`${GROUND.dir}/${BRANCH}/version.dll`) === 'v');
job = await put1(GROUND, 33);
expect('a script alone joins the profile', job.state === 'done' && there(`${LIVE}/scripts/sight.lua`) && there(`${LIVE}/scripts/hands.lua`), job.error);
await out1(GROUND, 31); await out1(GROUND, 33);
for (const dir of [PROFILE, LIVE]) for (const name of ['user_script.txt']) if (there(`${dir}/${name}`)) put(`${dir}/${name}`, 'x\n');   // Ghost VR's highest settings, written at any start
rmSync(at(`${LIVE}/user_script.txt`), {force: true});
asItWas('a UEVR game', GROUND);

job = await put1(VILLAGE, 41);
expect('an RE Engine mod’s files go to REFramework, which reads loose files from then on', job.state === 'done' && there(`${VILLAGE.dir}/natives/stm/hands.mesh`) && there(`${VILLAGE.dir}/reframework/autorun/hands.lua`) && read(`${VILLAGE.dir}/dinput8.dll`) === 'REFramework' && /\[settings\]\nre2_fw_config\.txt LooseFileLoader_Enabled=true/.test(entry(VILLAGE)), [job.error, entry(VILLAGE)]);
await out1(VILLAGE, 41);
expect('the setting goes with it', !/LooseFile/.test(entry(VILLAGE)));
expect('and the folder is as it was', same(tree(VILLAGE.dir), before.get(VILLAGE).tree));

const PLUGINS = `${SKYRIM.user}/AppData/Local/Skyrim VR/plugins.txt`;
job = await put1(SKYRIM, 51);
expect('a Skyrim VR installer’s recommended choice goes in', job.state === 'done' && read(`${SKYRIM.dir}/Data/Hands.esp`) === 'TES4' && read(`${SKYRIM.dir}/Data/Meshes/hands/a.nif`) === 'small', job.error);
job = await put1(SKYRIM, 53);
expect('its plugins are switched on, the player’s own lines kept', job.state === 'done' && read(PLUGINS) === '# a list\r\n*Own.esp\r\n*Hands.esp\r\n*Master.esm\r\n', [job.error, read(PLUGINS)]);
job = await put1(SKYRIM, 52);
expect('a light plugin needs the mod that reads them', job.state === 'failed' && /Skyrim VR ESL Support/.test(job.error), job.error);
await out1(SKYRIM, 51); await out1(SKYRIM, 53); asItWas('Skyrim VR', SKYRIM);

job = await put1(LAB, 61);
expect('BONELAB’s go in Windows’s own folder, on the other drive', job.state === 'done' && there(`${LAB.user}/AppData/LocalLow/Stress Level Zero/BONELAB/Mods/maker.Crowbar/pallet.json`), job.error);
await out1(LAB, 61);
rmSync(at(`${LAB.user}/AppData/LocalLow`), {recursive: true, force: true}); asItWas('BONELAB', LAB);

job = await put1(DERAIL, 71);
const UMM = `${DERAIL.dir}/DerailValley_Data/Managed/UnityModManager`;
expect('Unity Mod Manager is set up for the game as its own program would', job.state === 'done' && there(`${DERAIL.dir}/Mods/Whistle/Whistle.dll`) && read(`${UMM}/0Harmony.dll`) === 'Harmony/2.2/0Harmony.dll' && !there(`${UMM}/System.Xml.dll`) && read(`${DERAIL.dir}/winhttp.dll`) === 'winhttp_x64.dll'
  && /target_assembly = DerailValley_Data\\Managed\\UnityModManager\\UnityModManager\.dll/.test(read(`${DERAIL.dir}/doorstop_config.ini`)) && /Derail Valley/.test(read(`${UMM}/Config.xml`)) && !/Other/.test(read(`${UMM}/Config.xml`)) && /winhttp=n,b/.test(entry(DERAIL)), [job.error, Object.keys(tree(DERAIL.dir))]);
await out1(DERAIL, 71); asItWas('Derail Valley', DERAIL);
job = await put1(SKY, 81);
expect('an old No Man’s Sky mod is refused', job.state === 'failed' && /older No Man/.test(job.error), job.error);

// --- a VR mod that's on Nexus ----------------------------------------------------------------------
const lunacid = gameByKey('steam:1745510');
expect('a game whose VR mod is there is in the app', lunacid && feed.gameWantsNexus(lunacid));
const DIR = '/mnt/usb0/Lunacid';
put(`${DIR}/LUNACID.exe`, 'MZ'); put(`${DIR}/LUNACID_Data/globalgamemanagers`, 'g'); put(`${DIR}/LUNACID_Data/Managed/UnityEngine.dll`, 'u'); put(`${DIR}/UnityPlayer.dll`, 'p');
const was = tree(DIR);
job = await over(queue.enqueue(lunacid, 'folder', {path: DIR}));
refreshInstalled();
expect('adding the game puts its VR mod in from Nexus', job.state === 'done' && installInfo(lunacid)?.method === 'mod' && there(`${DIR}/BepInEx/plugins/LunacidVR/LunacidVR.dll`) && there(`${DIR}/BepInEx/core/BepInEx.dll`) && !there(`${DIR}/steam_api64.dll`), [job.error, Object.keys(tree(DIR))]);
expect('with its loader switched on', /winhttp=n,b/.test(installInfo(lunacid)?.overrides || ''), installInfo(lunacid));
const info = installInfo(lunacid);
job = await over(queue.enqueue(lunacid, 'remove', {path: info.path, tile: info.tile, source: info.source}));
expect('and Remove leaves the player’s folder as it was', job.state === 'done' && same(tree(DIR), was), [job.error, Object.keys(tree(DIR)).filter(key => !(key in was))]);

// a game's folder that stays, with mods in it
await put1(BLADE, 11);
const blade = installInfo(g(BLADE));
job = await over(queue.enqueue(g(BLADE), 'remove', {path: blade.path, tile: blade.tile, source: 'folder'}));
expect('Remove takes the Nexus mods out of a folder that stays', job.state === 'done' && !there(`${BLADE.dir}/BladeAndSorcery_Data/StreamingAssets/Mods/Sword`) && !there(`${BLADE.dir}/ghostvr-mods.json`), job.error);

// --- Premium, and an account that ends --------------------------------------------------------------
account.is_premium = true; remake(); await nexus(); opened.length = 0;
await nx.refreshNexus(Date.now() + 25 * 3600e3);
expect('becoming Premium is noticed', nx.nexusState()?.premium === true);
job = await put1(SUB, 1);
expect('Premium downloads without a page', job.state === 'done' && !opened.length, [job.error, opened]);
account.is_premium = false; remake(); await nexus();
job = await put1(SUB, 2);
expect('Premium that ended goes through the page again', job.state === 'done' && opened.length === 1, [job.error, opened]);
await out1(SUB, 1); await out1(SUB, 2); asItWas('after everything', SUB);
nx.signOutNexus();
expect('signing out leaves no key', nx.nexusState() === null && !there(`${DATA}/nexus/session.json`));
const log = read(`${DATA}/app.log`);
expect('the app’s log has no key, name or download address', !log.includes(KEY) && !/Tester|pagekey|\/cdn\//.test(log));
expect('every request to Nexus says which app asks', asked.filter(one => one.url.startsWith('http://127.0.0.1') && !one.url.endsWith('/nexus')).every(one => one.headers['Application-Name'] === 'Ghost VR' && one.headers['Application-Version']));

// --- AI upscaling (data/upscaling.js): its files in and out of a game, the shared ones, and the guard ---------------
const up = await load('data/upscaling.js');
const ups = await load('data/upscalerstate.js');
const OURS = 'amd_fidelityfx_upscaler_dx12.dll', SHARED = `${DATA}/upscale`;
releases['optiscaler/OptiScaler'] = ['v0.9.5', pack('Optiscaler_0.9.5-final.20261116.7z', {'OptiScaler.dll': 'opti', 'OptiScaler.ini': 'theirs', 'fakenvapi.dll': 'nvapi', 'fakenvapi.ini': 'n', [OURS]: 'amd fsr 3', 'amd_fidelityfx_dx12.dll': 'big', 'D3D12_Optiscaler/D3D12Core.dll': 'agility', 'Licenses/OptiScaler.txt': 'GPL', 'setup_windows.bat': 'x'})];
releases['daniel-h-0/bc250-fsr4-fork'] = ['v4.0.0-rc12', pack('bc250-fsr4-dll-4.0.0-rc12.zip', {[OURS]: 'fsr 4', 'notices/LICENSE.txt': 'MIT'})];
const ourKit = (mark, body) => { pack('upscale.zip', {[OURS]: body, 'qssr/gvr_qssr.dll': `${body}, qssr`, 'qssr/gvr_xess.dll': `${body}, dx11`}); put('/app0/data/kit/upscale.zip'); copyFileSync(join(shelf, 'upscale.zip'), at('/app0/data/kit/upscale.zip')); put('/app0/data/kit/upscale.txt', `${mark}\n`); };
ourKit('one', 'ours 1');
const PAL = 'Pal/Binaries/Win64';
const PALWORLD = game('steam:1623730', '/mnt/ext1/pal', `${PAL}/Palworld-Win64-Shipping.exe`, {'Pal/Content/Paks/a.pak': 'p', 'Engine/Plugins/Runtime/Nvidia/DLSS/Binaries/ThirdParty/Win64/nvngx_dlss.dll': 'd', [`${PAL}/uevr/UEVRBackend.dll`]: 'u', [`${PAL}/uevr-profile/user_script.txt`]: 'theirs 1\n'}, {method: 'uevr', ours: [`${PAL}/uevr`, `${PAL}/uevr-profile`]});
const SIM = game('steam:1250410', '/mnt/ext1/sim', 'FlightSimulator.exe', {'dxgi.dll': 'the player’s own', 'libxess.dll': 'x', 'amd_fidelityfx_upscaler_dx12.dll': 'the game’s'}, {method: 'openxr'});
const SABER = game('steam:620980', '/mnt/ext1/saber', 'Beat Saber.exe', {'Beat Saber_Data/a.dat': 'a'}, {method: 'openxr'});
const PAV = game('steam:555160', '/mnt/ext1/pavlov', 'Pavlov/Binaries/Win64/Pavlov-Win64-Shipping.exe', {'nvngx_dlss.dll': 'd'});
refreshInstalled();
for (const one of [PALWORLD, SIM, SABER, PAV]) before.set(one, {tree: tree(one.dir), user: tree(one.user), ini: entry(one)});
const at1 = one => installInfo(g(one));
const upIn = one => over(queue.enqueue(g(one), 'upscaler')), upOut = one => over(queue.enqueue(g(one), 'upscaler-remove'));
const script = () => read(`${PALWORLD.dir}/${PAL}/uevr-profile/user_script.txt`);

expect('nothing is known of a game before it’s looked at', ups.upscalingOf(PALWORLD.title).has === null);
expect('a game’s own upscalers are found in its folder', same((await up.knowUpscalers(at1(PALWORLD))).has, ['DLSS']) && same((await up.knowUpscalers(at1(SIM))).has, ['FSR', 'XeSS']) && same((await up.knowUpscalers(at1(SABER))).has, []));
put(`${SABER.dir}/nvngx_dlss.dll`, 'd');
expect('once is enough', same((await up.knowUpscalers(at1(SABER))).has, []));
up.forgetUpscalers(SABER.title);
expect('until the game’s files change', same((await up.knowUpscalers(at1(SABER))).has, ['DLSS']));
unlinkSync(at(`${SABER.dir}/nvngx_dlss.dll`)); up.forgetUpscalers(SABER.title);
job = await upIn(SABER);
expect('a game without one says so and gets nothing', job.state === 'failed' && /no DLSS, FSR or XeSS/.test(job.error) && !there(SHARED), job.error);
job = await upIn(PAV);
expect('nor does one with Easy Anti-Cheat', job.state === 'failed' && /anti-cheat/.test(job.error) && !there(SHARED), job.error);
github = false;
job = await upIn(PALWORLD);
expect('a download that fails leaves the game alone', job.state === 'failed' && !ups.upscalingOf(PALWORLD.title).on, job.error); asItWas('a failed download', PALWORLD);
github = true;
expect('the first one has something to download', !up.upscalersHere());
job = await upIn(PALWORLD);
expect('it goes in beside the game’s program', job.state === 'done' && read(`${PALWORLD.dir}/${PAL}/dxgi.dll`) === 'opti' && read(`${PALWORLD.dir}/${PAL}/fakenvapi.dll`) === 'nvapi', [job.error, Object.keys(tree(PALWORLD.dir))]);
expect('with our settings, not its own', read(`${PALWORLD.dir}/${PAL}/OptiScaler.ini`) === up.optiIni() && /^FfxDx12SRPath=Z:\\data\\ghostvr\\upscale\r$/m.test(up.optiIni()));
expect('and nothing of the package that isn’t needed', !Object.keys(tree(PALWORLD.dir)).some(path => /D3D12|setup_|Licenses|stage|amd_fid/.test(path)) && !there(`${SHARED}/.part`) && !there(`${SHARED}/.ours`));
expect('every upscaler is in the shared folder under its own name', read(`${SHARED}/${OURS}`) === 'ours 1' && read(`${SHARED}/fsr3/gvr_fsr3.dll`) === 'amd fsr 3' && read(`${SHARED}/fsr4/gvr_fsr4.dll`) === 'fsr 4' && there(`${SHARED}/licenses/OptiScaler.txt`) && there(`${SHARED}/licenses/fsr4-LICENSE.txt`), Object.keys(tree(SHARED)));
expect('the tile loads it', /^overrides = .*dxgi=n,b/m.test(entry(PALWORLD)), entry(PALWORLD));
expect('a UEVR game’s DLSS goes on by itself, two thirds of each side', /^r\.NGX\.DLSS\.Enable 1$/m.test(script()) && /^r\.ScreenPercentage 67$/m.test(script()) && !/ScreenPercentage 100/.test(script()) && /theirs 1/.test(script()), script());
expect('it isn’t among the Nexus mods', !mods.nexusModsIn(g(PALWORLD)).length);
const gets = asked.length;
job = await upIn(SIM);
expect('the next game downloads nothing', job.state === 'done' && asked.length === gets && up.upscalersHere(), [job.error, asked.slice(gets).map(one => one.url)]);
expect('and the player’s own file in its place is left alone', read(`${SIM.dir}/dxgi.dll`) === 'the player’s own' && read(`${SIM.dir}/winmm.dll`) === 'opti' && read(`${SIM.dir}/${OURS}`) === 'the game’s' && /winmm=n,b/.test(entry(SIM)), entry(SIM));
job = await upIn(SIM);
expect('twice is as good as once', job.state === 'done' && read(`${SIM.dir}/winmm.dll`) === 'opti' && !there(`${SIM.dir}/version.dll`), Object.keys(tree(SIM.dir)));

// the game gets an update with it in
mods.holdMods(SIM.dir, SIM.title);
mods.releaseMods(SIM.dir, SIM.title);
expect('an update of the game leaves it in', read(`${SIM.dir}/winmm.dll`) === 'opti' && read(`${SIM.dir}/dxgi.dll`) === 'the player’s own');

// the guard: the first run with it in
const both = [PALWORLD, SIM].map(one => ({game: g(one), title: one.title}));
const runs = {};
await up.refreshUpscaling(both, title => runs[title] || null);
expect('with no run yet it stays', ups.upscalingOf(PALWORLD.title).on && ups.upscalingOf(SIM.title).on);
runs[PALWORLD.title] = {mark: '100', end: 'clean'}; runs[SIM.title] = {mark: '200', end: 'unhandled'};
await up.refreshUpscaling(both, title => runs[title]);
expect('a run that went well settles it', ups.upscalingOf(PALWORLD.title).on && ups.upscalingOf(PALWORLD.title).trial === '');
expect('one that crashed takes it out and says so', !ups.upscalingOf(SIM.title).on && ups.upscalingOf(SIM.title).left && ups.upscalingWords(ups.upscalingOf(SIM.title)) === 'off after a crash'); asItWas('after a crash', SIM);
runs[PALWORLD.title] = {mark: '300', end: 'unhandled'};
await up.refreshUpscaling(both, title => runs[title]);
expect('a later crash of a settled game isn’t its fault', ups.upscalingOf(PALWORLD.title).on);
// before 1.5.6 no run had a mark ('none' on trial for good): it stays
ups.keepUpscaling(PALWORLD.title, {...ups.upscalingOf(PALWORLD.title), trial: 'none'});
await up.refreshUpscaling(both, title => runs[title]);
expect('one from before runs had marks stays', ups.upscalingOf(PALWORLD.title).on && ups.upscalingOf(PALWORLD.title).trial === '');

// what's shared comes up to date by itself
ourKit('two', 'ours 2');
await up.refreshUpscaling(both, () => null);
expect('an app update brings our DLLs', read(`${SHARED}/${OURS}`) === 'ours 2' && read(`${SHARED}/qssr/gvr_qssr.dll`) === 'ours 2, qssr' && read(`${SHARED}/qssr/gvr_xess.dll`) === 'ours 2, dx11');
expect('no DLSS files: none shared', !up.hasDlssFiles() && !there(`${SHARED}/dlss`));
put(`${up.DLSS_FOLDER}/HelixSR/amd_fidelityfx_dx12.dll`, 'helix'); put(`${up.DLSS_FOLDER}/HelixSR/nvngx_dlss.bin`, 'theirs');
await up.refreshUpscaling(both, () => null);
expect('the player’s DLSS files are taken as they are', up.hasDlssFiles() && read(`${SHARED}/dlss/gvr_dlss.dll`) === 'helix' && read(`${SHARED}/dlss/nvngx_dlss.bin`) === 'theirs' && read(`${up.DLSS_FOLDER}/HelixSR/amd_fidelityfx_dx12.dll`) === 'helix');
rmSync(at(up.DLSS_FOLDER), {recursive: true});
await up.refreshUpscaling(both, () => null);
expect('and go when the player takes them away', !there(`${SHARED}/dlss`));
const library = `${SHARED}/qssr/${up.QSSR_LIBRARY}`;
expect('no QSSR library: none shared, our half of it stays', !up.hasQssrFile() && !there(library) && there(`${SHARED}/qssr/gvr_qssr.dll`));
put(`${up.QSSR_FOLDER}/from a game/libscepsmlmfsr2b.PRX`, 'sony'); put(`${up.QSSR_FOLDER}/from a game/eboot.bin`, 'not this');
await up.refreshUpscaling(both, () => null);
expect('the player’s QSSR library goes beside it, however its name is written', up.hasQssrFile() && read(library) === 'sony' && !there(`${SHARED}/qssr/eboot.bin`) && read(`${up.QSSR_FOLDER}/from a game/libscepsmlmfsr2b.PRX`) === 'sony');
// DirectX 11: OptiScaler takes ours for Intel's while there is a library and the player has picked QSSR
const vrset = await load('data/vrset.js'), palAt = vrset.vrPlace(g(PALWORLD), at1(PALWORLD));
const optiOf = one => read(`${one.dir}/${PAL}/OptiScaler.ini`), picks = upscaler => vrset.setVrValues(palAt, {...vrset.vrValues(palAt), upscaler});
expect('a library alone changes no game: its settings are what 1.5.6 wrote', optiOf(PALWORLD) === up.optiIni() && !/xess/i.test(optiOf(PALWORLD)) && !up.settleOpti(g(PALWORLD)), optiOf(PALWORLD));
picks(5);
expect('DirectX 11 games have QSSR when the player picks it', up.settleOpti(g(PALWORLD)) && optiOf(PALWORLD) === up.optiIni(true) && /^Dx11Upscaler=xess\r$/m.test(optiOf(PALWORLD)) && /^XeSSDx11Path=Z:\\data\\ghostvr\\upscale\\qssr\\gvr_xess\.dll\r$/m.test(optiOf(PALWORLD)) && /^Dx12Upscaler=fsr31\r$/m.test(optiOf(PALWORLD)), optiOf(PALWORLD));
picks(2);
expect('not when the player picks FSR', up.settleOpti(g(PALWORLD)) && optiOf(PALWORLD) === up.optiIni() && !up.settleOpti(g(PALWORLD)));
picks(5);
expect('again when they pick QSSR', up.settleOpti(g(PALWORLD)) && optiOf(PALWORLD) === up.optiIni(true));
picks(0);
put(`${PALWORLD.dir}/${PAL}/OptiScaler.ini`, '; the player’s own\n');
expect('and the player’s own settings file is theirs', !up.settleOpti(g(PALWORLD)) && optiOf(PALWORLD) === '; the player’s own\n');
picks(5);
put(`${PALWORLD.dir}/${PAL}/OptiScaler.ini`, up.optiIni(true));
ourKit('three', 'ours 3');
await up.refreshUpscaling(both, () => null);
expect('and stays through an app update', read(library) === 'sony' && optiOf(PALWORLD) === up.optiIni(true) && read(`${SHARED}/qssr/gvr_qssr.dll`) === 'ours 3, qssr');
rmSync(at(up.QSSR_FOLDER), {recursive: true});
await up.refreshUpscaling(both, () => null);
expect('gone with the player’s file', !there(library) && there(`${SHARED}/qssr/gvr_qssr.dll`) && optiOf(PALWORLD) === up.optiIni());
put(`/data/VI-QSSR/${up.QSSR_LIBRARY}`, 'the GTA VI mod’s');
await up.refreshUpscaling(both, () => null);
expect('one that a QSSR mod for GTA VI has does too', up.hasQssrFile() && read(library) === 'the GTA VI mod’s');
renameSync(at(SHARED), at(`${SHARED}-away`));
await up.refreshUpscaling([], () => null);
expect('and with no upscaler installed, for the games PS5XR gives it to', read(library) === 'the GTA VI mod’s' && !there(`${SHARED}/${OURS}`) && !there(`${SHARED}/qssr/gvr_qssr.dll`));
rmSync(at('/data/VI-QSSR'), {recursive: true});
await up.refreshUpscaling([], () => null);
expect('until it goes', !there(library));
rmSync(at(SHARED), {recursive: true}); renameSync(at(`${SHARED}-away`), at(SHARED));
await up.refreshUpscaling(both, () => null);

job = await upOut(PALWORLD);
expect('out again', job.state === 'done' && !ups.upscalingOf(PALWORLD.title).on && /ScreenPercentage 100/.test(script()) && !/NGX/.test(script()), [job.error, script()]);
put(`${PALWORLD.dir}/${PAL}/uevr-profile/user_script.txt`, 'theirs 1\n'); asItWas('AI upscaling out', PALWORLD);

console.log(failed ? `${failed} failed, ${passed} passed` : `ok  nexus mods: ${passed} passed`);
process.exit(failed ? 1 : 0);
