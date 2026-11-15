// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#include "gv_bitstream.h"

namespace gv::wivrn_remote::bitstream
{
namespace
{
uint8_t nal_type(const uint8_t * p, bool hevc)
{
	return hevc ? (p[0] >> 1) & 0x3f : p[0] & 0x1f;
}

// Index in the NAL (raw bytes) of RBSP byte k, skipping emulation prevention
// bytes (00 00 03). hdr = NAL header size. -1 if the NAL is shorter.
long raw_index(std::span<const uint8_t> n, size_t hdr, size_t k)
{
	size_t zeros = 0, r = 0;
	for (size_t i = hdr; i < n.size(); i++)
	{
		if (zeros >= 2 && n[i] == 3)
		{
			zeros = 0;
			continue;
		}
		if (r == k)
			return long(i);
		zeros = n[i] == 0 ? zeros + 1 : 0;
		r++;
	}
	return -1;
}

// Where level_idc sits, in RBSP bytes after the NAL header.
//   H.264 SPS: profile_idc, constraint flags, level_idc.
//   HEVC SPS: vps id / max sub layers / nesting (1 byte), then profile_tier_level:
//     profile space/tier/idc (1), compatibility flags (4), constraint flags (6), level.
long level_offset(std::span<const uint8_t> n, uint8_t type, bool hevc)
{
	if (!hevc)
		return type == 7 ? raw_index(n, 1, 2) : -1;
	return type == 33 ? raw_index(n, 2, 1 + 1 + 4 + 6) : -1;
}

} // namespace

std::vector<nal> split(std::span<const uint8_t> d, bool hevc)
{
	std::vector<nal> out;
	size_t i = 0;
	auto next_start = [&](size_t from, size_t & code_len) -> size_t {
		for (size_t j = from; j + 2 < d.size(); j++)
			if (d[j] == 0 && d[j + 1] == 0)
			{
				if (d[j + 2] == 1)
				{
					code_len = 3;
					return j;
				}
				if (j + 3 < d.size() && d[j + 2] == 0 && d[j + 3] == 1)
				{
					code_len = 4;
					return j;
				}
			}
		code_len = 0;
		return d.size();
	};
	size_t len;
	i = next_start(0, len);
	while (i < d.size())
	{
		size_t begin = i + len;
		size_t next_len;
		size_t end = next_start(begin, next_len);
		if (begin < end)
			out.push_back({begin, end - begin, nal_type(&d[begin], hevc)});
		i = end;
		len = next_len;
	}
	return out;
}

bool is_key_type(uint8_t type, bool hevc)
{
	return hevc ? type >= 16 && type <= 21 : type == 5;
}

bool is_key(std::span<const uint8_t> au, bool hevc)
{
	for (const auto & n: split(au, hevc))
		if (is_key_type(n.type, hevc))
			return true;
	return false;
}

std::vector<std::span<const uint8_t>> access_units(std::span<const uint8_t> d, bool hevc)
{
	const uint8_t aud = hevc ? 35 : 9;
	std::vector<size_t> starts;
	for (const auto & n: split(d, hevc))
		if (n.type == aud)
		{
			// back up over the start code
			size_t s = n.start - 3;
			if (s > 0 && d[s - 1] == 0)
				s--;
			starts.push_back(s);
		}
	std::vector<std::span<const uint8_t>> out;
	for (size_t k = 0; k < starts.size(); k++)
	{
		size_t end = k + 1 < starts.size() ? starts[k + 1] : d.size();
		out.push_back(d.subspan(starts[k], end - starts[k]));
	}
	return out;
}

int declared_level(std::span<const uint8_t> d, bool hevc)
{
	for (const auto & n: split(d, hevc))
		if ((!hevc && n.type == 7) || (hevc && n.type == 33))
		{
			auto s = d.subspan(n.start, n.size);
			long o = level_offset(s, n.type, hevc);
			return o < 0 ? -1 : s[o];
		}
	return -1;
}

} // namespace gv::wivrn_remote::bitstream
