// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A report of a game that didn't work, sent with the logs of the run that went wrong. Ghost VR collects
// them itself, so a report is never only "it doesn't work"; theghostonline.dev refuses one without them
// (tools/compat_server.py) and lists it publicly with them at /gvr.
//   PC game   the tile's newest run from prospero-win's session logs, its entry.ini and ps5xr.ini, the
//             logs its VR method writes (UEVR and its loader, REFramework, OpenComposite, BepInEx), the
//             game's own (Unity's Player.log, Unreal's Saved/Logs), the files in its folder, its install
//             record and the app's own log
//   PS4 game  TGOVR's agent.log from this game's last launch, with TGOVR's firmware and build lines, and
//             eboot.txt: which eboot.bin the game ran (TGOVR keeps a copy). The server asks for the file
//             itself when it has no copy with that SHA-256, and it goes in the background after the report
//             (owner only, like the logs): a crash or a stall is then read in the game's own code
//   both      context.txt: app, fixes, firmware, console model, game and runtime; kernel.txt, the
//             kernel's own account of the game's newest crash (what killed it, registers, libraries)
// Together they're what fixing a game has needed so far, so a report rarely needs a question back.
import {DeviceInfo, FileSystem, Http} from '@ps5-react/core';
import {consoleId} from './works.js';
import {VERSION as APP_VERSION} from '../version.js';
import {fixesVersion} from './fixes.js';
import {ON_CONSOLE, installInfo} from './console.js';
import {tool} from './engine.js';
import {DATA_DIR, note, rotateAppLog} from './state.js';
import {tgovrLine} from './tgovr.js';
import {devicesIn} from './unityvr.js';

// The desktop preview can send to a local server with a file holding its address (as data/showcase.js).
const SERVER = ON_CONSOLE ? 'https://theghostonline.dev/gvr/v1'
  : ((() => { try { return FileSystem.readFile(`${DATA_DIR}/dev-showcase-server`); } catch { return null; } })()
    || 'https://theghostonline.dev/gvr/v1').trim();
export const REPORTS_PAGE = 'theghostonline.dev/gvr';
const SESSION_LOGS = '/data/prospero-win/logs';
const PREFIXES = '/data/prospero-win/prefixes';
// The desktop preview has no /data: a stand-in TGOVR log beside its own data (as data/showcase.js's dev-av).
const DEV_AGENT_LOG = `${DATA_DIR}/dev-tgovr/agent.log`;
const agentLog = () => (!ON_CONSOLE && FileSystem.exists?.(DEV_AGENT_LOG) ? DEV_AGENT_LOG : '/data/tgovr/agent.log');
const EBOOTS = '/data/tgovr/eboot';   // TGOVR's copies, <TITLEID>.bin + .txt (ps4/payload/eboot_keep.c)
const CRASHES = '/data/ghostvr/crashes';
const CRASH_AGE = 7 * 24 * 3600;
const engine = globalThis.__ghostvr?.tail ? globalThis.__ghostvr : null;

export const PROBLEMS = [
  {key: 'start', label: 'Doesn’t start, or goes back to Home'},
  {key: 'black', label: 'Nothing in the headset'},
  {key: 'picture', label: 'Wrong picture in the headset'},
  {key: 'controls', label: 'Controllers don’t work'},
  {key: 'crash', label: 'Crashes or freezes while playing'},
  {key: 'tweak', label: 'Plays, but needs a tweak'},
];
// A game that never got as far as a run: its install stopped. Sent with the app's log, which has the error.
export const INSTALL_PROBLEM = {key: 'install', label: 'The install stopped'};

const tail = (path, bytes = 1024 * 1024) => {
  if (engine) return engine.tail(path, bytes);
  try { return FileSystem.readFile(path).slice(-bytes); } catch { return null; }
};
const list = path => { try { return FileSystem.readDir(path) || []; } catch { return []; } };
const at = line => Number(/ t=([\d.]+)/.exec(line)?.[1] || 0);
// A run's clock only moves forward, a little at a time (stats every 10 s); an older run's leftover lines
// go back in time, or jump ahead when they come from before the console last started.
const sameRun = (before, after) => !at(after) || !at(before) || (at(after) >= at(before) - 1 && at(after) - at(before) < 900);

/** The game a tile starts now, from its entry.ini: a tile id is reused when a game is removed and
 * another installed (report 107: Synth Riders on FAKE79000 sent Beat Saber's run from before). */
const entryGame = text => text ? {dir: iniValue(text, 'dir'), exe: iniValue(text, 'exe')} : null;
const runGame = line => {
  const m = / dir=(.*?) exe=(.*?)(?: launcher=|$)/.exec(line);
  return m && {dir: m[1].trim(), exe: m[2].trim()};
};

/** The ring's slots, newest first: next.txt names the slot the next run takes. Uptime (t=) can't order
 * them, it starts again at every boot. Without next.txt, every slot, newest by t=. */
function slotsNewestFirst() {
  const next = Number.parseInt(tail(`${SESSION_LOGS}/next.txt`, 64), 10);
  if (!Number.isInteger(next) || next < 0 || next > 7) return null;
  return Array.from({length: 8}, (_, k) => (next + 7 - k) % 8);
}

/* The title writes a run in chunks of 1 MB: session-N.log is the one it's on, session-N.previous.log the one before, and
 * what came before that is gone (pw_diagnostics.c). Each chunk starts with "PW_REPORT/1 ... profile=fake79004 ... pid=",
 * the line naming the tile's entry.ini is only in the first. So a run over 1 MB (hours of play, Wine's exception trace)
 * looked like nobody's: the report said "No log to send yet" (xmeus 12-08), or an older run went (Boxing Underdog 680
 * sent a crash from four runs before; The Thrill of the Fight 2 616 and 614 the run before). */
const RUN_READS = [1024 * 1024, 4 * 1024 * 1024];
const chunkOf = text => /^PW_REPORT\/1 .*\bprofile=(\S+).*?\bpid=(\d+) time=(\d+)/.exec(text || '');

/** One slot's lines and the index of the line where the tile's run starts in them (-1: none); `size` = what was read. */
function slotRun(slot, tile, game) {
  const path = `${SESSION_LOGS}/session-${slot}`;
  const entryIn = lines => lines.findIndex(line => {
    if (!line.includes(`/games/${tile}/entry.ini`)) return false;
    const ran = game && runGame(line);
    return !ran || (ran.dir === game.dir && ran.exe === game.exe);
  });
  let size = 0;
  for (const bytes of RUN_READS) {
    const text = tail(`${path}.log`, bytes);
    if (!text) return {entry: -1, size};
    const lines = text.split('\n');
    size = utf8Length(text);
    const entry = entryIn(lines);
    if (entry >= 0) return {lines, entry, size};
    if (size >= bytes * 0.99 && !chunkOf(text)) continue;
    const chunk = chunkOf(text);
    if (chunk?.[1].toLowerCase() !== tile.toLowerCase()) return {entry: -1, size};
    const before = tail(`${path}.previous.log`, RUN_READS[1]) || '';
    const its = chunkOf(before);
    if (!its || its[2] !== chunk[2] || its[3] !== chunk[3]) return {entry: -1, size}; // a first chunk, of another game's run
    size += utf8Length(before);
    const all = [...before.replace(/\n$/, '').split('\n'), ...lines.slice(1)];
    const start = entryIn(all);
    // its start is gone, or names another game that had this tile
    if (start < 0 && before.includes(`/games/${tile}/entry.ini`)) return {entry: -1, size};
    return {lines: all, entry: Math.max(start, 0), size};
  }
  return {entry: -1, size, cut: true};
}

/** The tile's newest run of the game it starts now, from the session-log ring (newest slot first). `seen`, when
 * given, gets what each slot held, for app.log when no run is found. */
function sessionRun(tile, entryText = tail(`/data/ghostvr/games/${tile}/entry.ini`, 64 * 1024), seen = null) {
  const game = entryGame(entryText);
  const order = slotsNewestFirst();
  let best = null;
  for (const n of order || [0, 1, 2, 3, 4, 5, 6, 7]) {
    const {lines, entry, size, cut} = slotRun(n, tile, game);
    seen?.push(`${n}: ${size ? `${Math.round(size / 1024)} KB${cut ? ' (more than read, no start found)' : ''}` : 'none'}`);
    if (entry < 0) continue;
    const time = at(lines[entry]) || at(lines.slice(entry).find(at) || '');
    if (best && time <= best.time) continue;
    let start = entry;
    while (start > 0 && sameRun(lines[start - 1], lines[start])) start--;
    let end = entry + 1;
    while (end < lines.length && sameRun(lines[end - 1], lines[end])) end++;
    best = {time, text: lines.slice(start, end).join('\n')};
    if (order) break;   // the newest slot with a run of this game
  }
  return best?.text || null;
}

