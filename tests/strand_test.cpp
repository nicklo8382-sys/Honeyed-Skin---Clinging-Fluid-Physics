// Offline checks of the strand. Build: c++ -std=c++20 -O2 -Isrc tests/strand_test.cpp src/core/Strand.cpp
#include "core/Strand.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

using namespace hs;

namespace
{
	int        g_fails = 0;
	const Vec3 kDown{ 0, 0, -9.81f };

	void Check(const char* a_name, bool a_ok, const std::string& a_detail)
	{
		std::printf("%s  %s: %s\n", a_ok ? "PASS" : "FAIL", a_name, a_detail.c_str());
		g_fails += !a_ok;
	}
	template <class... A>
	std::string F(const char* a_f, A... a)
	{
		char b[256];
		std::snprintf(b, sizeof b, a_f, a...);
		return b;
	}
	// No thinning or springiness: what the textbook formulas describe.
	Fluid Plain()
	{
		Fluid f;
		f.viscosity = 300;
		f.surfaceTension = 0.05f;
		f.breakRadius = 0.0004f;
		f.runny = 5;
		f.thinning = f.spring = 0;
		return f;
	}
	Thread Even(const Vec3& a, const Vec3& b, float r, std::size_t n)
	{
		const float v = 3.14159265f * r * r * Length(b - a);
		Thread      t = MakeThread(a, b, v, n);
		std::fill(t.volume.begin(), t.volume.end(), v / n);
		return t;
	}

	// Pull a strand apart as in the game test. Returns the time it snapped, or -1.
	struct Pull
	{
		float snap = -1, atLength = 0, volumeError = 0, thin = 1, thick = 0, worstSpeed = 0;
		int   pieces = 0;
	};
	Pull Run(const Fluid& f, int passes, Positions how, float speed = 0.12f, float reach = 0.55f, bool print = false)
	{
		std::vector<Thread> all{ MakeThread({ 0, 0, 1 }, { 0.03f, 0, 1 }, 1.0e-6f, 12) };
		const float         v0 = all[0].TotalVolume();
		Pull                r;
		for (int i = 0; i < 120 * 12; ++i) {
			const float d = std::min(reach, 0.03f + speed * i / 120.0f);
			const Vec3  ends[2] = { { 0, 0, 1 }, { d * 0.96f, 0, 1 - d * 0.28f } };
			std::vector<Thread> fresh;
			for (auto& t : all) {
				Step(t, f, ends, kDown, 1 / 120.0f, passes, how);
				Drain(t, f, kDown, 1 / 120.0f);
				Remesh(t, 0.004f);
				if (Snap(t, f, fresh) && r.snap < 0) {
					r.snap = i / 120.0f;
					r.atLength = d;
				}
			}
			for (auto& t : fresh) {
				all.push_back(std::move(t));
			}
			float v = 0;
			for (auto& t : all) {
				v += t.TotalVolume();
				for (auto& p : t.vel) {
					r.worstSpeed = std::max(r.worstSpeed, Length(p));
				}
			}
			r.volumeError = std::max(r.volumeError, std::abs(v - v0) / v0);
			if (r.snap < 0) {
				r.thin = 1;
				r.thick = 0;
				for (std::size_t s = 0; s < all[0].Segments(); ++s) {
					r.thin = std::min(r.thin, all[0].Radius(s));
					r.thick = std::max(r.thick, all[0].Radius(s));
				}
				if (print && i % 60 == 0) {
					float low = 9;
					for (auto& p : all[0].pos) {
						low = std::min(low, p.z);
					}
					std::printf("      t %.1f s: apart %.0f cm, thread %.0f cm, %zu segments, radius %.2f to %.2f mm, lowest point %.0f cm down\n", i / 120.0f,
						d * 100, all[0].TotalLength() * 100, all[0].Segments(), r.thin * 1000, r.thick * 1000, (1 - low) * 100);
				}
			}
			r.pieces = static_cast<int>(all.size());
			if (all.size() > 400) {
				return r;  // runaway: the caller reports it
			}
		}
		return r;
	}
}

