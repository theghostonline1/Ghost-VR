/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Keeps wineopenxr.prx loaded for the rest of the process. Since research/10
 * (11-15) on every path, from the Unix bridge's first init (bridge_unix.c
 * u_init); the remote backend asks again before its threads start and gets the
 * same answer. The plain PS VR2 path needs it too: PS5XR's debug server thread
 * stayed behind in an unloaded image holding :9330, and each new image
 * allocated Hmd2's buffers again (direct_alloc never frees).
 *
 * Why: the server's threads (accept loop, the headset session's network and
 * worker threads, the encoder) run in wineopenxr.prx and live for the
 * process, so a headset stays connected across the instances a game makes
 * (psvr2_remote.cpp, psvr2_shutdown). But a game's OpenXR loader frees the
 * runtime DLL when its last instance goes (Unity games and OpenComposite probe
 * with an instance that waits for the headset, then destroy it), Wine then
 * releases the builtin and dlcloses its Unix library (ntdll unix/virtual.c
 * release_builtin_module), and prospero-win's dlclose unloads the PRX at
 * reference zero (pw_wine_dl_close -> sceKernelStopUnloadModule). The server's
 * threads then run on in unmapped code: Quest RC1, 11-14, Beat Saber and Angry
 * Birds VR died 1-3 s after the headset connected, the network thread faulting
 * as poll() returned into connection::poll, and Wine's SIGSEGV handler, which
 * can't handle a thread it didn't make, faulting in its own report.
 *
 * Fix: one more reference on the same module, through prospero-win's own
 * dlopen (ntdll exports dlopen and dlsym, not dladdr or dlclose). pw_wine_dl
 * matches modules by the exact path Wine opened, which Wine builds as
 * <dll dir>/x86_64-unix/wineopenxr.so with the dll dir taken from the ntdll
 * directory the title passes in WINE_PS5_NTDLL_DIR (patch 0520, loader.c
 * init_paths / open_builtin_library). The handle's __wine_unix_call_funcs must
 * be our own table, or the module isn't us. */
#pragma once

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef void *(*gv_pin_dlopen_fn)(const char *path, int mode);
typedef void *(*gv_pin_dlsym_fn)(void *handle, const char *name);

/* Wine's path for our Unix library from its ntdll directory (out: path). */
static inline int gv_runtime_pin_path(const char *ntdll_dir, char *out, size_t size)
{
	static const char so_dir[] = "/x86_64-unix";
	if (!ntdll_dir || !*ntdll_dir)
		return 0;
	size_t len = strlen(ntdll_dir);
	while (len > 1 && ntdll_dir[len - 1] == '/')
		len--;
	/* loader.c: dll_dir = remove_tail(ntdll_dir, "/x86_64-unix") or ntdll_dir itself, then the
	 * builtin's unix library = dll_dir + "/x86_64-unix/" + name.so */
	const size_t tail = sizeof so_dir - 1;
	const int has_tail = len >= tail && !strncmp(ntdll_dir + len - tail, so_dir, tail);
	int n = snprintf(out, size, "%.*s%s/wineopenxr.so", (int)len, ntdll_dir, has_tail ? "" : so_dir);
	return n > 0 && (size_t)n < size;
}

/* Returns 1 when pinned; msg says what happened either way (one log line). */
static inline int gv_runtime_pin_with(gv_pin_dlopen_fn open_fn, gv_pin_dlsym_fn sym_fn, const char *ntdll_dir,
                                      const void *own_funcs, char *msg, size_t size)
{
	char path[1024];
	if (!open_fn || !sym_fn) {
		snprintf(msg, size, "runtime not pinned: the title's dlopen/dlsym aren't there");
		return 0;
	}
	if (!gv_runtime_pin_path(ntdll_dir, path, sizeof path)) {
		snprintf(msg, size, "runtime not pinned: no WINE_PS5_NTDLL_DIR");
		return 0;
	}
	void *h = open_fn(path, 2 /* RTLD_NOW */);
	if (!h) {
		snprintf(msg, size, "runtime not pinned: dlopen %s failed", path);
		return 0;
	}
	const void *funcs = sym_fn(h, "__wine_unix_call_funcs");
	if (funcs != own_funcs) {
		snprintf(msg, size, "runtime not pinned: %s is another module (funcs %p, ours %p)", path, funcs, own_funcs);
		return 0;
	}
	snprintf(msg, size, "runtime pinned (%s stays loaded for the process)", path);
	return 1;
}
