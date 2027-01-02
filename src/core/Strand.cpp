// Rod steps adapted from Stable Cosserat Rods (https://github.com/jerryhsu32/StableCosseratRods)
// Copyright 2025 Jerry Hsu, MIT licence: see THIRD_PARTY.md. Taken from sim/iterate.cpp, sim/vbd.cpp
// and sim/lambda.cpp; rewritten for one unbranched chain without glm, KittenEngine or OpenGL.
// The viscous-thread rules follow Bergou et al., Discrete Viscous Threads, SIGGRAPH 2010.
#include "core/Strand.h"

#include <cstring>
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

	float Thread::PointVolume(std::size_t i) const { return 0.5f * ((i > 0 ? volume[i - 1] : 0.0f) + (i < volume.size() ? volume[i] : 0.0f)); }
	float Thread::PointRadius(std::size_t i) const
	{
		const std::size_t a = i ? i - 1 : 0;
		const std::size_t b = i < len.size() ? i : len.size() - 1;
		// Never fatter than the ball its own liquid and its neighbours' would make.
		const float both = volume[a] + (b != a ? volume[b] : 0);
		return (std::min)(std::sqrt((volume[a] + volume[b]) / (kPi * (len[a] + len[b]))), std::cbrt(both * 0.2387f));
	}
	int Thread::Touching() const
	{
		int n = 0;
		for (const auto& t : touch) {
			n += t.shape >= 0;
		}
		return n;
	}

	void Thread::InsertPoint(std::size_t s)
	{
		const auto at = static_cast<std::ptrdiff_t>(s);
		pos.insert(pos.begin() + at + 1, (pos[s] + pos[s + 1]) * 0.5f);
		vel.insert(vel.begin() + at + 1, (vel[s] + vel[s + 1]) * 0.5f);
		Touch between;
		if (touch[s].shape >= 0 && touch[s].shape == touch[s + 1].shape) {
			// Between two points that lie on skin: this one lies there too, instead of dropping on to it.
			const Touch& b = touch[s + 1];
			between = touch[s];
			between.local = (between.local + b.local) * 0.5f;
			between.slide = (between.slide + b.slide) * 0.5f;
			between.carry = (between.carry + b.carry) * 0.5f;
		}
		between.flown = (std::max)(touch[s].flown, touch[s + 1].flown);
		touch.insert(touch.begin() + at + 1, between);
		for (auto* v : { &len, &rest, &volume }) {
			const float half = (*v)[s] * 0.5f;
			(*v)[s] = half;
			v->insert(v->begin() + at, half);
		}
		for (auto* v : { &pull, &rate }) {
			const float same = (*v)[s];
			v->insert(v->begin() + at, same);
		}
		const Quat q = rot[s];
		rot.insert(rot.begin() + at, q);
	}
	float Thread::BallRadius() const { return std::cbrt(TotalVolume() * 3 / (4 * kPi)); }

	Vec3 Thread::Middle(float& extent) const
	{
		Vec3  c;
		float all = 0;
		for (std::size_t s = 0; s < volume.size(); ++s) {
			c += (pos[s] + pos[s + 1]) * (0.5f * volume[s]);
			all += volume[s];
		}
		c = c * (1 / (std::max)(1e-15f, all));
		extent = 0;
		for (const auto& p : pos) {
			extent = (std::max)(extent, Length(p - c));
		}
		return c;
	}

	void Thread::Straighten()
	{
		for (std::size_t s = 0; s < rot.size(); ++s) {
			const Vec3 d = pos[s + 1] - pos[s];
			if (const float l = Length(d); l > 1e-7f) {
				rot[s] = FromTo(kX, d * (1 / l));
			}
		}
	}

	void Thread::RoundOff()
	{
		float       extent;
		const Vec3  c = Middle(extent);
		const float all = TotalVolume(), r = BallRadius();
		Vec3        way{ 0, 0, -1 };
		float       furthest = 1e-5f;
		for (const auto& p : pos) {
			if (const float l = Length(p - c); l > furthest) {
				furthest = l;
				way = (p - c) * (1 / l);
			}
		}
		Vec3 v;
		for (std::size_t s = 0; s < volume.size(); ++s) {
			v += (vel[s] + vel[s + 1]) * (0.5f * volume[s] / all);
		}
		const float half = std::clamp(extent, 0.6f * r, 1.3f * r);
		pos = { c - way * half, c, c + way * half };
		vel.assign(3, v);
		float flown = 0;
		for (const auto& k : touch) {
			flown = (std::max)(flown, k.flown);
		}
		touch.assign(3, Touch{});
		for (auto& k : touch) {
			k.flown = flown;
		}
		rot.assign(2, FromTo(kX, way));
		len.assign(2, half);
		rest = len;
		volume.assign(2, 0.5f * all);
		pull.assign(2, 0.0f);
		rate.assign(2, 0.0f);
	}

	void Thread::DropFirst()
	{
		pos.erase(pos.begin());
		vel.erase(vel.begin());
		touch.erase(touch.begin());
		rot.erase(rot.begin());
		for (auto* v : { &len, &rest, &volume, &pull, &rate }) {
			v->erase(v->begin());
		}
		held[0] = false;
	}
	void Thread::DropLast()
	{
		pos.pop_back();
		vel.pop_back();
		touch.pop_back();
		rot.pop_back();
		for (auto* v : { &len, &rest, &volume, &pull, &rate }) {
			v->pop_back();
		}
		held[1] = false;
	}
	void Thread::AddFirst(const Vec3& a_pos, const Vec3& a_vel, float a_volume)
	{
		const Vec3  d = pos[0] - a_pos;
		const float l = Length(d);
		pos.insert(pos.begin(), a_pos);
		vel.insert(vel.begin(), a_vel);
		touch.insert(touch.begin(), Touch{});
		rot.insert(rot.begin(), l > 1e-6f ? FromTo(kX, d * (1 / l)) : Quat{});
		len.insert(len.begin(), (std::max)(kTiny, l));
		rest.insert(rest.begin(), (std::max)(kTiny, l));
		volume.insert(volume.begin(), a_volume);
		pull.insert(pull.begin(), 0.0f);
		rate.insert(rate.begin(), 0.0f);
	}

	Hue HueOf(const Fluid& f, int a_kind)
	{
		Hue         h;
		const float much = std::clamp(f.changes, 0.0f, 1.0f);
		float       most = 0, least = 255;
		// The dried colour as set, if that is asked for; else the dried colour takes the liquid's own tint
		// (a white liquid dries as set, a red one to a pale red: until 0.9.51 every one dried the same pale white).
		const float top = (std::max)({ f.colour[0], f.colour[1], f.colour[2], 1.0f });
		for (int k = 0; k < 3; ++k) {
			const float fresh = std::clamp(f.colour[k], 0.0f, 255.0f);
			const float dried = std::clamp(f.driedOwn >= 0.5f ? f.dried[k] : f.dried[k] * (0.35f + 0.65f * fresh / top), 0.0f, 255.0f);
			h.fresh[k] = static_cast<std::uint8_t>(std::nearbyint(fresh));
			h.dry[k] = static_cast<std::uint8_t>(std::nearbyint(fresh + (dried - fresh) * much));
			most = (std::max)(most, fresh);
			least = (std::min)(least, fresh);
		}
		// By itself: a full or a dark colour counts for much, white and pale grey for little.
		const float found = 0.12f + 0.88f * (std::max)(most > 0 ? (most - least) / most : 0.0f, 1.0f - most / 255.0f);
		h.power = static_cast<std::uint8_t>(std::clamp(std::nearbyint(255.0f * (f.strength > 0 ? f.strength : found)), 1.0f, 255.0f));
		h.kind = static_cast<std::uint8_t>(std::clamp(a_kind, 0, 255));
		h.see = static_cast<std::uint8_t>(std::clamp(std::nearbyint(255.0f * f.opacity), 8.0f, 255.0f));
		return h;
	}

	Fluid Warmed(const Fluid& f, float seconds, float thick)
	{
		Fluid       g = f;
		const float by = thick / (1 + 4 * f.warming * (1 - std::exp(-seconds / 20)));
		g.viscosity *= by;
		g.runny *= by;
		g.skin *= by;
		return g;
	}

	float Dryness(const Fluid& f, float age)
	{
		return f.drying * std::clamp((age / (std::max)(1.0f, f.stay) - 0.35f) / 0.65f, 0.0f, 1.0f);
	}

	// How long this strand can get before it lets go: the liquid's reach, up to 28% more or less from one
	// strand to the next, so that they do not all part at the same length. From how much is in it, which
	// stays the same while it hangs.
	static float Reach(const Thread& t, const Fluid& f)
	{
		const float   v = t.TotalVolume();
		std::uint32_t bits = 0;
		std::memcpy(&bits, &v, sizeof(bits));
		bits = (bits >> 6) * 2654435761u;
		return f.reach * (0.72f + 0.56f * static_cast<float>((bits >> 8) & 0xFFFF) / 65535.0f);
	}

	float DryLook(const Fluid& f, float age)
	{
		return (std::min)(1.0f, 3 * f.drying) * std::clamp((age / (std::max)(1.0f, f.stay) - 0.35f) / 0.65f, 0.0f, 1.0f);
	}

	Thread MakeDrop(const Vec3& a_pos, const Vec3& a_vel, float a_volume)
	{
		// About as long as it is wide, along the way it flies.
		const float r = std::cbrt(a_volume * 3 / (4 * kPi));
		const float speed = Length(a_vel);
		const Vec3  d = speed > 0.01f ? a_vel * (1 / speed) : Vec3{ 0, 0, -1 };
		Thread      t = MakeThread(a_pos - d * r, a_pos + d * r, a_volume, 2, a_vel, a_vel);
		t.held[0] = t.held[1] = false;
		return t;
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
		t.touch.resize(a_segments + 1);
		t.rest = t.len;
		t.pull.assign(a_segments, 0.0f);
		t.rate.assign(a_segments, 0.0f);
		t.held[0] = t.held[1] = true;
		return t;
	}

	void Step(Thread& t, const Fluid& f, const Vec3 (&ends)[2], const Vec3& g, float h, int passes, Positions how)
	{
		const std::size_t n = t.Segments();
		if (n == 0) {
			return;
		}
		static thread_local std::vector<float>  kss, kbt, mass, off, mu, start;
		static thread_local std::vector<double> own, pivot;
		static thread_local std::vector<std::array<double, 3>> sum;
		static thread_local std::vector<Quat>  rest;
		static thread_local std::vector<Vec3>  y, dx;
		kss.resize(n);
		mu.resize(n);
		start.resize(n);
		kbt.resize(n);
		rest.resize(n);
		mass.assign(n + 1, 0.0f);
		y.resize(n + 1);
		dx.resize(n + 1);
		own.resize(n + 1);
		pivot.resize(n + 1);
		sum.resize(n + 1);
		off.resize(n + 1);

		// Viscous thread: the shape it has now is its rest shape, so it only resists CHANGE.
		// What hangs from something is drawn out by its own weight, and long molecules line up as it is: that
		// makes it stiffer, so it sags into a string instead of dropping off. In flight it is not.
		const bool  hung = (t.held[0] || t.held[1]) && !t.feeding;
		const float thins = hung ? f.thinning * (1 - 0.8f * f.together) : f.thinning;
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(kTiny, Length(t.pos[s + 1] - t.pos[s]));
			start[s] = t.len[s];
			// The more it is drawn out the firmer: fat it gives way, thin it holds.
			mu[s] = f.viscosity * (hung ? 1 + 12 * f.together * std::clamp((0.0028f - t.Radius(s)) / 0.002f, 0.0f, 1.0f) : 1.0f);
			if (f.thinning > 0) {
				// Flows more easily the faster it is stretched, as far as a hundredth of its thickness.
				const float x = 0.5f * t.rate[s];
				mu[s] *= (std::max)(0.01f, std::pow(1 + x * x, -0.4f * thins));
			}
			if (t.pull[s] < 0 && t.rate[s] > 4) {
				// Pushed together fast, a thread folds up instead of passing the push on like a rod.
				mu[s] *= 0.05f;
			}
			// Stretching stiffness 3 mu A / h. The solver stores it times the length, and A x length
			// is the volume, so this never changes as the thread thins. The force does: it is kss / len.
			kss[s] = 3 * mu[s] * t.volume[s] / h;
			if (f.spring > 0) {
				// A spring beside it, which pulls back to an older length.
				const float wv = kss[s] / (t.len[s] * t.len[s]);
				const float ws = f.spring * (1 - 0.6f * f.together) * t.volume[s] / (t.rest[s] * t.rest[s]);
				const float both = (wv * t.len[s] + ws * t.rest[s]) / (wv + ws);
				kss[s] = (wv + ws) * both * both;
				t.len[s] = both;
			}
			mass[s] += 0.5f * f.density * t.volume[s];
			mass[s + 1] += 0.5f * f.density * t.volume[s];
		}
		for (std::size_t s = 0; s + 1 < n; ++s) {
			rest[s] = Inverse(t.rot[s]) * t.rot[s + 1];
			if (t.touch[s + 1].shape < 0) {  // surface tension smooths kinks out, or a slack string looks like wire
				rest[s].v = rest[s].v * std::exp(-h * (2 + 10 * f.together));
				rest[s] = Normal(rest[s]);
			}
			const float l = 0.5f * (t.len[s] + t.len[s + 1]);
			const float area = 0.5f * (t.volume[s] + t.volume[s + 1]) / l;
			// Bending 3 mu A r^2 / (4 h); the solver wants 4 B / length. Twist uses the same value.
			kbt[s] = 4 * (3 * 0.5f * (mu[s] + mu[s + 1]) * area * (area / kPi) / (4 * h)) / l;
		}

		// Where each point would go on its own: speed, gravity and surface tension.
		for (std::size_t i = 0; i <= n; ++i) {
			Vec3 a = g;
			// Surface energy with fixed volume pulls along the thread with a force of tension x pi x r.
			// A thin, runny thread would shrink faster than a step can follow, so it is limited to a
			// quarter of its length a step.
			const auto pull = [&](std::size_t s, float sign) {
				const float r = t.Radius(s);
				const float tension = (std::min)(f.surfaceTension, 0.25f * 3 * mu[s] * r / h);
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
		const bool moved = t.move.size() == n + 1;
		for (std::size_t i = 0; moved && i <= n; ++i) {
			if (t.touch[i].shape >= 0) {
				dx[i] = t.move[i];
			}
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
		const auto  fixed = [&](std::size_t i) { return (i == 0 && t.held[0]) || (i == n && t.held[1]) || (moved && t.touch[i].shape >= 0); };
		for (int p = 0; p < passes; ++p) {
			if (how == Positions::kExact) {
				// With the orientations fixed, positions are a linear chain: solve it in one sweep.
				// own: what holds a point apart from the points it is solved with.
				for (std::size_t i = 0; i <= n; ++i) {
					auto& r = sum[i];
					off[i] = 0;
					if (fixed(i)) {
						own[i] = 1;
						r = { dx[i].x, dx[i].y, dx[i].z };
						continue;
					}
					const double heavy = static_cast<double>(mass[i]) * ih2;
					own[i] = heavy;
					r = { y[i].x * heavy, y[i].y * heavy, y[i].z * heavy };
					const auto join = [&](std::size_t s, std::size_t o, float sign) {
						const double w = kss[s] / (static_cast<double>(t.len[s]) * t.len[s]);
						const Vec3   c = ((t.pos[s + 1] - t.pos[s]) - Rotate(t.rot[s], kX) * t.len[s]) * sign;
						r[0] += c.x * w;
						r[1] += c.y * w;
						r[2] += c.z * w;
						if (fixed(o)) {
							own[i] += w;
							r[0] += dx[o].x * w;
							r[1] += dx[o].y * w;
							r[2] += dx[o].z * w;
						} else if (o > i) {
							off[i] = static_cast<float>(-w);
						}
					};
					if (i < n) {
						join(i, i + 1, 1);
					}
					if (i > 0) {
						join(i - 1, i - 1, -1);
					}
				}
				// A crumpled thick thread has springs millions of times stronger than its weight. Taking
				// one from the other in the usual sweep leaves nothing, or less than nothing, so this
				// follows what is left over (`extra`) by adding only, which can never reach zero.
				double extra = own[0];
				for (std::size_t i = 0; i <= n; ++i) {
					const double w = i < n ? -static_cast<double>(off[i]) : 0.0;
					pivot[i] = extra + w;
					if (i < n) {
						const double m = w / pivot[i];
						sum[i + 1][0] += sum[i][0] * m;
						sum[i + 1][1] += sum[i][1] * m;
						sum[i + 1][2] += sum[i][2] * m;
						extra = own[i + 1] + extra * m;
					}
				}
				double last[3] = { 0, 0, 0 };
				for (std::size_t i = n + 1; i-- > 0;) {
					const double w = i < n ? -static_cast<double>(off[i]) : 0.0;
					for (int k = 0; k < 3; ++k) {
						last[k] = (sum[i][k] + last[k] * w) / pivot[i];
					}
					dx[i] = { static_cast<float>(last[0]), static_cast<float>(last[1]), static_cast<float>(last[2]) };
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
			if (const float d = Length(dx[i]); !(d < 100.0f)) {
				dx[i] = {};  // not a usable number: stay put rather than spread it
				t.vel[i] = {};
			} else if (!fixed(i) && d > furthest) {
				dx[i] = dx[i] * (furthest / d);
			}
			t.vel[i] = dx[i] * (fixed(i) ? 1 / h : keep / h);
			t.pos[i] += dx[i];
		}
		for (std::size_t s = 0; s < n; ++s) {
			const float now = (std::max)(kTiny, Length(t.pos[s + 1] - t.pos[s]));
			t.pull[s] = kss[s] / t.len[s] * (now / t.len[s] - 1);
			t.rate[s] += 0.3f * (std::abs(now - start[s]) / (start[s] * h) - t.rate[s]);
			t.len[s] = now;
			// The spring only remembers small stretches: past half again its length it has simply flowed.
			// It also forgets by itself in about a second and a half, and never pushes.
			t.rest[s] += (now - t.rest[s]) * (std::min)(1.0f, h / 1.5f);
			t.rest[s] = std::clamp(t.rest[s], now / 1.5f, now);
		}
		t.age += h;
	}

	void Drain(Thread& t, const Fluid& f, const Vec3& g, float h)
	{
		if (t.bead) {
			return;
		}
		const std::size_t n = t.Segments();
		if (n < 2) {
			return;
		}
		// Down a hanging string the liquid runs in its outer layer, over a core that stays: faster where
		// there is more of it, so thick places catch up with thin ones and slide down as lumps.
		const float core = (t.held[0] || t.held[1] ? 0.0014f : 0.0011f) - 0.0006f * f.together;
		const float slides = 0.03f * std::pow(9 / f.runny, 0.6f) * (0.3f + 1.4f * f.together);  // m/s, for 2 mm
		for (std::size_t s = 0; s + 1 < n; ++s) {
			// Laminar flow down a round thread: pi r^4 density g / (8 viscosity).
			const Vec3  d = t.pos[s + 2] - t.pos[s];
			const float along = Dot(g, d) / (std::max)(1e-6f, Length(d));
			const auto  from = along > 0 ? s : s + 1;
			const auto  to = along > 0 ? s + 1 : s;
			const float r = t.Radius(from);
			const bool  root = (from == 0 && t.held[0]) || (from + 1 == n && t.held[1]);
			float       flow = root ? 0.0f : kPi * r * r * r * r * f.density * std::abs(along) / (8 * f.runny);
			const bool  air = t.touch[s].shape < 0 || t.touch[s + 1].shape < 0 || t.touch[s + 2].shape < 0;
			const float foot = root ? (std::max)(core, 0.0012f) : core;  // where it holds on, a little always stays
			if (air && r > foot) {
				const float fat = (std::min)(9.0f, r * r / 4e-6f);
				flow += kPi * (r * r - foot * foot) * slides * fat * std::abs(along) / 9.81f;
			}
			const float move = (std::min)(flow * h, 0.2f * t.volume[from]);
			t.volume[from] -= move;
			t.volume[to] += move;
		}
		// A place much fatter than its neighbours spreads out: surface tension does not allow a disc. The
		// drop at a loose end may be as round as a ball.
		for (std::size_t s = 0; s < n; ++s) {
			const float r = t.Radius(s);
			const bool  tip = (s == 0 && !t.held[0] && t.touch[0].shape < 0) || (s + 1 == n && !t.held[1] && t.touch[n].shape < 0);
			for (int side = -1; side <= 1; side += 2) {
				if ((side < 0 && s == 0) || (side > 0 && s + 1 == n)) {
					continue;
				}
				const std::size_t o = side < 0 ? s - 1 : s + 1;
				const float       step = 0.5f * (t.len[s] + t.len[o]);
				if (r - t.Radius(o) > (tip ? 1.6f : 0.7f) * step) {
					const float move = 0.08f * t.volume[s];
					t.volume[s] -= move;
					t.volume[o] += move;
				}
			}
		}
	}

	void DrawIn(Thread& t, const Fluid& f, float h)
	{
		if (t.bead || t.feeding || t.Segments() < 3) {
			return;
		}
		const std::size_t n = t.Segments();
		for (const bool last : { false, true }) {
			const std::size_t end = last ? n : 0, next = last ? n - 1 : 1, seg = last ? n - 1 : 0;
			if (t.held[last ? 1 : 0] || t.touch[end].shape >= 0) {
				continue;
			}
			// Its length shrinks by a share a second; the liquid in it stays, so it gets fatter.
			const float by = 1 - std::exp(-h * (1 + 7 * f.together) * std::clamp(std::pow(9 / f.runny, 0.4f), 0.4f, 2.0f));
			t.pos[end] += (t.pos[next] - t.pos[end]) * by;
			t.len[seg] = (std::max)(kTiny, t.len[seg] * (1 - by));
			t.rest[seg] = (std::min)(t.rest[seg], t.len[seg]);
		}
	}

	void Remesh(Thread& t, float shortest)
	{
		if (t.bead) {
			return;
		}
		const float longest = (std::max)(2.2f * shortest, 1.6f * t.TotalLength() / kMaxSegments);
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			if (t.len[s] <= longest || t.Segments() >= kMaxSegments) {
				continue;
			}
			t.InsertPoint(s);
			++s;
		}
		for (std::size_t s = 0; s + 1 < t.Segments() && t.Segments() > 2;) {
			// On skin a strand needs no more points than it is wide, so crumpled ones become a streak.
			const bool  lies = t.touch[s].shape >= 0 && t.touch[s + 1].shape >= 0 && t.touch[s + 2].shape >= 0;
			// The drop at a loose end is one piece, about as long as it is wide.
			// But not the neck it hangs from: taken into the drop it could never draw out.
			const float ra = t.Radius(s), rb = t.Radius(s + 1);
			const bool  tip = (std::min)(ra, rb) > 0.6f * (std::max)(ra, rb) && ((s == 0 && !t.held[0] && t.touch[0].shape < 0) || (s + 2 == t.Segments() && !t.held[1] && t.touch[s + 2].shape < 0));
			const float least = lies ? (std::max)(shortest, 1.4f * t.PointRadius(s + 1)) : tip ? (std::max)(shortest, 2 * t.PointRadius(s + 1)) : shortest;
			if (t.len[s] + t.len[s + 1] >= least) {
				++s;
				continue;
			}
			// Drop the point between them; its momentum goes to the two that stay.
			const auto  at = static_cast<std::ptrdiff_t>(s);
			const float a = t.volume[s], b = t.volume[s + 1];
			const Vec3  extra = (t.vel[s + 1] - (t.vel[s] * b + t.vel[s + 2] * a) * (1 / (a + b)));
			const float share = 0.5f;
			// Keep a hold on the skin if the point that goes was the one holding.
			for (const std::size_t k : { s, s + 2 }) {
				if (t.touch[s + 1].shape >= 0 && t.touch[k].shape < 0 && !(k == 0 && t.held[0]) && !(k == t.Segments() && t.held[1])) {
					t.touch[k] = t.touch[s + 1];
					t.pos[k] = t.pos[s + 1];
					t.vel[k] = t.vel[s + 1];
					break;
				}
			}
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
			t.touch.erase(t.touch.begin() + at + 1);
			t.rest[s] += t.rest[s + 1];
			t.rest.erase(t.rest.begin() + at + 1);
			t.pull.erase(t.pull.begin() + at + 1);
			t.rate.erase(t.rate.begin() + at + 1);
			const Vec3 d = t.pos[s + 1] - t.pos[s];
			t.len[s] = (std::max)(kTiny, Length(d));
			if (const float real = Length(d); real > 1e-7f) {
				t.rot[s] = FromTo(kX, d * (1 / real));
			}
		}
	}

	int Snap(Thread& t, const Fluid& f, std::vector<Thread>& out)
	{
		if (t.bead) {
			return 0;
		}
		// One break at a time, at the thinnest place: its neighbours get its liquid.
		std::size_t at = t.Segments();
		// Never more than half of what this piece usually measures, or a thick setting shreds it at once.
		const float usual = std::sqrt(t.TotalVolume() / (kPi * (std::max)(kTiny, t.TotalLength())));
		// But nothing gets thinner than a tenth of a millimetre, even a thread that thins evenly.
		float       thinnest = (std::max)(1e-4f, (std::min)(f.breakRadius * (1.35f - 0.7f * f.together), 0.5f * usual));
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			// Pulled quickly it draws out into a fine thread before it breaks.
			if (t.Radius(s) < thinnest && t.Radius(s) < (std::max)(1e-4f, (std::min)(f.breakRadius * (1.35f - 0.7f * f.together), 0.5f * usual) * std::clamp(1.1f - 0.12f * t.rate[s], 0.35f, 1.0f))) {
				thinnest = t.Radius(s);
				at = s;
			}
		}
		return Cut(t, at, out);
	}

	int Cut(Thread& t, std::size_t at, std::vector<Thread>& out)
	{
		const std::size_t n = t.Segments();
		if (at >= n || n < 2) {
			return 0;
		}
		const float v = t.volume[at];
		const bool  left = at > 0, right = at + 1 < n;
		if (left) {
			t.volume[at - 1] += v * (right ? 0.5f : 1.0f);
		}
		if (right) {
			t.volume[at + 1] += v * (left ? 0.5f : 1.0f);
			Thread b = t;
			for (std::size_t i = 0; i <= at; ++i) {
				b.DropFirst();
			}
			b.age = 0;
			b.source = -1;
			b.feeding = false;
			if (!left) {
				t = std::move(b);
				return 1;
			}
			out.push_back(std::move(b));
		}
		while (t.Segments() > at) {
			t.DropLast();
		}
		t.age = 0;
		return 1;
	}

	bool Thread::Spans() const
	{
		const std::size_t n = pos.size();
		return !held[0] && !held[1] && !bead && !feeding && n >= 4 && touch[0].shape >= 0 && touch[n - 1].shape >= 0 && static_cast<std::size_t>(Touching()) * 2 <= n;
	}

	// A loose strand, held nowhere, that lies on skin in places: what hangs free from the last place it
	// touches may only be so long, and so may what spans the air between two places it touches.
	static int LooseLetGo(Thread& t, const Fluid& f, std::vector<Thread>& out)
	{
		const std::size_t n = t.Segments();
		if (t.held[0] || t.held[1] || t.bead || t.feeding || n < 4) {
			return 0;
		}
		std::size_t first = n + 1, last = 0;
		for (std::size_t i = 0; i <= n; ++i) {
			if (t.touch[i].shape >= 0) {
				first = (std::min)(first, i);
				last = i;
			}
		}
		if (first > n) {
			return 0;  // in the air all of it: it falls
		}
		const float hang = f.reach * (0.4f + 0.6f * f.hanging * f.hanging) * (0.85f + 0.15f * t.thick);
		float       before = 0, after = 0;
		for (std::size_t s = 0; s < first; ++s) {
			before += t.len[s];
		}
		for (std::size_t s = last; s < n; ++s) {
			after += t.len[s];
		}
		if (after > hang && last + 2 <= n) {
			return Cut(t, std::clamp<std::size_t>(last + 1, 1, n - 2), out);
		}
		if (before > hang && first >= 2) {
			return Cut(t, std::clamp<std::size_t>(first - 2, 1, n - 2), out);
		}
		// Between two places: the widest gap.
		std::size_t from = first, a = first, b = first;
		for (std::size_t i = first + 1; i <= last; ++i) {
			if (t.touch[i].shape >= 0) {
				if (i - from > b - a) {
					a = from;
					b = i;
				}
				from = i;
			}
		}
		if (b - a >= 3 && (Length(t.pos[b] - t.pos[a]) > Reach(t, f) * (0.85f + 0.15f * t.thick) || t.age > (2 + 6 * f.sticky) * (0.7f + 0.3f * t.thick))) {
			std::size_t at = a + 1;
			for (std::size_t s = a + 1; s + 1 < b; ++s) {
				at = t.Radius(s) < t.Radius(at) ? s : at;
			}
			return Cut(t, std::clamp<std::size_t>(at, 1, n - 2), out);
		}
		return 0;
	}

	int LetGo(Thread& t, const Fluid& f, float blocked, float h, std::vector<Thread>& out)
	{
		if (const int cut = LooseLetGo(t, f, out)) {
			t.blocked = 0;
			return cut;
		}
		const bool both = (t.held[0] && t.held[1]) || t.Spans();
		// The tail a drop leaves as it slides or falls from skin: stuck there at one end only.
		const std::size_t points = t.pos.size();
		const int         stuck = t.held[0] || t.held[1] || t.bead || points < 4 ? -1 : t.touch[0].shape >= 0 && t.touch[points - 1].shape < 0 ? 0 : t.touch[points - 1].shape >= 0 && t.touch[0].shape < 0 ? 1 : -1;
		const bool        tail = stuck >= 0 && static_cast<std::size_t>(t.Touching()) * 3 <= points;
		if (t.bead || t.feeding || t.Segments() < 1 || (!t.held[0] && !t.held[1] && !tail && !both)) {
			t.blocked = 0;
			return 0;
		}
		const bool first = tail ? stuck == 0 : t.held[0];  // which end stays
		t.blocked = blocked >= 0 ? t.blocked + h : 0.0f;
		const float long_ = both ? Length(t.pos.back() - t.pos[0]) : t.TotalLength();
		// What hangs from skin lets go sooner than what spans two skins or hangs from the tip.
		const bool  skin = !both && (tail || t.Rooted(0) || t.Rooted(1));
		const bool  far_ = long_ > Reach(t, f) * (skin ? 0.4f + 0.6f * f.hanging * f.hanging : 1.0f) * (0.85f + 0.15f * t.thick);
		// Between two skins it sags and gives way by itself after a while, stretched or not.
		const bool  old = both && t.age > (2 + 6 * f.sticky) * (0.7f + 0.3f * t.thick);
		// Hanging from one place, there is only so much that can hang there before it drips.
		const float most = (0.05f + 0.35f * f.tip) * 1e-6f, all = t.TotalVolume();
		// One that is still sinking is on its way to becoming a string: that is left to its length.
		const float sinks = both ? 0.0f : Length((first ? t.vel.back() : t.vel[0]) - (first ? t.vel[0] : t.vel.back()));
		bool        heavy = !both && !tail && all > most && t.age > 0.3f && long_ < 0.3f * f.reach && (sinks < 0.02f || all > 4 * most);
		if (heavy && all <= 4 * most) {
			// Not as a ball popping off: it first draws out into a teardrop on a short neck.
			const float ball = std::cbrt(all * 0.2387f);
			if (long_ < 3.2f * ball) {
				const float       sag = 0.01f + 0.03f * (all / most - 1);  // m/s
				const std::size_t n_ = t.pos.size();
				for (std::size_t i = 0; i < n_; ++i) {
					const float along = static_cast<float>(first ? i : n_ - 1 - i) / static_cast<float>(n_ - 1);
					t.pos[i].z -= sag * h * along;
					t.vel[i].z = (std::min)(t.vel[i].z, -sag * along);
				}
				heavy = false;
			}
		}
		if (!far_ && !heavy && !old && t.blocked < 0.12f) {
			return 0;
		}
		while (t.Segments() < (both ? 3u : 4u)) {  // too short to break anywhere and leave a piece that can still take more
			std::size_t longest = 0;
			for (std::size_t s = 1; s < t.Segments(); ++s) {
				longest = t.len[s] > t.len[longest] ? s : longest;
			}
			if (t.len[longest] < 4e-4f) {
				return 0;
			}
			t.InsertPoint(longest);
		}
		const std::size_t n = t.Segments();
		// Where: at the skin in the way; else between two skins at its thinnest place, and hanging
		// from one a little way down from where it hangs, where the weight below pulls hardest.
		std::size_t at = n / 2;
		if (t.blocked >= 0.12f) {
			float run = 0;
			for (at = 0; at + 1 < n && run + t.len[at] < blocked; ++at) {
				run += t.len[at];
			}
			at = std::clamp<std::size_t>(at, 1, n - 2);
		} else if (both) {
			for (std::size_t s = 1; s + 1 < n; ++s) {
				at = t.Radius(s) < t.Radius(at) ? s : at;
			}
		} else {
			// At the tip only a stump stays, so nothing has to curl back up: it breaks off there.
			const float keep = skin ? (0.1f + 0.25f * f.tip) * long_ : (std::min)((0.1f + 0.25f * f.tip) * long_, 0.006f);
			float       run = 0;
			at = 1;
			for (std::size_t k = 0; k + 2 < n; ++k) {
				const std::size_t s = first ? k : n - 1 - k;
				run += t.len[s];
				at = s;
				if (run >= keep) {
					break;
				}
			}
			at = first ? std::clamp<std::size_t>(at, 2, n - 2) : std::clamp<std::size_t>(at, 1, n - 3);
			// What stays behind takes its share along, so there is something to see there.
			const std::size_t a = first ? 0 : at + 1, b = first ? at : n, c = first ? at + 1 : 0, d = first ? n : at;
			float             stays = 0, falls = 0;
			for (std::size_t s = a; s < b; ++s) {
				stays += t.volume[s];
			}
			for (std::size_t s = c; s < d; ++s) {
				falls += t.volume[s];
			}
			const float want = (std::min)(0.5f * f.tip * all, 0.6f * most);
			if (falls > 0 && stays > 0) {
				const float more = std::clamp(want - stays, -0.95f * stays, 0.8f * falls);
				for (std::size_t s = c; s < d; ++s) {
					t.volume[s] *= 1 + -more / falls;
				}
				for (std::size_t s = a; s < b; ++s) {
					t.volume[s] *= 1 + more / stays;
				}
			}
		}
			t.spent = !skin;  // both halves
		t.blocked = 0;
		return Cut(t, at, out);
	}

	float CutBelow(Thread& t, float height)
	{
		float      gone = 0;
		const auto sunk = [&](std::size_t i, bool a_held) { return !a_held && t.touch[i].shape < 0 && t.pos[i].z < height; };
		while (t.Segments() > 1 && sunk(t.Segments(), t.held[1]) && sunk(t.Segments() - 1, false)) {
			gone += t.volume.back();
			t.DropLast();
		}
		while (t.Segments() > 1 && sunk(0, t.held[0]) && sunk(1, false)) {
			gone += t.volume.front();
			t.DropFirst();
		}
		return gone;
	}
}

namespace hs
{
	float DropVolume(const Fluid& f)
	{
		const float a = (std::max)(1e-7f, f.surfaceTension / ((std::max)(100.0f, f.density) * 9.81f));  // m2: the capillary length squared
		return std::clamp(3.8f * a * std::sqrt(a) * (0.6f + 1.2f * std::clamp(f.together, 0.0f, 1.0f)), 0.02e-6f, 0.6e-6f);
	}
}
