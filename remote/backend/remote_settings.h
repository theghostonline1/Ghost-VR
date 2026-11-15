// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// What the Ghost VR app and the remote backend share on the console, in
// /data/ghostvr/remote (the app's side is app/ghost-vr/src/data/remote.js):
//   remote.ini   "key = value" lines, written by the app: the console's PIN
//                (pin), until when another headset may pair (pair_until, unix
//                seconds), and optional stream settings (name, eye, fps, hevc,
//                port). The backend reads it when the game starts; it writes
//                it only to make a PIN when there is none and to close the
//                pairing window once a headset has used it.
//   known_keys   the paired headsets (gv_keys.h); the app lists and removes them.
//   status.json  written by the backend: waiting / streaming / left / stopped,
//                the headset, the stream's numbers, refused headsets. The app
//                shows it as the last stream (it doesn't run beside a game).
#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gv::wivrn_remote
{
// "key = value" per line; '#' and ';' start comments, [sections] are ignored.
inline std::map<std::string, std::string> parse_ini(std::string_view text)
{
	std::map<std::string, std::string> out;
	auto trim = [](std::string_view s) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
			s.remove_prefix(1);
		while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
			s.remove_suffix(1);
		return s;
	};
	while (!text.empty())
	{
		size_t nl = text.find('\n');
		std::string_view line = trim(text.substr(0, nl));
		text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
		if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
			continue;
		size_t eq = line.find('=');
		if (eq == std::string_view::npos)
			continue;
		std::string key(trim(line.substr(0, eq)));
		if (!key.empty())
			out[key] = std::string(trim(line.substr(eq + 1)));
	}
	return out;
}

inline std::string read_file(const std::string & path)
{
	std::ifstream f(path, std::ios::binary);
	if (!f)
		return {};
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}

// Written beside, then renamed over: a reader never sees half a file.
inline bool write_file_atomic(const std::string & path, std::string_view text)
{
	const std::string tmp = path + ".tmp";
	{
		std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
		if (!f)
			return false;
		f.write(text.data(), std::streamsize(text.size()));
		if (!f)
			return false;
	}
	return std::rename(tmp.c_str(), path.c_str()) == 0;
}

// Sets (or adds) one "key = value" line, leaving every other line as it was.
inline std::string ini_with(std::string_view text, const std::string & key, const std::string & value)
{
	std::string out;
	bool done = false;
	while (!text.empty())
	{
		size_t nl = text.find('\n');
		std::string_view line = text.substr(0, nl);
		text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
		auto parsed = parse_ini(line);
		if (!done && parsed.size() == 1 && parsed.begin()->first == key)
		{
			out += key + " = " + value + "\n";
			done = true;
		}
		else
		{
			out.append(line);
			out += '\n';
		}
	}
	if (!done)
		out += key + " = " + value + "\n";
	return out;
}

inline bool valid_pin(std::string_view pin)
{
	if (pin.size() != 6)
		return false;
	for (char c: pin)
		if (c < '0' || c > '9')
			return false;
	return true;
}

inline std::string new_pin()
{
	std::random_device rd;
	char pin[8];
	std::snprintf(pin, sizeof pin, "%06u", unsigned(rd() % 1000000u));
	return pin;
}

// Who may pair when a headset the console doesn't know connects.
enum class pairing_rule
{
	first,        // nothing paired yet: the first headset pairs with the PIN
	window,       // the app's "Pair another headset" is open
	paired_only,  // only headsets already paired
	no_pin,       // no valid PIN (only paired headsets)
	wrong_pins,   // too many wrong PINs since the game started (only paired headsets)
};

inline pairing_rule pairing_for(bool have_pin, size_t paired, int64_t now_unix, int64_t pair_until, int wrong_pins, int max_wrong_pins)
{
	if (!have_pin)
		return pairing_rule::no_pin;
	if (wrong_pins >= max_wrong_pins)
		return pairing_rule::wrong_pins;
	if (paired == 0)
		return pairing_rule::first;
	if (now_unix < pair_until)
		return pairing_rule::window;
	return pairing_rule::paired_only;
}

inline bool pairing_open(pairing_rule r)
{
	return r == pairing_rule::first || r == pairing_rule::window;
}

inline const char * pairing_name(pairing_rule r)
{
	switch (r)
	{
		case pairing_rule::first: return "first";
		case pairing_rule::window: return "window";
		case pairing_rule::paired_only: return "paired-only";
		case pairing_rule::no_pin: return "no-pin";
		case pairing_rule::wrong_pins: return "wrong-pins";
	}
	return "?";
}

inline std::string json_string(std::string_view s)
{
	std::string out = "\"";
	for (unsigned char c: s)
	{
		switch (c)
		{
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (c < 0x20)
				{
					char u[8];
					std::snprintf(u, sizeof u, "\\u%04x", c);
					out += u;
				}
				else
					out += char(c);
		}
	}
	return out + "\"";
}

// status.json: one object, fields in the order they were first set.
class status_file
{
	std::string path;
	std::mutex m;
	std::vector<std::pair<std::string, std::string>> fields; // key, JSON value

	void put(const std::string & key, std::string value)
	{
		for (auto & f: fields)
			if (f.first == key)
			{
				f.second = std::move(value);
				return;
			}
		fields.emplace_back(key, std::move(value));
	}

public:
	explicit status_file(std::string path = {}) :
	        path(std::move(path)) {}
	void set_path(std::string p)
	{
		std::lock_guard lock(m);
		path = std::move(p);
	}

	void str(const std::string & key, std::string_view v)
	{
		std::lock_guard lock(m);
		put(key, json_string(v));
	}
	void num(const std::string & key, double v)
	{
		char b[32];
		if (v == double(int64_t(v)))
			std::snprintf(b, sizeof b, "%lld", (long long)v);
		else
			std::snprintf(b, sizeof b, "%.1f", v);
		std::lock_guard lock(m);
		put(key, b);
	}
	void flag(const std::string & key, bool v)
	{
		std::lock_guard lock(m);
		put(key, v ? "true" : "false");
	}

	std::string text()
	{
		std::lock_guard lock(m);
		return text_locked();
	}

	// Writes the file with "updated" = now; false when there is no path or it failed.
	bool write()
	{
		std::lock_guard lock(m);
		if (path.empty())
			return false;
		put("updated", std::to_string((long long)std::time(nullptr)));
		return write_file_atomic(path, text_locked());
	}

private:
	std::string text_locked() const
	{
		std::string out = "{";
		for (size_t i = 0; i < fields.size(); i++)
			out += (i ? ",\n " : "\n ") + json_string(fields[i].first) + ": " + fields[i].second;
		return out + "\n}\n";
	}
};
} // namespace gv::wivrn_remote
