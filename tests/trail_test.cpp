// Offline check of the streaks. Build: c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/trail_test.cpp src/core/*.cpp
// Run with the path of TestTube.nif, and optionally a body.bin.
#include "core/StrandTest.h"
#include "mannequin.h"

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
	const std::size_t   bytes = StreakKind::kVerts * sizeof(Vertex);
	const std::uint32_t head[2] = { (StreakKind::kVerts << 16) | StreakKind::kTriangles, static_cast<std::uint32_t>(bytes + StreakKind::kTriangles * 6) };
	const auto          at = nif.find(std::string(reinterpret_cast<const char*>(head), 8));
	if (at == std::string::npos) {
		std::puts("FAIL: the streaks' sizes in the nif do not match the code");
		return 1;
	}
	std::vector<std::uint16_t> tris(StreakKind::kTriangles * 3);
	std::memcpy(tris.data(), nif.data() + at + 8 + bytes, tris.size() * 2);

	const Body body = MakeBody(argc > 2 ? LoadBody(argv[2]) : Mannequin());
	bool       good = true;
	for (int preset = 0; preset < 3; ++preset) {
		for (const auto kind : { TestKind::kFive, TestKind::kRain }) {
			for (const float size : { 0.05f, 1.0f }) {
				StrandTest   t;
				TestSettings set;
				set.kind = kind;
				set.dropSize = size;
				set.dropRate = 30;
				auto& f = set.fluid;
				if (preset != 1) {
					const bool thin = preset == 0;
					f.viscosity = thin ? 15.0f : 1500.0f;
					f.runny = thin ? 2.0f : 40.0f;
					f.spring = thin ? 50.0f : 0.0f;
					f.skin = thin ? 3.0f : 60.0f;
					f.grip = thin ? 25.0f : 150.0f;
					f.splatter = thin ? 0.8f : 0.1f;
					f.surfaceTension = 0.05f;
					f.coat = thin ? 0.00008f : 0.0005f;
				}
				t.figure.body = &body;
				t.figure.rest = body.rest;
				std::vector<Vertex> v(StreakKind::kEach);
				std::vector<Rib>    ribs;
				SlowSkin            slow;
				long                bad = 0, off = 0, checked = 0, inward = 0, faces = 0;
				std::size_t         most = 0;
				for (int frame = 0; frame < 60 * 40; ++frame) {
					const float time = static_cast<float>(frame) / 60;
					Stance      s;
					s.shift = { 0.03f * std::sin(time * 3), 0.03f * std::sin(time * 5), 0 };
					s.turn = 0.2f * std::sin(time * 1.5f);
					s.bend = 0.5f + 0.5f * std::sin(time);
					t.figure.before = t.figure.now;
					Stand(body.bones, s, t.figure.now);
					if (frame == 0) {
						t.figure.before = t.figure.now;
					}
					TestPlace p;
					p.above = s.shift + Vec3{ 0, 0.02f, 2.2f };
					p.row = { s.shift + Vec3{ 0, 0, 2.2f }, s.shift + Vec3{ 0.09f, -0.04f, 2.2f }, s.shift + Vec3{ -0.09f, -0.04f, 2.2f }, s.shift + Vec3{ 0.17f, -0.06f, 2.2f }, s.shift + Vec3{ -0.17f, -0.06f, 2.2f } };
					p.middle = s.shift + Vec3{ 0, 0, 1 };
					p.floor = 0;
					if (t.Update(set, p, 1 / 60.0f) == StrandTest::kRunEnded) {
						break;
					}
					most = std::max(most, t.trails.lines.size());
					if (frame % 45) {
						continue;
					}
					slow.Set(body, t.figure.now);
					for (const auto& l : t.trails.lines) {
						t.trails.Ribs(l, t.Skin(), ribs);
						for (const auto& r : ribs) {
							++checked;
							bad += !(Length(r.at[0]) < 10 && Length(r.at[1]) < 10 && Length(r.at[2]) < 10 && Length(r.at[3]) < 10 && Length(r.at[4]) < 10 && Length(r.out) > 0.9f && r.high < 0.01f && r.solid >= 0 && r.solid <= 1);
							off += std::abs(slow.Distance(r.Middle())) > 0.001f || Length(r.at[0] - r.at[4]) > 0.06f;
						}
						for (auto& r : ribs) {  // game size, or the packed numbers are too coarse to check
							for (auto& q : r.at) {
								q = q * 70.0f;
							}
							r.high *= 70;
						}
						BuildStreak(v.data(), ribs);
						for (std::uint32_t i = 0; i < StreakKind::kTriangles / StreakKind::streaks * 3; i += 3) {
							const auto &a = v[tris[i]], &b = v[tris[i + 1]], &c = v[tris[i + 2]];
							const Vec3  e{ b.pos[0] - a.pos[0], b.pos[1] - a.pos[1], b.pos[2] - a.pos[2] }, g{ c.pos[0] - a.pos[0], c.pos[1] - a.pos[1], c.pos[2] - a.pos[2] };
							const auto  N = [](const Vertex& w, int k) { return w.normal[k] / 127.5f - 1.0f; };
							const Vec3  m = Cross(e, g);
							if (Length(m) > 1e-3f) {
								++faces;
								inward += Dot(m, { N(a, 0) + N(b, 0) + N(c, 0), N(a, 1) + N(b, 1) + N(c, 1), N(a, 2) + N(b, 2) + N(c, 2) }) < 0;
							}
						}
					}
				}
				const auto& r = t.last;
				// The mannequin's parts poke through each other, and a ribbon folds where it crosses a joint.
				const bool  ok = !bad && (off * 200 <= checked || off < 10) && (inward * (argc > 2 ? 50 : 20) <= faces || inward < (argc > 2 ? 100 : 1000)) && std::abs(r.lost) < 1e-3f && most <= Trails::kMost;
				good &= ok;
				std::printf("%s preset %d %s %.2f ml: %5.1f ml, %zu streaks holding %2.0f%%, %4d splashes, lost %.4f%% | %ld places: %ld bad, %ld off the skin | faces inward %ld of %ld\n",
					ok ? "PASS" : "FAIL", preset, kind == TestKind::kFive ? "five" : "rain", size, r.poured, most, r.streaks * 100, r.splashes, r.lost * 100, checked, bad, off, inward, faces);
			}
		}
	}
	std::puts(good ? "ALL PASS" : "FAILED");
	return good ? 0 : 1;
}
