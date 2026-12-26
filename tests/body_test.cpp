// Offline check of every test on the bench, against a standing body.
// Build: c++ -std=c++20 -O2 -pthread -Isrc tests/body_test.cpp src/core/*.cpp
#include "core/StrandTest.h"
#include "core/TubeMesh.h"
#include "mannequin.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace hs;

int main(int argc, char** argv)
{
	const char* names[] = { "pull", "held", "blob", "drop", "five", "rain", "face", "shaft", "stress" };
	int         fails = 0;
	const float sway = argc > 2 ? 0.0f : 1.0f;
	const Body  body = MakeBody(argc > 3 ? LoadBody(argv[3]) : Mannequin());
	const int   stance = argc > 4 ? std::stoi(argv[4]) : 0;  // 0 as modelled, 1 arms down, 2 arms up, 3 bent over, 4 looking down and aside
	std::printf("body: %zu points, %zu triangles, stance %d\n", body.points.size(), body.tris.size(), stance);
	for (int k = argc > 1 ? std::stoi(argv[1]) : 3; k < (argc > 1 ? std::stoi(argv[1]) + 1 : static_cast<int>(TestKind::kTotal)); ++k) {
		for (int hard = argc > 5 ? std::stoi(argv[5]) : 0; hard < (argc > 5 ? std::stoi(argv[5]) + 1 : argc > 2 ? 1 : 3); ++hard) {
			StrandTest   t;
			TestSettings set;
			set.kind = static_cast<TestKind>(k);
			if (hard) {  // the menu's thin and honey-thick, and a hundred shots
				auto& f = set.fluid;
				f = {};
				const bool thin = hard == 1;
				f.viscosity = thin ? 15.0f : 1500.0f;
				f.runny = thin ? 2.0f : 40.0f;
				f.thinning = thin ? 0.6f : 0.2f;
				f.spring = thin ? 50.0f : 0.0f;
				f.skin = thin ? 3.0f : 60.0f;
				f.grip = thin ? 25.0f : 150.0f;
				f.splatter = thin ? 0.8f : 0.1f;
				f.surfaceTension = 0.05f;
				f.coat = thin ? 0.00008f : 0.0005f;
				set.dropRate = 40;
				set.strength = thin ? 8.0f : 3.5f;
				set.jets = 100;
			}
			t.figure.body = &body;
			t.figure.rest = body.rest;
			SlowSkin slow;
			std::size_t most = 0;  // streaks at once
			long     above = 0, settled = 0;  // on skin, and of those more than 3 mm over it
			double              total = 0, worst = 0;
			int                 frames = 0;
			float               deepest = 0;
			long                points = 0, buried = 0;  // buried: more than 3 mm inside
			std::ofstream       dump(argc > 2 ? argv[2] : "/dev/null", std::ios::binary);
			std::vector<Vertex> verts(kLong.TubeVerts());
			for (; frames < 60 * 40; ++frames) {
				const float time = static_cast<float>(frames) / 60;
				const Vec3  shift{ sway * 0.03f * std::sin(time * 3), sway * 0.03f * std::sin(time * 5), sway * 0.01f * std::sin(time * 7) };
				const float turn = sway * 0.2f * std::sin(time * 1.5f);
				Stance s;
				s.shift = shift;
				s.turn = turn;
				s.arms = stance == 1 ? 0.35f : stance == 2 ? -1.0f : 0;
				s.bend = stance == 3 ? 1.2f : 0;
				s.nod = stance == 4 ? 0.5f : 0;
				s.look = stance == 4 ? 0.6f : 0;
				t.figure.before = t.figure.now;
				Stand(body.bones, s, t.figure.now);
				if (frames == 0) {
					t.figure.before = t.figure.now;
				}
				TestPlace p;
				p.middle = shift + Vec3{ 0, 0, 1.0f };
				p.above = shift + Vec3{ 0, 0.02f, 2.2f };
				p.right = shift + Vec3{ 0.4f, 0.4f, 1.0f };
				p.left = shift + Vec3{ -0.4f, 0.4f, 1.0f };
				p.hand = shift + Vec3{ 0.42f, 0.04f, 1.3f };
				if (argc > 3) {  // beside the back of the real hand
					p.hand = shift + Vec3{ 0.437f, 0.066f, 0.972f } + Vec3{ 0.85f, 0.13f, 0.51f } * 0.086f;
					p.handWay = Vec3{ 0.85f, 0.13f, 0.51f } * -1.0f;
				}
				p.row = { shift + Vec3{ 0, 0, 2.2f }, shift + Vec3{ 0.09f, -0.04f, 2.2f }, shift + Vec3{ -0.09f, -0.04f, 2.2f }, shift + Vec3{ 0.17f, -0.06f, 2.2f }, shift + Vec3{ -0.17f, -0.06f, 2.2f } };
				p.face = shift + Vec3{ 0, 0.12f, 1.72f };
				p.forward = { 0, 1, 0 };
				p.tip = shift + Vec3{ 0, 0.26f, 0.905f };
				p.tipDirection = { 0, 0.8f, 0.6f };
				p.hasTip = true;
				p.floor = 0;
				const auto   t0 = std::chrono::steady_clock::now();
				const auto   event = t.Update(set, p, 1 / 60.0f);
				const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
				total += us;
				worst = std::max(worst, us);
				most = std::max(most, t.trails.lines.size());
				if (event == StrandTest::kRunEnded) {
					break;
				}
				if (argc > 2 && frames % 3 == 0) {
					std::vector<float> radii;
					std::uint32_t      n = static_cast<std::uint32_t>(t.pieces.size());
					dump.write(reinterpret_cast<const char*>(&n), 4);
					for (const auto& q : t.pieces) {
						std::vector<Vec3> press;
						for (const auto& c : q.touch) {
							press.push_back(c.shape >= 0 ? c.normal * c.grown : Vec3{});
						}
						PointRadii(q, radii);
						BuildTube(kLong, verts.data(), q.pos, radii, press);
						dump.write(reinterpret_cast<const char*>(verts.data()), static_cast<std::streamsize>(verts.size() * sizeof(Vertex)));
					}
				}
				if (frames % 4) {
					continue;
				}
				slow.Set(body, t.figure.now);
				for (const auto& q : t.pieces) {
					for (std::size_t i = 0; i < q.pos.size(); ++i) {
						if (q.held[0] && i == 0) {
							continue;
						}
						const float here = slow.Distance(q.pos[i]);
						if (q.touch[i].shape >= 0 && q.touch[i].grown > 0.5f && !q.hangs) {
							++settled;
							above += here > 0.003f + 0.3f * q.PointRadius(i);
						}
						deepest = std::min(deepest, here);
						++points;
						buried += here < -0.003f;
					}
				}
			}
			const auto& r = t.last;
			const bool  ok = r.lost < 1e-3f && buried * (argc > 3 ? 200 : 100) < points  /* the mannequin's parts overlap, and liquid gets in between */ && above * 100 <= settled && r.poured > 0 && r.mostPieces <= static_cast<int>(StrandTest::kMaxPieces);
			fails += !ok;
			std::printf("%s %-6s %s: %5.1f ml, skin %3.0f%%, streaks %2.0f%% in %3zu, floor %3.0f%%, removed %.1f%%, pieces %3d, joined %3d, splashed %3d, let go %3d, hardest %.1f m/s, lost %.4f%%, deepest %.1f mm, buried %.2f%%, hovering %.2f%% | %.0f us, worst %.0f\n",
				ok ? "PASS" : "FAIL", names[k], hard == 2 ? "honey " : hard ? "thin  " : "medium", r.poured, r.onSkin * 100, r.streaks * 100, most, r.onFloor * 100, r.removed * 100, r.mostPieces, r.merged, r.splashes, r.letGo, r.hardest, r.lost * 100, deepest * 1000, 100.0 * buried / std::max(1L, points), 100.0 * above / std::max(1L, settled), total / frames, worst);
		}
	}
	std::puts(fails ? "FAILED" : "ALL PASS");
	return fails != 0;
}
