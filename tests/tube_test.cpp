// Offline check of the mesh. Build: c++ -std=c++20 -O2 -Isrc tests/tube_test.cpp src/core/*.cpp
#include "core/StrandTest.h"
#include "core/TubeMesh.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace hs;

int main(int argc, char** argv)
{
	if (argc < 2) {
		return 2;
	}
	std::ifstream     in(argv[1], std::ios::binary);
	const std::string nif{ std::istreambuf_iterator<char>(in), {} };
	const auto        bytes = kVerts * sizeof(Vertex);
	const std::size_t triBytes = kTubes * (kRings - 1) * kSides * 12;
	std::string       key(8, '\0');
	const std::uint32_t head[2] = { (kVerts << 16) | static_cast<std::uint32_t>(triBytes / 6), static_cast<std::uint32_t>(bytes + triBytes) };
	std::memcpy(key.data(), head, 8);
	const auto at = nif.find(key);
	if (at == std::string::npos) {
		std::puts("FAIL: mesh sizes in the nif do not match the code");
		return 1;
	}
	std::vector<Vertex>        rest(kVerts), v(kVerts);
	std::vector<std::uint16_t> tris(triBytes / 2);
	std::memcpy(rest.data(), nif.data() + at + 8, bytes);
	std::memcpy(tris.data(), nif.data() + at + 8 + bytes, triBytes);

	// The whole in-game bench, with hands that sway, at 60 frames a second: 60 s of each test.
	StrandTest   test;
	TestSettings set;
	double       solve = 0, build = 0, worst = 0;
	int          bad = 0, inward = 0, checked = 0, snaps = 0;
	std::size_t  most = 0;
	std::vector<Vec3>  pts;
	std::vector<float> radii;
	std::ofstream      dump(argc > 2 ? argv[2] : "/dev/null", std::ios::binary);
	constexpr int      frames = 3 * 60 * 60;
	float              lost = 0;
	for (int f = 0; f < frames; ++f) {
		set.kind = static_cast<TestKind>(f / 3600);
		const float time = f / 60.0f;
		const Vec3  a{ 0.02f * std::sin(time * 1.3f), 0, 0.02f * std::sin(time * 2.1f) };
		const Vec3  b{ 0.55f + 0.02f * std::sin(time * 1.7f), 0, 0.02f * std::cos(time) };
		const auto  t0 = std::chrono::steady_clock::now();
		const auto  event = test.Update(set, { a, b, { 0.3f, 0, 1.0f }, { 0, 1, 0 }, -1.0f }, 1 / 60.0f);
		const auto t1 = std::chrono::steady_clock::now();
		if (event == StrandTest::kRunEnded) {
			const auto& r = test.last;
			++snaps;
			lost = std::max(lost, r.lost);
			if (snaps < 4 || f % 3600 > 3000) {
				std::printf("test %d: snapped at %.2f s, %.0f cm, %d snaps, up to %d pieces, biggest drop %.0f%%, lost %.4f%%\n", static_cast<int>(r.kind),
					r.snapTime, r.snapLength * 100, r.snaps, r.mostPieces, r.biggestDrop * 100, r.lost * 100);
			}
		}
		std::uint32_t used = 0;
		for (const auto& t : test.pieces) {
			pts.clear();
			for (const auto& p : t.pos) {
				pts.push_back(p * 70.0f);
			}
			PointRadii(t, radii);
			for (float& r : radii) {
				r *= 70.0f;
			}
			BuildTube(v.data() + used++ * kTubeVerts, pts, radii);
		}
		const auto   t2 = std::chrono::steady_clock::now();
		const double s = std::chrono::duration<double, std::micro>(t1 - t0).count(), m = std::chrono::duration<double, std::micro>(t2 - t1).count();
		solve += s;
		build += m;
		worst = std::max(worst, s + m);
		most = std::max(most, test.pieces.size());
		for (std::uint32_t i = 0; i < used * kTubeVerts; ++i) {
			const float d = std::hypot(v[i].pos[0], v[i].pos[1], v[i].pos[2]);
			bad += !(d < 250.0f);
		}
		if (f % 7 == 0) {
			const auto N = [](const Vertex& a_v, int i) { return a_v.normal[i] / 127.5f - 1.0f; };
			for (std::size_t i = 0; i < used * (triBytes / 2 / kTubes); i += 3) {
				const auto &p = v[tris[i]], &q = v[tris[i + 1]], &r = v[tris[i + 2]];
				const Vec3  e{ q.pos[0] - p.pos[0], q.pos[1] - p.pos[1], q.pos[2] - p.pos[2] };
				const Vec3  g{ r.pos[0] - p.pos[0], r.pos[1] - p.pos[1], r.pos[2] - p.pos[2] };
				const Vec3  n = Cross(e, g);
				if (Length(n) > 1e-3f) {
					++checked;
					inward += Dot(n, { N(p, 0) + N(q, 0) + N(r, 0), N(p, 1) + N(q, 1) + N(r, 1), N(p, 2) + N(q, 2) + N(r, 2) }) < 0;
				}
			}
		}
		if (f % 6 == 0 && f % 3600 < 480) {
			dump.write(reinterpret_cast<const char*>(&used), 4);
			dump.write(reinterpret_cast<const char*>(v.data()), used * kTubeVerts * sizeof(Vertex));
		}
	}
	int order = 0;
	HideTube(v.data());
	for (std::uint32_t i = 0; i < kTubeVerts; ++i) {
		order += v[i].uv[0] != rest[i].uv[0] || std::abs(v[i].uv[1] - rest[i].uv[1]) > 1;
	}
	std::printf("%d runs in 3 minutes, up to %zu pieces\n", snaps, most);
	std::printf("not a number or too far: %d | triangles facing inward: %d of %d | out of order: %d\n", bad, inward, checked, order);
	std::printf("per frame: strand %.1f us, tube %.1f us, worst together %.0f us\n", solve / frames, build / frames, worst);
	const bool ok = !bad && inward * 1000 < checked && !order && snaps > 15 && lost < 1e-3f && most < kTubes;
	std::puts(ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
