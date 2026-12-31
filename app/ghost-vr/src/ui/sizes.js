// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The sizes text is baked at, in render px (assets.config.js), and so the ones look.js picks from: a size in between
// would draw as its neighbour. The engine takes 16 a font: titles (Outfit) get the big ones, the rest (Inter) the small.
import {LOFT} from './resolution.js';

const TV_TITLES = [15, 17, 19, 21, 23, 25, 28, 31, 34, 38, 42, 46, 50, 55, 63, 72];
const TV_TEXT = [15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 26, 28, 30, 33, 38, 44];
// Half as big again. They aren't baked into the app but read from data/loft/fonts.bin (tools/loft/pack_fonts.mjs).
export const LOFT_TITLES = [23, 26, 29, 32, 35, 38, 42, 47, 51, 57, 63, 69, 75, 83, 95, 108];
export const LOFT_TEXT = [23, 24, 26, 27, 29, 30, 32, 33, 35, 36, 39, 42, 45, 50, 57, 66];
export const TITLE_SIZES = LOFT ? LOFT_TITLES : TV_TITLES;
export const TEXT_SIZES = LOFT ? LOFT_TEXT : TV_TEXT;
