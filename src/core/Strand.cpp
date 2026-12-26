// Rod steps adapted from Stable Cosserat Rods (https://github.com/jerryhsu32/StableCosseratRods)
// Copyright 2025 Jerry Hsu, MIT licence: see THIRD_PARTY.md. Taken from sim/iterate.cpp, sim/vbd.cpp
// and sim/lambda.cpp; rewritten for one unbranched chain without glm, KittenEngine or OpenGL.
// The viscous-thread rules follow Bergou et al., Discrete Viscous Threads, SIGGRAPH 2010.
#include "core/Strand.h"

#include <algorithm>
#include <array>

namespace hs
{
	namespace
	{
		constexpr float kPi = 3.14159265f;
		constexpr Vec3  kX{ 1, 0, 0 };
		constexpr float kTiny = 1e-4f;     // m: no segment counts as shorter, even with both ends in one place
		constexpr float kFastest = 15.0f;  // m/s: only tiny scraps of watery liquid ever get near this

		Quat operator*(const Quat& a, const Quat& b) { return { b.v * a.w + a.v * b.w + Cross(a.v, b.v), a.w * b.w - Dot(a.v, b.v) }; }
		Quat Inverse(const Quat& q) { return { q.v * -1.0f, q.w }; }
		float Dot4(const Quat& a, const Quat& b) { return Dot(a.v, b.v) + a.w * b.w; }
		Vec3 Rotate(const Quat& q, const Vec3& p)
		{
			const Vec3 a = p * q.w + Cross(q.v, p);
			return a * q.w + Cross(q.v, a) + q.v * Dot(p, q.v);
		}
		Quat Normal(const Quat& q)
		{
			const float l = std::sqrt(Dot4(q, q));
			return l > 1e-20f ? Quat{ q.v * (1 / l), q.w / l } : Quat{};
		}
		Quat FromTo(const Vec3& a, const Vec3& b)  // unit vectors
		{
			Vec3        h = (a + b) * 0.5f;
			const float l = Length(h);
			h = l > 1e-6f ? h * (1 / l) : Vec3{ 0, 1, 0 };
			return { Cross(a, h), Dot(a, h) };
		}

		// Closed-form orientation update ("iterateSegLambda" in the original).
		void Orient(Thread& t, std::size_t s, const Vec3& edge, float kss, const std::vector<float>& kbt, const std::vector<Quat>& rest)
		{
			const Vec3 v = edge * (-2 * kss / t.len[s]);
			Quat       b{ {}, 0 };
			const auto add = [&](const Quat& target, float k) {
				const float sign = Dot4(t.rot[s], target) > 0 ? k : -k;
				b.v += target.v * sign;
				b.w += target.w * sign;
			};
			if (s > 0) {
				add(t.rot[s - 1] * rest[s - 1], kbt[s - 1]);
			}
			if (s + 1 < t.Segments()) {
				add(t.rot[s + 1] * Inverse(rest[s]), kbt[s]);
			}
			const float lb = std::sqrt(Dot4(b, b));
			const float lv = Length(v);
			if (lv < 1e-20f) {
				return;
			}
			if (Length(edge) < 1e-7f) {
				return;
			}
			if (lb < 1e-6f * lv) {
				t.rot[s] = FromTo(kX, edge * (1 / Length(edge)));
				return;
			}
			const float lambda = lv + lb;
			Quat        q = Quat{ v, 0 } * b * Quat{ kX, 0 };
			q.v += b.v * lambda;
			q.w += b.w * lambda;
			t.rot[s] = Normal(q);
		}
	}

	float Thread::Radius(std::size_t s) const { return std::sqrt(volume[s] / (kPi * len[s])); }
	float Thread::TotalLength() const
	{
		float l = 0;
		for (const float x : len) {
			l += x;
		}
		return l;
	}
	float Thread::TotalVolume() const
	{
		double v = 0;
		for (const float x : volume) {
			v += x;
		}
		return static_cast<float>(v);
	}

