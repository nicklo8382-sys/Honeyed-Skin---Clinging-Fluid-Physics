// Offline check of the mesh. Build: c++ -std=c++20 -O2 -pthread -Isrc tests/tube_test.cpp src/core/*.cpp
#include "core/StrandTest.h"
#include "core/TubeMesh.h"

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
	std::ifstream       in(argv[1], std::ios::binary);
	const std::string   nif{ std::istreambuf_iterator<char>(in), {} };
	const std::size_t   bytes = kVerts * sizeof(Vertex);
	const std::uint32_t triangles = kLong.Triangles() + kShort.Triangles();
	std::string         key(8, '\0');
	const std::uint32_t head[2] = { (kVerts << 16) | triangles, static_cast<std::uint32_t>(bytes + triangles * 6) };
	std::memcpy(key.data(), head, 8);
	const auto at = nif.find(key);
	if (at == std::string::npos) {
		std::puts("FAIL: mesh sizes in the nif do not match the code");
		return 1;
	}
	std::vector<Vertex>        rest(kVerts), v(kVerts);
	std::vector<std::uint16_t> tris(triangles * 3);
	std::memcpy(rest.data(), nif.data() + at + 8, bytes);
	std::memcpy(tris.data(), nif.data() + at + 8 + bytes, triangles * 6);

	// The free-hanging tests, drawn with both kinds of tube, some of them pressed flat.
	StrandTest         test;
	TestSettings       set;
	int                bad = 0, inward = 0, checked = 0, runs = 0, order = 0;
	std::vector<Vec3>  pts, press;
	std::vector<float> radii;
	for (int f = 0; f < 3 * 1800; ++f) {
		set.kind = static_cast<TestKind>(f / 1800);
		const float time = f / 60.0f;
		TestPlace   p;
		p.right = { 0.02f * std::sin(time * 1.3f), 0, 1 };
		p.left = { 0.55f, 0, 1 + 0.02f * std::cos(time) };
		p.above = { 0.3f, 0, 2 };
		p.forward = { 0, 1, 0 };
		runs += test.Update(set, p, 1 / 60.0f) == StrandTest::kRunEnded;
		std::uint32_t n = 0;
		for (const auto& t : test.pieces) {
			if (t.lain > 0) {
				continue;  // lying folded on the ground: its tube folds with it, which is no fault of the tube
			}
			pts.clear();
			press.clear();
			for (const auto& q : t.pos) {
				pts.push_back(q * 70.0f);
				press.push_back(Vec3{ 0, 0.6f, 0.8f } * (0.5f + 0.5f * std::sin(time)));
			}
			PointRadii(t, radii);
			for (float& r : radii) {
				r *= 70.0f;
			}
			for (const TubeKind* kind : { &kLong, &kShort }) {
				if (n >= kind->tubes) {
					continue;
				}
				const std::uint32_t first = (kind == &kLong ? 0 : kLong.Verts()) + n * kind->TubeVerts();
				BuildTube(*kind, v.data() + first, pts, radii, f % 2 ? std::span<const Vec3>(press) : std::span<const Vec3>());
				for (std::uint32_t i = first; i < first + kind->TubeVerts(); ++i) {
					bad += !(std::hypot(v[i].pos[0], v[i].pos[1], v[i].pos[2]) < 300.0f);
				}
				const std::uint32_t each = kind->Triangles() / kind->tubes;
				const std::uint32_t t0 = (kind == &kLong ? 0 : kLong.Triangles()) + n * each;
				for (std::uint32_t i = t0 * 3; i < (t0 + each) * 3; i += 3) {
					const auto &a = v[tris[i]], &b = v[tris[i + 1]], &c = v[tris[i + 2]];
					const auto  N = [](const Vertex& w, int k) { return w.normal[k] / 127.5f - 1.0f; };
					const Vec3  e{ b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2] }, g{ c.pos[0] - a.pos[0], c.pos[1] - a.pos[1], c.pos[2] - a.pos[2] };
					const Vec3  m = Cross(e, g);
					if (Length(m) > 1e-3f) {
						++checked;
						inward += Dot(m, { N(a, 0) + N(b, 0) + N(c, 0), N(a, 1) + N(b, 1) + N(c, 1), N(a, 2) + N(b, 2) + N(c, 2) }) < 0;
					}
				}
			}
			++n;
		}
	}
	for (std::uint32_t n = 0; n < kLong.tubes; ++n) {
		HideTube(kLong, v.data() + n * kLong.TubeVerts());
	}
	for (std::uint32_t n = 0; n < kShort.tubes; ++n) {
		HideTube(kShort, v.data() + kLong.Verts() + n * kShort.TubeVerts());
	}
	for (std::uint32_t i = 0; i < kVerts; ++i) {
		order += v[i].uv[0] != rest[i].uv[0] || std::abs(v[i].uv[1] - rest[i].uv[1]) > 1;
	}
	std::printf("%u vertices, %u triangles, %d runs\nnot a number or too far: %d | triangles facing inward: %d of %d | out of order: %d\n", kVerts, triangles, runs, bad, inward, checked, order);
	const bool ok = !bad && inward * 1000 < checked && !order && runs > 9;
	std::puts(ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
