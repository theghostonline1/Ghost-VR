// SPDX-License-Identifier: GPL-3.0-or-later
// How big React draws, in render px: 1920 × 1080 for the TV. A start for Twilight Loft (data/vrview.js) draws
// 2880 × 1620, since the panel in the loft is wider than a TV across the room; the TV itself still gets 1920 × 1080.
// The native side decides it before the first line of this runs and tells it in `screen`.
export const LOFT = globalThis.screen?.width === 2880;
export const WIDTH = LOFT ? 2880 : 1920;
export const HEIGHT = LOFT ? 1620 : 1080;
/** Render px to a logical one, of which there are 1280 across. */
export const PER_UNIT = WIDTH / 1280;
/** What was measured, painted or compiled for a 1920 render, at this one. */
export const GROW = WIDTH / 1920;
export const fromHD = value => (LOFT ? Math.round(value * GROW) : value);
