// Requests and downloads wait for a free slot instead of failing. ps5-react's network service holds 8 tasks at once,
// requests and downloads together, and answers a ninth with "download/request queue is full (8 tasks); poll
// completed tasks". The app's own lookups (Steam art for each game page, the works and fixes lists, GitHub releases)
// had no deadline and no cap, so a slow network filled every slot and a press on Install failed at once: Discord
// 12-11/12-12, "Last try stopped: network.download /data/ghostvr/downloads/runtime-kit028-1.zip: download/request
// queue is full (8 tasks); poll completed tasks", every PC game. Same rule as LZ4 Compression 1.6.3.
//
// guardNetwork() runs once at start (index.jsx) on the core's own Http and Downloads objects, so every caller gets
// it without importing anything else:
//   - a lookup (a GET with no body and no signal of its own) waits its turn behind at most LOOKUPS others and gets a
//     deadline, so lookups never hold more than half the slots, and never for minutes;
//   - any request that finds the queue full waits up to REQUEST_WAIT_MS for a slot;
//   - a download that finds it full waits up to DOWNLOAD_WAIT_MS, as a task that is "queued" until it starts.

export const LOOKUPS = 4;
export const LOOKUP_TIMEOUT_MS = 90000;
export const REQUEST_WAIT_MS = 60000;
export const DOWNLOAD_WAIT_MS = 10 * 60000;
const STEP_MS = 250;

export const queueFull = error => /queue is full/i.test(String(error?.message ?? error));

/** A signal for a request that's given up after `ms`: {signal, clear}. */
export function deadline(ms, setTimer = setTimeout, clearTimer = clearTimeout) {
  const listeners = new Set();
  const signal = {
    aborted: false,
    addEventListener: (type, fn) => { if (type === 'abort') listeners.add(fn); },
    removeEventListener: (type, fn) => listeners.delete(fn),
  };
  const id = setTimer(() => {
    signal.aborted = true;
    for (const fn of [...listeners]) fn();
  }, ms);
  return {signal, clear: () => clearTimer(id)};
}

/** Wraps core.Http.request and core.Downloads.enqueue in place; a second call does nothing. */
export function guardNetwork(core, {now = Date.now, setTimer = setTimeout, clearTimer = clearTimeout, lookupsMax = LOOKUPS,
  lookupTimeoutMs = LOOKUP_TIMEOUT_MS, requestWaitMs = REQUEST_WAIT_MS, downloadWaitMs = DOWNLOAD_WAIT_MS, stepMs = STEP_MS} = {}) {
  const {Http, Downloads} = core;
  if (!Http || !Downloads || Http.request.__guarded) return;
  const sleep = ms => new Promise(resolve => setTimer(resolve, ms));
  const request = Http.request.bind(Http);
  const enqueue = Downloads.enqueue.bind(Downloads);
  let lookups = 0;
  const turn = [];

  async function withSlot(start, waitMs) {
    const started = now();
    for (;;) {
      try {
        return await start();
      } catch (error) {
        if (!queueFull(error) || now() - started >= waitMs) throw error;
        await sleep(stepMs);
      }
    }
  }

  async function lookup(url, options) {
    if (lookups >= lookupsMax) await new Promise(resolve => turn.push(resolve));
    lookups++;
    const timer = deadline(lookupTimeoutMs, setTimer, clearTimer);
    try {
      return await withSlot(() => request(url, {...options, signal: timer.signal}), requestWaitMs);
    } catch (error) {
      if (!timer.signal.aborted) throw error;
      const late = new Error(`${url}: no answer within ${Math.round(lookupTimeoutMs / 1000)} s`);
      late.timeout = true;
      throw late;
    } finally {
      timer.clear();
      lookups--;
      turn.shift()?.();
    }
  }

  Http.request = function guardedRequest(url, options = {}) {
    const method = String(options.method || 'GET').toUpperCase();
    if (method === 'GET' && options.body == null && !options.signal) return lookup(url, options);
    return withSlot(() => request(url, options), requestWaitMs);
  };
  Http.request.__guarded = true;

  Downloads.enqueue = function guardedEnqueue(options) {
    try {
      return enqueue(options);
    } catch (error) {
      if (!queueFull(error)) throw error;
      return waiting(() => enqueue(options), options.destination || '');
    }
  };

  // A download that waits for a slot: the same task shape (id, done, cancel, snapshot, subscribe), "queued" until it
  // starts, then the real task's.
  function waiting(start, destination) {
    let real = null;
    let cancelled = false;
    const listeners = new Map();
    const queued = Object.freeze({id: 0, destination, state: 'queued', received: 0, written: 0, total: null,
      bytesPerSecond: 0, connections: 0, retries: 0, bufferedBytes: 0});
    const done = (async () => {
      const started = now();
      for (;;) {
        if (cancelled) {
          const error = new Error(`Downloads.enqueue ${destination}: cancelled`);
          error.name = 'AbortError';
          throw error;
        }
        try {
          real = start();
          break;
        } catch (error) {
          if (!queueFull(error) || now() - started >= downloadWaitMs) throw error;
          await sleep(stepMs * 2);
        }
      }
      for (const [listener, entry] of listeners) entry.stop = real.subscribe(listener);
      return real.done;
    })();
    done.catch(() => {});
    return Object.freeze({
      get id() { return real ? real.id : 0; },
      done,
      cancel() { cancelled = true; if (real) real.cancel(); },
      get snapshot() { return real ? real.snapshot : queued; },
      subscribe(listener) {
        if (real) return real.subscribe(listener);
        listener(queued);
        const entry = {stop: null};
        listeners.set(listener, entry);
        return () => { listeners.delete(listener); if (entry.stop) entry.stop(); };
      },
    });
  }
}
