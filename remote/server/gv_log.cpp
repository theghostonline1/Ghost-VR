// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// gv_wivrn_log: where the U_LOG_* lines of the WiVRn server files go
// (stderr; on the console that ends up in the payload log).
#include "util/u_logging.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static int threshold()
{
	static int level = [] {
		const char * e = std::getenv("GV_WIVRN_LOG");
		if (!e)
			return int(U_LOGGING_INFO);
		static const char * names[] = {"trace", "debug", "info", "warn", "error"};
		for (int i = 0; i < 5; i++)
			if (!std::strcmp(e, names[i]))
				return i;
		return int(U_LOGGING_INFO);
	}();
	return level;
}

extern "C" void gv_wivrn_log(enum u_logging_level level, const char * func, const char * fmt, ...)
{
	if (int(level) < threshold())
		return;
	static const char tag[] = "TDIWE ";
	char line[1024];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	std::fprintf(stderr, "[wivrn] %c %s: %s\n", tag[level < 6 ? level : 5], func, line);
}