/* What a run says of itself in a few lines: the VR settings it had, made pictures, the frame rate, how it ended. */
const RUN_SAYS = [/\[ps5xr\] settings:/, /\[ps5xr\] (?:made pictures|turbo off)/, /\[ps5xr\] performance: \d/,
  /\[ps5xr\] pace: (?:locked|unlocked|each frame|\d+% of frames)/, /\[ps5xr\] session: running/,
  / (?:tile exit reason|vr shutdown why)=/, /wine: Unhandled/,
  // a fault the game's own handler caught (G-Rebels 712): what and where, and the console's view; not the code line
  /\[wineopenxr\] fault \d+(?: \(thread |: the console)/, /\[wineopenxr\] faults: \d+ in the run/,
  // the GPU stopped (Stray 759: the run before the one sent ended on the same GPU timeout, and its lines here were only
  // its frame rates): radv's summary, not its words; with RADV_PS5_TRACE (tiles.js refreshGpuTrace) the draw that
  // didn't finish, its programs and tables, and what isn't mapped
  /radv\/ps5: GPU stall: (?:sync wait|AGC has not|breadcrumb|[A-Z]{2} (?:program|tables) |submission \d+ (?:words \d+-\d+ did not|stopped before|draw \d+ at word|[A-Z]{2} program))/,
  /radv\/ps5: GPU stall: .*NOT MAPPED/,
  // pictures Hmd2 refused as their frame was given up, and how the game's picture is turned (Into the Radius 2 765, upside down)
  /\[ps5xr\] (?:psvr2: \d+ of the game's \d+ pictures|compositor: the game's picture:)/,
  // where a frame's time goes, once a minute (Crisis Zone VR 764, "playable with dips": its earlier runs, with other
  // settings, had only their frame rates here)
  /\[(?:ps5xr|wineopenxr)\] frame cost:/];
const RUN_LINES = 60;
/* A game that can't hold a rate says so all the time: Turok 2 761's run before the last had "(242 lines left out)", its pace
 * going back and forth, and only two of its frame rates were left. So these go first, down to PACE_LINES at each end. */
const PACE_SAYS = /\[ps5xr\] pace: /, PACE_LINES = 5;

/** The sizes a run drew at, each once and in order: the game's window (DXVK's swapchain), the full screen it asked for and
 * each eye. A mod can draw the eyes as big as the window: Turok 2 761 "have to change an option to fullscreen to see it
 * properly" had 1920x1080 an eye once that was done, and nothing said what the window was before. null without a window. */
function pictureSizes(run) {
  const window = [], full = [], eye = [];
  const add = (sizes, size) => { if (size && !sizes.includes(size)) sizes.push(size); };
  for (const line of run) {
    add(window, / WINE info: +Buffer size: +(\d+x\d+)/.exec(line)?.[1]);
    add(full, / WINE info: +Setting display mode: (\S+)/.exec(line)?.[1]);
    add(eye, /\[ps5xr\] compositor: eye image (-?\d+x-?\d+) of /.exec(line)?.[1]);
  }
  if (!window.length) return null;
  const said = sizes => `${sizes.slice(0, 8).join(', then ')}${sizes.length > 8 ? `, and ${sizes.length - 8} more` : ''}`;
  return `picture sizes: the game's window ${said(window)}; ${full.length ? `full screen ${said(full)}` : 'no full screen asked for'}; ${eye.length ? `each eye ${said(eye)}` : 'no eyes drawn'}`;
}

/** The tile's earlier runs of the game it starts now, still in the session-log ring: newest first, `most` of them, each a
 * few lines (RUN_SAYS) under when it started. The report sends the newest run whole; Ace Combat 7 720 ("bad performance
 * when activate FG2x") was sent after a run with frame generation off ("settings: sharpen 0.25 headrumble 1 triggers 2
 * force 1"), so the run it was about wasn't in it. null when there is none, or the ring's order isn't known. */
function earlierRuns(tile, entryText, most = 3) {
  const order = slotsNewestFirst();
  if (!order) return null;
  const game = entryGame(entryText);
  const runs = [];
  for (const n of order) {
    if (runs.length > most) break;
    const {lines, entry} = slotRun(n, tile, game);
    if (entry < 0) continue;
    let start = entry, end = entry + 1;
    while (start > 0 && sameRun(lines[start - 1], lines[start])) start--;
    while (end < lines.length && sameRun(lines[end - 1], lines[end])) end++;
    runs.push(lines.slice(start, end));
  }
  const out = [];
  for (const run of runs.slice(1)) {
    const head = chunkOf(run.find(line => line.startsWith('PW_REPORT/')) || '');
    const when = head ? new Date(Number(head[3]) * 1000).toISOString().replace(/\.\d+Z$/, 'Z') : 'at an unknown time';
    let said = run.filter(line => RUN_SAYS.some(re => re.test(line))).map(line => line.replace(/^REC seq=\d+ /, ''));
    const pace = said.length > RUN_LINES ? said.filter(line => PACE_SAYS.test(line)) : [];
    if (pace.length > 2 * PACE_LINES) {
      const out = new Set(pace.slice(PACE_LINES, -PACE_LINES)), first = said.indexOf(pace[PACE_LINES]);
      said = said.flatMap((line, i) => i === first ? [`(${out.size} pace lines left out)`] : out.has(line) ? [] : [line]);
    }
    if (said.length > RUN_LINES) said = [...said.slice(0, 10), `(${said.length - RUN_LINES} lines left out)`, ...said.slice(-(RUN_LINES - 10))];
    const ended = explainRun(run.join('\n'));
    const sizes = pictureSizes(run);
    out.push(`== run ${head ? `pid ${head[2]} ` : ''}started ${when}`, ...(sizes ? [sizes] : []), ...(said.length ? said : ['(no VR runtime lines)']),
      ...(ended ? [`ended: ${ended.text}`] : []), '');
  }
  return out.length ? out.join('\n') : null;
}

/** How a tile's newest run ended: 'unhandled' when Wine ended it on an exception nothing caught ("Unhandled page
 * fault ... no debugger, ending the process": DOOM VFR 408 and 11 more reports, with no trail but the address),
 * 'clean' when it ended any other way, null when there is no finished run. tiles.js refreshWinedebug turns Wine's
 * exception trace on for the next launch after an unhandled one. */
export const lastRunEnd = tile => endOf(sessionRun(tile));

/* What tells a run from another: its pid and start, from the header each of its chunks begins with. The header has no
 * clock of its own (t=), and the mark was the clock of the run's first line: '' for a run read from its header on, so
 * what waits for another run never saw one. Medal of Honor: Above and Beyond 813 ran the memory out three times and kept
 * Unreal's full texture pool (data/graphics.js). The last header: an older run's leftover lines may stand before it. */
const markOf = text => {
  const head = [...text.matchAll(/^PW_REPORT\/1 .*?\bpid=(\d+) time=(\d+)/gm)].pop();
  return head ? `${head[2]}-${head[1]}` : String(at(text.split('\n').find(at) || '') || '');
};
/** The newest run's text, how it ended (as lastRunEnd) and a mark that tells it from another run, or null. */
export function lastRunFacts(tile) {
  const text = sessionRun(tile);
  return text ? {text, end: endOf(text), mark: markOf(text)} : null;
}

function endOf(run) {
  if (!run) return null;
  if (/Unhandled .* no debugger, ending the process/.test(run)) return 'unhandled';
  // Wine ended before the game ever loaded VR, with no message box: UnLoop 457 (Unreal 5) left only its D3D12
  // start-up and "vr shutdown why=wine-exit loaded=0"; an Unreal crash starts its crash reporter as a second
  // process, which Wine here can't, so nothing else says why
  if (/vr shutdown why=wine-exit loaded=0/.test(run) && !/msgbox:MSGBOX_OnInit/.test(run)) return 'early';
  return / (?:tile exit reason|vr shutdown why)=/.test(run) ? 'clean' : null;
}

/** A box's text that asks for Valve's Steam client, as pw_message_box_steam in pc/vrtitle 0013 tells it. */
const STEAM_CLIENT_BOX = /steamclient|steam isn|steam is not running|steam (?:must|needs to) be running|steam to be running|steam is required|steam client|(?:start|launch|run) steam/i;

/** PS5XR's own verdict on the console's memory (xr_instance.c), from its largest free block. */
export const RAN_OUT = /\[ps5xr\] render: .* ran the console's direct memory out at /;

/** What ended a PC game's run, in a line a player can read: the tile only says "CE-108255-1" (its
 * shell exits after Wine has), and the cause is the last thing Wine said (reports 100-102). A fault
 * address is named as module+offset from the run's own loaddll lines. null for a normal quit. */
export function explainRun(text, info = null) {
  if (!text) return null;
  const lines = text.split('\n');
  const exit = lines.map(line => / (?:tile exit reason|vr shutdown why)=(\S+)/.exec(line)?.[1]).filter(Boolean).pop();
  if (!exit) return null;
  const modules = [];
  for (const line of lines) {
    const m = /Loaded L"(.+?)" at ([0-9A-Fa-f]+): (native|builtin)/.exec(line);
    if (m) modules.push({name: m[1].split('\\').pop(), base: BigInt(`0x${m[2]}`)});
  }
  const where = hex => {
    const at = BigInt(`0x${hex}`);
    let best = null;
    for (const mod of modules) if (mod.base <= at && (!best || mod.base > best.base)) best = mod;
    return best && at - best.base < 0x10000000n ? `${best.name}+0x${(at - best.base).toString(16)}` : `0x${hex.replace(/^0+/, '')}`;
  };
  const wine = lines.filter(line => / WINE /.test(line)).map(line => line.replace(/^.* WINE (?:[0-9a-f]{4}:)?/, '').trim());
  const fault = wine.filter(line => /^wine: Unhandled/.test(line)).pop();
  const memory = wine.some(line => /DxvkMemoryAllocator: Memory allocation failed/.test(line));
  if (fault) {
    const m = /Unhandled (.+?) (?:on (?:read|write|execute) access to [0-9A-Fa-f]+ )?at address ([0-9A-Fa-f]+)/.exec(fault);
    const stop = m ? `${m[1]} in ${where(m[2])}` : fault.replace(/^wine: /, '');
    return {exit, text: memory ? `It ran out of graphics memory, then stopped (${stop}): lower its texture or quality settings`
      : `Wine stopped the game: ${stop}`};
  }
  // Out of file descriptors: Wine says so, or a library load fails with c000011f (STATUS_TOO_MANY_OPENED_FILES),
  // which then reads as a missing DLL (Blade and Sorcery, reports 47, 59, 99; TMNT 67)
  // Not a smaller limit than Windows': a title keeps 4000+ descriptors (Earth ran at 1552); what the console
  // refuses is a new open file, and how many it allows is what the shell's start line now measures.
  if (wine.some(line => /Too many open files|failed \(error c000011f\)/.test(line))) {
    const limit = lines.map(line => /open files=(\d+) \(open stopped: errno (\d+)\)/.exec(line)).filter(Boolean).pop();
    return {exit, text: `The console refused to open another file for it${limit
      ? ` (it allows ${limit[1]} open files at once${limit[2] === '23' ? ' across the console' : ''})` : ''}`};
  }
  // A function Wine only has a stub of ends the program at the call, which is the cause whatever else is missing:
  // Fallout 4 VR 587 at New Game, reported as "It needs winegstreamer.dll" from 198 lines about its voices before it
  const stub = wine.map(line => /^wine: Call from \S+ to unimplemented function (\S+?), aborting/.exec(line)?.[1]).filter(Boolean).pop();
  if (stub) return {exit, text: `It used a part of Windows that Wine doesn’t have yet (${stub.length > 60 ? `${stub.slice(0, 60)}…` : stub})`};
  const missing = wine.map(line => /import_dll Library (\S+) .*not found/.exec(line)?.[1]).filter(Boolean).pop();
  if (missing) return {exit, text: `It needs ${missing}, which isn’t beside the program`};
  if (wine.some(line => /Wine Mono is not installed/.test(line))) return {exit, text: 'The program is a .NET one (Wine has no .NET): pick the game’s own .exe'};
  if (memory) return {exit, text: 'It ran out of graphics memory: lower its texture or quality settings'};
  // PS5XR saw the console's memory run out, with nothing of it from DXVK: Medal of Honor: Above and Beyond 813 stopped at
  // a box ("Cannot create DX texture swap chain: err -2") with 60 MB left, and its page gave no reason
  if (lines.some(line => RAN_OUT.test(line))) return {exit, text: 'It used up the console’s memory: lower its texture or quality settings'};
  // The driver crashed while it made a pipeline, most often on an entry of its shader cache a closed game left half
  // written (Resident Evil 3 648); the tile removes the cache at its next start (pc/vrtitle 0015)
  if (wine.some(line => /^err:vulkan:vkCreate\w*Pipelines Exception 0x/.test(line)))
    return {exit, text: 'The graphics driver crashed on its saved shaders. They’re made new the next time you start it'};
  // A message box asking for Valve's Steam client while the emulator stood in for Steam (the run's "tile steam: state="
  // line; Steam online logs "tile steam: online"): nothing in the run can answer it, and the game ended after.
  // Hogwarts Legacy 756 "Unable to load library steamclient64.dll" (its own load by name; a Valve steam_api has loaded
  // the client from Steam's folder by then), Subnautica 2 751 "Steam isn't running..." (a Steam loader beside the
  // program). The shell's notification says the same (pc/vrtitle 0013 pw_message_box_steam, 0023).
  const emulated = lines.some(line => / PW_WINE64 tile steam: state=/.test(line));
  const asked = emulated && wine.map(line => /^trace:msgbox:MSGBOX_OnInit L"(.*)"$/.exec(line)?.[1]).filter(Boolean)
    .map(text => text.replace(/\\[nrt]/g, ' ').replace(/\\(["\\])/g, '$1').replace(/\s+/g, ' ').trim()).find(text => STEAM_CLIENT_BOX.test(text));
  if (asked) return {exit, text: `It stopped at a message asking for Valve’s Steam client (“${asked.length > 80 ? `${asked.slice(0, 80)}…` : asked}”), `
    + 'which Ghost VR’s Steam emulator doesn’t run: use Steam online (see the manual)'};
  const times = lines.map(line => Number(/ t=([\d.]+)/.exec(line)?.[1] || 0)).filter(Boolean);
  const secs = times.length ? times[times.length - 1] - times[0] : 0;
  if (exit === 'wine-exit' && secs > 0 && secs < 15 && info?.steamstub)
    return {exit, text: `It closed by itself ${secs.toFixed(1)} s in: its program is wrapped in Steam's DRM, which needs the Steam client running`};
  if (exit === 'wine-exit' && secs > 0 && secs < 15) return {exit, text: `It closed by itself ${secs.toFixed(1)} s in, with no error from Wine`};
  if (exit === 'fault') return {exit, text: 'The tile stopped on a fault'};
  return null;
}

/** Why a Quest game closed itself, from Venture's log of its newest run, or null: Wine sees such a game end like any
 * other, so nothing said why. The same cases Venture's own launcher (library.cpp) tells from a log:
 *  - Meta answered its ownership check with "not owned" (-20002) and it closed within a minute (The Thrill of the
 *    Fight 2 673: back to Home with no word, three times);
 *  - it asked Meta who is signed in and nobody was (-20001);
 *  - it asked for proof of a real headset (an integrity token) and closed within a minute;
 *  - it showed a message Venture can't show, or a big file beside the APK is missing, before its first real frames. */
export function explainQuestRun(text) {
  if (!text) return null;
  const start = text.lastIndexOf('[launch] Process started at ');
  const lines = (start < 0 ? text : text.slice(text.lastIndexOf('\n', start) + 1)).split('\n');
  let last = 0, frames = 0, refused = -1, unproven = -1, signedOut = false, initFailed = false;
  let dialog = null, missing = null, missed = false;
  for (const line of lines) {
    const time = /^\s*(\d+\.\d+)\s/.exec(line);
    if (!time) continue;   // the rest of a longer message
    last = Number(time[1]);
    frames = Number(/\[xr\] Frames submitted=(\d+)/.exec(line)?.[1] || frames);
    const answer = /\[ovrplatform\] (\S+) request=.*?(?: error=(-?\d+)| completed)/.exec(line);
    if (answer) {
      const [, what, error] = answer;
      if (what === 'ovr_Entitlement_GetIsViewerEntitled') refused = error === '-20002' ? last : -1;
      if (error === '-20001' && /^ovr_(?:Entitlement_GetIsViewerEntitled|User_GetLoggedInUser)$/.test(what)) signedOut = true;
      if (error === '-20001' && what === 'ovr_PlatformInitializeAndroidAsynchronous') initFailed = true;
      if (error && what === 'ovr_DeviceApplicationIntegrity_GetIntegrityToken') unproven = last;
    }
    if (line.includes('[ovrplatform] initialization failed error=-20001')) initFailed = true;
    const shown = / \[dialog\] Shown without presentation: (.+?)\s*$/.exec(line);
    if (shown) dialog = {text: shown[1], at: last, frames};
    missing = missing || /\[vfs\] Missing expansion file: the game looked for ([^,]+),/.exec(line)?.[1] || null;
    if (missing && / E \[/.test(line) && line.includes(missing)) missed = true;
  }
  const soon = at => at >= 0 && last - at < 60;
  if (signedOut || (initFailed && frames < 10))
    return {exit: 'quest', text: 'It needs your Meta account. Sign in under Settings > Quest games'};
  if (soon(refused)) return {exit: 'quest', text: 'Meta says the signed-in account doesn\u2019t own it. Sign in with the one that bought it'};
  if (soon(unproven)) return {exit: 'quest', text: 'It asks for proof that it runs on a real Quest, which the PS5 can\u2019t give'};
  if (dialog && soon(dialog.at) && frames - dialog.frames < 10)
    return {exit: 'quest', text: `It closed after this message: ${dialog.text.length > 140 ? `${dialog.text.slice(0, 140)}\u2026` : dialog.text}`};
  if (missing && missed && frames < 10) return {exit: 'quest', text: `It needs ${missing} next to its APK`};
  return null;
}

/** Where Venture logs a Quest tile's runs (entry.js questArgs), or null. */
const ventureLog = entry => /--log "([^"]+)"/.exec(iniValue(entry, 'args') || '')?.[1]?.replace(/^Z:/i, '').replace(/\\/g, '/') || null;

/** The newest run's ending for a PC or Quest game, or null. */
export function lastRun(game) {
  const info = installInfo(game);
  if (!info?.tile) return null;
  const run = sessionRun(info.tile);
  if (info.method === 'quest' && endOf(run)) {
    const log = ventureLog(tail(`/data/ghostvr/games/${info.tile}/entry.ini`, 64 * 1024));
    const why = explainQuestRun(log && tail(log, 1024 * 1024));
    if (why) return why;
  }
  return explainRun(run, info);
}

/** Unity's own log for the tile's Wine profile, when the game wrote one. */
function unityLog(entryIni) {
  const profile = /^profile = (.+)$/m.exec(entryIni || '')?.[1]?.trim();
  if (!profile) return null;
  const low = `${PREFIXES}/${profile}/drive_c/users/prospero/AppData/LocalLow`;
  // Unity writes LocalLow/<company>/<product>, named in <exe>_Data/app.info beside the program. The
  // profile outlives a game when the tile is reused (report 107 sent Beat Saber's log for Synth Riders),
  // so another game's folder there is not this one's.
  const dir = iniValue(entryIni, 'dir'), exe = iniValue(entryIni, 'exe');
  const data = unityDataOf(dir, exe);
  const own = text => !/Z:\//.test(text.slice(0, 4096)) || text.slice(0, 4096).includes(`Z:${dir}/`);
  // a game built without a log is started with this one (tiles.js unityLogArg)
  if (/(^|\s)-logFile C:\/users\/prospero\/AppData\/LocalLow\/Player\.log(\s|$)/.test(iniValue(entryIni, 'args'))) {
    const ours = tail(`${low}/Player.log`, 512 * 1024);
    if (ours && own(ours)) return ours;
  }
  const info = data ? tail(`${data}/app.info`, 4096) : null;
  const [company, product] = (info || '').split(/\r?\n/).map(part => part.trim());
  if (company && product) {
    const named = tail(`${low}/${company}/${product}/Player.log`, 512 * 1024);
    if (named) return named;
    // Unity 2017.2 to 2017.4 wrote output_log.txt there, before it was named Player.log (Duck Season 555, Unity
    // 2017.4: its frames stopped after one WaitGetPoses and the report had no Unity log at all)
    const older = tail(`${low}/${company}/${product}/output_log.txt`, 512 * 1024);
    if (older) return older;
    // VRChat writes one output_log_<yyyy-MM-dd_HH-mm-ss>.txt a start there (help.vrchat.com 9521522810899): the newest
    const dated = list(`${low}/${company}/${product}`).filter(entry => !entry.isDirectory && /^output_log_[\d_-]+\.txt$/i.test(entry.name))
      .sort((a, b) => (b.modified || 0) - (a.modified || 0) || b.name.localeCompare(a.name))[0];
    const newest = dated && tail(`${low}/${company}/${product}/${dated.name}`, 512 * 1024);
    if (newest) return newest;
  }
  // Unity before 2018 writes <exe>_Data/output_log.txt beside the program instead (Koikatsu 379, Unity 5.6: its 42 KB
  // KoikatuVR_Data/output_log.txt was in the folder and the report sent none)
  const old = data ? tail(`${data}/output_log.txt`, 512 * 1024) : null;
  if (old) return old;
  // none where app.info points (VR Kanojo 389 sent no Player.log): any of this game's under LocalLow
  for (const company of list(low)) {
    for (const game of list(`${low}/${company.name}`)) {
      for (const name of ['Player.log', 'output_log.txt']) {
        const text = tail(`${low}/${company.name}/${game.name}/${name}`, 512 * 1024);
        if (text && own(text)) return text;
      }
    }
  }
  return null;
}

/** Unity's own record of a crash: its crash handler names the folder in Player.log ("see the latest crash report
 * generated in: * C:/users/prospero/AppData/Local/Temp/<company>/<product>/Crashes") and writes error.log there with
 * the exception's code and address. Player.log alone has only "Crash!!!" and frames without names (Blade and
 * Sorcery 560/564, crashed loading a level). The newest crash folder's error.log, or null. */
function unityCrash(entryIni, playerLog) {
  const profile = /^profile = (.+)$/m.exec(entryIni || '')?.[1]?.trim();
  const m = /crash report generated in:\s*\*?\s*C:\/users\/prospero\/([^\r\n]+?)\s*$/im.exec(playerLog);
  if (!profile || !m) return null;
  const root = `${PREFIXES}/${profile}/drive_c/users/prospero/${m[1].replace(/\\/g, '/').replace(/\/$/, '')}`;
  let newest = null;
  for (const entry of list(root)) {
    if (entry.isDirectory && (!newest || (entry.modified || 0) > (newest.modified || 0))) newest = entry;
  }
  if (!newest) return null;
  const text = tail(`${root}/${newest.name}/error.log`, 64 * 1024);
  return text ? `--- ${newest.name}/error.log\n${text}` : null;
}

/** TGOVR's log from this game's newest launch, up to the next PS VR game's (a player often tries
 * another game before reporting), after the lines that say which firmware profile and build it
 * started with: {run, id} (the title id its line names, one of `ids`), or null. */
function agentRun(ids) {
  // A long session's start can be further back than 1 MB (Squadrons logged 968 KB in a few minutes,
  // report 33): then further back. The eboot's tail gives 4 MB at most (engine/gv_bridge.cpp js_tail),
  // whatever is asked; agentSearch says when that wasn't far enough.
  for (const bytes of [1024 * 1024, AGENT_READ]) {
    const found = agentRunIn((tail(agentLog(), bytes) || '').split('\n'), ids);
    if (found) {
      const {run} = found;
      return {...found, run: run.length <= RUN_MAX ? run : `${run.slice(0, HEAD)}\n[... the middle left out ...]\n${run.slice(-(RUN_MAX - HEAD - 64))}`};
    }
  }
  return null;
}
const RUN_MAX = 1024 * 1024; // a run's start (memory, profile) and its end (what went wrong) when longer
const AGENT_READ = 8 * 1024 * 1024;

/** What a report looked through when TGOVR's log had no run of the game, and what that log does hold. DOOM 3 VR Edition
 * (CUSA23402 1.01, Ghost VR 1.4.4, Discord 12-20) ran, and Report answered "Play it once with TGOVR running first" with
 * nothing anywhere saying which ids it looked for, how far back it read, or which games TGOVR did name. {lines, text}:
 * lines for search.txt and app.log, text = the part of the log that was read (null: no log to read). */
function agentSearch(ids, installed) {
  const path = agentLog();
  let size = null;
  try { size = FileSystem.stat?.(path)?.size ?? null; } catch { /* not there, or no stat in the preview */ }
  const lines = [`looked for: ${ids.join(', ')} (installed as ${installed})`];
  const text = tail(path, AGENT_READ);
  if (text === null) return {lines: [...lines, `agent.log: ${path} can't be read${size === null ? ', not there' : ` (${size} bytes)`}`], text: null};
  const all = text.split('\n');
  const time = line => /^(\d\d:\d\d:\d\d\.\d{3}) /.exec(line)?.[1];
  const first = all.find(time);
  let last = null;
  for (let i = all.length - 1; i >= 0 && !last; i--) if (time(all[i])) last = all[i];
  const read = text.length;
  lines.push(`agent.log: ${path}, ${size ?? '?'} bytes; read the last ${read}${size !== null && size > read ? ` (the ${size - read} before weren't read)` : ' (all of it)'}`
    + `, lines from ${first ? time(first) : '?'} to ${last ? time(last) : '?'} (UTC)`);
  const starts = all.filter(line => /tgovr: resident\b/.test(line));
  lines.push(`TGOVR starts in it: ${starts.length}${starts.length ? `, the last: ${starts.at(-1).slice(0, 160)}` : ''}`);
  // Each PS4 game TGOVR named, newest last: its line, how often, when last
  const games = new Map();
  for (const line of all) {
    const m = /(not a )?PS VR game: (.*?) \(([A-Z]{4}\d{5}), version ([^)]*)\)/.exec(line);
    const pid = !m && /tgovr: game pid \d+ \(([A-Z]{4}\d{5})\)/.exec(line);
    const id = m?.[3] || pid?.[1];
    if (!id) continue;
    const seen = games.get(id) || {id, name: '', kind: '', count: 0, at: ''};
    games.delete(id);
    if (m) Object.assign(seen, {name: `${m[2]}, version ${m[4]}`, kind: m[1] ? 'not a PS VR game' : 'PS VR game', count: seen.count + 1});
    else seen.agent = (seen.agent || 0) + 1;
    seen.at = time(line) || seen.at;
    games.set(id, seen);
  }
  const named = [...games.values()].slice(-12);
  lines.push(named.length ? `PS4 games it names, newest last:` : 'PS4 games it names: none');
  for (const game of named) {
    lines.push(`  ${game.id} ${game.name || '?'}: ${game.count} ${game.kind || 'game'} line(s)${game.agent ? `, ${game.agent} 'game pid'` : ''}, last at ${game.at || '?'}`);
  }
  const mentions = all.filter(line => ids.some(id => line.includes(id)));
  lines.push(mentions.length ? `other lines naming ${ids.join(' or ')}: ${mentions.length}, the last: ${mentions.at(-1).slice(0, 200)}`
    : `no line names ${ids.join(' or ')}`);
  // TGOVR keeps the newest games' eboot.bin (ps4/payload/eboot_keep.c): a record means it held the game at its start
  for (const id of ids) {
    const kept = tail(`${EBOOTS}/${id}.txt`, 4096);
    if (kept) lines.push(`kept eboot record ${id}.txt: ${kept.split('\n').filter(Boolean).slice(0, 3).join('; ')}`);
  }
  return {lines, text};
}

function agentRunIn(lines, ids) {
  let next = lines.length;
  for (let i = lines.length - 1; i >= 0; i--) {
    if (!lines[i].includes('PS VR game:')) continue;
    const id = ids.find(one => lines[i].includes(one));
    if (!id) { next = i; continue; }
    const head = [];
    // TGOVR from 0.9.5 starts each line with its time ("03:28:57.123 "): the same line from another launch differs only there
    const kind = line => line.replace(/^\d\d:\d\d:\d\d\.\d{3} /, '').split(',')[0];
    for (let j = i - 1; j >= 0 && head.length < 2; j--) {
      if (/tgovr: (firmware |resident, agent)/.test(lines[j]) && !head.some(line => kind(line) === kind(lines[j]))) head.unshift(lines[j]);
    }
    return {id, run: [...head, ...lines.slice(i, next)].join('\n')};
  }
  return null;
}

/** Keeps each game's crash block from the kernel's log (gv-tool `crashes`), run as the app starts: the
 * log is 128 KB and fills in minutes, and a game that crashed ends with the player back here. */
export async function saveCrashes() {
  if (!ON_CONSOLE) return;
  rotateAppLog();
  try {
    kernelFirmware = (await tool('crashes', {out: CRASHES})).firmware || null;
  } catch (error) {
    note(`crashes: ${error.message}`);
  }
}

// The kernel's firmware (gv-tool reads it with the crashes): the system's own number can be spoofed,
// and testers on 10.01 and 10.60 sent "12.090.001".
let kernelFirmware = null;

/** This console's firmware ("13.60"): the kernel's once gv-tool has read it, else the system's own number, else null. */
export function consoleFirmware() {
  if (kernelFirmware) return kernelFirmware;
  try { return DeviceInfo.get()?.firmware || null; } catch { return null; }
}

/** The kernel's newest crash block for one of these titles from the last week. */
function kernelCrash(titles) {
  let best = null;
  for (const file of list(CRASHES)) {
    const match = /^([A-Z]{4}\d{5})_(\d+)\.txt$/.exec(file.name);
    const time = Number(match?.[2]);
    if (match && titles.includes(match[1]) && time > Date.now() / 1000 - CRASH_AGE && (!best || time > best.time)) {
      best = {time, path: `${CRASHES}/${file.name}`};
    }
  }
  return best ? tail(best.path, 64 * 1024) : null;
}

const EXTRA = 256 * 1024;   // each extra log; the server takes 3 MB a report
const HEAD = 32 * 1024;     // a long log keeps its start too: what a tool found when it started

/** A log's end, and its start when it's longer than that: REFramework's start says which game build it
 * found, then the same warning can fill the rest (RE2 2019, 11-03). */
function headAndTail(path, bytes) {
  const end = tail(path, bytes);
  if (!end || end.length < bytes) return end;
  let start = '';
  try { start = FileSystem.readFile(path).slice(0, HEAD); } catch { /* the end alone, then */ }
  return start ? `${start}\n[... the middle left out ...]\n${end.slice(HEAD)}` : end;
}
const iniValue = (ini, key) => new RegExp(`^${key} = (.+)$`, 'm').exec(ini || '')?.[1]?.trim() || '';

/** The tile's prefix, and where it came from when it was the one an earlier Remove of the game kept (tiles.js
 * takeKeptPrefix): "prefix fake79007, kept from FAKE79004 (removed 2026-12-21)". A lost save asks this first. */
export function prefixLine(tile, entry) {
  const profile = iniValue(entry, 'profile') || tile.toLowerCase();
  let mark = null;
  try { mark = JSON.parse(FileSystem.readFile(`${PREFIXES}/${profile}/ghostvr-game.json`)); } catch { /* none */ }
  return mark?.taken_by === tile ? `prefix ${profile}, kept from ${mark.tile} (removed ${String(mark.removed).slice(0, 10)})` : `prefix ${profile}`;
}
const parentOf = path => path.slice(0, Math.max(path.lastIndexOf('/'), 0)) || path;
const stemOf = path => path.split('/').pop().replace(/\.exe$/i, '');

/** A Unity program's <name>_Data folder: its own, or, for a launcher beside a Unity player (VRChat 705's launch.exe,
 * Steam's entry, beside VRChat.exe), the player's: the one <name>_Data there with its <name>.exe. null for neither. */
function unityDataOf(dir, exe) {
  if (!dir || !exe) return null;
  const home = parentOf(`${dir}/${exe}`);
  const own = `${home}/${stemOf(exe)}_Data`;
  if (list(own).length) return own;
  const here = list(home);
  const programs = new Set(here.filter(entry => !entry.isDirectory).map(entry => entry.name.toLowerCase()));
  const players = here.filter(entry => entry.isDirectory && /_Data$/i.test(entry.name) && programs.has(`${entry.name.slice(0, -5)}.exe`.toLowerCase()));
  return players.length === 1 ? `${home}/${players[0].name}` : null;
}

/** The VR runtime and anti-cheat DLLs the run loaded, and those it couldn't, from Wine's +loaddll and warn+module lines:
 * VRChat 705's player said "different openxr dll so fails", and nothing in the report named one (its run stopped at
 * launch.exe). A line each for context.txt. */
const VR_DLL = /(?:^|[\\/"])((?:openxr_loader|openvr_api|wineopenxr|vrclient(?:_x64)?|UnityOpenXR|XRSDKOpenVR|OVRPlugin|OculusXRPlugin|EasyAntiCheat\w*|EOSSDK-Win64-Shipping)\.dll)"?/i;
export function vrDllLines(run, dir) {
  if (!run) return [];
  const where = path => {
    const unix = path.replace(/\\\\/g, '\\').replace(/^Z:/i, '').replace(/\\/g, '/');
    const folder = unix.slice(0, unix.lastIndexOf('/'));
    return dir && folder.startsWith(`${dir}/`) ? folder.slice(dir.length + 1) : dir && folder === dir ? '.' : folder;
  };
  const loaded = new Map(), failed = new Map();
  for (const line of run.split('\n')) {
    let m = /trace:loaddll:\w+ Loaded L"([^"]+)" at \S+: (\w+)/.exec(line);
    if (m && VR_DLL.test(m[1])) {
      const name = VR_DLL.exec(m[1])[1];
      const text = `${name} (${m[2]}, ${where(m[1])})`;
      if (!loaded.has(text.toLowerCase())) loaded.set(text.toLowerCase(), text);
      continue;
    }
    m = /warn:module:load_dll Failed to load module L"([^"]+)"; status=(\w+)/.exec(line) || /err:module:import_dll Library (\S+) \(which is needed by L"([^"]+)"\) not found/.exec(line);
    const name = m && VR_DLL.exec(m[1])?.[1];
    if (name) {
      const text = line.includes('import_dll') ? `${name} (needed by ${m[2].replace(/\\\\/g, '\\').split('\\').pop()}, not found)` : `${name} (status ${m[2]})`;
      if (!failed.has(text.toLowerCase())) failed.set(text.toLowerCase(), text);
    }
  }
  const programs = [...new Set([...run.matchAll(/PW_WINE64 process name=(\S+)/g)].map(m => m[1]))];
  const lines = [];
  if (loaded.size) lines.push(`vr dlls loaded: ${[...loaded.values()].slice(0, 12).join(', ')}`);
  if (failed.size) lines.push(`vr dlls not loaded: ${[...failed.values()].slice(0, 12).join(', ')}`);
  if (!loaded.size && !failed.size) lines.push(`vr dlls: none loaded in this run${programs.length ? ` (its program: ${programs.join(', ')})` : ''}`);
  return lines;
}

/** The Unity version a serialized file or bundle was built with, from its header (16 MB and smaller), or ''. */
function unityVersionIn(path, size) {
  if (!(size > 0) || size > 16 * 1024 * 1024) return '';
  let head = '';
  try { head = String(FileSystem.readFile(path) || '').slice(0, 512); } catch { return ''; }
  return /((?:\d{4}|[45])\.\d+\.\d+[abfpx]\d+)/.exec(head)?.[1] || '';
}

/** Names and sizes of the files in a folder and one level below, so a missing or extra DLL shows. */
function listing(dir, depth = 1, prefix = '', out = []) {
  for (const entry of list(dir)) {
    if (out.length >= 400) break;
    out.push(`${prefix}${entry.name}${entry.isDirectory ? '/' : ` ${entry.size ?? ''}`}`);
    if (entry.isDirectory && depth > 0) listing(`${dir}/${entry.name}`, depth - 1, `${prefix}${entry.name}/`, out);
  }
  return out;
}

/** The newest file named like `pattern` in a folder's subfolders `<any>/<sub>`. */
function newestIn(root, sub, pattern) {
  let best = null;
  for (const group of list(root)) {
    for (const file of list(`${root}/${group.name}/${sub}`)) {
      if (pattern.test(file.name) && (!best || (file.modified || 0) > best.modified)) {
        best = {path: `${root}/${group.name}/${sub}/${file.name}`, modified: file.modified || 0};
      }
    }
  }
  return best?.path || null;
}

/** The newest Unreal Engine 3 Launch.log two folders below root (<game>/<Name>Game/Logs), or null. */
function newestUe3Log(root) {
  let best = null;
  for (const game of list(root)) {
    if (!game.isDirectory) continue;
    for (const sub of list(`${root}/${game.name}`)) {
      if (!sub.isDirectory) continue;
      for (const file of list(`${root}/${game.name}/${sub.name}/Logs`)) {
        if (/^Launch\.log$/i.test(file.name) && (!best || (file.modified || 0) > best.modified)) {
          best = {path: `${root}/${game.name}/${sub.name}/Logs/${file.name}`, modified: file.modified || 0};
        }
      }
    }
  }
  return best?.path || null;
}

/** REFramework's VR, OpenXR, error and warning lines, the first time each says something (a repeat only counts). */
export function refwVrLines(path, bytes = 64 * 1024) {
  let text;
  try { text = FileSystem.readFile(path); } catch { return null; }
  if (!text) return null;
  const seen = new Map();
  for (const line of String(text).split('\n')) {
    if (!/\[VR\]|VR::|VR: |OpenXR|openxr|\[error\]|\[warning\]|\[critical\]|\[ps5vr\] pad/.test(line)) continue;
    const key = line.replace(/^\[[^\]]*\] /, '');
    const was = seen.get(key);
    if (was) was.count += 1;
    else seen.set(key, {line, count: 1});
  }
  const out = [...seen.values()].map(({line, count}) => (count > 1 ? `${line}  (x${count})` : line)).join('\n');
  return out ? out.slice(0, bytes) : null;
}

/** What the run was made of: versions, firmware and the game. */
function context(game, extra = []) {
  let device = {};
  try { device = DeviceInfo.get() || {}; } catch { /* the preview has none */ }
  const firmware = kernelFirmware ? `${kernelFirmware} (system says ${device.firmware || '?'})` : device.firmware || '?';
  return [`app ${APP_VERSION}`, `fixes ${fixesVersion()}`, `firmware ${firmware}`, `model ${device.model || '?'}`,
    `game ${game.k} ${game.n} (${game.t})`, ...nexusLine(game), ...extra].join('\n');
}

// Each PC tile's ends (written by TGOVR's payload, ps4/payload/tile_ends.c)
const ENDS = '/data/ghostvr/ends';

/** Free space where the console keeps its data and where the game sits: a full drive stops a prefix, a cache
 * or a save from being written, and no report said how much was left. */
function freeSpace(dir) {
  const free = path => {
    try {
      return Math.floor(FileSystem.diskUsage(path).free / (1024 * 1024));
    } catch {
      return null;
    }
  };
  const lines = [];
  const data = free('/data');
  if (data != null) lines.push(`free /data ${data} MB`);
  const drive = dir && /^\/mnt\/(ext\d|usb\d)/.exec(dir)?.[0];
  if (drive && free(drive) != null) lines.push(`free ${drive} ${free(drive)} MB`);
  return lines;
}

/** A PC game's logs beside its session log. */
/** The game's SteamVR Input files OpenComposite read (its log names the manifest, a Windows path under Z:): the
 * manifest and the binding file it lists for Oculus Touch (what PS5XR offers a game), at most 48 KB each. */
export function steamVrBindings(ocLog) {
  const m = /Loading manifest file '([^']+)'/.exec(ocLog || '');
  if (!m) return null;
  const unix = path => path.replace(/\\/g, '/').replace(/^Z:/i, '');
  const manifestPath = unix(m[1]);
  const manifest = tail(manifestPath, 48 * 1024);
  if (!manifest) return null;
  let binding = '', bindingPath = '';
  try {
    const parsed = JSON.parse(manifest);
    const touch = (parsed.default_bindings || []).find(b => /oculus_touch/i.test(b.controller_type || ''));
    if (touch?.binding_url) {
      bindingPath = `${manifestPath.slice(0, manifestPath.lastIndexOf('/'))}/${unix(touch.binding_url)}`;
      binding = tail(bindingPath, 48 * 1024) || '';
    }
  } catch {
    // not JSON: the manifest as it is
  }
  return `== ${manifestPath}\n${manifest}${binding ? `\n== ${bindingPath}\n${binding}` : ''}`;
}