int main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	// 1. A hanging thread stretches under its own weight at rho g L^2 / (6 mu).
	for (const float mu : { 500.0f, 5000.0f }) {
		Fluid f = Plain();
		f.viscosity = mu;
		f.surfaceTension = 0;
		f.drag = 0;
		Thread t = Even({ 0, 0, 1 }, { 0, 0, 0.9f }, 0.003f, 16);
		t.held[1] = false;
		const Vec3 ends[2] = { { 0, 0, 1 }, {} };
		for (int i = 0; i < 6; ++i) {
			Step(t, f, ends, kDown, 1 / 480.0f);
		}
		const float l0 = t.TotalLength();
		Step(t, f, ends, kDown, 1 / 480.0f);
		const float got = (t.TotalLength() - l0) * 480, want = 1000 * 9.81f * l0 * l0 / (6 * mu);
		Check("stretch under its own weight", std::abs(got / want - 1) < 0.05f, F("mu %.0f: %.5f m/s, theory %.5f (%.1f%%)", mu, got, want, 100 * (got / want - 1)));
	}
	// 2. Surface tension thins a thread that is free to move at its ends: radius falls at tension / (6 mu).
	{
		Fluid f = Plain();
		f.viscosity = 20;
		f.drag = 0;
		Thread t = Even({ 0, 0, 0 }, { 0.05f, 0, 0 }, 0.001f, 16);
		t.held[0] = t.held[1] = false;
		for (int i = 0; i < 240; ++i) {
			Step(t, f, { {}, {} }, {}, 1 / 240.0f);
		}
		const float got = t.Radius(8), want = 0.001f + 0.05f / (6 * 20);
		Check("surface tension shortens a free piece", std::abs(got - want) / want < 0.05f, F("radius after 1 s %.4f mm, theory %.4f", got * 1000, want * 1000));
	}
	// 3. Pull apart: thins, necks, snaps, keeps its volume.
	Fluid f = Plain();
	std::puts("      pulling the default strand:");
	const Pull a = Run(f, 2, Positions::kExact, 0.12f, 0.55f, true);
	Check("snaps when pulled", a.snap > 0.5f && a.snap < 11, F("after %.2f s, %.0f cm apart", a.snap, a.atLength * 100));
	Check("necks before it snaps", a.thick > 2.5f * a.thin, F("radius %.2f to %.2f mm in the last moment", a.thin * 1000, a.thick * 1000));
	Check("volume", a.volumeError < 1e-3f, F("worst change %.4f%%", a.volumeError * 100));
	// 4. Settled: more passes must not change the answer much. Necking exaggerates tiny differences,
	// so compare with a fully settled run.
	const Pull b = Run(f, 64, Positions::kExact);
	std::printf("      snap time with 2, 4, 16, 64 passes: %.3f %.3f %.3f %.3f s\n", a.snap, Run(f, 4, Positions::kExact).snap, Run(f, 16, Positions::kExact).snap, b.snap);
	Check("2 passes are enough", std::abs(b.snap / a.snap - 1) < 0.05f, F("snaps at %.3f s, settled %.3f s", a.snap, b.snap));
	for (const float mu : { 150.0f, 1500.0f }) {
		Fluid g = Plain();
		g.viscosity = mu;
		const Pull e = Run(g, 2, Positions::kExact), o = Run(g, 4, Positions::kGaussSeidel), o2 = Run(g, 64, Positions::kGaussSeidel);
		std::printf("      mu %.0f, snap time: exact %.2f s | original point-by-point, 4 passes %.2f s, 64 passes %.2f s\n", mu, e.snap, o.snap, o2.snap);
	}
	// 5. Nothing explodes over the whole range of the sliders.
	int bad = 0;
	for (const float mu : { 2.0f, 20.0f, 200.0f, 2000.0f, 10000.0f }) {
		for (const float st : { 0.0f, 0.05f, 0.5f }) {
			for (const float br : { 0.0001f, 0.0005f, 0.002f }) {
				Fluid g = Plain();
				g.viscosity = mu;
				g.surfaceTension = st;
				g.breakRadius = br;
				const Pull p = Run(g, 2, Positions::kExact);
				if (!(p.volumeError < 2e-3f) || !std::isfinite(p.worstSpeed) || p.pieces > 200) {
					++bad;
					std::printf("      bad: mu %.0f tension %.2f break %.4f: volume %.4f speed %.1f pieces %d\n", mu, st, br, p.volumeError, p.worstSpeed, p.pieces);
				}
			}
		}
	}
	Check("stable over the slider range", bad == 0, F("%d of 45 went wrong", bad));
	// 6. Both ends in exactly the same place, as with touching skin.
	{
		Thread     t = MakeThread({ 0, 0, 1 }, { 0, 0, 1 }, 5e-6f, 8);
		const Vec3 ends[2] = { { 0, 0, 1 }, { 0, 0, 1 } };
		float      reach = 0;
		for (int i = 0; i < 600; ++i) {
			Step(t, Plain(), ends, kDown, 1 / 120.0f, 2);
			Drain(t, Plain(), kDown, 1 / 120.0f);
			Remesh(t, 0.004f);
			for (const auto& p : t.pos) {
				reach = std::max(reach, Length(p - ends[0]));
			}
		}
		Check("ends in one place", std::isfinite(t.TotalVolume()) && std::isfinite(t.pos[1].x) && std::isfinite(reach), F("volume %.2f ml, reach %.2f m", t.TotalVolume() * 1e6f, reach));
	}
	// 7. Crumpled thick strands. The first game crash came from here: one in tens of thousands broke.
	{
		std::uint32_t seed = 12345;
		const auto    u = [&] {
			seed = seed * 1664525u + 1013904223u;
			return static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;
		};
		int broken = 0;
		for (int k = 0; k < 200000; ++k) {
			const std::size_t n = 2 + static_cast<std::size_t>(k % 10);
			const Vec3        o{ 20.9f, 14.4f, 1.9f };
			Thread            t = MakeThread(o, o + Vec3{ n * 1e-4f, 0, 0 }, 1e-7f * n, n);
			t.held[0] = t.held[1] = false;
			for (auto& p : t.pos) {
				p += Vec3{ u(), u(), u() } * 1e-4f;
			}
			Fluid g = Plain();
			g.viscosity = 5000;
			Step(t, g, { {}, {} }, kDown, 1 / 120.0f, 2);
			bool bad = false;
			for (const auto& v : t.vel) {
				bad |= !(Length(v) < 3);
			}
			broken += bad;
		}
		Check("crumpled thick strands", broken == 0, F("%d of 200000 broke", broken));
	}
	// 8. Cost: a full 32-segment strand, 2 steps a frame.
	{
		Thread     t = Even({ 0, 0, 1 }, { 0.4f, 0, 1 }, 0.001f, 32);
		const Vec3 ends[2] = { { 0, 0, 1 }, { 0.4f, 0, 1 } };
		Fluid      g;
		g.breakRadius = 0;
		g.viscosity = 5000;
		const auto t0 = std::chrono::steady_clock::now();
		for (int i = 0; i < 4000; ++i) {
			Step(t, g, ends, {}, 1 / 120.0f, 2);
			Drain(t, g, kDown, 1 / 120.0f);
			Remesh(t, 0.004f);
		}
		const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 2000;
		Check("cost", us < 100, F("%.1f us a frame for a full strand (2 steps)", us));
	}
	std::puts(g_fails ? "FAILED" : "ALL PASS");
	return g_fails != 0;
}
