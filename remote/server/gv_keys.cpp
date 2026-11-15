// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_keys.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <regex>
#include <sstream>

namespace gv::wivrn_remote
{
std::string clean_key(std::string key)
{
	// Same expressions as WiVRn server/driver/wivrn_connection.cpp clean_key().
	static const std::regex header{"^-+BEGIN .*-+$", std::regex_constants::multiline};
	static const std::regex footer{"^-+END .*-+$", std::regex_constants::multiline};
	static const std::regex whitespace{"[[:space:]]"};

	key = std::regex_replace(key, header, "");
	key = std::regex_replace(key, footer, "");
	key = std::regex_replace(key, whitespace, "");
	return key;
}

key_store::key_store(std::string path) :
        path(std::move(path)) {}

std::vector<known_key> key_store::load() const
{
	std::vector<known_key> keys;
	std::ifstream in(path);
	std::string line;
	while (std::getline(in, line))
	{
		std::istringstream fields(line);
		std::string ts, name, key;
		if (!std::getline(fields, ts, '\t') || !std::getline(fields, name, '\t') || !std::getline(fields, key))
			continue;
		if (key.empty())
			continue;
		keys.push_back({.public_key = key, .name = name, .last_connection = std::atoll(ts.c_str())});
	}
	return keys;
}

bool key_store::contains(const std::string & clean_public_key) const
{
	auto keys = load();
	return std::ranges::any_of(keys, [&](const known_key & k) { return k.public_key == clean_public_key; });
}

void key_store::save(const std::vector<known_key> & keys) const
{
	// Write a new file and rename it over the old one, so a crash mid-write
	// never leaves a half list.
	std::string tmp = path + ".new";
	{
		std::ofstream out(tmp, std::ios::trunc);
		for (const auto & k: keys)
		{
			std::string name = k.name;
			std::ranges::replace(name, '\t', ' ');
			std::ranges::replace(name, '\n', ' ');
			out << k.last_connection << '\t' << name << '\t' << k.public_key << '\n';
		}
	}
	std::rename(tmp.c_str(), path.c_str());
}

void key_store::add(const known_key & key)
{
	auto keys = load();
	std::erase_if(keys, [&](const known_key & k) { return k.public_key == key.public_key; });
	known_key k = key;
	if (!k.last_connection)
		k.last_connection = std::time(nullptr);
	keys.push_back(k);
	save(keys);
}

void key_store::touch(const std::string & clean_public_key)
{
	auto keys = load();
	for (auto & k: keys)
		if (k.public_key == clean_public_key)
			k.last_connection = std::time(nullptr);
	save(keys);
}

void key_store::remove(const std::string & clean_public_key)
{
	auto keys = load();
	std::erase_if(keys, [&](const known_key & k) { return k.public_key == clean_public_key; });
	save(keys);
}
} // namespace gv::wivrn_remote
