// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// gv_bitstream on recorded Avcap2 captures (Annex B):
//   test_bitstream FILE.h264|FILE.h265 AUS KEYS LEVEL
// Checks the access unit, key frame and declared level, and that the access
// units cover the file exactly, in order.
#include "../server/gv_bitstream.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

using namespace gv::wivrn_remote;

int main(int argc, char ** argv)
{
	if (argc < 5)
	{
		std::fprintf(stderr, "usage: test_bitstream FILE AUS KEYS LEVEL\n");
		return 2;
	}
	std::string path = argv[1];
	bool hevc = path.ends_with(".h265") || path.ends_with(".hevc");
	std::ifstream f(path, std::ios::binary);
	std::vector<uint8_t> d(std::istreambuf_iterator<char>(f), {});
	auto aus = bitstream::access_units(d, hevc);
	size_t keys = 0, total = 0;
	const uint8_t * expect = d.data();
	bool ordered = true;
	for (auto au: aus)
	{
		keys += bitstream::is_key(au, hevc);
		ordered = ordered && au.data() == expect;
		expect = au.data() + au.size();
		total += au.size();
	}
	int level = bitstream::declared_level(d, hevc);
	bool ok = aus.size() == size_t(std::atoi(argv[2])) && keys == size_t(std::atoi(argv[3])) && level == std::atoi(argv[4]) &&
	          ordered && total == d.size() && bitstream::is_key(aus.front(), hevc);
	std::printf("%s: %zu access units, %zu key, level_idc %d, %s: %s\n", path.c_str(), aus.size(), keys, level,
	            ordered && total == d.size() ? "cover the file" : "GAPS", ok ? "ok" : "FAIL");
	return ok ? 0 : 1;
}
