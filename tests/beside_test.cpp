// Offline check of the physics running beside the drawing, the way the game does it: the liquid is
// worked out for the last pose and drawn on the next one. It has to lie on the skin all the same.
// Build: c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/beside_test.cpp src/core/*.cpp; optionally run with a body.bin
#include "core/Jobs.h"
#include "core/StrandTest.h"
#include "mannequin.h"

#include <chrono>
#include <cstdio>

using namespace hs;

int main(int argc, char** argv)
{
	const Body   body = MakeBody(argc > 1 ? LoadBody(argv[1]) : Mannequin());
	StrandTest   t;
	TestSettings set;
	set.kind = TestKind::kRain;
	set.dropSize = argc > 2 ? static_cast<float>(std::atof(argv[2])) : 1.0f;
	set.dropRate = argc > 3 ? static_cast<float>(std::atof(argv[3])) : 40.0f;
	set.fluid.splashSpeed = 12;
	t.figure.body = &body;
	t.figure.rest = body.rest;

	const auto place = [](const Stance& s) {
		TestPlace p;
		p.middle = s.shift + Vec3{ 0, 0.02f, 1 };
		p.above = s.shift + Vec3{ 0, 0.02f, 2.2f };
		p.floor = 0;
		return p;
	};
	using Clock = std::chrono::steady_clock;
	const auto us = [](Clock::duration d) { return std::chrono::duration<double, std::micro>(d).count(); };
	SlowSkin   slow;
	long       places = 0, off = 0, late = 0, ribs_ = 0, ribsOff = 0, ribsLate = 0;
	double     drawn = 0, beside = 0, waited = 0;
	int        frames = 0;
	std::vector<Vec3> at, press;
	std::vector<Rib>  ribs;
	for (; frames < 1000; ++frames) {
		const float time = static_cast<float>(frames) / 60;
		Stance      s;  // a quick, rough ride: up to about 1.5 m/s
		s.shift = { 0.08f * std::sin(time * 11), 0.10f * std::sin(time * 13), 0.03f * std::sin(time * 17) };
		s.turn = 0.3f * std::sin(time * 5);
		s.bend = 0.5f + 0.4f * std::sin(time * 4);

		auto t0 = Clock::now();
		Jobs::Wait();
		waited += us(Clock::now() - t0);
		t.figure.before = t.figure.now;
		Stand(body.bones, s, t.figure.now);
		if (frames == 0) {
			t.figure.before = t.figure.now;
		}
		const auto now = place(s);
		t0 = Clock::now();
		t.Repose();
		if (frames % 20 == 0) {
			slow.Set(body, t.figure.now);
		}
		for (const auto& q : t.pieces) {
			t.Shown(q, now, at, press);
			for (std::size_t i = 0; frames % 20 == 0 && i < at.size(); ++i) {
				if (q.touch[i].shape >= 0 && !q.hangs) {
					++places;
					const float room = 0.004f + 0.6f * q.PointRadius(i);
					off += std::abs(slow.Distance(at[i])) > room;
					late += std::abs(slow.Distance(q.pos[i])) > room;
				}
			}
		}
		for (const auto& l : t.trails.lines) {
			Trails::Shown(l, t.Skin(), ribs);
			for (std::size_t k = 0; frames % 20 == 0 && k < ribs.size(); ++k) {
				++ribs_;
				ribsOff += std::abs(slow.Distance(ribs[k].Middle())) > 0.001f;
				const Pose was = t.Skin().Settled(l.ready[k].tri);
				ribsLate += std::abs(slow.Distance(was.ToWorld(l.ready[k].rib.Middle()))) > 0.001f;
			}
		}
		drawn += frames % 20 ? us(Clock::now() - t0) : 0;
		Jobs::Start([&, now] {
			const auto t1 = Clock::now();
			t.Update(set, now, 1 / 60.0f);
			beside += us(Clock::now() - t1);
		});
	}
	Jobs::Wait();
	std::printf("%ld places of liquid on skin: %ld off it as drawn (%ld if drawn late) | %ld of streaks: %ld off (%ld if drawn late)\n", places, off, late, ribs_, ribsOff, ribsLate);
	std::printf("beside %.0f us a frame, placing it %.0f us, lost %.5f%%\n", beside / frames, drawn / frames, t.run.lost * 100);
	const bool ok = places > 1000 && off * 100 < places && ribsOff * 100 < ribs_ && t.run.lost < 1e-3f;
	std::puts(ok ? "PASS" : "FAIL");
	return ok ? 0 : 1;
}
