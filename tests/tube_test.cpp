// Offline check of the test mesh. Build: c++ -std=c++20 -O2 -Isrc tests/tube_test.cpp src/core/TubeMesh.cpp
#include "core/TubeMesh.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

int main(int argc, char** argv)
{
	if (argc < 2) {
		return 2;
	}
	std::ifstream     in(argv[1], std::ios::binary);
	const std::string nif{ std::istreambuf_iterator<char>(in), {} };
	const auto        bytes = hs::kVerts * sizeof(hs::Vertex);
	const std::size_t triBytes = hs::kStrands * (hs::kRings - 1) * hs::kSides * 12;
	std::string       key(8, '\0');
	const std::uint32_t head[2] = { (hs::kVerts << 16) | static_cast<std::uint32_t>(triBytes / 6), static_cast<std::uint32_t>(bytes + triBytes) };
	std::memcpy(key.data(), head, 8);
	const auto at = nif.find(key);
	int        bad = 0;
	if (at == std::string::npos) {
		std::puts("FAIL: mesh sizes in the nif do not match the code");
		return 1;
	}
	const auto* rest = reinterpret_cast<const hs::Vertex*>(nif.data() + at + 8);
	const auto* tris = reinterpret_cast<const std::uint16_t*>(nif.data() + at + 8 + bytes);

	std::vector<hs::Vertex> v;
	double                  worst = 0, total = 0;
	float                   reach = 0;
	int                     inward = 0;
	const auto N = [](const hs::Vertex& a, int i) { return a.normal[i] / 127.5f - 1.0f; };
	for (int f = 0; f < 2000; ++f) {
		const auto t0 = std::chrono::steady_clock::now();
		hs::BuildTube(v, f * 0.0333f, f % 2);
		const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
		total += us;
		worst = std::max(worst, us);
		for (const auto& p : v) {
			const float x = p.pos[0], y = p.pos[1], z = p.pos[2] + 35.0f;
			const float d = std::sqrt(x * x + y * y + z * z);
			if (!(d < 55.0f)) {
				++bad;
			}
			reach = std::max(reach, d);
		}
		if (f % 50 == 0) {
			for (std::size_t i = 0; i < triBytes / 2; i += 3) {
				const auto &a = v[tris[i]], &b = v[tris[i + 1]], &c = v[tris[i + 2]];
				float       e[3], g[3];
				for (int k = 0; k < 3; ++k) {
					e[k] = b.pos[k] - a.pos[k];
					g[k] = c.pos[k] - a.pos[k];
				}
				const float n[3] = { e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0] };
				const float area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
				if (area > 1e-3f && n[0] * N(a, 0) + n[1] * N(a, 1) + n[2] * N(a, 2) < 0) {
					++inward;
				}
			}
		}
	}
	// Same vertex order: every vertex keeps its texture position.
	int order = 0;
	for (std::uint32_t i = 0; i < hs::kVerts; ++i) {
		order += v[i].uv[0] != rest[i].uv[0] || std::abs(v[i].uv[1] - rest[i].uv[1]) > 1;
	}
	std::printf("outside bound or not a number: %d, furthest %.1f of 55\n", bad, reach);
	std::printf("triangles facing inward: %d\nvertices out of order: %d\n", inward, order);
	std::printf("build: %.0f us average, %.0f us worst, %zu bytes\n", total / 2000, worst, bytes);
	const bool ok = !bad && !inward && !order;
	std::puts(ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
