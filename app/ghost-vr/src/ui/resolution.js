// SPDX-License-Identifier: GPL-3.0-or-later
// React renders once at this resolution. TV scanout stays 1920 × 1080.
// Keep the original, pixel-authored artwork at its designed angular size.
export const WIDTH = 2880;
export const HEIGHT = 1620;
export const PER_UNIT = WIDTH / 1280;
export const fromHD = value => Math.round(value * WIDTH / 1920);
