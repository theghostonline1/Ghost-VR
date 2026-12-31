// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// How big the interface is and what colours its chrome has. The build compiles every className to a style made for
// 1280 logical pixels across and the Night theme, and hands each file's styles to adapt() once (tailwind.config.js
// `adapt`), which fits them to the player's choice. A new choice refits them all in place; index.jsx then draws the
// app again from its root. Numbers written in a style go through px(), colours through COLOR or tint().
import {prefs, setPref} from '../data/state.js';
import {TEXT_SIZES, TITLE_SIZES} from './sizes.js';
import {WIDTH, HEIGHT, GROW, PER_UNIT as BASE} from './resolution.js';   // BASE: render pixels to a logical one at size Large

export const SIZES = {
  small: {label: 'Small', scale: 0.78},
  medium: {label: 'Medium', scale: 0.88},
  large: {label: 'Large', scale: 1},
};

// Night's own colours, as tailwind.config.js has them.
const NIGHT = {ink: '#070a15', panel: '#0e1428', raised: '#18213c', lifted: '#26335a', line: '#2c3a60',
  muted: '#93a1c4', soft: '#c9d3ec', snow: '#f4f7ff', accentLo: '#3f55d8', accent: '#5f7dff', accentHi: '#8fb0ff'};

const PANE = '#d5ddff';   // `pane` in tailwind.config.js: the light rim of a row in focus

/** `night`: whether the backdrop draws the night picture; `wash`: a colour laid over it. */
export const THEMES = {
  night: {label: 'Night', night: true, colors: NIGHT},
  black: {label: 'Black', night: false, colors: {...NIGHT, ink: '#000000', panel: '#0b0b0e', raised: '#16161b', lifted: '#26262e',
    line: '#30303a', muted: '#9a9aa8', soft: '#d0d0da', snow: '#ffffff'}},
  plum: {label: 'Plum', night: true, wash: '#2a0b3a8c', colors: {...NIGHT, ink: '#0f0716', panel: '#1b0f29', raised: '#2a193e', lifted: '#40285c',
    line: '#4a3168', muted: '#ab98c6', soft: '#ddd0ee', snow: '#fbf6ff', accentLo: '#8a3fd0', accent: '#b06bff', accentHi: '#d0a8ff'}},
  pine: {label: 'Pine', night: true, wash: '#04261e94', colors: {...NIGHT, ink: '#04100e', panel: '#0a1d1a', raised: '#122d29', lifted: '#1e4640',
    line: '#27534b', muted: '#8bb0a7', soft: '#c7e0da', snow: '#f1fffb', accentLo: '#0f8f74', accent: '#1fb893', accentHi: '#74e6c9'}},
};

/** Accents a player can fix; 'game' follows the focused game. */
export const ACCENTS = {
  game: {label: 'The game’s'},
  blue: {label: 'Blue', color: '#5f7dff'}, cyan: {label: 'Cyan', color: '#22c3dd'}, green: {label: 'Green', color: '#35c27a'},
  gold: {label: 'Gold', color: '#e0a422'}, rose: {label: 'Rose', color: '#f0528f'}, violet: {label: 'Violet', color: '#9a6bff'},
};

const SMALLEST = 15;   // render px: below this a TV across the room loses the letters

let scale = 1;
let palette = new Map();   // Night's colour -> the theme's
/** The screen in logical pixels at the size chosen: bigger as the interface gets smaller. */
export const view = {w: 1280, h: 720};
export const COLOR = {white: '#ffffff', good: '#4cc38a', bad: '#ff5d73', warn: '#f5b82e', gold: '#ffcb45'};

/** A colour in its palest shade: the light a pane has when it's the chosen one, or in focus. */
export function paleOf(hex, white = 0.82) {
  const n = parseInt(hex.slice(1, 7), 16);
  return `#${[(n >> 16) & 255, (n >> 8) & 255, n & 255].map(c => Math.round(c + (255 - c) * white).toString(16).padStart(2, '0')).join('')}`;
}
/** `share` of colour a in colour b. */
export function mix(a, b, share) {
  const [m, n] = [a, b].map(hex => parseInt(hex.slice(1, 7), 16));
  return `#${[16, 8, 0].map(bit => Math.round(((m >> bit) & 255) * share + ((n >> bit) & 255) * (1 - share)).toString(16).padStart(2, '0')).join('')}`;
}
/** What is written on a pane. */
export const PANE_INK = '#0b1226';

/** Logical px to render px. */
export const px = value => Math.round(value * BASE * scale);
/** A colour of the chrome in the theme's own, its alpha kept. Anything else comes back as it is. */
export function tint(color) {
  if (typeof color !== 'string' || color[0] !== '#' || color.length < 7) return color;
  const to = palette.get(color.slice(0, 7).toLowerCase());
  return to ? to + color.slice(7) : color;
}

