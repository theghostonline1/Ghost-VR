// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The one version: app.json's, in the console's XX.YYY.ZZZ form (00.900.000 is 0.9.0). Settings
// shows it, and every report and It works press carries it, so the server can tell versions apart.
import app from '../app.json';

const [major, minor] = app.version.split('.').map(Number);
export const VERSION = `${major}.${Math.floor(minor / 100)}.${minor % 100}`;
export const BETA = false; // 1.0 (user 11-15): the first full release
export const VERSION_LABEL = BETA ? `${VERSION} Beta` : VERSION;
/** The version as people say it: 1.0 rather than 1.0.0 (1.0.1 stays as it is). */
export const VERSION_NAME = VERSION.replace(/\.0$/, '');
