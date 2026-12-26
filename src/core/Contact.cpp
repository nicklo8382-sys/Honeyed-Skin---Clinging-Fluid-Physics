#include "core/Contact.h"

#include "core/BodyShape.h"

#include <algorithm>

namespace hs
{
	namespace
	{
		constexpr float kSit = 0.35f;     // a point rests this much of its radius above the skin
		constexpr float kFastest = 1.0f;  // m/s over skin
		constexpr int   kPatience = 12;   // steps before liquid that let go may stick again

		// How easily quick movement throws liquid off each part. Torso and head: never.
		float Fling(Region r)
		{
			switch (r) {
			case Region::kFinger:
				return 1.0f;
			case Region::kShaft:
				return 0.8f;
			case Region::kHand:
			case Region::kFoot:
				return 0.5f;
			case Region::kArm:
				return 0.2f;
			case Region::kLeg:
				return 0.1f;
			default:
				return 0.0f;
			}
		}

		Pose Blend(const Pose& p, const Pose& q, float f)
		{
			Pose o;
			o.a = p.a + (q.a - p.a) * f;
			o.scale = p.scale + (q.scale - p.scale) * f;
			Vec3 x = p.axes[0] + (q.axes[0] - p.axes[0]) * f;
			Vec3 y = p.axes[1] + (q.axes[1] - p.axes[1]) * f;
			x = x * (1 / (std::max)(1e-6f, Length(x)));
			y = y - x * Dot(x, y);
			y = y * (1 / (std::max)(1e-6f, Length(y)));
			o.axes[0] = x;
			o.axes[1] = y;
			const Vec3 z = Cross(x, y);
			o.axes[2] = z * (Dot(z, q.axes[2]) < 0 ? -1.0f : 1.0f);
			return o;
		}

		// Cheap, repeatable randomness.
		float Noise(std::uint32_t& s)
		{
			s ^= s << 13;
			s ^= s >> 17;
			s ^= s << 5;
			return static_cast<float>(s & 0xFFFFFF) / 8388608.0f - 1.0f;
		}
	}

	float Distance(const Pose& pose, const BoneShape& form, const Vec3& p, Vec3& out)
	{
		Vec3        n;
		const float d = form.Distance(pose.ToLocal(p), &n) * pose.scale;
		out = pose.Turn(n);
		return d;
	}

	void Bodies::Set(const std::vector<Shape>& a_shapes, int a_steps)
	{
		shapes = a_shapes;
		steps = a_steps;
		poses.clear();
		balls.clear();
		for (const auto& s : shapes) {
			for (int i = 0; i <= steps; ++i) {
				poses.push_back(i == steps ? s.now : i == 0 ? s.before : Blend(s.before, s.now, static_cast<float>(i) / steps));
				poses.back().mid = poses.back().ToWorld(s.form->centre);
			}
			const Vec3 first = s.before.ToWorld(s.form->centre), last = s.now.ToWorld(s.form->centre);
			balls.push_back({ (first + last) * 0.5f, 0.5f * Length(last - first) + s.form->reach * s.now.scale });
		}
	}

	void Bodies::Around(const Thread& t, std::vector<int>& out) const
	{
		out.clear();
		Vec3 lo = t.pos[0], hi = t.pos[0];
		for (const auto& p : t.pos) {
			lo = { (std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z) };
			hi = { (std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z) };
		}
		constexpr float room = 0.03f;
		for (std::size_t i = 0; i < balls.size(); ++i) {
			const auto& b = balls[i];
			const float x = (std::max)({ lo.x - b.c.x, 0.0f, b.c.x - hi.x });
			const float y = (std::max)({ lo.y - b.c.y, 0.0f, b.c.y - hi.y });
			const float z = (std::max)({ lo.z - b.c.z, 0.0f, b.c.z - hi.z });
			if (x * x + y * y + z * z < (b.r + room) * (b.r + room)) {
				out.push_back(static_cast<int>(i));
			}
		}
	}

	int Bodies::Nearest(const Vec3& p, int when, const std::vector<int>& some, float& d, Vec3& n) const
	{
		int best = -1;
		d = 1e9f;
		for (const int i : some) {
			const auto& s = shapes[static_cast<std::size_t>(i)];
			const Pose& pose = At(i, when);
			const Vec3  off = p - pose.mid;
			const float room = s.form->reach * s.now.scale + (std::max)(0.0f, (std::min)(d, 1.0f));
			if (Dot(off, off) > room * room) {
				continue;
			}
			Vec3        out;
			const float here = Distance(pose, *s.form, p, out);
			if (here < d) {
				d = here;
				n = out;
				best = i;
			}
		}
		return best;
	}