/** The baked size nearest to a compiled size at the scale chosen; small text shrinks less than the rest. */
export function fontSize(size, family = '') {
  const wanted = Math.max(size * scale, Math.min(size, SMALLEST)) * GROW, sizes = /Outfit/.test(family) ? TITLE_SIZES : TEXT_SIZES;
  let best = sizes[0];
  for (const one of sizes) if (Math.abs(one - wanted) < Math.abs(best - wanted)) best = one;
  return best;
}

const LENGTHS = new Set(['width', 'height', 'minWidth', 'minHeight', 'maxWidth', 'maxHeight', 'left', 'top', 'right', 'bottom',
  'margin', 'marginLeft', 'marginRight', 'marginTop', 'marginBottom', 'marginHorizontal', 'marginVertical',
  'padding', 'paddingLeft', 'paddingRight', 'paddingTop', 'paddingBottom', 'paddingHorizontal', 'paddingVertical',
  'gap', 'rowGap', 'columnGap', 'borderRadius', 'borderTopLeftRadius', 'borderTopRightRadius', 'borderBottomLeftRadius',
  'borderBottomRightRadius', 'letterSpacing', 'flexBasis']);
const BORDERS = new Set(['borderWidth', 'borderTopWidth', 'borderBottomWidth', 'borderLeftWidth', 'borderRightWidth']);
// The build compiles for a 1920 × 1080 render (app.json); a start for the loft grows what it made (resolution.js).
const COMPILED = {width: 1920, height: 1080, minWidth: 1920, minHeight: 1080, maxWidth: 1920, maxHeight: 1080};
const SCREEN = {width: WIDTH, height: HEIGHT, minWidth: WIDTH, minHeight: HEIGHT, maxWidth: WIDTH, maxHeight: HEIGHT};

function fit(style) {
  const out = {}, scaled = scale * GROW;
  for (const [key, value] of Object.entries(style)) {
    if (typeof value === 'string') out[key] = tint(value);
    else if (key === 'fontSize') out[key] = fontSize(value, style.fontFamily);
    else if (key === 'lineHeight') out[key] = Math.round(style.fontSize ? value * fontSize(style.fontSize, style.fontFamily) / style.fontSize : value * scaled);
    else if (typeof value === 'number' && LENGTHS.has(key)) {
      out[key] = value === COMPILED[key] ? SCREEN[key] : value >= 9000 ? value : key === 'letterSpacing' ? value * scaled : Math.round(value * scaled);
    } else if (typeof value === 'number' && BORDERS.has(key)) out[key] = value ? Math.max(1, Math.round(value * scaled)) : 0;
    else if (key === 'backgroundGradient') out[key] = {...value, stops: value.stops.map(stop => ({...stop, color: tint(stop.color)}))};
    else if (key === 'transform') out[key] = value.map(one => ('translateX' in one ? {translateX: Math.round(one.translateX * scaled)}
      : 'translateY' in one ? {translateY: Math.round(one.translateY * scaled)} : one));
    else out[key] = value;
  }
  return out;
}

const files = [];   // [what the build compiled, what the elements read]
export function adapt(styles) {
  const live = styles.map(fit);
  files.push([styles, live]);
  return live;
}

export const sizeKey = () => (SIZES[prefs.uiSize] ? prefs.uiSize : 'medium');
export const themeKey = () => (THEMES[prefs.theme] ? prefs.theme : 'night');
export const accentKey = () => (ACCENTS[prefs.accent] ? prefs.accent : 'game');
export const theme = () => THEMES[themeKey()];
/** The accent the player fixed, or null while it follows the game. */
export const ownAccent = () => ACCENTS[accentKey()].color || null;

function settle() {
  scale = SIZES[sizeKey()].scale;
  view.w = Math.round(1280 / scale);
  view.h = Math.round(720 / scale);
  const {colors} = theme();
  Object.assign(COLOR, colors, {glass: `${colors.raised}a8`, glassHi: `${colors.lifted}e6`, glassLo: `${colors.panel}99`, pane: paleOf(ownAccent() || colors.accent, 0.74)});
  palette = new Map([...Object.entries(NIGHT).map(([name, color]) => [color, colors[name]]), [PANE, COLOR.pane]]);
}
settle();

let version = 0;
const listeners = new Set();
export const lookVersion = () => version;
export const subscribeLook = listener => { listeners.add(listener); return () => listeners.delete(listener); };

/** Keeps a choice (uiSize, theme or accent) and refits everything to it. */
export function setLook(key, value) {
  if (prefs[key] === value) return;
  setPref(key, value);
  settle();
  for (const [styles, live] of files) styles.forEach((style, i) => { live[i] = fit(style); });
  version += 1;
  for (const listener of listeners) listener();
}
