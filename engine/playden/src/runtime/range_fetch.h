// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// From Playden's runtime/redist_install.h (ff49202), the part runtime/steam_client_install.cpp uses. Ghost VR passes no
// fetch: the app's downloader puts Valve's package in downloads/ (SHA-256 checked), and InstallSteamClient keeps a
// package there that has the manifest's hash.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace playden::runtime {
// One ranged GET: the bytes [offset, offset + length) of url, or nothing with a reason.
using RangeFetch = std::function<std::optional<std::string>(const std::string& url, std::uint64_t offset,
                                                            std::uint64_t length, std::string* error)>;
inline constexpr std::uint64_t kRedistChunkBytes = 8ull << 20;
}  // namespace playden::runtime