/** Text with anything shaped like a Meta credential out, as Venture's own debug report does it
 * (launcher/debug_report.cpp redact), and the signed-in account's own name, ids and token (data/meta.js). */
export function withoutMetaAccount(text, session = tail(`${DATA_DIR}/meta/session.json`, 64 * 1024)) {
  let out = text.replace(/\b(OC|FRL)[A-Za-z0-9]{40,}|eyJ[\w-]{8,}\.[\w-]{8,}\.[\w-]*/g, '<removed>')
    .replace(/((bearer|access_token|refresh_token|password|nonce)(["']?\s*[:=]\s*["']?|\s+))[^\s"',&]{8,}/gi, '$1<removed>');
  let account = {};
  try { account = JSON.parse(session || '{}') || {}; } catch { /* signed out */ }
  for (const key of ['accessToken', 'accountId', 'profileId', 'key', 'displayName', 'alias'])
    if (String(account[key] ?? '').length >= 3) out = out.split(String(account[key])).join('<account>');
  // and the Nexus Mods sign-in (nexus.js), which never goes in a log, should one ever
  let nexus = {};
  try { nexus = JSON.parse(tail(`${DATA_DIR}/nexus/session.json`, 8 * 1024) || '{}') || {}; } catch { /* signed out */ }
  for (const key of ['key', 'name']) if (String(nexus[key] ?? '').length >= 3) out = out.split(String(nexus[key])).join('<account>');
  return out;
}

/** The Nexus mods in a PC game, a line for a report: which mods and files went in (nexusmods.js), nothing of the player's. */
function nexusLine(game) {
  const dir = installInfo(game)?.path;
  let list = null;
  try { list = dir ? JSON.parse(FileSystem.readFile(`${dir}/ghostvr-mods.json`)) : null; } catch { list = null; }
  const mods = (list?.mods || []).map(mod => (mod.loader ? `${mod.loader} ${mod.version || ''}`.trim() : `${mod.domain}/${mod.id} file ${mod.file} (${mod.put?.length || 0} files)`));
  return mods.length ? [`nexus mods: ${mods.join(', ')}`] : [];
}

// meta.js's own lines in app.log, the forms that carry nothing of the account (up to 1.0.25 one named it)
const META_NOTE = /^meta: (sign-in started|sign-in stopped: |the browser's callback arrived|signed in \(key [0-9a-f]{12}\)$|signed out$)/;

/** A Quest report's lines on the Meta sign-in: whether Ghost VR holds one (the three files meta.js writes and
 * ghostvr_jitmap.dll copies into Venture) and how the last tries went. c1 (735 736 753): every run was Venture's
 * "local" user and Meta's platform answered -20001, and 753's "signing in gives an error" was in no report: meta.js
 * writes why a sign-in stopped to app.log, which went only with a failed install. */
export function metaLines(dir = `${DATA_DIR}/meta`, app = [tail(`${DATA_DIR}/app.log.1`), tail(`${DATA_DIR}/app.log`)].join('\n')) {
  const size = name => { const text = tail(`${dir}/${name}`, 64 * 1024); return text == null ? 'none' : `${text.length} bytes`; };
  let state = 'none';
  const session = tail(`${dir}/session.json`, 64 * 1024);
  if (session != null) {
    try {
      const json = JSON.parse(session);
      state = json?.accessToken && json?.accountId ? 'signed in' : 'session.json holds no sign-in';
    } catch {
      state = 'session.json unreadable';
    }
  }
  const tries = (app || '').split('\n').filter(line => META_NOTE.test(line))
    .map(line => line.replace(/^meta: signed in \(key [0-9a-f]{12}\)$/, 'meta: signed in')).slice(-8);
  return [`meta sign-in: ${state} (account ${size('account')}, session.json ${size('session.json')}, index.json ${size('index.json')})`,
    ...(tries.length ? tries.map(line => `meta sign-in, app.log: ${line.slice(6)}`) : ['meta sign-in, app.log: no sign-in tried'])];
}

/** A Quest game's logs: what Venture (entry.js questArgs) wrote about the run beside the game, its shim's, and the
 * game's own folder. The Thrill of the Fight 2 (12-16): venture.log alone said why it went back to Home, an Android
 * class Venture has none of, and the player had to find and copy it by hand. */
function questLogs(entry) {
  const logs = {};
  const add = (name, text) => { if (text) logs[name] = text; };   // collectLogs takes the Meta account out of them all
  const unix = path => path.replace(/^Z:/i, '').replace(/\\/g, '/');
  const args = iniValue(entry, 'args');
  const home = unix(/--game "([^"]+)"/.exec(args)?.[1] || '');
  const log = ventureLog(entry);
  const venture = iniValue(entry, 'dir');
  const profile = iniValue(entry, 'profile');
  add('venture.log', log && headAndTail(log, 512 * 1024));
  add('jitmap.log', tail(`${venture}/jitmap.log`, 32 * 1024));   // one file for every Quest game: the newest run is its end
  add('venture-build.txt', tail(`${venture}/GHOSTVR-BUILD.txt`, 2048));
  add('ps5xr.ini', headAndTail(`/data/ghostvr/runtime/${iniValue(entry, 'runtime')}/pcvr/ps5xr.ini`, 64 * 1024));
  add('ps5xr-probe.txt', headAndTail('/data/prospero-win/ps5xr-probe.txt', 16 * 1024));
  if (profile) add('profile.txt', headAndTail(`/data/prospero-win/profiles/${profile}.profile`, 16 * 1024));
  if (home) {
    add('plan.json', tail(`${home}/plan.json`, 64 * 1024));
    const record = [home, parentOf(home)].find(at => tail(`${at}/ghostvr.json`, 16) != null);
    if (record) add('install.json', headAndTail(`${record}/ghostvr.json`, 64 * 1024));
    add('files.txt', listing(home).join('\n'));
    add('obb-view.txt', obbView(home).join('\n'));
  }
  return logs;
}

/** The view Venture gives a Quest game its expansion files in (<game>/.obb/<account>): each file there (a copy) or in
 * its link table (the player's own file, queststorage.js), and Venture's record of the copies it made. 757's files.txt
 * stopped at .obb/local/, so which files had been copied, and why Venture copied them again a day later, couldn't be told. */
function obbView(home) {
  const views = `${home}/.obb`, out = [];
  for (const entry of list(views)) {
    if (out.length >= 400) break;
    if (entry.isDirectory) {
      out.push(`${entry.name}/`);
      listing(`${views}/${entry.name}`, 0, `${entry.name}/`, out);
      const table = tail(`${views}/${entry.name}/.pw-symlinks`, 8192);
      if (table) out.push(`${entry.name}/.pw-symlinks:`, ...table.trim().split('\n').map(line => `  ${line}`));
    } else if (entry.name.endsWith('.json')) out.push(`${entry.name}: ${(tail(`${views}/${entry.name}`, 32 * 1024) || '').trim()}`);
    else out.push(`${entry.name} ${entry.size ?? ''}`);
  }
  return out;
}

// vr-trial.txt's letter after its settings' hash (core/vrset_file.h)
const TRIAL = {t: 'on trial: the next start puts them aside unless 300 frames went to the headset with them, or the system closed it',
  b: 'put aside after a crash: all off until one is changed', o: 'proven'};

/** What the game's page saved for a PC or Quest tile and the performance view's switch for every game, as PS5XR reads them
 * at the start (core/vrset_file.h, core/perf.h). w28: a Quest game "boots with all default values" and the performance
 * view always on, and no report carried the tile's settings files: which of them held what couldn't be told. Also the
 * ps5xr.ini PS5XR said it read when that isn't the runtime's (ps5xr.ini): kit012's tiles read /data/prospero-win's. */
function tileSettings(tile, run, runtime) {
  const dir = `/data/ghostvr/games/${tile}`, out = [];
  const file = (name, path) => {
    const text = tail(path, 4096);
    if (text == null) return out.push(`${name}: none`);
    const body = text.replace(/\s+$/, '');
    out.push(`${name} (${path}, ${text.length} bytes)${body ? ':' : ': empty'}`, ...(body ? body.split('\n').map(l => `  ${l}`) : []));
  };
  file('vr.ini', `${dir}/vr.ini`);
  const mark = tail(`${dir}/vr-trial.txt`, 64);
  const letter = mark == null ? '' : String(mark).trim().split(/\s+/)[1] || '';
  out.push(`vr-trial.txt: ${mark == null ? 'none' : `${String(mark).trim() || 'empty'}${TRIAL[letter] ? ` (${TRIAL[letter]})` : ''}`}`);
  file('buttons.txt', `${dir}/buttons.txt`);
  const osd = tail(`${DATA_DIR}/osd`, 64);
  out.push(`performance view in every game (Settings > In the headset, ${DATA_DIR}/osd): ${osd == null ? 'off' : String(osd).startsWith('f') ? 'frames a second' : 'everything'}`);
  const read = /\[ps5xr\] host: config (\S+)/.exec(run || '')?.[1];
  if (read && read !== `/data/ghostvr/runtime/${runtime}/pcvr/ps5xr.ini`) file('ps5xr.ini PS5XR read', read);
  return `${out.join('\n')}\n`;
}

const LOG_FILE = /(?:\.log|log[\w-]*\.txt)$/i;
const SETTINGS_FILE = /\.(?:ini|cfg|toml)$/i;
const stemAt = path => path.slice(path.lastIndexOf('/') + 1).replace(/\.[^.]*$/, '').toLowerCase();
/* the logs that go under names of their own (pcLogs) */
const KNOWN_LOGS = /^(?:opencomposite|uevr_loader|re2_framework_log|RealVR(?:64)?|steam_api.*|LogOutput|OptiScaler|UE4SS)\.(?:log|txt)$/i;

/** What a PC game's VR mod wrote down here and how it's set, by Ghost VR's record of the files it put in (`home` is the
 * record's folder): {logs: {'mod.log', 'mod-more.txt', 'mod-settings.txt'}, paths}. Its logs are the ones named as its files
 * are, and all those in a folder that has its settings. Turok 2 761 "poor performance": the mod times its frames in
 * turok2vr/turok2vr.log and copies the engine's log beside it, and the report had their names and sizes alone (files.txt).
 * mod.log is the one named as the mod: its maker may get it when the player says yes (modlogs.js), so the rest, which can be
 * the game's, goes as a .txt, which the site never sends on. */
function modFiles(home) {
  let files;
  try { files = JSON.parse(tail(`${home}/ghostvr.json`, 1024 * 1024)).files.filter(file => file.path && !file.original).map(file => file.path); }
  catch { return {logs: {}, paths: []}; }
  const stems = new Map(), settled = new Set();   // each folder's names; the folders with its settings
  for (const path of files) {
    const folder = path.includes('/') ? parentOf(path) : '';
    if (!stems.has(folder)) stems.set(folder, new Set());
    stems.get(folder).add(stemAt(path));
    if (folder && SETTINGS_FILE.test(path)) settled.add(folder);
  }
  const found = [];
  for (const [folder, names] of [...stems].slice(0, 24)) {
    for (const file of list(folder ? `${home}/${folder}` : home)) {
      if (file.isDirectory || file.size === 0 || !LOG_FILE.test(file.name) || KNOWN_LOGS.test(file.name)) continue;
      const stem = stemAt(file.name), named = [...names].some(name => name.length > 2 && stem.startsWith(name));
      if (named || settled.has(folder)) found.push({path: folder ? `${folder}/${file.name}` : file.name, named, modified: file.modified || 0});
    }
  }
  found.sort((a, b) => b.modified - a.modified || a.path.length - b.path.length);
  const logs = {}, parts = (paths, bytes) => paths.map(path => [path, headAndTail(`${home}/${path}`, bytes)])
    .filter(([, text]) => text).map(([path, text]) => `--- ${path}\n${text}`).join('\n');
  const its = found.find(file => file.named) || found[0];
  const newest = its && headAndTail(`${home}/${its.path}`, 64 * 1024);
  const more = parts(found.filter(file => file !== its).slice(0, 3).map(file => file.path), 48 * 1024);
  const settings = parts(files.filter(path => SETTINGS_FILE.test(path)).slice(0, 8), 16 * 1024);
  if (newest) logs['mod.log'] = newest;
  if (more) logs['mod-more.txt'] = more;
  if (settings) logs['mod-settings.txt'] = settings;
  return {logs, paths: found.map(file => `${home}/${file.path}`)};
}

/** A KEX Engine game's own settings (its window, its size, the graphics) and log: beside the game in older builds, under the
 * player's Nightdive Studios folder in newer ones. Without its key binds and anything of an account. When there's none,
 * where it was looked for: Turok 2 761 has none in its folder, and which one its build uses isn't known. */
function kexFiles(dir, user) {
  if (!list(dir).some(file => !file.isDirectory && /\.kpf$/i.test(file.name))) return {};
  const homes = [['', dir]];
  for (const place of user ? ['Saved Games', 'AppData/Roaming', 'AppData/Local', 'Documents'] : [])
    for (const game of list(`${user}/${place}/Nightdive Studios`)) if (game.isDirectory)
      homes.push([`${place}/Nightdive Studios/${game.name}/`, `${user}/${place}/Nightdive Studios/${game.name}`]);
  const newest = name => homes.flatMap(([label, home]) => list(home).filter(file => !file.isDirectory && file.name.toLowerCase() === name)
    .map(file => ({label: `${label}${file.name}`, path: `${home}/${file.name}`, modified: file.modified || 0}))).sort((a, b) => b.modified - a.modified)[0];
  const config = newest('kexengine.cfg'), log = newest('kexengine.log');
  const text = config && headAndTail(config.path, 64 * 1024);
  const lines = (text || '').split('\n').filter(line => !/^\s*(?:un)?bind/i.test(line) && !/token|passw|account|secret|session|e-?mail/i.test(line));
  const saved = user ? list(`${user}/Saved Games`).map(file => file.name).slice(0, 12) : [];
  const out = {'game-config.txt': config ? `--- ${config.label}\n${lines.join('\n')}`
    : `kexengine.cfg: not found in the game's folder or a Nightdive Studios folder; Saved Games has ${saved.join(', ') || 'nothing'}`};
  const said = log && headAndTail(log.path, 64 * 1024);
  return said ? {...out, 'game-log.txt': said} : out;
}

function pcLogs(entry) {
  if (iniValue(entry, 'method') === 'quest') return questLogs(entry);
  const logs = {};
  const add = (name, path, bytes = EXTRA) => {
    const text = path && headAndTail(path, bytes);
    if (text) logs[name] = text;
  };
  const profile = iniValue(entry, 'profile');
  const dir = iniValue(entry, 'dir');
  const exe = iniValue(entry, 'exe');
  const exeDir = exe ? parentOf(`${dir}/${exe}`) : dir;
  const user = profile ? `${PREFIXES}/${profile}/drive_c/users/prospero` : null;
  const runtime = iniValue(entry, 'runtime');
  let modOwn = [];   // the VR mod's logs, sent as its own
  if (runtime) add('ps5xr.ini', `/data/ghostvr/runtime/${runtime}/pcvr/ps5xr.ini`, 64 * 1024);
  // What PS5XR's size learner decided for each game (picture size, memory verdicts), the graphics memory DXVK is
  // told (dxvk.conf) and the profile the shell wrote: a memory failure can't be judged without them.
  add('ps5xr-probe.txt', '/data/prospero-win/ps5xr-probe.txt', 16 * 1024);
  // (the game's own one when its textures are filtered by it: textures.js)
  add('dxvk.conf', /^DXVK_CONFIG_FILE=Z:(\/data\/ghostvr\/\S+)$/m.exec(entry)?.[1] || '/data/ghostvr/dxvk.conf', 4096);
  if (profile) add('profile.txt', `/data/prospero-win/profiles/${profile}.profile`, 16 * 1024);
  if (dir) {
    add('reframework.log', `${exeDir}/re2_framework_log.txt`);
    // Every VR line of REFramework's whole log, each once with its count: reframework.log keeps only its head and
    // tail, and on HAKIM's 9.00 console (254-264, black screen, "Failed to get primary camera!" in the tail) the
    // cut took out exactly the VR start (11-15: the same game, build and settings reach the title screen here).
    const vr = refwVrLines(`${exeDir}/re2_framework_log.txt`);
    if (vr) logs['reframework-vr.txt'] = vr;
    add('bepinex.log', `${exeDir}/BepInEx/LogOutput.log`);
    // The Steam emulator's own record of an interface version it doesn't serve, which it shows in a box and then
    // ends the game on (Operation Warcade 474: "INTERFACE=STEAMUNIFIEDMESSAGES_INTERFACE_VERSION001, CALLER
    // FN=Steam_Client::GetISteamController()"): written beside the program, or beside a Unity game's Plugins DLL.
    add('emu-missing-interface.txt', `${exeDir}/EMU_MISSING_INTERFACE.txt`, 16 * 1024);
    if (!logs['emu-missing-interface.txt'] && unityDataOf(dir, exe)) add('emu-missing-interface.txt', `${unityDataOf(dir, exe)}/Plugins/x86_64/EMU_MISSING_INTERFACE.txt`, 16 * 1024);
    // gbe_fork writes it beside the DLL it runs from, and Unreal loads its own copy (ours since 0006) by path from
    // Engine/Binaries/ThirdParty/Steamworks/Steamv<N>/Win64: Hogwarts Legacy 730/731 stopped on a box as that copy
    // loaded, with nothing of the emulator's in the report.
    const steamworks = `${dir}/Engine/Binaries/ThirdParty/Steamworks`;
    for (const version of logs['emu-missing-interface.txt'] ? [] : list(steamworks).filter(entry => entry.isDirectory)) {
      add('emu-missing-interface.txt', `${steamworks}/${version.name}/Win64/EMU_MISSING_INTERFACE.txt`, 16 * 1024);
      if (logs['emu-missing-interface.txt']) break;
    }
    // R.E.A.L. VR's own log beside the program (FINAL FANTASY VII REBIRTH 339 died inside its dxgi.dll with only
    // Wine's fault line to read; Dark Souls III 179 the same)
    if (iniValue(entry, 'method') === 'realvr') {
      add('realvr.log', `${exeDir}/RealVR64.log`, 64 * 1024);
      if (!logs['realvr.log']) add('realvr.log', `${exeDir}/RealVR.log`, 64 * 1024);
    }
    // An RE Engine game's own settings beside its program (re2_config.ini: Texture Quality's pool, the graphics
    // API, image quality). Resident Evil 2 359: the console's free memory ran from 630 MB to 21 MB in two minutes
    // of play with Wine's share flat, then vkd3d-proton's allocations failed; the pool that grows is the game's
    // own setting, and the report had only the file's size.
    if (iniValue(entry, 'method') === 'refw') {
      const configs = list(exeDir).filter(file => !file.isDirectory && /_config\.ini$/i.test(file.name)
        && !/_default_config\.ini$|_config_default\.ini$/i.test(file.name)).slice(0, 4);
      const text = configs.map(file => {
        const body = headAndTail(`${exeDir}/${file.name}`, 16 * 1024);
        return body == null ? null : `--- ${file.name}\n${body}`;
      }).filter(Boolean).join('\n');
      if (text) logs['game-config.txt'] = text;
    }
    // Ghost VR's record sits in the game's folder, which an RE Engine tile's dir can be a level below (entry.js programHome)
    const record = [dir, parentOf(dir), parentOf(parentOf(dir))].find(at => at && tail(`${at}/ghostvr.json`, 16) != null);
    if (record) add('install.json', `${record}/ghostvr.json`, 64 * 1024);
    if (record && iniValue(entry, 'method') === 'mod') {
      const mod = modFiles(record);
      Object.assign(logs, mod.logs);
      modOwn = mod.paths;
    }
    Object.assign(logs, kexFiles(dir, user));
    const deep = exeDir !== dir && exeDir.startsWith(`${dir}/`);
    const files = [...listing(dir), ...(deep ? listing(exeDir, 0, `${exeDir.slice(dir.length + 1)}/`) : [])];
    // An Unreal game's packed content, which files.txt stops above: Ziggy 553/559 ended on "Failed to open
    // descriptor file ../../../Ziggy/Ziggy.uproject" with both its programs, said nothing else, and a shipped game
    // reads its .uproject from the paks in <Project>/Content/Paks
    for (const project of list(dir).filter(entry => entry.isDirectory && entry.name !== 'Engine')) {
      const paks = `${dir}/${project.name}/Content/Paks`;
      if (list(paks).length) files.push(...listing(paks, 1, `${project.name}/Content/Paks/`));
    }
    if (files.length) logs['files.txt'] = files.join('\n');
    // The files a packaged Unreal game ships outside its paks, as its build listed them (Ziggy 553/559)
    const manifest = list(dir).find(entry => !entry.isDirectory && /^Manifest_NonUFSFiles_\w+\.txt$/i.test(entry.name));
    if (manifest) add('unreal-manifest.txt', `${dir}/${manifest.name}`, 32 * 1024);
    // A Unity game's VR plugins and the XR subsystems it registers: Paper Beast and Until You Fall (reports 282,
    // 283) started without VR, opened neither OpenVR nor OpenXR and said nothing why; files.txt stops two levels
    // down, above <Game>_Data/Plugins and UnitySubsystems.
    // A launcher's tile (VRChat 705: Steam's entry launch.exe) gets the Unity player's beside it: its OpenVR and OpenXR
    // DLLs are in Plugins/x86_64, which no other file named.
    const data = unityDataOf(dir, exe);
    if (data && list(data).length) {
      const unity = [...(data !== `${exeDir}/${stemOf(exe)}_Data` ? [`the Unity player beside ${stemOf(exe)}.exe: ${data.slice(data.lastIndexOf('/') + 1)}`] : []),
        ...listing(`${data}/Plugins`, 1, 'Plugins/'), ...listing(`${data}/UnitySubsystems`, 1, 'UnitySubsystems/')];
      for (const sub of list(`${data}/UnitySubsystems`)) {
        const text = sub.isDirectory && headAndTail(`${data}/UnitySubsystems/${sub.name}/UnitySubsystemsManifest.json`, 4096);
        if (text) unity.push(`--- UnitySubsystems/${sub.name}/UnitySubsystemsManifest.json`, text);
      }
      // The data files beside it with the Unity version each was built with: Beat Saber 303, 304 and 346 ended on
      // "Unknown error occurred while loading .../globalgamemanagers ... corrupted, or built with mismatching
      // editor" on two copies, and nothing showed which (the files' sizes and versions against UnityPlayer.dll's).
      for (const file of list(data).filter(entry => !entry.isDirectory).slice(0, 40)) {
        const built = /^(globalgamemanagers|data\.unity3d|mainData|level0|unity default resources)$/i.test(file.name) ? unityVersionIn(`${data}/${file.name}`, file.size) : '';
        unity.push(`data: ${file.name} ${file.size ?? ''}${built ? ` (Unity ${built})` : ''}`);
      }
      // How the game starts Unity's own VR (vr-enabled, vr-device-list): Paper Beast 332 never turned it on.
      const boot = headAndTail(`${data}/boot.config`, 4096);
      if (boot) unity.push('--- boot.config', boot);
      else {
        const main = list(data).find(file => file.name === 'globalgamemanagers');
        const devices = main && main.size <= 16 * 1024 * 1024 ? devicesIn(String(FileSystem.readFile(`${data}/globalgamemanagers`) || '')) : [];
        unity.push(`VR devices: ${devices.join(', ') || 'no list found'}`);
      }
      if (unity.length) logs['unity.txt'] = unity.join('\n');
    }
  }
  if (user) {
    add('uevr.log', exe ? `${user}/AppData/Roaming/UnrealVRMod/${stemOf(exe)}/log.txt` : null);
    // What a UEVR profile's own scripts record of themselves: UEVR's json.dump_file writes into the profile's data/,
    // where strayer's Ace Combat 7 fixes keep a status file each (intro_banner_status.json: whether the widget with the
    // intro subtitles was found and put on screen; radio_subtitles_status.json with the cockpit mod). Ace Combat 7 725
    // (1.4.10, "no subtitles") ran IntroBanner.lua (uevr.log:1135), and nothing of what it found came with the report.
    if (exe && iniValue(entry, 'method') === 'uevr') {
      const data = `${user}/AppData/Roaming/UnrealVRMod/${stemOf(exe)}/data`;
      const states = list(data).filter(file => !file.isDirectory && /status.*\.json$/i.test(file.name))
        .sort((a, b) => a.name.localeCompare(b.name)).slice(0, 12)
        .map(file => [file.name, tail(`${data}/${file.name}`, 16 * 1024)]).filter(([, text]) => text)
        .map(([name, text]) => `--- ${name}\n${text}`);
      if (states.length) logs['uevr-scripts.txt'] = states.join('\n');
    }
    // only a UEVR game's: a native game's folder can keep the loader's log from an older install (Subside 357)
    if (dir && iniValue(entry, 'method') === 'uevr') add('uevr_loader.log', `${exeDir}/uevr_loader.log`, 64 * 1024);
    if (dir) add('upscaler.log', `${exeDir}/OptiScaler.log`, 64 * 1024);
    // UE4SS, which loads Ace Combat 7's cockpit mod (uevrpacks.json `own`): whether it started and found the mod
    if (dir && iniValue(entry, 'method') === 'uevr') add('ue4ss.log', `${exeDir}/ue4ss/UE4SS.log`, 64 * 1024);
    add('opencomposite.log', `${user}/AppData/Local/OpenComposite/logs/opencomposite.log`);
    if (!logs['opencomposite.log']) add('opencomposite.log', `${exeDir}/opencomposite.log`);
    // Mods for Skyrim VR and Fallout 4 VR: the script extender's own logs (what it and its plugins loaded) and the list
    // of plugins the game was given (pc/opencomposite 0011)
    for (const [game, short, name] of [['Skyrim VR', 'SKSE', 'sksevr'], ['Fallout4VR', 'F4SE', 'f4sevr']]) {
      add(`${name}.log`, `${user}/Documents/My Games/${game}/${short}/${name}.log`, 64 * 1024);
      add(`${name}_loader.log`, `${user}/Documents/My Games/${game}/${short}/${name}_steam_loader.log`, 16 * 1024);
      add('plugins.txt', `${user}/AppData/Local/${game}/plugins.txt`, 64 * 1024);
    }
    // A SteamVR Input game's own bindings: which of its actions each Touch button drives. Vertigo Remastered 504:
    // right A fired its "reload" and left X none of its actions, and nothing said what the game binds them to.
    const bindings = steamVrBindings(logs['opencomposite.log']);
    if (bindings) logs['steamvr-bindings.txt'] = bindings;
    add('unreal.log', newestIn(`${user}/AppData/Local`, 'Saved/Logs', /\.log$/i));
    // Unreal Engine 3 keeps its log under Documents/My Games/<game>/<Name>Game/Logs/Launch.log (Borderlands 2 VR:
    // Borderlands 2 VR/WillowGame): its device checks are there, and 334/431 ended on a "no VR device" box with no
    // OpenComposite call to show what it had looked for.
    if (!logs['unreal.log']) add('unreal.log', newestUe3Log(`${user}/Documents/My Games`));
  }
  // Steam online (G3, steamonline.js): Ghost VR's steam.exe logs each step in the game's bottle (handoff read, client
  // checked, sign-in, ownership, ready; never a token, account or SteamID) and the title keeps the second process's
  // Wine messages in its library root, one file for every game, so that one only goes with a game set to online.
  if (profile) add('steam-host.log', `${PREFIXES}/${profile}/drive_c/ghostvr/steam-host.log`, 64 * 1024);
  if (iniValue(entry, 'steam') === 'online') add('helper-wine.log', '/data/prospero-win/helper-wine.log');
  // Unreal by its project name (the folder above Binaries/): no report has ever carried unreal.log through the
  // folder search above, and Moss VR (report 238) ended on an empty "Fatal error!" box with nothing else to read.
  // A shipped game writes Saved/ under the user's AppData/Local/<Project> or, run from its own folder, next to
  // Binaries/. Its crash folder holds the error and the call stack the box leaves out (CrashContext.runtime-xml).
  const project = /^(?:.*\/)?([^/]+)\/Binaries\/Win(?:64|32)\//i.exec(exe || '')?.[1];
  if (project) {
    // The log is named after the project, which the program's name carries and the folder may not: The Marvellous
    // Machine 395 is TMMSteam/Binaries/Win64/TheMarvellousMachine-Win64-Shipping.exe, and its report had only an
    // empty crash record. Then any log in Saved/Logs, then the copy Unreal keeps in the crash's own folder.
    const named = /^(.+?)-Win(?:64|32|GDK)(?:-[A-Za-z]+)?\.exe$/i.exec(stemOf(exe) + '.exe')?.[1];
    const names = [...new Set([project, named].filter(Boolean))];
    const roots = names.flatMap(name => [user && `${user}/AppData/Local/${name}/Saved`, dir && `${dir}/${project}/Saved`]);
    for (const root of [...new Set(roots.filter(Boolean))]) {
      for (const name of names) if (!logs['unreal.log']) add('unreal.log', `${root}/Logs/${name}.log`);
      if (!logs['unreal.log']) add('unreal.log', newestIn(root, '.', /\.log$/i));
      if (!logs['unreal-crash.txt']) {
        const crash = newestIn(`${root}/Crashes`, '.', /^CrashContext\.runtime-xml$/i);
        if (crash) add('unreal-crash.txt', crash, 64 * 1024);
      }
      if (!logs['unreal.log']) add('unreal.log', newestIn(`${root}/Crashes`, '.', /\.log$/i));
    }
  }
  // A game's own log folder beside it (Serious Engine's Log/SamTSE_VR.log: Serious Sam VR 516 stopped on "Display driver
  // is too old or version cannot be determined", and how it read the version is only in its own log)
  // ...or a log beside the program (Time Crisis VR 540/541: "Startup failed. See timecris.log next to the executable"),
  // not one of ours
  const ours = /^(opencomposite|uevr_loader|re2_framework_log|RealVR(64)?|steam_api.*)\.(log|txt)$/i;
  const ALL_RUNS = /\.all\.log$/i;   // Serious Engine's every-run copy (game-runs.txt below), never the last run's log
  const newestLog = (folder, runs = false) => list(folder).filter(file => !file.isDirectory && /\.log$/i.test(file.name) && !ours.test(file.name) && !modOwn.includes(`${folder}/${file.name}`) && (runs || !ALL_RUNS.test(file.name)))
    .sort((a, b) => (b.modified || 0) - (a.modified || 0) || a.name.length - b.name.length)[0];
  const ownLog = dir && (newestLog(`${dir}/Log`) || newestLog(`${dir}/Log`, true));
  // or its error log as a .txt (Synth Riders 577, 610, 737: ErrorLog.txt, 79 to 237 bytes, listed in files.txt and never sent)
  const errorText = folder => list(folder).filter(file => !file.isDirectory && /^(error|debug|crash|exception)s?[ _-]?logs?[\w-]*\.txt$/i.test(file.name) && file.size !== 0)
    .sort((a, b) => (b.modified || 0) - (a.modified || 0))[0];
  const besideLog = !ownLog && !logs['game-log.txt'] && exeDir && (newestLog(exeDir) || errorText(exeDir));
  if (ownLog) add('game-log.txt', `${dir}/Log/${ownLog.name}`, 64 * 1024);
  else if (besideLog) add('game-log.txt', `${exeDir}/${besideLog.name}`, 64 * 1024);
  // Serious Engine starts its log again each run and keeps every run in <name>.All.log beside it. Serious Sam 3 VR 768 "hangs
  // on loading screen" after the driver box, but the player started it once more before the report: its Sam3_VR.log held
  // only that last start, stopped at the box, and the run that hung was only in Sam3_VR.All.log (215 KB), which wasn't sent.
  const allRuns = ownLog && !ALL_RUNS.test(ownLog.name) &&
    list(`${dir}/Log`).find(file => !file.isDirectory && file.name.toLowerCase() === ownLog.name.toLowerCase().replace(/\.log$/, '.all.log'));
  if (allRuns) add('game-runs.txt', `${dir}/Log/${allRuns.name}`, 192 * 1024);
  add('app.log', '/data/ghostvr/app.log', 64 * 1024);
  if (logs['app.log']) logs['app.log'] = withoutMetaAccount(logs['app.log']);   // up to 1.0.25 it named the Meta account
  return logs;
}

/** The logs a report of this game sends, or why there are none: {logs, missing}. `played` is what its community mods add
 * (modlogs.js playedWith): their own logs, and a line each for context.txt. */
export function collectLogs(game, failed, played = {mods: [], logs: {}, lines: []}) {
  const info = installInfo(game);
  if (game.t === 'ps5vr') {   // it plays by itself: a report is about the mod in it
    const mod = played.mods[0];
    const extra = [`title ${info?.id || '?'}`, ...played.lines];
    if (!mod) return {logs: null, missing: 'There’s no mod in it, and Ghost VR adds nothing to a PS5 game, so a problem here is the game’s own.'};
    if (failed) {
      const app = tail('/data/ghostvr/app.log', 64 * 1024) || '';
      return app ? {logs: {'app.log': app, ...played.logs, 'context.txt': context(game, [`install ${failed.source} stopped: ${failed.error}`, ...extra])}, install: true}
        : {logs: null, missing: 'The app’s log is missing, so there’s nothing to send.'};
    }
    if (!played.logs['mod.log']) return {logs: null, missing: `${mod.name} has written no log here, so there’s nothing to send. Play it once first, or tell ${mod.by} on its own page.`};
    const kernel = info && kernelCrash([info.id]);
    return {logs: {...played.logs, ...(kernel ? {'kernel.txt': kernel} : {}), 'context.txt': context(game, extra)}};
  }
  if (!info && failed) {
    const app = withoutMetaAccount(tail('/data/ghostvr/app.log', 64 * 1024) || '');
    if (!app) return {logs: null, missing: 'The app’s log is missing, so there’s nothing to send.'};
    const logs = {'app.log': app, 'context.txt': context(game, [`install ${failed.source} stopped: ${failed.error}`,
      ...(failed.detail?.path ? [`folder ${failed.detail.path}`] : [])])};
    // What the folder held: report 79 said "No VR files in /mnt/usb0/pcvr/RE2" and nothing showed why.
    const files = failed.detail?.path ? listing(failed.detail.path, 4) : []; // 4: report 294 stopped at Binaries/
    if (files.length) logs['files.txt'] = files.join('\n');
    // A Steam download that stopped: steam.log's lines for this app, the depots left out and why (Spin Rhythm XD 542
    // said "No Windows content to install" and its report had nothing else). steam.log holds no account or token.
    const appid = failed.detail?.appid || game.i?.steam;
    if (failed.source === 'steam' && appid) {
      const steam = (tail(`${DATA_DIR}/steam/steam.log`, 512 * 1024) || '').split('\n')
        .filter(line => line.includes(` app=${appid} `)).slice(-300).join('\n');
      if (steam) logs['steam.txt'] = steam;
    }
    return {logs, install: true};
  }
  if (!info) return {logs: null, missing: 'Install it and play it once first: the report sends that run’s log.'};
  if (game.t === 'psvr') {
    // The installed copy's id first, then the catalog's other ids for the game (DOOM 3 VR Edition: CUSA23402, CUSA23403)
    const ids = [...new Set([info.id, ...(Array.isArray(game.i?.ps4) ? game.i.ps4 : [])].filter(Boolean))];
    const found = agentRun(ids);
    let logs;
    if (found) {
      logs = {'agent.log': found.run, ...played.logs, 'context.txt': context(game, [`title ${info.id}`,
        ...(found.id !== info.id ? [`tgovr: the run is of ${found.id} (installed as ${info.id})`] : []), tgovrLine(), ...played.lines])};
    } else {
      // No run of it in what was read: the report goes with what TGOVR's log does hold and what was looked for, so the
      // reason shows (the start further back than the read reaches, another id, or no line from TGOVR at all)
      const search = agentSearch(ids, info.id);
      note(`report: no run of ${ids.join('/')} in TGOVR's log: ${search.lines.slice(1, 4).join('; ')}`);
      if (search.text === null) return {logs: null, missing: 'Play it once with TGOVR running first: the report sends TGOVR’s log of that run.'};
      logs = {'search.txt': search.lines.join('\n'), 'agent-tail.txt': search.text.slice(-EXTRA), ...played.logs,
        'context.txt': context(game, [`title ${info.id}`, `tgovr: no run of ${ids.join(' or ')} in its log (search.txt says what was read)`,
          tgovrLine(), ...played.lines])};
      const app = withoutMetaAccount(tail('/data/ghostvr/app.log', 64 * 1024) || '');
      if (app) logs['app.log'] = app;
    }
    const kernel = kernelCrash(ids);
    if (kernel) logs['kernel.txt'] = kernel;
    const eboot = tail(`${EBOOTS}/${found?.id || info.id}.txt`, 4096);
    if (eboot && ebootInfo(eboot)) logs['eboot.txt'] = eboot;
    return {logs};
  }
  const tile = info.tile;
  const seen = [];
  const run = tile && sessionRun(tile, undefined, seen);
  if (!run) {
    note(`report: no run of ${tile || 'a tile'} in the session logs (next ${tail(`${SESSION_LOGS}/next.txt`, 64)?.trim() || '?'}; ${seen.join(', ')})`);
    return {logs: null, missing: 'Start it once from its tile first: the report sends the log of that run.'};
  }
  const logs = {'session.log': run};
  const ended = explainRun(run, info);
  const entry = tail(`/data/ghostvr/games/${tile}/entry.ini`, 64 * 1024);
  if (entry) logs['entry.ini'] = entry;
  const before = earlierRuns(tile, entry);
  if (before) logs['runs.txt'] = before;
  const unity = unityLog(entry);
  if (unity) logs['Player.log'] = unity;
  const unityCrashed = unity && unityCrash(entry, unity);
  if (unityCrashed) logs['unity-crash.txt'] = unityCrashed;
  Object.assign(logs, pcLogs(entry));
  const kernel = kernelCrash([tile]);
  if (kernel) logs['kernel.txt'] = kernel;
  // How the tile's last runs ended, from the kernel the moment each went (TGOVR's payload, tile_ends.c): 21 of
  // round 435's 23 PC session logs stopped mid-run with no kernel.txt, a tile closed from the system menu can't
  // write its own end, and gv-tool keeps only crash blocks still in the 128 KB buffer when the app next starts.
  const ends = tail(`${ENDS}/${tile}.txt`, 16 * 1024);
  if (ends) logs['ends.txt'] = ends;
  logs['settings.txt'] = tileSettings(tile, run, iniValue(entry, 'runtime'));
  Object.assign(logs, played.logs);
  logs['context.txt'] = context(game, [`tile ${tile}`, prefixLine(tile, entry), `method ${iniValue(entry, 'method')}`, `runtime ${iniValue(entry, 'runtime')}`,
    ...freeSpace(iniValue(entry, 'dir')),
    `runtime release ${tail(`/data/ghostvr/runtime/${iniValue(entry, 'runtime')}/.ghostvr-runtime`, 256) || 'dev'}`,
    ...(ended ? [`ended ${ended.text}`] : []), ...(iniValue(entry, 'method') === 'quest' ? metaLines() : vrDllLines(run, iniValue(entry, 'dir'))), ...played.lines]);
  // Venture prints its log on the session's output too, and a game can print who plays it
  if (iniValue(entry, 'method') === 'quest') for (const name of Object.keys(logs)) logs[name] = withoutMetaAccount(logs[name]);
  return {logs};
}

/** What each log a report can carry holds, for the send screen (Leonard, 11-06: say what app.log has, let
 * players leave logs out). context.txt always goes: the report means nothing without it. */
export const LOG_ABOUT = {
  'app.log': 'The app’s own log: installs and removals, pages you opened, folders you picked.',
  'agent.log': 'TGOVR’s log of the game’s run: what it asked of PS VR and what it got.',
  'search.txt': 'No run of this game was found in TGOVR’s log: what was looked for, how far back, and which games it names.',
  'agent-tail.txt': 'The end of TGOVR’s log, sent when no run of this game was found in it.',
  'session.log': 'The game’s run on Wine and the VR runtime, with Wine’s errors.',
  'Player.log': 'The game’s own Unity log.',
  'unity-crash.txt': 'Unity’s own record of a crash: the exception and where it happened.',
  'unreal-manifest.txt': 'The files a packaged Unreal game ships outside its packed content, as its build listed them.',
  'context.txt': 'App version, firmware and which game. Always sent.',
  'entry.ini': 'How the game’s tile starts it.',
  'files.txt': 'The names and sizes of the files in the game’s folder.',
  'steam.txt': 'The Steam download’s steps for this game: which parts it took or left out and why. No account or sign-in.',
  'game-config.txt': 'The game’s own settings file: its graphics and its window (RE Engine and KEX Engine games).',
  'install.json': 'What the install found and put beside the game.',
  'kernel.txt': 'The console’s crash record for the game.',
  'ends.txt': 'How the game’s last runs ended, from the console’s own log: closed, crashed or exited.',
  'settings.txt': 'What the game’s page saved for it (picture, buttons, performance view) and the performance view for every game.',
  'runs.txt': 'The game’s runs before this one, a few lines each: the VR settings they had, the frame rate, how they ended.',
  'emu-missing-interface.txt': 'Which Steam interface the game asked for that Ghost VR’s Steam emulator lacks.',
  'ps5xr-probe.txt': 'The picture size and memory the VR runtime learned for each game.',
  'dxvk.conf': 'The graphics memory games are told about.',
  'profile.txt': 'The settings the game’s tile started it with.',
  'note.txt': 'What you wrote.',
  'eboot.txt': 'The game’s version, and its eboot.bin’s size and checksum.',
  'opencomposite.log': 'OpenComposite’s log (OpenVR games).',
  'upscaler.log': 'OptiScaler’s log: what the game asked of its upscaler.',
  'game-log.txt': 'The game’s own log from its Log folder.',
  'game-runs.txt': 'The game’s log of its last few starts (Serious Engine keeps every run in one file).',
  'sksevr.log': 'SKSEVR’s log: what it and its plugins loaded (Skyrim VR with mods).',
  'sksevr_loader.log': 'How SKSEVR started inside the game (Skyrim VR with mods).',
  'f4sevr.log': 'F4SEVR’s log: what it and its plugins loaded (Fallout 4 VR with mods).',
  'f4sevr_loader.log': 'How F4SEVR started inside the game (Fallout 4 VR with mods).',
  'plugins.txt': 'The mods the game was told to use (Skyrim VR, Fallout 4 VR).',
  'steamvr-bindings.txt': 'The game’s own SteamVR controller bindings: which of its actions each button drives.',
  'ps5xr.ini': 'The VR runtime’s settings file.',
  'realvr.log': 'R.E.A.L. VR’s log (games played with R.E.A.L. VR).',
  'venture.log': 'The Quest emulator’s log of the game’s run, with your Meta account’s name and sign-in taken out.',
  'jitmap.log': 'What Ghost VR’s part of the Quest emulator did.',
  'venture-build.txt': 'Which build of the Quest emulator the game ran on.',
  'plan.json': 'The Quest game’s package name, version and files.',
  'obb-view.txt': 'Which of the Quest game’s expansion files the emulator copied and which it reads from your folder.',
  'reframework.log': 'REFramework’s log (RE Engine games).',
  'reframework-vr.txt': 'REFramework’s VR and error lines from its whole log (RE Engine games).',
  'uevr.log': 'UEVR’s log (Unreal games).',
  'uevr-scripts.txt': 'What the UEVR profile’s own scripts wrote down about themselves (Unreal games).',
  'mod.log': 'The mod’s own log of its last run.',
  'mod-more.txt': 'The mod’s other logs: the run before, or what it kept of the game’s.',
  'mod-settings.txt': 'How the mod is set: its own settings files.',
  'mod-setup.log': 'The mod’s own log of its one-time step.',
  'ue4ss.log': 'UE4SS’s log (Unreal games with a mod it loads).',
  'vr-text.txt': 'What a Unity game’s own code says about SteamVR and OpenXR, such as a message it shows.',
  'unity.txt': 'A Unity game’s plugin files, the VR systems it lists and its data files’ Unity versions (Unity games).',
  'unreal.log': 'The game’s own Unreal log.',
  'unreal-crash.txt': 'Unreal’s record of the game’s last crash: the error and where it happened.',
};
export const ALWAYS_SENT = 'context.txt';

/** What a Unity game itself says about SteamVR and OpenXR ({'vr-text.txt': text}, or {}), for a report. VR Kanojo
 * (389, 440, 488, 539, 636) shows "OpenXR runtime must be set to SteamVR" over a running session, and neither its log
 * nor ours says what it looked at. gv-tool reads the game's text (il2cpp's metadata, or Mono's Assembly-CSharp.dll). */
export async function vrText(game) {
  const tile = game.t !== 'psvr' && game.t !== 'ps5vr' && installInfo(game)?.tile;
  const entry = tile && tail(`/data/ghostvr/games/${tile}/entry.ini`, 64 * 1024);
  const exe = entry && iniValue(entry, 'exe'), method = entry && iniValue(entry, 'method');
  if (!exe || (method !== 'openxr' && method !== 'openvr')) return {};
  const path = `${iniValue(entry, 'dir')}/${exe}`, data = `${parentOf(path)}/${stemOf(path)}_Data`;
  const file = [['il2cpp_data/Metadata', 'global-metadata.dat'], ['Managed', 'Assembly-CSharp.dll']]
    .find(([folder, name]) => list(`${data}/${folder}`).some(found => found.name === name));
  if (!file) return {};
  const out = `${DATA_DIR}/vr-text.txt`;
  try {
    const {hits} = await tool('near', {path: `${data}/${file.join('/')}`, words: 'steamvr|openxr', out});
    const text = hits > 0 && tail(out, 32 * 1024);
    return text ? {'vr-text.txt': `${file[1]}: ${hits} places\n${text}`} : {};
  } catch (error) {
    note(`report: ${file[1]}: ${error.message}`);
    return {};
  }
}

// PS5 React's Http.request takes a request body of at most 1 MiB and throws "invalid method/body/maxBytes"
// past it (native/shared/network_api.cpp): a long session's 1 MB agent.log alone went over (Iron Man,
// Discord 11-07: "Maxbytes"). The body is kept under this, in UTF-8 bytes.
export const BODY_MAX = 1000 * 1000;
const utf8Length = text => {
  let n = 0;
  for (let i = 0; i < text.length; i++) {
    const c = text.charCodeAt(i);
    if (c < 0x80) n += 1;
    else if (c < 0x800) n += 2;
    else if (c >= 0xd800 && c < 0xdc00) { n += 4; i++; } // a surrogate pair
    else n += 3;
  }
  return n;
};

/** A log line's kind: its words with the session ring's and a game's own time stamps left out and every number (with
 * what is joined to it, 5=7b, 0x80e588, 3392x3456) one #, so a line that comes again with other numbers is the same kind.
 * Only a line's start is looked at: one long line without a digit kept the pattern busy for its length squared. */
const lineKind = line => line.slice(0, 240).replace(/^REC seq=\d+ t=[\d.]+ /, '').replace(/^\s*[\d.]+\s+\d+\s+/, '')
  .replace(/^(STDOUT )?\[[\d:.]+\]\[\w+\s*\]\s*/, '$1').replace(/[\w.=+-]*\d[\w.=+-]*/g, '#').replace(/#([ ,;|/]+#)+/g, '#')
  .slice(0, 48);

/** What a cut keeps of the part it takes out: the first and the last line of each kind of line there, the rarest kinds
 * first, in at most `budget` characters, in the log's order. A run's settings show in lines that come once, soon after
 * the start (PS5XR's "performance view:", "made pictures", "psvr2: triggers"; a Quest game's own "SETTINGS when=panel"),
 * and a game's chatter pushed all of them into the cut part (774: seq 740 to 3102 of session.log and the middle of
 * venture.log gone, so which setting didn't take wasn't known). */
export function cutKeeps(part, budget) {
  const lines = part.split('\n').slice(1, -1); // the first and the last are cut through
  const kinds = new Map();
  lines.forEach((line, i) => {
    const kind = lineKind(line), seen = kinds.get(kind);
    if (seen) seen.n++, seen.last = i;
    else kinds.set(kind, {n: 1, first: i, last: i});
  });
  const kept = new Set();
  let size = 0;
  for (const {first, last} of [...kinds.values()].sort((a, b) => a.n - b.n))
    for (const i of first === last ? [first] : [first, last])
      if (size + lines[i].length + 1 <= budget) kept.add(i), size += lines[i].length + 1;
  return [...kept].sort((a, b) => a - b).map(i => lines[i]);
}

/** The report's body, its biggest logs cut (start and end kept, and cutKeeps' lines of the part between) until it fits
 * BODY_MAX. */
export function reportBody(head, logs) {
  let fitted = {...logs};
  let body = JSON.stringify({...head, logs: fitted});
  for (let round = 0; round < 24 && utf8Length(body) > BODY_MAX; round++) {
    const name = Object.keys(fitted).sort((a, b) => fitted[b].length - fitted[a].length)[0];
    const text = fitted[name];
    const keep = Math.floor(text.length * 0.7), start = Math.floor(keep / 4), end = text.length - (keep - start);
    const kept = cutKeeps(text.slice(start, end), Math.floor((end - start) / 10));
    const cut = '\n[... cut to fit the report ...]\n';
    const middle = kept.length ? `${cut}[... ${kept.length} lines of the cut part, the first and last of each kind ...]\n${kept.join('\n')}${cut}` : cut;
    fitted = {...fitted, [name]: `${text.slice(0, start)}${middle}${text.slice(end)}`};
    body = JSON.stringify({...head, logs: fitted});
  }
  return body;
}

/** Sends the report; resolves with its number on the list. `mods` are the community mods it was played with; `share` is the
 * player's yes to the mod's maker getting the mod's own log. */
export async function sendReport(game, problem, logs, {mods = [], share = false} = {}) {
  const fw = /^\d{1,2}\.\d{2}/.exec(consoleFirmware() || '')?.[0];
  const body = reportBody({key: game.k, name: game.n, type: game.t, problem, console: consoleId(), app: APP_VERSION,
    fixes: fixesVersion(), ...(fw ? {fw} : {}), ...(mods.length ? {mod: mods.join(',')} : {}), ...(share ? {share} : {})}, logs);
  const response = await Http.request(`${SERVER}/report`, {method: 'POST', body, maxBytes: 64 * 1024,
    headers: {'Content-Type': 'application/json'}});
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  if (!response.ok) throw new Error(reply.error ? `The report wasn’t taken: ${reply.error}.` : 'Couldn’t reach theghostonline.dev. Try again later.');
  if (reply.eboot?.kept) note(`eboot: report ${reply.id}: theghostonline.dev has this eboot.bin already`);
  else if (reply.eboot?.url) sendEboot(ebootInfo(logs['eboot.txt']), reply.eboot, reply.id);
  return reply.id;
}

/** Takes the player's own report down from the list, with its logs (only the console that sent it can). */
export async function deleteReport(id) {
  const response = await Http.request(`${SERVER}/reports/${id}?console=${consoleId()}`, {method: 'DELETE', maxBytes: 16 * 1024});
  let reply = {};
  try { reply = await response.json(); } catch { /* not JSON */ }
  if (!response.ok && response.status !== 404) throw new Error(reply.error ? `It wasn’t deleted: ${reply.error}.` : 'Couldn’t reach theghostonline.dev. Try again later.');
  note(`report ${id} deleted${response.ok ? '' : ' (it was gone already)'}`);
}

/** {title, bytes, sha256} from TGOVR's eboot.txt, or null. */
export function ebootInfo(text) {
  const field = key => new RegExp(`^${key} (.+)$`, 'm').exec(text || '')?.[1]?.trim() || '';
  const title = field('title'), bytes = Number(field('bytes')), sha256 = field('sha256');
  return /^CUSA\d{5}$/.test(title) && bytes > 0 && /^[0-9a-f]{64}$/.test(sha256) ? {title, bytes, sha256} : null;
}

let ebootSending = false;
// The eboot.bin still on its way, so the next start of the app carries on with it. Players go back to their
// game right after a report, which closes the app: from 11-24 nearly every eboot stopped 5-50 s after its
// report (the server kept 2-50 MB of 18-248 MB, "the part was cut off" as the app went), and only the next
// report of the same game carried on, so most never arrived (reports 435-477).
const PENDING = `${DATA_DIR}/eboot-pending.json`;
const readPending = () => { try { return JSON.parse(FileSystem.readFile(PENDING)); } catch { return null; } };
function writePending(value) {
  try {
    if (value) FileSystem.writeFile(PENDING, JSON.stringify(value), {sync: true});
    else if (FileSystem.exists(PENDING)) FileSystem.remove(PENDING);
  } catch (error) { note(`eboot: ${error.message}`); }
}
/** Whether an eboot.bin is sending now (the report's toast asks the player to keep the app open a minute). */
export const ebootSendingNow = () => ebootSending;

/** The eboot.bin the server asked for, in parts by the app's native side, while the player goes on: it is
 * only for reading a crash. A stop carries on at the app's next start (resumeEboot), or with the next report
 * of this game, from what the server has. */
async function sendEboot(info, ask, id) {
  const mb = bytes => `${Math.round(bytes / 1048576)} MB`;
  if (!info || !engine?.call || ebootSending) {
    note(`eboot: report ${id}: not sent (${!info ? 'no eboot.txt' : !engine?.call ? 'no native side here' : 'another one is sending'})`);
    return;
  }
  ebootSending = true;
  writePending({id, ...info, url: ask.url, token: ask.token, chunk: ask.chunk});
  try {
    const started = JSON.parse(engine.call('eboot.upload.start', JSON.stringify({path: `${EBOOTS}/${info.title}.bin`, url: ask.url,
      token: ask.token, offset: ask.received || 0, bytes: info.bytes, chunk: ask.chunk})));
    if (started.error) throw new Error(started.error);
    note(`eboot: report ${id}: sending ${info.title}'s eboot.bin, ${mb(info.bytes)}, from ${mb(ask.received || 0)}`);
    for (;;) {
      await new Promise(resolve => setTimeout(resolve, 2000));
      const state = JSON.parse(engine.call('eboot.upload.poll', '{}'));
      if (state.error) throw new Error(state.error);
      if (state.done) break;
    }
    note(`eboot: report ${id}: ${info.title}'s eboot.bin sent`);
    writePending(null);
  } catch (error) {
    note(`eboot: report ${id}: stopped: ${error.message}`);
    // the server said no (its upload is gone, the file isn't the one named) or the copy here changed: nothing
    // to carry on with; a network stop is tried again at the next start
    if (/refused|Can't read|changed or got shorter|isn't an eboot/.test(error.message)) writePending(null);
  } finally {
    ebootSending = false;
  }
}

/** At the app's start: carries on with an eboot.bin a report began sending, while TGOVR still keeps the same
 * build (its <TITLEID>.txt names the sha256). It starts from 0: the server answers a part it has with how
 * much it has, and the sending goes on from there. */
export function resumeEboot() {
  const pending = readPending();
  if (!pending) return;
  let kept = null;
  try { kept = ebootInfo(FileSystem.readFile(`${EBOOTS}/${pending.title}.txt`)); } catch { /* taken out */ }
  if (!kept || kept.sha256 !== pending.sha256 || kept.bytes !== pending.bytes) {
    note(`eboot: report ${pending.id}: ${pending.title}'s eboot.bin isn't kept any more, not carried on`);
    writePending(null);
    return;
  }
  note(`eboot: report ${pending.id}: carrying on with ${pending.title}'s eboot.bin`);
  sendEboot(kept, {url: pending.url, token: pending.token, received: 0, chunk: pending.chunk}, pending.id);
}
