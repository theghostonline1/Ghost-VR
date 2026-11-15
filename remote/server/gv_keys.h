// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Paired headsets for the PS5 WiVRn server: one line per headset,
// "<unix seconds of last connection>\t<name>\t<public key without PEM armour>".
// On the console the file lives in /data/ghostvr/wivrn/known_keys.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gv::wivrn_remote
{
struct known_key
{
	std::string public_key; // base64 body only, as WiVRn's clean_key() leaves it
	std::string name;
	int64_t last_connection = 0;
};

class key_store
{
	std::string path;

public:
	explicit key_store(std::string path);

	std::vector<known_key> load() const;
	bool contains(const std::string & clean_public_key) const;
	void add(const known_key & key);
	void touch(const std::string & clean_public_key);
	void remove(const std::string & clean_public_key);

private:
	void save(const std::vector<known_key> & keys) const;
};

// WiVRn's clean_key(): drops the PEM BEGIN/END lines and all whitespace.
std::string clean_key(std::string key);
} // namespace gv::wivrn_remote