	void Bodies::Carry(Thread& t, const Fluid& f, const Vec3& g, int step, float h, ContactStats& stats) const
	{
		const std::size_t n = t.Segments();
		t.move.assign(n + 1, Vec3{});
		int on = t.Touching();
		if (on == 0) {
			return;
		}
		static thread_local std::vector<int> some;
		Around(t, some);
		for (std::size_t i = 0; i <= n; ++i) {
			auto& c = t.touch[i];
			if (c.shape < 0) {
				continue;
			}
			if (c.shape >= static_cast<int>(shapes.size()) || some.empty()) {
				c = {};  // that body is gone
				--on;
				continue;
			}
			const auto& s = shapes[static_cast<std::size_t>(c.shape)];
			const Vec3  carried = At(c.shape, step + 1).ToWorld(c.local);
			const Vec3  speed = (carried - t.pos[i]) * (1 / h);
			const Vec3  jolt = (speed - c.carry) * (0.25f / h);  // smoothed over about four steps
			c.carry += (speed - c.carry) * 0.25f;
			const Vec3  carriedSpeed = c.carry;
			c.grown = (std::min)(1.0f, c.grown + h / 0.15f);

			// Its weight, and whatever still hangs from it.
			const float m = f.density * t.PointVolume(i);
			Vec3        force = g * m;
			float       length = 0;
			for (int side = 0; side < 2; ++side) {
				if ((side == 0 && i == 0) || (side == 1 && i == n)) {
					continue;
				}
				const std::size_t seg = side ? i : i - 1, other = side ? i + 1 : i - 1;
				length += 0.5f * t.len[seg];
				if (t.touch[other].shape < 0) {
					force += (t.pos[other] - t.pos[i]) * (t.pull[seg] / t.len[seg]);
				}
			}
			const float r = t.PointRadius(i);
			const float area = 2 * r * (std::max)(length, r);
			const float out = Dot(force, c.normal);
			const float fling = Fling(s.region) * m * (std::max)(0.0f, -Dot(jolt, c.normal));

			// Too heavy for its hold: it lets go. The last point always stays, so a string forms from
			// it and a little is left behind. Only a hard flick takes that off, and only from some parts.
			const float hold = f.grip * area;
			const bool  last = on == 1 && !t.held[0] && !t.held[1];
			if (last ? fling > 6 * hold : out + fling > hold) {
				c = {};
				c.wait = kPatience;
				t.vel[i] = carriedSpeed;
				--on;
				++stats.letGo;
				continue;
			}

			// Creeps the way it is pulled along the skin: thick liquid slowly, big drops faster.
			const Vec3 along = force - c.normal * out;
			Vec3       want = along * (r / (3 * f.skin * area));
			if (const float w = Length(want); w > kFastest) {
				want = want * (kFastest / w);
			}
			// Surface tension pulls a crooked strand straight along the skin, and a fat short one apart.
			const float quick = (std::min)(8.0f, (std::max)(0.02f, f.surfaceTension) / (f.skin * (std::max)(5e-4f, r)));
			if (i > 0 && i < n) {
				Vec3 bend = (t.pos[i - 1] + t.pos[i + 1]) * 0.5f - t.pos[i];
				want += (bend - c.normal * Dot(bend, c.normal)) * quick;
			}
			for (int side = 0; side < 2; ++side) {
				if ((side == 0 && i == 0) || (side == 1 && i == n)) {
					continue;
				}
				const std::size_t seg = side ? i : i - 1, other = side ? i + 1 : i - 1;
				const float       room = 0.9f * r - t.len[seg];
				if (room > 0) {
					Vec3 away = t.pos[i] - t.pos[other];
					away = away - c.normal * Dot(away, c.normal);
					const float l = Length(away);
					away = l > 1e-5f ? away * (1 / l) : Cross(c.normal, { 0.6f, 0.8f, 0 }) * (side ? 1.0f : -1.0f);
					want += away * (std::min)(0.15f, 12 * room);
				}
			}
			const float ease = 1 - std::exp(-h * 3 * f.skin / (f.density * r * r));
			c.slide += (want - c.slide) * ease;
			c.slide = c.slide - c.normal * Dot(c.slide, c.normal);

			// Back on to the nearest surface, which may by now be another part of the body.
			Vec3      p = carried + c.slide * h;
			float     d;
			Vec3      normal;
			const int near_ = Nearest(p, step + 1, some, d, normal);
			if (near_ < 0 || d > 0.02f) {
				c = {};  // slid off an edge
				c.wait = kPatience;
				--on;
				continue;
			}
			p = p - normal * (d - kSit * r);
			float     d2;
			Vec3      normal2;
			if (Nearest(p, step + 1, some, d2, normal2) >= 0 && d2 < 0) {
				p = p - normal2 * d2;  // a fold: out of the neighbour too
			}
			// Never jerked about: what still pulls on it would be whipped along.
			Vec3 shift = p - carried;
			if (const float l = Length(shift); l > kFastest * h) {
				shift = shift * (kFastest * h / l);
				p = carried + shift;
			}
			c.shape = near_;
			c.normal = normal;
			c.local = At(near_, step + 1).ToLocal(p);
			t.move[i] = p - t.pos[i];
		}
	}

