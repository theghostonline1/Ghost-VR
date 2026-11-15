// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Stand-in for Monado's util/u_logging.h, for the WiVRn server files we build
// unchanged (clock_offset, tracking_control, pose_list, idr_handler): the
// U_LOG_* macros they use, printed by gv_wivrn_log (remote/server/gv_log.cpp).
// Level from GV_WIVRN_LOG=trace|debug|info|warn|error (default info).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum u_logging_level
{
	U_LOGGING_TRACE,
	U_LOGGING_DEBUG,
	U_LOGGING_INFO,
	U_LOGGING_WARN,
	U_LOGGING_ERROR,
	U_LOGGING_RAW,
};

void gv_wivrn_log(enum u_logging_level level, const char * func, const char * fmt, ...) __attribute__((format(printf, 3, 4)));

#ifdef __cplusplus
}
#endif

#define U_LOG_T(...) gv_wivrn_log(U_LOGGING_TRACE, __func__, __VA_ARGS__)
#define U_LOG_D(...) gv_wivrn_log(U_LOGGING_DEBUG, __func__, __VA_ARGS__)
#define U_LOG_I(...) gv_wivrn_log(U_LOGGING_INFO, __func__, __VA_ARGS__)
#define U_LOG_W(...) gv_wivrn_log(U_LOGGING_WARN, __func__, __VA_ARGS__)
#define U_LOG_E(...) gv_wivrn_log(U_LOGGING_ERROR, __func__, __VA_ARGS__)
