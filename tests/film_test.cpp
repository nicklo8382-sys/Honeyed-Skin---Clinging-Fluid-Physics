// Offline check of the layer on the skin: nothing is lost, it stays on him while he moves, it runs the
// other way when he is turned over, and it is still there after he changed clothes.
// Build: c++ -std=c++20 -O2 -pthread -Isrc -Itests tests/film_test.cpp src/core/*.cpp; optionally run with a body.bin
#include "core/StrandTest.h"
#include "mannequin.h"

#include <algorithm>
#include <cstdio>

using namespace hs;

namespace
{
	int g_bad = 0;

	void Check(bool a_ok, const char* a_what)
	{
		std::printf("%s  %s\n", a_ok ? "PASS" : "FAIL", a_what);
		g_bad += !a_ok;
	}

	void CheckSkin(const Body& body)
	{
		const auto& f = body.fine;
		double      coarse = 0, fine = 0, spots = 0;
		float       longest = 0;
		long        bad = 0;
		for (const auto& t : body.tris) {
			coarse += 0.5 * Length(Cross(body.rest[t.p[1]] - body.rest[t.p[0]], body.rest[t.p[2]] - body.rest[t.p[0]]));
		}
		std::vector<Vec3> at;
		for (const auto& s : f.spots) {
			const auto& p = body.tris[static_cast<std::size_t>(s.tri)].p;
			at.push_back(body.rest[p[0]] * s.w[0] + body.rest[p[1]] * s.w[1] + body.rest[p[2]] * s.w[2]);
		}
		for (std::size_t i = 0; i < body.tris.size(); ++i) {
			for (auto t = f.trisAt[i]; t < f.trisAt[i + 1]; ++t) {
				const auto& p = f.tris[t].p;
				fine += 0.5 * Length(Cross(at[p[1]] - at[p[0]], at[p[2]] - at[p[0]]));
				for (int k = 0; k < 3; ++k) {
					longest = (std::max)(longest, Length(at[p[k]] - at[p[(k + 1) % 3]]));
					bad += p[k] == p[(k + 1) % 3];
				}
			}
		}
		for (const float a : f.area) {
			spots += a;
		}
		std::printf("%zu points and %zu triangles made into %zu spots and %zu triangles, longest side %.1f mm, %.3f m2 of %.3f\n", body.points.size(), body.tris.size(), f.spots.size(), f.tris.size(), longest * 1000, fine, coarse);
		Check(std::abs(fine - coarse) < 1e-4 * coarse && std::abs(spots - coarse) < 2e-2 * coarse && bad == 0 && f.trisAt.back() == f.tris.size(), "the finer skin covers the same skin");
	}
}

constexpr float kClosed = 0.6f;  // how far his arms go down until they touch his sides

