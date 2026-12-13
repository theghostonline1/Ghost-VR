// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// app/ghost-vr/src/data/net.js against a stand-in for ps5-react's network service: 8 tasks at once, requests and
// downloads together, a ninth refused with its real error. Discord 12-11/12-12 (N30RYU): lookups that never answered
// held every slot and each PC install stopped at "network.download .../runtime-kit028-1.zip: download/request queue
// is full (8 tasks); poll completed tasks".
import {dirname, join} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const source = join(dirname(fileURLToPath(import.meta.url)), '../../app/ghost-vr/src/data/net.js');
const {guardNetwork, queueFull} = await import(pathToFileURL(source).href);

let failed = 0;
const expect = (name, ok) => { console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}`); if (!ok) failed++; };
const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

function service() {
  const s = {active: 0, peak: 0, hang: new Set(), lookups: 0};
  const take = call => {
    if (s.active >= 8) throw new Error(`${call}: download/request queue is full (8 tasks); poll completed tasks`);
    s.active++;
    s.peak = Math.max(s.peak, s.active);
  };
  s.Http = {
    request(url, options = {}) {
      take('Http.request');
      if (/art/.test(url)) s.lookups++;
      return new Promise((resolve, reject) => {
        const finish = () => { s.active--; };
        if (/never/.test(url)) {
          // a lookup the network never answers: only a cancel (the signal) frees its slot
          options.signal?.addEventListener('abort', () => { finish(); reject(new Error('cancelled')); });
          s.hang.add(url);
          return;
        }
        setTimeout(() => { finish(); resolve({status: 200, ok: true, url}); }, 20);
      });
    },
  };
  s.Downloads = {
    enqueue({url, destination}) {
      take(`network.download ${destination}`);
      let release;
      const done = new Promise(resolve => { release = resolve; });
      const snapshot = {id: 7, destination, state: 'running'};
      setTimeout(() => { s.active--; release({destination, state: 'completed'}); }, 30);
      return {id: 7, done, cancel() {}, get snapshot() { return snapshot; }, subscribe(fn) { fn(snapshot); return () => {}; }};
    },
  };
  return s;
}

// 1. The 12-11 failure, without the guard: eight lookups that never answer, then Install.
{
  const s = service();
  for (let i = 0; i < 8; i++) s.Http.request(`https://art/never/${i}`).catch(() => {});
  let error = null;
  try { s.Downloads.enqueue({url: 'x', destination: '/data/ghostvr/downloads/runtime-kit028-1.zip'}); } catch (e) { error = e; }
  expect('without the guard: Install fails at once with "queue is full"', queueFull(error));
}

// 2. With it: lookups take at most four slots, so the download starts at once.
{
  const s = service();
  guardNetwork(s, {lookupTimeoutMs: 400, stepMs: 10});
  const lookups = [];
  for (let i = 0; i < 12; i++) lookups.push(s.Http.request(`https://art/never/${i}`).catch(e => e));
  await sleep(20);
  expect('lookups hold at most 4 slots however many are asked for', s.active === 4 && s.hang.size === 4);
  const task = s.Downloads.enqueue({url: 'x', destination: '/data/ghostvr/downloads/runtime-kit028-1.zip'});
  const result = await task.done;
  expect('with the guard: the download starts and completes', result.state === 'completed');
  const errors = await Promise.all(lookups);
  expect('a lookup the network never answers ends at its deadline', errors.every(e => e.timeout));
  expect('and frees its slot', s.active === 0);
}

// 3. A full queue (eight downloads running): a ninth waits as a queued task, then runs.
{
  const s = service();
  guardNetwork(s, {stepMs: 5});
  const first = Array.from({length: 8}, (_, i) => s.Downloads.enqueue({url: 'x', destination: `/d/${i}`}));
  const ninth = s.Downloads.enqueue({url: 'x', destination: '/d/9'});
  const seen = [];
  ninth.subscribe(snap => seen.push(snap.state));
  expect('the ninth download waits as "queued"', ninth.snapshot.state === 'queued' && seen[0] === 'queued');
  await Promise.all(first.map(t => t.done));
  const done = await ninth.done;
  expect('and runs once a slot is free', done.destination === '/d/9' && seen.includes('running'));
  expect('never more than 8 at once', s.peak <= 8);
}

// 4. A request with a body (a report upload) waits for a slot too, and keeps no deadline of ours.
{
  const s = service();
  guardNetwork(s, {stepMs: 5});
  const busy = Array.from({length: 8}, (_, i) => s.Downloads.enqueue({url: 'x', destination: `/b/${i}`}));
  const response = await s.Http.request('https://server/report', {method: 'POST', body: '{}'});
  expect('an upload that found the queue full waits and goes through', response.ok);
  await Promise.all(busy.map(t => t.done));
}

// 5. Other errors are not swallowed, and the guard goes on once.
{
  const s = service();
  s.Downloads.enqueue = () => { throw new Error('destination already belongs to a queued task'); };
  guardNetwork(s);
  const wrapped = s.Http.request;
  guardNetwork(s);
  let error = null;
  try { s.Downloads.enqueue({url: 'x', destination: '/x'}); } catch (e) { error = e; }
  expect('another error still throws', /already belongs/.test(error?.message));
  expect('a second guardNetwork changes nothing', s.Http.request === wrapped);
}

console.log(failed ? `NET TEST FAIL (${failed})` : 'NET TEST PASS');
process.exit(failed ? 1 : 0);
