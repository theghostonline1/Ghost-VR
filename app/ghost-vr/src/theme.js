// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The VR types the library sorts games into. Each has a colour (tailwind.config.js has the same
// values as classes): the card band, focus ring, glows and the controller's light follow it. PS VR2
// is white like a PS5 box's band, so what sits on it is dark (ink).

export const TYPE_ORDER = ['psvr', 'ps5vr', 'openvr', 'openxr', 'uevr', 'refw', 'realvr', 'mod', 'quest', 'other'];

// The lists Home's shelves and the Library's sidebar show: one per VR type, except that the few VR mods share
// UEVR's list (Discord suggestion 12-12: six mods didn't need a list of their own). Both are Flat2VR's ways
// into flat games. A game keeps its own type, band and colour; only the list is shared.
export const LIST_ORDER = ['psvr', 'ps5vr', 'openvr', 'openxr', 'uevr', 'refw', 'realvr', 'quest', 'other'];
export const LIST_TYPES = {uevr: ['uevr', 'mod']};

export const TYPES = {
  psvr: {label: 'PS VR', band: 'PS VR', color: '#3d7dff', rgb: [61, 125, 255], section: 'PS VR'},
  ps5vr: {label: 'PS VR2', band: 'PS VR2', color: '#ffffff', rgb: [255, 255, 255], section: 'PS VR2', ink: '#070a15'},
  openvr: {label: 'OpenVR', band: 'OPENVR', color: '#2bd46b', rgb: [43, 212, 107], section: 'OpenVR'},
  openxr: {label: 'OpenXR', band: 'OPENXR', color: '#18c6d0', rgb: [24, 198, 208], section: 'OpenXR'},
  uevr: {label: 'UEVR', band: 'UEVR', color: '#ff8a1f', rgb: [255, 138, 31], section: 'UEVR and VR mods'},
  refw: {label: 'REFramework', band: 'REFRAMEWORK', color: '#f04848', rgb: [240, 72, 72], section: 'REFramework'},
  realvr: {label: 'R.E.A.L. VR', band: 'R.E.A.L. VR', color: '#f0479a', rgb: [240, 71, 154], section: 'R.E.A.L. VR'},
  mod: {label: 'VR mod', band: 'VR MOD', color: '#c6e03a', rgb: [198, 224, 58], section: 'VR mods (Flat2VR)', ink: '#070a15'},
  quest: {label: 'Quest', band: 'QUEST', color: '#a77bff', rgb: [167, 123, 255], section: 'Quest'},
  other: {label: 'Other', band: 'OTHER', color: '#f5b82e', rgb: [245, 184, 46], section: 'More VR'},
};

// What the band says on a game of the "other" type, from why it is parked.
export const OTHER_BAND = {libovr: 'META', viveport: 'VIVEPORT', quest: 'QUEST', mod: 'MOD'};

export const typeOf = game => TYPES[game?.t] || TYPES.other;
/** The colour for words and icons on a type's colour. */
export const inkOf = type => type?.ink || '#ffffff';
/** The same for any '#rrggbb' colour: dark on a light colour, white otherwise. */
export function inkOn(hex, limit = 186) {
  const n = parseInt(String(hex).slice(1, 7), 16);
  return 0.299 * ((n >> 16) & 255) + 0.587 * ((n >> 8) & 255) + 0.114 * (n & 255) > limit ? '#070a15' : '#ffffff';
}
export const bandOf = game => (game?.t === 'other' && OTHER_BAND[game.w]) || typeOf(game).band;

export const STATUS = {
  works: {label: 'Works', tone: 'good'},
  fails: {label: 'Doesn’t work', tone: 'bad'},
  untested: {label: 'Not tried yet', tone: 'muted'},
  parked: {label: 'On hold', tone: 'warn'},
};

export const WHY = {
  libovr: 'Uses the Oculus SDK only',
  quest: 'Quest game, needs the Quest emulator',
  viveport: 'Viveport game, add your own copy',
  mod: 'Uses a community mod Ghost VR doesn’t install',
  noid: 'Not in the PlayStation title list',
};

export const CONTROLLERS = {ds4: 'DualShock 4', move: 'Move (Sense)', move_opt: 'Move optional', aim: 'Aim (Sense)',
  mc: 'Motion controllers', pad: 'Gamepad', kbm: 'Keyboard and mouse'};

/** '#rrggbb' + alpha 0..1 as '#rrggbbaa'. */
export function alpha(hex, a) {
  return hex + Math.round(Math.max(0, Math.min(1, a)) * 255).toString(16).padStart(2, '0');
}

/** Mixes '#rrggbb' toward another colour by k (0..1). */
export function mix(hex, target, k) {
  const a = parseInt(hex.slice(1), 16), b = parseInt(target.slice(1), 16);
  const c = [16, 8, 0].map(shift => Math.round(((a >> shift) & 255) + ((((b >> shift) & 255) - ((a >> shift) & 255)) * k)));
  return `#${c.map(v => v.toString(16).padStart(2, '0')).join('')}`;
}

// No game in focus: the logo's own coating (app/tools/logo.py), once round and back to the start, so the ring has
// no seam.
const HOUSE = ['#46d4ff', '#4676ff', '#8e5cff', '#fa4aa8', '#ffb25c', '#46d4ff'];
// PS VR2's white: pearl to silver, so the white ghost on the mark still shows
const WHITE = ['#eeecf6', '#ffffff', '#b9b4cd', '#e4e1f0', '#8d88a7', '#eeecf6'];

const rgbOf = hex => [16, 8, 0].map(shift => (parseInt(hex.slice(1), 16) >> shift) & 255);

/** The art's colour when it's vivid enough to weave in; grey or near black art made the brand muddy. */
function vivid(art) {
  if (!/^#[0-9a-f]{6}$/i.test(art || '')) return null;
  const [r, g, b] = rgbOf(art);
  const hi = Math.max(r, g, b), lo = Math.min(r, g, b);
  if (hi < 70 || hi - lo < 50) return null;
  return hi < 140 ? mix(art, '#ffffff', 0.35) : art;
}

/**
 * Six colours for the brand pieces (tab ring, mark, wordmark): shades of the focused game's band
 * colour with its art's colour woven in when that's vivid, starting and ending alike; the app icon's
 * colours with no game. A PS VR2 game's colour is white, so its brand is white, whatever its art.
 */
export function paletteFor(game, art) {
  if (!game) return HOUSE;
  const base = typeOf(game).color;
  if (base.toLowerCase() === '#ffffff') return WHITE;
  const tint = vivid(art) || base;
  return [base, mix(tint, '#ffffff', 0.45), tint === base ? mix(base, '#000000', 0.3) : tint,
    mix(base, '#ffffff', 0.7), mix(tint, '#000000', 0.35), base];
}