	Thread MakeThread(const Vec3& a, const Vec3& b, float a_volume, std::size_t a_segments, const Vec3& a_va, const Vec3& a_vb)
	{
		Thread      t;
		const Vec3  d = b - a;
		const float l = (std::max)(kTiny * a_segments, Length(d));
		float       sum = 0;
		for (std::size_t i = 0; i <= a_segments; ++i) {
			t.pos.push_back(a + d * (static_cast<float>(i) / a_segments));
			t.vel.push_back(a_va + (a_vb - a_va) * (static_cast<float>(i) / a_segments));
		}
		for (std::size_t s = 0; s < a_segments; ++s) {
			const float u = 2.0f * (s + 0.5f) / a_segments - 1.0f;
			t.len.push_back(l / a_segments);
			const float x = static_cast<float>(s);
			const float uneven = 0.10f * std::sin(x * 1.9f + 0.7f) + 0.08f * std::sin(x * 3.1f + 2.0f);
			t.volume.push_back((1.0f + 0.5f * u * u) * (1.0f + uneven));
			t.rot.push_back(Length(d) > 1e-6f ? FromTo(kX, d * (1 / Length(d))) : Quat{});
			sum += t.volume.back();
		}
		for (float& v : t.volume) {
			v *= a_volume / sum;
		}
		t.held[0] = t.held[1] = true;
		return t;
	}

	void Step(Thread& t, const Fluid& f, const Vec3 (&ends)[2], const Vec3& g, float h, int passes, Positions how)
	{
		const std::size_t n = t.Segments();
		if (n == 0) {
			return;
		}
		static thread_local std::vector<float> kss, kbt, mass, diag, off;
		static thread_local std::vector<Quat>  rest;
		static thread_local std::vector<Vec3>  y, dx, rhs;
		kss.resize(n);
		kbt.resize(n);
		rest.resize(n);
		mass.assign(n + 1, 0.0f);
		y.resize(n + 1);
		dx.resize(n + 1);
		diag.resize(n + 1);
		off.resize(n + 1);
		rhs.resize(n + 1);

		// Viscous thread: the shape it has now is its rest shape, so it only resists CHANGE.
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(kTiny, Length(t.pos[s + 1] - t.pos[s]));
			// Stretching stiffness 3 mu A / h. The solver stores it times the length, and A x length
			// is the volume, so this never changes as the thread thins. The force does: it is kss / len.
			kss[s] = 3 * f.viscosity * t.volume[s] / h;
			mass[s] += 0.5f * f.density * t.volume[s];
			mass[s + 1] += 0.5f * f.density * t.volume[s];
		}
		for (std::size_t s = 0; s + 1 < n; ++s) {
			rest[s] = Inverse(t.rot[s]) * t.rot[s + 1];
			const float l = 0.5f * (t.len[s] + t.len[s + 1]);
			const float area = 0.5f * (t.volume[s] + t.volume[s + 1]) / l;
			// Bending 3 mu A r^2 / (4 h); the solver wants 4 B / length. Twist uses the same value.
			kbt[s] = 4 * (3 * f.viscosity * area * (area / kPi) / (4 * h)) / l;
		}

		// Where each point would go on its own: speed, gravity and surface tension.
		for (std::size_t i = 0; i <= n; ++i) {
			Vec3 a = g;
			// Surface energy with fixed volume pulls along the thread with a force of tension x pi x r.
			// A thin, runny thread would shrink faster than a step can follow, so it is limited to a
			// quarter of its length a step.
			const auto pull = [&](std::size_t s, float sign) {
				const float r = t.Radius(s);
				const float tension = (std::min)(f.surfaceTension, 0.25f * 3 * f.viscosity * r / h);
				a += (t.pos[s + 1] - t.pos[s]) * (sign * tension * kPi * r / (t.len[s] * mass[i]));
			};
			if (i < n) {
				pull(i, 1);
			}
			if (i > 0) {
				pull(i - 1, -1);
			}
			y[i] = t.vel[i] * h + a * (h * h);
			dx[i] = t.vel[i] * h;
		}
		if (t.held[0]) {
			dx[0] = ends[0] - t.pos[0];
		}
		if (t.held[1]) {
			dx[n] = ends[1] - t.pos[n];
		}

		// Start each orientation turned the way its segment is already moving. Otherwise a swinging
		// thread is held back by last step's directions and needs many more passes. Not in the original.
		for (std::size_t s = 0; s < n; ++s) {
			const Vec3  was = t.pos[s + 1] - t.pos[s];
			const Vec3  now = was + (dx[s + 1] - dx[s]);
			const float a = Length(was), b = Length(now);
			if (a > 1e-7f && b > 1e-7f) {
				t.rot[s] = Normal(FromTo(was * (1 / a), now * (1 / b)) * t.rot[s]);
			}
		}

