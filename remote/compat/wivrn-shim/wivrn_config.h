// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// WiVRn v26.9 common/wivrn_config.h.in, configured for the PS5 server and the
// Mac test builds: the constants as the template has them, no optional
// encoders or features (the PS5 encoder is our own, remote/server/enc_*).
#pragma once

#include <cstdint>
namespace wivrn
{
// Default port for server to listen, both TCP and UDP
static const int default_port = 9757;

static const int64_t max_extrapolation_ns = 80'000'000;
} // namespace wivrn

#define WIVRN_USE_NVENC 0
#define WIVRN_USE_VAAPI 0
#define WIVRN_USE_VULKAN_ENCODE 0
#define WIVRN_USE_X264 0

#define WIVRN_USE_PIPEWIRE 0

#define WIVRN_FEATURE_DEBUG_GUI 0
#define WIVRN_FEATURE_RENDERDOC 0
#define WIVRN_FEATURE_STEAMVR_LIGHTHOUSE 0
#define WIVRN_FEATURE_SOLARXR 0

#define WIVRN_SHOW_IMGUI_DEMO_WINDOW 0
#define WIVRN_CLIENT_DEBUG_MENU 0

#define WIVRN_INSTALL_PREFIX "/data/ghostvr"
#define OVR_COMPAT_SEARCH_PATH ""

#define WIVRN_ENVIRONMENTS_URL ""
