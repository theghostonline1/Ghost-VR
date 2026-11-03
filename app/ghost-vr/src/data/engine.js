// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The line to gv-tool, the part of Ghost VR that isn't JavaScript (engine/gv_tool.c). On the console
// the app's eboot sends it to the payload loader (globalThis.__ghostvr, engine/gv_bridge.cpp); in the
// desktop preview tests/app/dev_bridge.py runs the same program built for the Mac, so a preview
// install does the real work on real files.
import {Http} from '@ps5-react/core';

const bridge = globalThis.__ghostvr || null;
const DEV = 'http://127.0.0.1:9787';
const POLL_MS = 200;

const request = (verb, args) => ['GVT1', verb,
  ...Object.entries(args).map(([key, value]) => `${key}=${String(value).replace(/[\r\n]+/g, ' ')}`), '', ''].join('\n');

const later = ms => new Promise(resolve => { setTimeout(resolve, ms); });

async function pollDev(id) {
  const response = await Http.request(`${DEV}/poll/${id}`);
  return response.json();
}

async function startDev(text) {
  let response;
  try {
    response = await Http.request(`${DEV}/start`, {method: 'POST', body: text});
  } catch {
    throw new Error('Start tests/app/dev_bridge.py for the preview’s tool');
  }
  return (await response.json()).id;
}

/** Runs one tool request. Resolves with its answer; rejects with the reason it gives.
 * onProgress(done, total) follows it; onReady() fires on its "ready" line. */
export async function tool(verb, args = {}, {onProgress = null, onReady = null} = {}) {
  const text = request(verb, args);
  let id;
  if (bridge) {
    id = bridge.start(text);
    if (!id) throw new Error('Ghost VR’s tool didn’t start');
  } else {
    id = await startDev(text);
  }
  for (;;) {
    const reply = bridge ? JSON.parse(bridge.poll(id) || '{"done":true,"lines":[]}') : await pollDev(id);
    for (const line of reply.lines) {
      if (line.startsWith('ok')) return JSON.parse(line.slice(2).trim() || '{}');
      if (line.startsWith('fail')) throw new Error(line.slice(4).trim());
      if (line === 'ready') onReady?.();
      else if (line.startsWith('p ') && onProgress) {
        const [done, total] = line.slice(2).split(' ').map(Number);
        onProgress(done, total);
      }
    }
    if (reply.done) throw new Error('Ghost VR’s tool stopped answering');
    await later(POLL_MS);
  }
}