		const float ih2 = 1 / (h * h);
		const auto  fixed = [&](std::size_t i) { return (i == 0 && t.held[0]) || (i == n && t.held[1]); };
		for (int p = 0; p < passes; ++p) {
			if (how == Positions::kExact) {
				// With the orientations fixed, positions are a linear chain: solve it in one sweep.
				for (std::size_t i = 0; i <= n; ++i) {
					if (fixed(i)) {
						diag[i] = 1;
						rhs[i] = dx[i];
						off[i] = 0;
						continue;
					}
					diag[i] = mass[i] * ih2;
					rhs[i] = y[i] * (mass[i] * ih2);
					off[i] = 0;
					if (i < n) {
						const float w = kss[i] / (t.len[i] * t.len[i]);
						const Vec3  c = (t.pos[i + 1] - t.pos[i]) - Rotate(t.rot[i], kX) * t.len[i];
						diag[i] += w;
						rhs[i] += c * w;
						if (fixed(i + 1)) {
							rhs[i] += dx[i + 1] * w;
						} else {
							off[i] = -w;
						}
					}
					if (i > 0) {
						const float w = kss[i - 1] / (t.len[i - 1] * t.len[i - 1]);
						const Vec3  c = (t.pos[i] - t.pos[i - 1]) - Rotate(t.rot[i - 1], kX) * t.len[i - 1];
						diag[i] += w;
						rhs[i] += c * -w;
						if (fixed(i - 1)) {
							rhs[i] += dx[i - 1] * w;
						}
					}
				}
				for (std::size_t i = 1; i <= n; ++i) {
					const float low = off[i - 1];  // symmetric; 0 next to a fixed point
					const float m = low / diag[i - 1];
					diag[i] -= m * off[i - 1];
					rhs[i] += rhs[i - 1] * -m;
				}
				dx[n] = rhs[n] * (1 / diag[n]);
				for (std::size_t i = n; i-- > 0;) {
					dx[i] = (rhs[i] + dx[i + 1] * -off[i]) * (1 / diag[i]);
				}
			} else {
				// "iterateVertVBD" in the original.
				for (std::size_t i = 0; i <= n; ++i) {
					if (fixed(i)) {
						continue;
					}
					float H = mass[i] * ih2;
					Vec3  force = (y[i] - dx[i]) * H;
					for (int side = 0; side < 2; ++side) {
						if ((side == 0 && i == 0) || (side == 1 && i == n)) {
							continue;
						}
						const std::size_t s = side ? i : i - 1;
						const std::size_t o = side ? i + 1 : i - 1;
						const float       order = side ? 1.0f : -1.0f;
						const float       il = 1 / t.len[s];
						const Vec3        c = ((t.pos[o] - t.pos[i]) + (dx[o] - dx[i])) * (order * il) - Rotate(t.rot[s], kX);
						const float       k = kss[s] * il;
						force += c * (order * k);
						H += k * il;
					}
					dx[i] += force * (1 / H);
				}
			}
			for (std::size_t s = 0; s < n; ++s) {
				Orient(t, s, (t.pos[s + 1] - t.pos[s]) + (dx[s + 1] - dx[s]), kss[s], kbt, rest);
			}
		}

