// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Stand-in for WiVRn's server/driver/wivrn_connection.h (which brings in
// Monado's IPC): WiVRn's session pieces we build unchanged take a
// wivrn::wivrn_connection & and only call send_control / send_stream, which
// gv::wivrn_remote::connection (remote/server/gv_connection.h) provides.
// This directory comes before WiVRn's server/ on the include path.
#pragma once

#include "gv_connection.h"

namespace wivrn
{
class wivrn_connection : public gv::wivrn_remote::connection
{
public:
	using gv::wivrn_remote::connection::connection;
};
} // namespace wivrn