	void Bodies::Collide(Thread& t, const Fluid& f, const std::vector<Vec3>& from, int step, float h, std::vector<Thread>& out, ContactStats& stats) const
	{
		static thread_local std::vector<int> some;
		Around(t, some);
		if (some.empty()) {
			return;
		}
		const std::size_t n = t.Segments();
		std::uint32_t     seed = 2463534242u ^ static_cast<std::uint32_t>(t.age * 7919.0f) ^ static_cast<std::uint32_t>(t.pos[0].x * 1e5f) * 31u;
		seed = seed ? seed : 1u;
		for (std::size_t i = 0; i <= n; ++i) {
			auto& c = t.touch[i];
			if (c.shape >= 0 || (i == 0 && t.held[0]) || (i == n && t.held[1])) {
				continue;
			}
			c.wait = (std::max)(0, c.wait - 1);
			const float r = t.PointRadius(i);
			const float sit = kSit * r;

			// Follow the point through the step as the moving shape sees it, so nothing fast slips through.
			int   hit = -1;
			float when = 2;
			Vec3  normal;
			for (const int k : some) {
				const auto& s = shapes[static_cast<std::size_t>(k)];
				const auto& pose = At(k, step + 1);
				const Vec3  a = pose.ToWorld(At(k, step).ToLocal(from[i]));
				const Vec3  way = t.pos[i] - a;
				const float l = Length(way);
				const float room = s.form->reach * s.now.scale + l + sit;
				if (const Vec3 off = a - pose.mid; Dot(off, off) > room * room) {
					continue;
				}
				Vec3  dir;
				float d = Distance(pose, *s.form, a, dir) - sit;
				if (d > l) {
					continue;
				}
				float at = 0;
				for (int k2 = 0; k2 < 12 && d > 1e-4f && at < 1; ++k2) {
					at += 0.8f * d / (std::max)(l, 1e-6f);  // the shapes are not perfect distances
					d = Distance(pose, *s.form, a + way * (std::min)(at, 1.0f), dir) - sit;
				}
				if (at >= 1 && d > 0) {
					continue;
				}
				if (at < when) {
					when = at;
					hit = k;
					normal = dir;
				}
			}
			if (hit < 0) {
				continue;
			}
			const auto& pose = At(hit, step + 1);
			const Vec3  start = pose.ToWorld(At(hit, step).ToLocal(from[i]));
			Vec3        p = start + (t.pos[i] - start) * (std::min)(when, 1.0f);
			float       d;
			int         best = -1;
			for (int k = 0; k < 4; ++k) {  // out of one shape may be into its neighbour
				const int next = Nearest(p, step + 1, some, d, normal);
				if (next < 0 || (best >= 0 && d > sit - 0.0005f)) {
					break;
				}
				best = next;
				p = p - normal * (d - sit);
			}
			if (best < 0) {
				continue;
			}

			const Vec3  moving = p - At(best, step).ToWorld(At(best, step + 1).ToLocal(p));
			const Vec3  under = moving * (1 / h);
			const Vec3  relative = t.vel[i] - under;
			const float into = -Dot(relative, normal);
			t.pos[i] = p;
			if (c.wait > 0) {
				if (into > 0) {
					t.vel[i] += normal * into;
				}
				continue;
			}
			stats.hardest = (std::max)(stats.hardest, into);
			c.shape = best;
			c.normal = normal;
			c.local = At(best, step + 1).ToLocal(p);
			c.carry = under;
			c.slide = relative + normal * into;
			if (const float w = Length(c.slide); w > kFastest) {
				c.slide = c.slide * (kFastest / w);
			}
			t.vel[i] = under + c.slide;

			// A hard hit knocks some of it loose.
			constexpr float gentle = 1.2f;
			if (f.splatter <= 0 || into < gentle) {
				continue;
			}
			const std::size_t seg = i < n ? i : n - 1;
			const float       share = f.splatter * (std::min)(0.6f, ((std::min)(into, 8.0f) - gentle) / 6.0f);
			const int         drops = into > 3 ? 2 : 1;
			const float       each = t.volume[seg] * share / drops;
			if (each < 5e-10f) {
				continue;
			}
			for (int k = 0; k < drops; ++k) {
				Vec3 side{ Noise(seed), Noise(seed), Noise(seed) };
				side = side - normal * Dot(side, normal);
				side = side * (1 / (std::max)(0.1f, Length(side)));
				const float quick = 0.6f + 0.4f * Noise(seed);
				const Vec3  v = under + c.slide * 0.5f + side * (0.45f * into * quick) + normal * (0.25f * into * quick);
				const float size = std::cbrt(each * 0.24f);
				Thread      drop = MakeDrop(p + normal * (size * 2 + r) + side * size, v, each);
				for (auto& w : drop.touch) {
					w.wait = kPatience;
				}
				out.push_back(std::move(drop));
				t.volume[seg] -= each;
				++stats.splashes;
			}
		}
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(1e-4f, Length(t.pos[s + 1] - t.pos[s]));
		}
	}
}