		const float keep = (std::max)(0.0f, 1 - f.drag * h);
		const float furthest = kFastest * h;
		for (std::size_t i = 0; i <= n; ++i) {
			if (const float d = Length(dx[i]); !fixed(i) && d > furthest) {
				dx[i] = dx[i] * (furthest / d);
			}
			t.vel[i] = dx[i] * (fixed(i) ? 1 / h : keep / h);
			t.pos[i] += dx[i];
		}
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(kTiny, Length(t.pos[s + 1] - t.pos[s]));
		}
		t.age += h;
	}

	void Drain(Thread& t, const Fluid& f, const Vec3& g, float h)
	{
		const std::size_t n = t.Segments();
		if (n < 2) {
			return;
		}
		for (std::size_t s = 0; s + 1 < n; ++s) {
			// Laminar flow down a round thread: pi r^4 density g / (8 viscosity).
			const Vec3  d = t.pos[s + 2] - t.pos[s];
			const float along = Dot(g, d) / (std::max)(1e-6f, Length(d));
			const auto  from = along > 0 ? s : s + 1;
			const auto  to = along > 0 ? s + 1 : s;
			if ((from == 0 && t.held[0]) || (from + 1 == n && t.held[1])) {
				continue;  // liquid touching a surface stays on it, so a foot is left behind
			}
			const float r = t.Radius(from);
			const float flow = kPi * r * r * r * r * f.density * std::abs(along) / (8 * f.runny);
			const float move = (std::min)(flow * h, 0.1f * t.volume[from]);
			t.volume[from] -= move;
			t.volume[to] += move;
		}
		// A place much fatter than its neighbours spreads out: surface tension does not allow a disc.
		for (std::size_t s = 0; s < n; ++s) {
			const float r = t.Radius(s);
			for (int side = -1; side <= 1; side += 2) {
				if ((side < 0 && s == 0) || (side > 0 && s + 1 == n)) {
					continue;
				}
				const std::size_t o = side < 0 ? s - 1 : s + 1;
				const float       step = 0.5f * (t.len[s] + t.len[o]);
				if (r - t.Radius(o) > 0.7f * step) {
					const float move = 0.08f * t.volume[s];
					t.volume[s] -= move;
					t.volume[o] += move;
				}
			}
		}
	}

	void Remesh(Thread& t, float shortest)
	{
		const float longest = (std::max)(2.2f * shortest, 1.6f * t.TotalLength() / kMaxSegments);
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			if (t.len[s] <= longest || t.Segments() >= kMaxSegments) {
				continue;
			}
			const auto at = static_cast<std::ptrdiff_t>(s);
			const Vec3 mid = (t.pos[s] + t.pos[s + 1]) * 0.5f;
			const Vec3 v = (t.vel[s] + t.vel[s + 1]) * 0.5f;
			t.pos.insert(t.pos.begin() + at + 1, mid);
			t.vel.insert(t.vel.begin() + at + 1, v);
			t.len[s] *= 0.5f;
			t.volume[s] *= 0.5f;
			const Quat  q = t.rot[s];
			const float l = t.len[s], vol = t.volume[s];
			t.len.insert(t.len.begin() + at, l);
			t.volume.insert(t.volume.begin() + at, vol);
			t.rot.insert(t.rot.begin() + at, q);
			++s;
		}
		for (std::size_t s = 0; s + 1 < t.Segments() && t.Segments() > 4;) {
			if (t.len[s] + t.len[s + 1] >= shortest) {
				++s;
				continue;
			}
			// Drop the point between them; its momentum goes to the two that stay.
			const auto  at = static_cast<std::ptrdiff_t>(s);
			const float a = t.volume[s], b = t.volume[s + 1];
			const Vec3  extra = (t.vel[s + 1] - (t.vel[s] * b + t.vel[s + 2] * a) * (1 / (a + b)));
			const float share = 0.5f;
			if (!(s == 0 && t.held[0])) {
				t.vel[s] += extra * share;
			}
			if (!(s + 2 == t.Segments() && t.held[1])) {
				t.vel[s + 2] += extra * share;
			}
			t.volume[s] = a + b;
			t.volume.erase(t.volume.begin() + at + 1);
			t.pos.erase(t.pos.begin() + at + 1);
			t.vel.erase(t.vel.begin() + at + 1);
			t.len.erase(t.len.begin() + at + 1);
			t.rot.erase(t.rot.begin() + at + 1);
			const Vec3 d = t.pos[s + 1] - t.pos[s];
			t.len[s] = (std::max)(kTiny, Length(d));
			if (const float real = Length(d); real > 1e-7f) {
				t.rot[s] = FromTo(kX, d * (1 / real));
			}
		}
	}

	int Snap(Thread& t, const Fluid& f, std::vector<Thread>& out)
	{
		// One break at a time, at the thinnest place: its neighbours get its liquid.
		std::size_t at = t.Segments();
		float       thinnest = f.breakRadius;
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			if (t.Radius(s) < thinnest) {
				thinnest = t.Radius(s);
				at = s;
			}
		}
		const std::size_t n = t.Segments();
		if (at == n || n < 2) {
			return 0;
		}
		const float v = t.volume[at];
		const bool  left = at > 0, right = at + 1 < n;
		if (left) {
			t.volume[at - 1] += v * (right ? 0.5f : 1.0f);
		}
		if (right) {
			t.volume[at + 1] += v * (left ? 0.5f : 1.0f);
			Thread     b;
			const auto k = static_cast<std::ptrdiff_t>(at) + 1;
			b.pos.assign(t.pos.begin() + k, t.pos.end());
			b.vel.assign(t.vel.begin() + k, t.vel.end());
			b.rot.assign(t.rot.begin() + k, t.rot.end());
			b.len.assign(t.len.begin() + k, t.len.end());
			b.volume.assign(t.volume.begin() + k, t.volume.end());
			b.held[1] = t.held[1];
			if (!left) {
				t = std::move(b);
				return 1;
			}
			out.push_back(std::move(b));
		}
		t.pos.resize(at + 1);
		t.vel.resize(at + 1);
		t.rot.resize(at);
		t.len.resize(at);
		t.volume.resize(at);
		t.held[1] = false;
		return 1;
	}
}
