// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// FileSystem.remove as the console has it: one file or one empty folder. A folder with something in it, or a path that isn't
// there, is an error, and there is no `recursive`: that's removeTree. A stand-in that forgives either hides a real failure.
import {lstatSync, rmdirSync, unlinkSync} from 'node:fs';

export const remove = path => (lstatSync(path).isDirectory() ? rmdirSync(path) : unlinkSync(path));
