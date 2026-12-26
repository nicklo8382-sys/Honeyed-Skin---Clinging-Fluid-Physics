#include "core/Contact.h"

#include "core/BodyShape.h"

#include <algorithm>

namespace hs
{
	namespace
	{
		constexpr float kSit = 0.2f;      // a point rests this much of its radius above the skin
		constexpr float kSitBead = 0.05f;  // a drop is a dome: its middle is at the skin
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

		// Cheap, repeatable randomness.
		float Noise(std::uint32_t& s)
		{
			s ^= s << 13;
			s ^= s >> 17;
			s ^= s << 5;
			return static_cast<float>(s & 0xFFFFFF) / 8388608.0f - 1.0f;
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

	void Bodies::Ride(Thread& t, const std::vector<Shape>& a_shapes, float part)
	{
		const auto on = [&](std::size_t i) { return t.touch[i].shape >= 0 && t.touch[i].shape < static_cast<int>(a_shapes.size()); };
		// Points in the air go with the nearest one along the strand that sits on something.
		const auto n = t.pos.size();
		int        last = -1;
		static thread_local std::vector<int> with;
		with.assign(n, -1);
		for (std::size_t i = 0; i < n; ++i) {
			last = on(i) ? static_cast<int>(i) : last;
			with[i] = last;
		}
		last = -1;
		for (std::size_t i = n; i-- > 0;) {
			last = on(i) ? static_cast<int>(i) : last;
			if (last >= 0 && (with[i] < 0 || last - static_cast<int>(i) < static_cast<int>(i) - with[i])) {
				with[i] = last;
			}
		}
		for (std::size_t i = 0; i < n; ++i) {
			if (with[i] < 0 || (i == 0 && t.held[0])) {
				continue;
			}
			const auto& s = a_shapes[static_cast<std::size_t>(t.touch[static_cast<std::size_t>(with[i])].shape)];
			t.pos[i] = Blend(s.before, s.now, part).ToWorld(s.before.ToLocal(t.pos[i]));
		}
		for (std::size_t s = 0; s < t.Segments(); ++s) {
			t.len[s] = (std::max)(1e-4f, Length(t.pos[s + 1] - t.pos[s]));
		}
		t.Straighten();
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

	int Bodies::Nearest(const Vec3& p, int when, const std::vector<int>& some, float& d, Vec3& n, Vec3* smooth, float a_blend) const
	{
		// The shapes of two bones meet in small ledges that are not on the real skin. The smooth
		// direction blends the shapes that are about as close, so nothing catches on those.
		// With a_blend, the size of a drop, both walls of a groove count: what pushes it across the
		// groove cancels out, so it settles there instead of going back and forth.
		const bool  walls = a_blend > 0;
		const float blend = (std::max)(0.003f, a_blend);
		constexpr int   most = 12;
		struct Found
		{
			float d;
			Vec3  n;
		};
		Found found[most];
		int   count = 0, best = -1;
		d = 1e9f;
		for (const int i : some) {
			const auto& s = shapes[static_cast<std::size_t>(i)];
			const Pose& pose = At(i, when);
			const Vec3  off = p - pose.mid;
			const float room = s.form->reach * s.now.scale + (std::max)(0.0f, (std::min)(d, 1.0f)) + (smooth ? 3 * blend : 0.0f);
			if (Dot(off, off) > room * room) {
				continue;
			}
			Vec3        out;
			const float here = Distance(pose, *s.form, p, out);
			if (smooth && here < d + 3 * blend) {
				if (count == most) {
					int worst = 0;
					for (int k = 1; k < most; ++k) {
						worst = found[k].d > found[worst].d ? k : worst;
					}
					if (here < found[worst].d) {
						found[worst] = { here, out };
					}
				} else {
					found[count++] = { here, out };
				}
			}
			if (here < d) {
				d = here;
				n = out;
				best = i;
			}
		}
		if (smooth) {
			Vec3 sum;
			for (int k = 0; k < count; ++k) {
				const float same = walls ? 1.0f : Dot(found[k].n, n);  // not the other side of a gap
				if (same > 0 && found[k].d < d + 3 * blend) {
					sum += found[k].n * (same * std::exp((d - found[k].d) / blend));
				}
			}
			const float l = Length(sum);
			*smooth = l > (walls ? 0.25f : 1e-4f) ? sum * (1 / l) : n;
		}
		return best;
	}

	bool Bodies::Rest(Vec3& p, const Vec3& way, float height, int when, const std::vector<int>& some, int& shape) const
	{
		for (int k = 0; k < 3; ++k) {
			float     d;
			Vec3      n;
			const int found = Nearest(p, when, some, d, n);
			if (found < 0 || d > 0.02f) {
				return false;
			}
			shape = found;
			if (std::abs(d - height) < 0.0002f) {
				break;
			}
			const float along = Dot(way, n);
			if (along < 0.3f) {
				p += n * (height - d);  // that way leads along the skin or into it: straight out instead
			} else {
				p += way * ((height - d) / (std::max)(0.5f, along));
			}
		}
		// Never left inside.
		for (int k = 0; k < 3; ++k) {
			float     d;
			Vec3      n;
			const int found = Nearest(p, when, some, d, n);
			if (found < 0 || d > -0.0005f) {
				break;
			}
			shape = found;
			p += n * (height - d);
		}
		return true;
	}

	bool Bodies::CarryBead(Thread& t, const Fluid& f, const Vec3& g, int step, float h, const std::vector<int>& some) const
	{
		if (t.held[0] || t.held[1] || t.feeding || some.empty()) {
			return false;
		}
		float       extent;
		const Vec3  middle = t.Middle(extent);
		const float big = t.BallRadius();
		if (t.hangs && !t.bead) {
			// A string does not grab the skin right beside the spot it hangs from.
			for (const auto& k : t.touch) {
				if (k.shape < 0 || k.shape >= static_cast<int>(shapes.size())) {
					continue;
				}
				const Vec3 root = At(k.shape, step).ToWorld(k.local);
				for (std::size_t i = 0; i < t.touch.size(); ++i) {
					if (t.touch[i].shape < 0 && Length(t.pos[i] - root) < 4 * big) {
						t.touch[i].wait = kPatience;
					}
				}
			}
		}
		if (!(extent < (t.bead ? 3.0f : 1.8f) * big)) {
			return false;
		}
		Touch c;
		float closest = 1e9f, holding = 0;
		Vec3  slide;
		for (std::size_t i = 0; i < t.touch.size(); ++i) {
			const auto& k = t.touch[i];
			if (k.wait > 0 && !t.hangs) {
				return false;  // just let go
			}
			if (k.shape < 0) {
				continue;
			}
			if (k.shape >= static_cast<int>(shapes.size())) {
				return false;
			}
			slide += k.slide;
			++holding;
			if (const float l = Length(t.pos[i] - middle); l < closest) {
				closest = l;
				c = k;
			}
		}
		if (holding == 0) {
			return false;
		}
		c.slide = slide * (1 / holding);
		const bool sags = t.bead && t.hangs;  // still a drop, drawn out from the point it hangs by
		if (sags) {
			c = t.touch[0];
		}

		const auto& s = shapes[static_cast<std::size_t>(c.shape)];
		const Vec3  start = sags ? t.pos[0] : t.bead ? t.pos[1] : middle;
		if (!t.bead) {
			c.local = At(c.shape, step).ToLocal(middle);
		}
		const Vec3 carried = At(c.shape, step + 1).ToWorld(c.local);
		const Vec3 speed = (carried - start) * (1 / h);
		const Vec3 jolt = (speed - c.carry) * (0.25f / h);
		c.carry += (speed - c.carry) * 0.25f;

		// Which way is out, as something of this size feels it.
		Vec3  out;
		float d;
		{
			Vec3 n, first;
			if (Nearest(carried, step + 1, some, d, n, &first, 0.3f * big) < 0 || d > 0.02f + big) {
				return false;
			}
			const Vec3 x = [&] {
				const Vec3 v = Cross(first, std::abs(first.z) < 0.8f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
				return v * (1 / Length(v));
			}();
			const Vec3 y = Cross(first, x);
			out = first;
			for (const Vec3& side : { x, y, x * -1.0f, y * -1.0f }) {
				Vec3  around;
				float gap;
				if (Nearest(carried + side * (0.8f * big), step + 1, some, gap, n, &around, 0.3f * big) >= 0 && std::abs(gap - d) < 1.5f * big) {
					out += around * 0.7f;
				}
			}
			const float sure = Length(out);
			out = sure > 0.5f ? out * (1 / sure) : t.bead ? c.normal : first;
			// It rolls over a corner instead of flipping to the other side of it.
			if (t.bead) {
				out = c.normal + (out - c.normal) * (1 - std::exp(-h / 0.03f));
				out = out * (1 / (std::max)(1e-4f, Length(out)));
			}
		}

		const float m = f.density * t.TotalVolume();
		const float area = 3.8f * big * big;
		const Vec3  force = g * m;
		const float weight = Dot(force, out);
		const float fling = Fling(s.region) * m * (std::max)(0.0f, -Dot(jolt, out));
		// Kept a little below its limit when it settles, so it does not switch back and forth.
		if (weight + fling > f.grip * area * (t.hangs ? 0.5f : t.bead ? 1.0f : 0.8f)) {
			if (t.hangs && !t.bead) {
				for (auto& k : t.touch) {
					if (k.shape < 0) {
						k.wait = kPatience;  // what hangs is not drawn back on to the skin
					}
				}
				return false;
			}
			// It sags from one point and is drawn out by its weight. Until it is a real string it is
			// moved as a whole: so short and fat a string would only thrash about.
			const float pull = Length(g);
			const Vec3  down = pull > 0 ? g * (1 / pull) : out;
			if (!t.hangs) {
				if (!t.bead) {
					t.RoundOff();
				}
				// It hangs from its upper end. From the lower one, the rest would swing over the top.
				if (Dot(t.pos[2] - t.pos[0], down) < 0) {
					std::swap(t.pos[0], t.pos[2]);
					std::swap(t.vel[0], t.vel[2]);
					std::swap(t.touch[0], t.touch[2]);
				}
				t.bead = t.hangs = true;
				t.volume[0] = 0.4f * t.TotalVolume();
				t.volume[1] = t.volume[0] * 1.5f;
			}
			const Vec3 want = (force - out * weight) * (0.2f * big / (3 * f.skin * area));
			c.slide += (want - c.slide) * (1 - std::exp(-h / 0.05f));
			c.slide = c.slide - out * Dot(c.slide, out);
			c.normal = out;
			c.grown = (std::min)(1.0f, c.grown + h / 0.15f);
			Vec3 root = carried + c.slide * h;
			int  shape = c.shape;
			Rest(root, out, kSitBead * big, step + 1, some, shape);
			root = carried + (root - carried) * (std::min)(1.0f, 0.12f * h / (std::max)(1e-9f, Length(root - carried)));

			// The tip follows what it hangs from a little late, and swings back under it.
			const Vec3  hung = t.pos[2] - t.pos[0];
			const float was = (std::max)(0.3f * big, Length(hung));
			Vec3        way = hung * (1 / (std::max)(1e-6f, Length(hung))) - c.carry * (h / was) * 0.5f;
			const Vec3  to = Dot(down, out) > 0.1f ? down : out * 0.5f + down;
			way += (to - way) * (1 - std::exp(-h / 0.08f));
			way = way * (1 / (std::max)(1e-4f, Length(way)));
			const float speedUp = std::clamp(f.density * pull * was / (3 * f.viscosity), 0.7f, 8.0f);
			const float length_ = was * (1 + h * speedUp);
			t.move.assign(3, Vec3{});
			for (int i = 0; i < 3; ++i) {
				const auto at = static_cast<std::size_t>(i);
				Vec3       p = root + way * (0.5f * length_ * static_cast<float>(i));
				for (int again = 0; i > 0 && again < 2; ++again) {
					float gap;
					Vec3  n;
					const float room = 0.2f * big * static_cast<float>(i);
					if (Nearest(p, step + 1, some, gap, n) < 0 || gap > room) {
						break;
					}
					p += n * (room - gap);
				}
				const Vec3 base = t.pos[at] + c.carry * h;
				if (const float l = Length(p - base); l > kFastest * h) {
					p = base + (p - base) * (kFastest * h / l);
				}
				auto& k = t.touch[at];
				k = c;
				k.shape = shape;
				k.local = At(shape, step + 1).ToLocal(p);
				k.grown = i == 0 ? c.grown : 0.0f;
				t.move[at] = p - t.pos[at];
			}
			if (length_ > 3.0f * big) {
				t.bead = false;  // a string from here on
				for (int i = 1; i < 3; ++i) {
					const auto at = static_cast<std::size_t>(i);
					t.touch[at] = {};
					t.touch[at].wait = kPatience;
					t.vel[at] = t.move[at] * (1 / h);
				}
				for (std::size_t k = 0; k < 2; ++k) {
					t.len[k] = (std::max)(1e-4f, Length(t.pos[k + 1] - t.pos[k]));
				}
				t.rest = t.len;
				t.pull.assign(2, 0.0f);
				t.rate.assign(2, 0.0f);
				t.Straighten();
			}
			return true;
		}
		t.hangs = false;

		Vec3 want = (force - out * weight) * (big / (3 * f.skin * area));
		if (const float w = Length(want); w > kFastest) {
			want = want * (kFastest / w);
		}
		c.slide += (want - c.slide) * (1 - std::exp(-h * 3 * f.skin / (f.density * big * big)));
		c.slide = c.slide - out * Dot(c.slide, out);

		if (!t.bead) {
			t.RoundOff();
			t.bead = true;
			c.grown = 0;
		}
		const float r = t.PointRadius(1), height = kSitBead * r;
		c.grown = (std::min)(1.0f, c.grown + h / 0.15f);
		Vec3 centre = carried + c.slide * h;
		int  shape = c.shape;
		if (!Rest(centre, out, height, step + 1, some, shape)) {
			t.bead = false;
			for (auto& k : t.touch) {
				k = {};
				k.wait = kPatience;
			}
			return false;
		}
		const auto limit = [&](const Vec3& p, const Vec3& base) {
			const Vec3  shift = p - base;
			const float l = Length(shift);
			return l > kFastest * h ? base + shift * (kFastest * h / l) : p;
		};
		{
			// Up or down on to the skin gently: a step in the shapes, or its own landing, is no jump.
			const Vec3  at = carried + c.slide * h, shift = centre - at;
			const float l = Length(shift);
			const float deep = 1 + (std::max)(0.0f, -d) / 0.002f;  // the deeper it is, the quicker
			const float part = 1 - std::exp(-h * deep * deep / 0.04f);
			const float most = (std::min)(kFastest, 0.12f * deep * deep) * h;
			centre = at + shift * (std::min)(part, most / (std::max)(1e-9f, l));
		}

		// It points the way it runs, and gets longer the faster it goes.
		Vec3 way = t.pos[2] - t.pos[0];
		way = way - out * Dot(way, out);
		const float quick = Length(c.slide);
		if (const float l = Length(way); l > 0.1f * big) {
			way = way * (1 / l);
		} else {
			way = quick > 1e-4f ? c.slide * (1 / quick) : Cross(out, std::abs(out.x) < 0.8f ? Vec3{ 1, 0, 0 } : Vec3{ 0, 1, 0 });
			way = way * (1 / Length(way));
		}
		if (quick > 0.002f) {
			const Vec3 to = c.slide * ((Dot(c.slide, way) < 0 ? -1.0f : 1.0f) / quick);
			way += (to - way) * (1 - std::exp(-h * (std::min)(8.0f, 200 * quick)));
			way = way * (1 / Length(way));
		}
		const float was = 0.5f * Length(t.pos[2] - t.pos[0]);
		const float half = was + (big * (0.5f + (std::min)(0.6f, 10 * quick)) - was) * (1 - std::exp(-h * 8));

		const float even = 0.05f * (t.volume[0] - t.volume[1]);
		t.volume[0] -= even;
		t.volume[1] += even;
		t.move.assign(3, Vec3{});
		c.normal = out;
		for (int i = 0; i < 3; ++i) {
			Vec3 p = centre + way * (half * static_cast<float>(i - 1));
			int  on = shape;
			if (i != 1) {
				Vec3 q = p;
				if (Rest(q, out, height, step + 1, some, on)) {
					// Over an edge the end stays with the drop instead of reaching down the other side.
					const Vec3  shift = q - p;
					const float l = Length(shift);
					p = l > 0.7f * big ? p + shift * (0.7f * big / l) : q;
				} else {
					on = shape;
				}
				p = limit(p, t.pos[static_cast<std::size_t>(i)] + c.carry * h);
				float gap;
				Vec3  n;
				if (Nearest(p, step + 1, some, gap, n) >= 0 && gap < -0.001f) {
					p = centre + (q - centre) * (std::min)(1.0f, 0.5f * big / (std::max)(1e-6f, Length(q - centre)));
					if (Nearest(p, step + 1, some, gap, n) >= 0 && gap < 0) {
						p = p - n * gap;
					}
				}
			}
			auto& k = t.touch[static_cast<std::size_t>(i)];
			k = c;
			k.shape = on;
			k.local = At(on, step + 1).ToLocal(p);
			t.move[static_cast<std::size_t>(i)] = p - t.pos[static_cast<std::size_t>(i)];
		}
		return true;
	}

	void Bodies::Carry(Thread& t, const Fluid& f, const Vec3& g, int step, float h, ContactStats& stats) const
	{
		std::size_t n = t.Segments();
		t.move.assign(n + 1, Vec3{});
		int on = t.Touching();
		if (on == 0) {
			t.bead = t.hangs = false;
			// A drop in the air does not tumble: it is round, so only its shape would show the spin.
			if (!t.held[0] && !t.held[1] && !t.feeding) {
				float      extent;
				t.Middle(extent);
				if (extent < 3 * t.BallRadius()) {
					Vec3 mean;
					for (const auto& v : t.vel) {
						mean += v * (1.0f / static_cast<float>(t.vel.size()));
					}
					Vec3        along = t.pos.back() - t.pos.front();
					const float l = Length(along);
					along = l > 1e-6f ? along * (1 / l) : Vec3{ 0, 0, 1 };
					const float keep = std::exp(-h / 0.02f);
					for (auto& v : t.vel) {
						const Vec3 own = v - mean, stretch = along * Dot(own, along);
						v = mean + stretch + (own - stretch) * keep;
					}
				}
			}
			// A loose drop that has crumpled up in the air is a plain drop again.
			if (n > 3 && !t.held[0] && !t.held[1] && !t.feeding) {
				float extent;
				t.Middle(extent);
				if (extent < 1.3f * t.BallRadius()) {
					const auto old = t.touch;
					int        wait = 0;
					for (const auto& k : old) {
						wait = (std::max)(wait, k.wait);
					}
					t.RoundOff();
					for (auto& k : t.touch) {
						k.wait = wait;
					}
					t.move.assign(t.pos.size(), Vec3{});
				}
			}
			return;
		}
		static thread_local std::vector<int> some;
		Around(t, some);
		if (CarryBead(t, f, g, step, h, some)) {
			return;
		}
		t.bead = false;
		n = t.Segments();
		t.move.assign(n + 1, Vec3{});
		on = t.Touching();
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
			const float r = t.PointRadius(i);
			Vec3        force = g * m;
			float       length = 0;
			for (int side = 0; side < 2; ++side) {
				if ((side == 0 && i == 0) || (side == 1 && i == n)) {
					continue;
				}
				const std::size_t seg = side ? i : i - 1, other = side ? i + 1 : i - 1;
				length += 0.5f * t.len[seg];
				if (t.touch[other].shape < 0) {
					// It feels the weight of what hangs from it, not every twitch of a stiff strand.
					// That would tear it off the skin and drop it back over and over.
					float hanging = 0;
					for (std::size_t k = other;; side ? ++k : --k) {
						if (t.touch[k].shape >= 0) {
							hanging *= 0.5f;  // held at both ends
							break;
						}
						hanging += t.PointVolume(k);
						if (k == (side ? n : 0)) {
							break;
						}
					}
					const float most = 1.5f * hanging * f.density * Length(g) + 3.0f * f.surfaceTension * r;
					force += (t.pos[other] - t.pos[i]) * (std::clamp(t.pull[seg], 0.0f, most) / t.len[seg]);
				}
			}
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
			if (t.hangs) {
				want = want * 0.2f;  // what swings from it does not drag the spot it hangs from about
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
			Vec3      smooth;
			const int near_ = Nearest(p, step + 1, some, d, normal, &smooth);
			if (near_ < 0 || d > 0.02f) {
				c = {};  // slid off an edge
				c.wait = kPatience;
				--on;
				continue;
			}
			// Down on to the skin gently, out of it at once.
			const float lift = (kSit * r - d) / (std::max)(0.5f, Dot(smooth, normal));
			p = p + smooth * (std::max)(lift, -0.25f * h);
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
			c.normal += (smooth - c.normal) * (1 - std::exp(-h / 0.03f));
			const float straight = Length(c.normal);
			c.normal = straight > 0.1f ? c.normal * (1 / straight) : smooth;
			c.local = At(near_, step + 1).ToLocal(p);
			t.move[i] = p - t.pos[i];
		}
	}

	void Bodies::Collide(Thread& t, const Fluid& f, const std::vector<Vec3>& from, int step, float h, const Vec3& gravity, std::vector<Thread>& out, ContactStats& stats) const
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
				if (t.feeding && s.region == Region::kShaft) {
					continue;  // a jet does not stick to what it is leaving
				}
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
		// Liquid wets skin: a strand that stands off it is drawn down from where it already sits, one
		// point after the other. Not under an overhang, where its weight wins.
		if (!t.bead && !t.hangs && !t.feeding) {
			const float pull = (std::max)(1e-3f, Length(gravity));
			for (std::size_t i = 0; i <= n; ++i) {
				auto& c = t.touch[i];
				if (c.shape >= 0 || c.wait > 0 || (i == 0 && t.held[0]) || (i == n && t.held[1])) {
					continue;
				}
				const auto settled = [&](std::size_t k) { return t.touch[k].shape >= 0 && t.touch[k].grown > 0.4f; };
				if (!(i > 0 && settled(i - 1)) && !(i < n && settled(i + 1))) {
					continue;
				}
				float     d;
				Vec3      normal;
				const int found = Nearest(t.pos[i], step + 1, some, d, normal);
				if (found < 0 || d > 0.012f || Dot(normal, gravity) > 0.35f * pull) {
					continue;
				}
				const auto& pose = At(found, step + 1);
				const Vec3  moving = t.pos[i] - At(found, step).ToWorld(pose.ToLocal(t.pos[i]));
				c.shape = found;
				c.normal = normal;
				c.local = pose.ToLocal(t.pos[i]);
				c.carry = moving * (1 / h);
				c.slide = {};
				c.grown = 0;
			}
		}
		for (std::size_t s = 0; s < n; ++s) {
			t.len[s] = (std::max)(1e-4f, Length(t.pos[s + 1] - t.pos[s]));
		}
	}
}
