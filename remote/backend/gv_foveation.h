// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Foveation math from WiVRn v26.9 server/compositor/foveation.cpp (GPL-3.0, Guillaume Meunier
// and Patrick Nicolas), unchanged in what it computes: the band lists a WiVRn server puts in
// view_info.foveation. Each axis is an odd-length list of stream pixel counts; the middle band is
// 1:1 with the full-size (render) picture and each band out from it takes one more source pixel
// per stream pixel (stream_defoveator.cpp). PS5XR's layer shader draws the stream with the same
// lists (warp.h bands), so the client's defoveation undoes it exactly.
#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

namespace gv::wivrn_remote
{
namespace fov_detail
{
inline double defoveate(double a, double b, double l, double c, double x)
{
	return l / a * std::tan(a * x + b) + c;
}

inline std::tuple<double, double> solve(double l, double c)
{
	auto b = [l, c](double a) { return std::atan(a * (1 - c) / l) - a; };
	auto eq = [l, c](double a) { return std::atan(a * (1 - c) / l) + std::atan(a * (1 + c) / l) - 2 * a; };
	double a0 = 0, a1 = 1;
	while (eq(a1) > 0)
		a1 *= 2;
	std::optional<double> f_a0;
	double f_a1 = eq(a1), a = 0;
	int n = 0;
	while (std::abs(a1 - a0) > 0.0000001 && n++ < 100)
	{
		if (!f_a0)
		{
			a = 0.5 * (a0 + a1);
			double val = eq(a);
			if (val > 0)
			{
				a0 = a;
				f_a0 = val;
			}
			else
			{
				a1 = a;
				f_a1 = val;
			}
		}
		else
		{
			a = a1 - f_a1 * (a1 - a0) / (f_a1 - *f_a0);
			a0 = a1;
			a1 = a;
			f_a0 = f_a1;
			f_a1 = eq(a);
		}
	}
	return {a, b(a)};
}
} // namespace fov_detail

// WiVRn's angles_to_center: where angle e lies across [l, r], in -1..1 (0 if it is outside).
inline float fovea_center(float e, float l, float r)
{
	e = std::tan(e);
	l = std::tan(l);
	r = std::tan(r);
	float res = std::clamp((e - l) / (r - l) * 2 - 1, -1.f, 1.f);
	return std::isnan(res) ? 0.f : res;
}

// WiVRn's fill_param_2d: the bands for foveated_dim stream pixels out of source_dim, 1:1 at c.
// A stream at least as big as the source gets one 1:1 band.
inline std::vector<uint16_t> fovea_bands(float c, size_t foveated_dim, size_t source_dim)
{
	if (foveated_dim >= source_dim || foveated_dim < 2)
		return {uint16_t(foveated_dim)};
	const double scale = double(foveated_dim) / source_dim;
	auto [a, b] = fov_detail::solve(scale, c);
	uint16_t last = 0;
	std::vector<uint16_t> left, right, out;
	for (size_t i = 1; i < foveated_dim; ++i)
	{
		double u = (i * 2.) / foveated_dim - 1;
		auto f = fov_detail::defoveate(a, b, scale, c, u);
		uint16_t n = std::clamp<uint16_t>(uint16_t((f * 0.5 + 0.5) * source_dim + 0.5), 0, uint16_t(source_dim));
		size_t count = n > last ? n - last : 1;
		auto & vec = u < c ? left : right;
		if (count > vec.size())
			vec.resize(count);
		vec[count - 1]++;
		last = n;
	}
	size_t count = source_dim > last ? source_dim - last : 1;
	if (count > right.size())
		right.resize(count);
	right[count - 1]++;
	count = std::max(left.size(), right.size());
	out.resize(count - left.size());
	out.insert(out.end(), left.rbegin(), left.rend());
	if (!right.empty())
		out.back() += right.front();
	if (right.size() > 1)
		out.insert(out.end(), right.begin() + 1, right.end());
	out.resize(count * 2 - 1);
	return out;
}

// The full-size size the client rebuilds (stream_defoveator::defoveated_size).
inline uint32_t fovea_source(const std::vector<uint16_t> & bands)
{
	const int n = int(bands.size() - 1) / 2;
	uint32_t res = 0;
	for (size_t i = 0; i < bands.size(); i++)
		res += uint32_t(std::abs(n - int(i)) + 1) * bands[i];
	return res;
}

// Stream pixel position (0..stream) of the full-size position u (0..1): for checks.
inline double fovea_stored_of_u(const std::vector<uint16_t> & bands, double u)
{
	const int n = int(bands.size() - 1) / 2;
	const double src = u * fovea_source(bands);
	double acc_out = 0, acc_src = 0;
	for (size_t i = 0; i < bands.size(); i++)
	{
		const int r = std::abs(n - int(i)) + 1;
		if (src <= acc_src + double(r) * bands[i] || i + 1 == bands.size())
			return acc_out + (src - acc_src) / r;
		acc_out += bands[i];
		acc_src += double(r) * bands[i];
	}
	return acc_out;
}
} // namespace gv::wivrn_remote