int main(int argc, char** argv)
{
	const bool       real = argc > 1;  // the arms of the doll are too short to touch it
	const BodySource src = argc > 1 ? LoadBody(argv[1]) : Mannequin();
	const Body       body = MakeBody(src), other = MakeBody(src);
	CheckSkin(body);

	for (int preset = 0; preset < 3; ++preset) {
		StrandTest   t;
		TestSettings set;
		set.kind = TestKind::kRain;
		set.dropSize = 4;
		set.dropRate = 5;
		set.rainWidth = 0.5f;
		auto& f = set.fluid;
		f.splashSpeed = 12;
		if (preset != 1) {
			f.viscosity = preset ? 1500.0f : 15.0f;
			f.runny = preset ? 40.0f : 2.0f;
			f.skin = preset ? 60.0f : 3.0f;
			f.grip = preset ? 150.0f : 25.0f;
			f.surfaceTension = 0.05f;
			f.coat = preset ? 5e-4f : 8e-5f;
		}
		t.figure.body = &body;
		t.figure.rest = body.rest;
		SlowSkin    slow;
		long        spots = 0, off = 0, inside = 0, wrong = 0, inward = 0, tris = 0;
		std::size_t most = 0;
		float       thick = 0, lost = 0, before = 0, after = 0;
		for (int frame = 0; frame < 1500; ++frame) {
			const float time = static_cast<float>(frame) / 60;
			Stance      s;
			s.shift = { 0.05f * std::sin(time * 9), 0.05f * std::sin(time * 7), 0 };
			s.turn = 0.3f * std::sin(time * 3);
			s.bend = 0.3f + 0.3f * std::sin(time * 2);
			t.figure.before = t.figure.now;
			const bool change = frame == 900;
			if (change) {
				before = t.film.Volume();
				t.NewBody(body, other);
				after = t.film.Volume();
				t.figure.body = &other;
				t.figure.rest = other.rest;
			}
			Stand(t.figure.body->bones, s, t.figure.now);
			if (frame == 0) {
				t.figure.before = t.figure.now;
			}
			TestPlace p;
			p.middle = s.shift + Vec3{ 0, 0.02f, 1 };
			p.above = s.shift + Vec3{ 0, 0.02f, 2.2f };
			p.floor = 0;
			t.Update(set, p, 1 / 60.0f);
			lost = (std::max)(lost, t.run.lost);
			most = (std::max)(most, t.film.Spots());
			thick = (std::max)(thick, t.film.Thickest());
			if (frame % 100 != 99) {
				continue;
			}
			slow.Set(*t.figure.body, t.figure.now);
			std::vector<Vec3> at, out;
			for (const auto& d : t.film.drawn) {
				const Pose q = t.Skin().Settled(d.tri);
				at.push_back(q.ToWorld(d.at));
				out.push_back(q.ToWorld(d.out) - q.a);
			}
			for (std::size_t i = 0; i < at.size(); i += 7) {
				const float d = slow.Distance(at[i]);
				++spots;
				off += !(std::abs(d) < 0.0095f);
				inside += d < -0.0005f;
			}
			for (const auto& piece : t.film.pieces) {
			for (std::size_t i = 0; i + 2 < piece.corners.size(); i += 3) {
				const std::size_t x = piece.corners[i], y = piece.corners[i + 1], z = piece.corners[i + 2];
				if (x >= piece.spots.size() || y >= piece.spots.size() || z >= piece.spots.size() || piece.spots.size() > Film::kSpots || piece.corners.size() > Film::kTriangles * 3) {
					++wrong;
					continue;
				}
				const auto a = piece.spots[x], b = piece.spots[y], c = piece.spots[z];
				if (a >= at.size() || b >= at.size() || c >= at.size()) {
					++wrong;
					continue;
				}
				++tris;
				inward += Dot(Cross(at[b] - at[a], at[c] - at[a]), out[a] + out[b] + out[c]) < 0;
			}
			}
		}
		std::printf("preset %d: %.0f ml, layer %.1f ml in up to %zu spots, thickest %.1f mm, lost %.4f%%, %d drops left it | %ld spots looked at: %ld off the skin, %ld inside | %ld triangles: %ld facing inward, %ld wrong | clothes changed: %.2f ml before, %.2f after\n",
			preset, t.run.poured > 0 ? t.run.poured : t.last.poured, t.film.Volume() * 1e6f, most, thick * 1000, lost * 100, t.film.shed, spots, off, inside, tris, inward, wrong, before * 1e6f, after * 1e6f);
		Check(lost < 2e-4f && wrong == 0 && spots > 100, "nothing lost, all of it can be drawn");
		Check(off * 200 < spots && inside * 100 < spots && inward * 100 < tris, "it lies on the skin");
		Check(before > 0 && std::abs(after - before) < 0.02f * before, "it is still there after he changed");
	}

	// He is wet, his arms touch his sides and part again: strings form in between if it is sticky.
	for (const float sticky : { 0.0f, 1.0f }) {
		StrandTest   t;
		TestSettings set;
		set.kind = TestKind::kRain;
		set.dropSize = 3;
		set.dropRate = 20;
		set.rainWidth = 0.7f;
		set.keepGoing = true;
		set.fluid.splashSpeed = 12;
		set.fluid.hanging = 0;
		set.fluid.sticky = sticky;
		t.figure.body = &body;
		t.figure.rest = body.rest;
		int   bridges = 0;
		float longest = 0, lost = 0;
		for (int frame = 0; frame < 700; ++frame) {
			const float time = static_cast<float>(frame) / 60, in = std::clamp(time - 5, 0.0f, 1.0f), away = std::clamp((time - 8) * 0.5f, 0.0f, 1.0f);
			Stance      s;
			s.arms = kClosed * in - 0.35f * away;
			t.figure.before = t.figure.now;
			Stand(body.bones, s, t.figure.now);
			if (frame == 0) {
				t.figure.before = t.figure.now;
			}
			TestPlace p;
			p.middle = { 0, 0.02f, 1 };
			p.above = { 0, 0.02f, 2.2f };
			p.floor = 0;
			t.Update(set, p, 1 / 60.0f);
			lost = (std::max)(lost, t.run.lost);
			int now = 0;
			for (const auto& q : t.pieces) {
				if (q.Rooted(0) && q.Rooted(1)) {
					++now;
					longest = (std::max)(longest, Length(q.pos.back() - q.pos[0]));
				}
			}
			bridges = (std::max)(bridges, now);
		}
		std::printf("sticky %.0f: %d strings formed, up to %d at once, up to %.0f mm apart, lost %.4f%%", sticky, t.film.strung, bridges, longest * 1000, lost * 100);
		// And then he takes everything off.
		const float wet = t.film.Volume();
		t.figure.gone.assign(4096, 1);
		TestPlace p;
		p.middle = { 0, 0.02f, 1 };
		p.above = { 0, 0.02f, 2.2f };
		p.floor = 0;
		t.Update(set, p, 1 / 60.0f);
		int on = 0;
		for (const auto& q : t.pieces) {
			on += q.Touching();
		}
		std::printf(" | taken off: %.2f ml in the layer, then %.2f, %zu streaks, %d still on it\n", wet * 1e6f, t.film.Volume() * 1e6f, t.trails.lines.size(), on);
		Check(lost < 2e-4f && (sticky > 0 ? t.film.strung > 0 || !real : t.film.strung == 0), "strings form between skin that parts, only if it is sticky");
		Check(wet > 0 && t.film.Volume() == 0 && t.trails.lines.empty() && on == 0, "nothing stays where his clothes were");
	}

	// One puddle on his chest. It creeps down; turned upside down it creeps back up.
	StrandTest   t;
	TestSettings set;
	set.kind = TestKind::kDrop;
	set.dropSize = 5;
	set.handGap = 0.01f;
	set.fluid.splatter = 0;
	set.fluid.skin = 6;
	set.fluid.hanging = set.fluid.sticky = 0;  // only the layer itself
	t.figure.body = &body;
	t.figure.rest = body.rest;
	const auto height = [&](bool a_over) {
		double v = 0, z = 0;
		for (const auto& d : t.film.drawn) {
			const float thick = (std::max)(0.0f, d.at.z - 0.00025f);  // it is drawn that much above the skin
			v += thick;
			z += thick * t.Skin().Settled(d.tri).ToWorld(d.at).z;
		}
		z /= (std::max)(1e-9, v);
		return static_cast<float>(a_over ? 2 - z : z);  // along his body, whichever way up he is
	};
	float at[4]{};
	for (int frame = 0; frame < 340; ++frame) {
		Stance s;
		Stand(body.bones, s, t.figure.now);
		const bool over = frame >= 180;
		if (over) {
			for (auto& b : t.figure.now) {  // half a turn about the middle of his body
				b.at = { b.at.x, -b.at.y, 2 - b.at.z };
				for (int k = 0; k < 3; ++k) {
					b.turn.m[1][k] *= -1;
					b.turn.m[2][k] *= -1;
				}
			}
		}
		t.figure.before = t.figure.now;
		TestPlace p;
		p.middle = { 0, 0.02f, 1 };
		p.above = { 0, 0.02f, 2.2f };
		p.hand = { 0.09f, 0.17f, 1.3f };
		p.handWay = { 0, -1, 0 };
		p.floor = -3;
		t.Update(set, p, 1 / 60.0f);
		if (frame == 90 || frame == 179 || frame == 181 || frame == 339) {
			at[frame == 90 ? 0 : frame == 179 ? 1 : frame == 181 ? 2 : 3] = height(over);
		}
	}
	std::printf("middle of a puddle: %.1f mm up, 1.5 s later %.1f | turned over %.1f, 2.6 s later %.1f\n", at[0] * 1000, at[1] * 1000, at[2] * 1000, at[3] * 1000);
	Check(at[1] < at[0] - 0.0002f && at[3] > at[2] + 0.0002f, "it runs down, and the other way when he is turned over");
	std::puts(g_bad ? "FAIL" : "ALL PASS");
	return g_bad != 0;
}
