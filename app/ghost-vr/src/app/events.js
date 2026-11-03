// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// App-wide notifications between screens (Ghost Play's): 'toast' for a message, 'sound' for an
// interface sound a screen wants played.
const listeners = new Map();

export const appEvents = {
  on(name, listener) {
    if (!listeners.has(name)) listeners.set(name, new Set());
    listeners.get(name).add(listener);
    return () => listeners.get(name).delete(listener);
  },
  /** Calls every listener; returns how many there were. */
  emit(name, payload) {
    const all = [...(listeners.get(name) || [])];
    for (const listener of all) {
      try { listener(payload); } catch (error) { console.error(`${name} listener failed:`, error); }
    }
    return all.length;
  },
};

export const showToast = (message, options) => appEvents.emit('toast', {message, ...options});
