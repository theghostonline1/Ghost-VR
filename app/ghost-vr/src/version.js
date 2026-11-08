// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The one version: app.json's, in the console's XX.YYY.ZZZ form (00.900.000 is 0.9.0). Settings
// shows it, and every report and It works press carries it, so the server can tell beta reports apart.
import app from '../app.json';

const [major, minor] = app.version.split('.').map(Number);
export const VERSION = `${major}.${Math.floor(minor / 100)}.${minor % 100}`;
export const BETA = true; // 1.0 was withdrawn the same morning (user 11-08): still a beta
export const VERSION_LABEL = BETA ? `${VERSION} Beta` : VERSION;
