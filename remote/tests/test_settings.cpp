// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// remote_settings.h: the app's remote.ini as the backend reads and edits it,
// who may pair when, and status.json's text. The app's side of the same files
// is tested in tests/app/test_remote.mjs (same sample text).
#include "remote_settings.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

using namespace gv::wivrn_remote;

static int failed = 0;
#define CHECK(x)                                                         \
	do                                                                   \
	{                                                                    \
		if (!(x))                                                        \
		{                                                                \
			std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);     \
			failed++;                                                    \
		}                                                                \
	} while (0)

int main()
{
	// as the app writes it (remote.js), with a hand-added line and a comment
	const std::string ini = "# Ghost VR: Stream to headset\npin = 042917\npair_until = 1794000000\n\n[stream]\neye=1440x1600\n; old\nname =  Living room PS5 \n";
	auto m = parse_ini(ini);
	CHECK(m["pin"] == "042917");
	CHECK(m["pair_until"] == "1794000000");
	CHECK(m["eye"] == "1440x1600");
	CHECK(m["name"] == "Living room PS5");
	CHECK(!m.count("; old"));

	// one line changes, everything else stays
	std::string closed = ini_with(ini, "pair_until", "0");
	CHECK(parse_ini(closed)["pair_until"] == "0");
	CHECK(parse_ini(closed)["pin"] == "042917");
	CHECK(closed.find("# Ghost VR: Stream to headset\n") == 0);
	CHECK(closed.find("; old\n") != std::string::npos);
	std::string added = ini_with("", "pin", "123456");
	CHECK(added == "pin = 123456\n");
	CHECK(parse_ini(ini_with("pin = 1\n", "pin", "654321"))["pin"] == "654321");

	CHECK(valid_pin("000000"));
	CHECK(valid_pin("042917"));
	CHECK(!valid_pin("12345"));
	CHECK(!valid_pin("1234567"));
	CHECK(!valid_pin("12a456"));
	CHECK(!valid_pin(""));
	for (int i = 0; i < 50; i++)
		CHECK(valid_pin(new_pin()));

	// who may pair
	const int64_t now = 1794000000;
	CHECK(pairing_for(false, 0, now, 0, 0, 5) == pairing_rule::no_pin);
	CHECK(pairing_for(true, 0, now, 0, 0, 5) == pairing_rule::first);
	CHECK(pairing_for(true, 1, now, 0, 0, 5) == pairing_rule::paired_only);
	CHECK(pairing_for(true, 1, now, now + 60, 0, 5) == pairing_rule::window);
	CHECK(pairing_for(true, 1, now, now, 0, 5) == pairing_rule::paired_only); // the window has ended
	CHECK(pairing_for(true, 0, now, 0, 4, 5) == pairing_rule::first);
	CHECK(pairing_for(true, 0, now, 0, 5, 5) == pairing_rule::wrong_pins);
	CHECK(pairing_for(true, 2, now, now + 60, 5, 5) == pairing_rule::wrong_pins);
	CHECK(pairing_open(pairing_rule::first) && pairing_open(pairing_rule::window));
	CHECK(!pairing_open(pairing_rule::paired_only) && !pairing_open(pairing_rule::no_pin) && !pairing_open(pairing_rule::wrong_pins));

	// status.json: a headset's name is the player's text
	CHECK(json_string("Quest 3") == "\"Quest 3\"");
	CHECK(json_string("a\"b\\c\nd\x01") == "\"a\\\"b\\\\c\\nd\\u0001\"");
	char dir[] = "/tmp/gv-settings-XXXXXX";
	CHECK(mkdtemp(dir));
	status_file s(std::string(dir) + "/status.json");
	s.str("state", "waiting");
	s.num("port", 9757);
	s.num("mbps", 48.25);
	s.flag("mdns", true);
	s.str("state", "streaming"); // replaced in place
	CHECK(s.write());
	std::string text = read_file(std::string(dir) + "/status.json");
	CHECK(text.find("\"state\": \"streaming\"") != std::string::npos);
	CHECK(text.find("\"state\"") == text.rfind("\"state\""));
	CHECK(text.find("\"port\": 9757") != std::string::npos);
	CHECK(text.find("\"mbps\": 48.2") != std::string::npos || text.find("\"mbps\": 48.3") != std::string::npos);
	CHECK(text.find("\"mdns\": true") != std::string::npos);
	CHECK(text.find("\"updated\": ") != std::string::npos);
	CHECK(text.front() == '{' && text.find("}\n") == text.size() - 2);
	status_file none;
	CHECK(!none.write());
	std::remove((std::string(dir) + "/status.json").c_str());
	rmdir(dir);

	if (failed)
	{
		std::printf("test_settings: %d FAILED\n", failed);
		return 1;
	}
	std::printf("test_settings: all passed\n");
	return 0;
}
