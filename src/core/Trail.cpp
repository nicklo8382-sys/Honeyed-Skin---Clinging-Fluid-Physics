#include "core/Trail.h"

#include "core/BodyShape.h"
#include "core/Jobs.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr float kLeast = 8e-9f;     // m3: a drop this small leaves nothing more
		constexpr float kFade = 6.0f;       // s that drying takes at the end
		constexpr float kOverWet = 0.12f;   // share of the usual layer left on skin that is wet already

		float coat_(const Fluid& f) { return f.coat * (1 + 1.5f * f.coating) * (1 - 0.7f * f.beading); }
	}

	void Trails::Clear()
	{
		lines.clear();
		ids.clear();
		wetUntil.clear();
		wetBy.clear();
		dried = 0;
		clock = 0;
		nextLine = 0;
	}

	Trails::Line* Trails::Find(int id)
	{
		const auto at = std::find(ids.begin(), ids.end(), id);
		return id >= 0 && at != ids.end() ? &lines[static_cast<std::size_t>(at - ids.begin())] : nullptr;
	}

	void Trails::Move(const Body& from, const Body& to)
	{
		if (wetUntil.size() != from.tris.size()) {
			return Clear();
		}
		const auto there = [&](int tri) { return tri >= 0 && static_cast<std::size_t>(tri) < from.keys.size() ? to.Find(from.keys[static_cast<std::size_t>(tri)]) : -1; };
		const auto put = [&](Mark& m) {
			bool all = true;
			for (auto& a : m.at) {
				a.tri = there(a.tri);
				all = all && a.tri >= 0;
			}
			return all;
		};
		for (std::size_t i = lines.size(); i-- > 0;) {
			auto& l = lines[i];
			bool  all = put(l.tip);
			for (auto& m : l.marks) {
				all = put(m) && all;
			}
			if (!all) {
				Drop(i);
			}
		}
		std::vector<float> until(to.tris.size(), 0.0f);
		std::vector<int>   by(to.tris.size(), -1);
		for (std::size_t i = 0; i < wetUntil.size(); ++i) {
			if (wetUntil[i] > clock) {
				if (const int t = there(static_cast<int>(i)); t >= 0) {
					until[static_cast<std::size_t>(t)] = wetUntil[i];
					by[static_cast<std::size_t>(t)] = wetBy[i];
				}
			}
		}
		wetUntil = std::move(until);
		wetBy = std::move(by);
	}

	int Trails::Start(const Mark& at, bool fresh)
	{
		Line l;
		l.hue = starting;
		l.marks.reserve(kMarks);
		l.marks.push_back(at);
		l.marks.back().volume = 0;
		l.tip = at;
		l.id = nextLine++ % (1 << 25);
		l.last = clock;
		l.seen = true;
		l.fresh = fresh;
		ids.push_back(l.id);
		lines.push_back(std::move(l));
		return ids.back();
	}

	void Trails::Drop(std::size_t i)
	{
		for (const auto& m : lines[i].marks) {
			dried += m.volume;
		}
		lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
		ids.erase(ids.begin() + static_cast<std::ptrdiff_t>(i));
	}

	float Trails::Volume() const
	{
		float v = 0;
		for (const auto& l : lines) {
			for (const auto& m : l.marks) {
				v += m.volume;
			}
		}
		return v;
	}

	void Trails::Ribs(const Line& line, const Bodies& bodies, std::vector<Rib>& out) const { Ribs(line, bodies, out, nullptr); }

	void Trails::Tear(const Bodies& bodies, bool all)
	{
		const auto apart = [&](const Mark& from, const Mark& to) {
			Vec3 a, b, unused;
			bodies.Where(from.Middle(), a, unused);
			bodies.Where(to.Middle(), b, unused);
			return Length(b - a) > (std::max)(0.02f, 3 * to.length);
		};
		for (std::size_t i = 0; i < lines.size(); ++i) {  // those added here are whole
			if (lines[i].marks.empty() || (!all && !lines[i].open)) {
				continue;  // the finished ones only now and then; one a drop is still laying, every time
			}
			// Where it has come apart: between two marks, or between the last and the drop laying it.
			std::size_t torn = 0;
			for (std::size_t k = 1; k < lines[i].marks.size() && !torn; ++k) {
				torn = apart(lines[i].marks[k - 1], lines[i].marks[k]) ? k : 0;
			}
			const bool tip = !torn && lines[i].open && apart(lines[i].marks.back(), lines[i].tip);
			if (!torn && !tip) {
				continue;
			}
			// What lies before the tear becomes a finished streak of its own. What lies after stays this
			// one, since a drop may still be laying it.
			const std::size_t       cut = tip ? lines[i].marks.size() : torn;
			const std::vector<Mark> head(lines[i].marks.begin(), lines[i].marks.begin() + static_cast<std::ptrdiff_t>(cut));
			if (tip) {
				lines[i].marks.assign(1, lines[i].tip);
				lines[i].marks[0].volume = 0;
			} else {
				lines[i].marks.erase(lines[i].marks.begin(), lines[i].marks.begin() + static_cast<std::ptrdiff_t>(cut));
			}
			lines[i].marks[0].length = 0;
			lines[i].ready.clear();
			lines[i].before = -1;
			lines[i].fresh = true;
			float kept = 0;
			for (const auto& m : head) {
				kept += m.volume;
			}
			if (lines.size() >= kMost || head.size() < 2) {
				dried += kept;  // no room for another streak, or too little to make one
				continue;
			}
			const float last = lines[i].last;
			starting = lines[i].hue;
			Start(head[0], true);
			auto& fresh = lines.back();
			fresh.marks = head;
			fresh.tip = head.back();
			fresh.open = false;
			fresh.last = last;
		}
	}

	void Trails::Prepare(const Bodies& bodies)
	{
		Jobs::Run(static_cast<int>(lines.size()), [&](int i) {
			static thread_local std::vector<Rib> ribs;
			static thread_local std::vector<int> tris;
			auto&                                line = lines[static_cast<std::size_t>(i)];
			Ribs(line, bodies, ribs, &tris);
			line.ready.resize(ribs.size());
			for (std::size_t k = 0; k < ribs.size(); ++k) {
				const Pose there = bodies.Settled(tris[k]);
				auto&      h = line.ready[k];
				h.tri = tris[k];
				h.rib = ribs[k];
				for (auto& p : h.rib.at) {
					p = there.ToLocal(p);
				}
				h.rib.out = there.ToLocal(there.a + ribs[k].out);
			}
		});
	}

	void Trails::Shown(const Line& line, const Bodies& bodies, std::vector<Rib>& out)
	{
		out.clear();
		for (const auto& h : line.ready) {
			const Pose here = bodies.Placed(h.tri);
			Rib        r = h.rib;
			for (auto& p : r.at) {
				p = here.ToWorld(p);
			}
			r.out = here.ToWorld(r.out) - here.a;
			out.push_back(r);
		}
	}

	void Trails::Ribs(const Line& line, const Bodies& bodies, std::vector<Rib>& out, std::vector<int>* tris) const
	{
		out.clear();
		if (tris) {
			tris->clear();
		}
		if (line.marks.empty()) {
			return;
		}
		const auto add = [&](const Mark& m, float layer) {
			Rib  r;
			Vec3 unused;
			for (std::size_t k = 0; k < std::size(r.at); ++k) {
				bodies.Where(m.at[k], r.at[k], k == std::size(r.at) / 2 ? r.out : unused);
			}
			// Real layers are too thin to see from the side, so a little is added while there is any.
			const float some = (std::min)(1.0f, layer / 2e-5f);
			r.high = 0.0002f + 0.00025f * some + 0.03f * m.wide + 1.5f * (std::min)(layer, 0.0025f);  // a wide one spans more of a curve
			r.solid = some * (0.45f + 0.5f * (std::min)(1.0f, layer / 4e-4f));
			r.dry = m.dry;
			r.hue = line.hue;
			out.push_back(r);
			if (tris) {
				tris->push_back(m.Middle().tri);
			}
		};
		// Thickness evened out along it: it is worked out in steps, but should not look like steps.
		const auto& m = line.marks;
		const auto  layer = [&](std::size_t i) {
			i = std::clamp(i, std::size_t{ m.size() > 1 ? 1u : 0u }, m.size() - 1);
			return m[i].volume / (std::max)(1e-9f, 2 * m[i].wide * m[i].length);
		};
		for (std::size_t i = 0; i < m.size(); ++i) {
			add(m[i], 0.12f * (layer(i > 1 ? i - 2 : 0) + layer(i + 2)) + 0.24f * (layer(i > 0 ? i - 1 : 0) + layer(i + 1)) + 0.28f * layer(i));
		}
		const Vec3 last = out.back().Middle();
		add(line.tip, layer(m.size() - 1));
		if (out.size() > 2 && Length(out.back().Middle() - last) < 0.0008f) {
			if (tris) {
				tris->erase(tris->end() - 2);
			}
			out.erase(out.end() - 2);  // the drop has only just left a mark there
		}
		const auto round = [](Rib& r, float share) {
			const Vec3 middle = r.Middle();
			for (auto& p : r.at) {
				p = middle + (p - middle) * share;
			}
			r.solid *= share;
		};
		if (line.fresh) {  // a rounded start, not a cut-off one
			round(out.front(), 0.25f);
			round(out[1], 0.8f);
		}
		if (!line.open && !line.goesOn) {
			round(out.back(), 0.25f);
			round(out[out.size() - 2], 0.8f);
		}
	}

	void Trails::Follow(Thread& t, const Fluid& f, const Bodies& bodies, float dt)
	{
		starting = t.hue;
		const auto leave = [&] {
			if (auto* l = Find(t.trail)) {
				l->open = false;
			}
			t.trail = -1;
		};
		// A drop lays its streak where it sits. A strand does it with its tail: the end of what lies on
		// skin that the rest runs away from.
		int i = -1;
		if (coat_(f) > 0 && !t.hangs) {
			const auto n = static_cast<int>(t.Segments());
			if (t.bead && n == 2) {
				i = t.touch[1].shape >= 0 ? 1 : t.touch[0].shape >= 0 ? 0 : t.touch[2].shape >= 0 ? 2 : -1;  // whichever part of it is on the skin
			} else if (n >= 1) {
				float best = -0.001f;  // m/s
				for (const int way : { 1, -1 }) {
					int k = way > 0 ? 0 : n;
					while (k >= 0 && k <= n && t.touch[static_cast<std::size_t>(k)].shape < 0) {
						k += way;
					}
					if (k < 0 || k > n || k + way < 0 || k + way > n || (k == 0 && t.held[0]) || (k == n && t.held[1])) {
						continue;
					}
					const auto  u = static_cast<std::size_t>(k);
					const Vec3  off = t.pos[u] - t.pos[static_cast<std::size_t>(k + way)];
					const float runs = Dot(t.touch[u].slide, off) / (std::max)(1e-6f, Length(off));
					if (runs < best) {
						best = runs;
						i = k;
					}
				}
				if (i < 0 && Find(t.trail)) {  // it lies still: nothing new, but the streak is not done yet
					Find(t.trail)->seen = true;
					return;
				}
			}
		}
		const bool drop = t.bead && t.Segments() == 2 && (t.touch[0].shape >= 0 || t.touch[1].shape >= 0 || t.touch[2].shape >= 0);
		if (i < 0) {
			if (drop) {
				++why[coat_(f) <= 0 ? 0 : t.hangs ? 1 : 2];
			}
			return leave();
		}
		const auto        on_ = static_cast<std::size_t>(i);
		const std::size_t skin = bodies.Triangles();
		if (wetUntil.size() != skin) {
			wetUntil.assign(skin, 0.0f);
			wetBy.assign(skin, -1);
		}
		const auto& c = t.touch[on_];
		const float quick = Length(c.slide);
		Line*       line = Find(t.trail);
		if (line) {
			line->seen = true;
		}
		// How far the drop has gone over the skin itself since the last frame, whatever the skin does:
		// 0.8.8 counted its speed in the world, and a drop riding on a body that breathes has that too.
		// A drop that creeps while the skin under it reports no sliding has no streak started by the rule
		// below. It gets one from how far it has gone over that piece of skin since it was last still:
		// once that is a millimetre and a half, which is far enough to tell the way from. (Taken frame by
		// frame, 0.9.0, the way came from hundredths of a millimetre and was as good as random: streaks
		// began turned inside out.)
		const bool same = t.trailShape == c.shape;
		Vec3       gone_;
		if (same && drop && !line && quick < 0.0005f) {
			const Pose under = bodies.Placed(c.shape);
			gone_ = under.ToWorld(c.local) - under.ToWorld(t.trailLocal);
		} else {
			t.trailShape = c.shape;
			t.trailLocal = c.local;
		}
		const bool creeps = Length(gone_) > 0.0015f;
		if (quick < 0.0005f && !line) {
			if (!creeps) {
				return;  // it has not set off yet
			}
			++why[3];
			t.trailLocal = c.local;
		}

		// Where it is on the skin, and across which way it runs.
		constexpr std::size_t kCentre = StreakKind::across / 2;
		Mark                  now;
		bodies.On(c.shape, t.pos[on_], now.at[kCentre]);
		Vec3 at, out;
		bodies.Where(now.Middle(), at, out);
		if (line) {
			Vec3 tip, unused;
			bodies.Where(line->tip.Middle(), tip, unused);
			const float gone = Length(at - tip);
			if (gone < 0.0005f) {
				return;  // nothing worth drawing
			}
			if (gone > 0.02f) {  // it let go in between, or another end leads now
				why[4] += drop;
				return leave();
			}
		}
		bodies.Look(t, dt);
		Vec3 way = c.slide;
		if (quick < 0.0005f) {
			way = t.pos[on_ > 0 ? on_ - 1 : 0] - t.pos[(std::min)(on_ + 1, t.pos.size() - 1)];
			if (creeps) {
				way = gone_;  // the way it really went
			}
		}
		if (line) {  // the way it really came, not the way it leans at this moment
			Vec3 last, unused;
			bodies.Where(line->marks.back().Middle(), last, unused);
			way = Length(at - last) > 0.001f ? at - last : way;
		}
		Vec3        across = Cross(out, way);
		const float l = Length(across);
		if (l < 1e-7f) {
			why[5] += drop;
			return;
		}
		across = across * (1 / l);
		now.wide = std::clamp((0.95f + 0.5f * f.coating - 0.35f * f.beading) * t.PointRadius(on_), 0.0006f, 0.018f);
		now.born = clock;
		if (line) {
			// It turns gradually, or the ribbon folds over itself. Running back the way it came lays
			// nothing new: that is a wet path like any other.
			const auto& m = line->marks.back();
			Vec3        a, b, unused;
			bodies.Where(m.at[0], a, unused);
			bodies.Where(m.at[4], b, unused);
			const Vec3  before = b - a;
			const float wide = Length(before);
			if (wide > 1e-6f) {
				if (Dot(before, across) < -0.3f * wide) {
					return leave();
				}
				across += before * (2.0f / wide);
				across = across - out * Dot(across, out);
				across = across * (1 / (std::max)(1e-6f, Length(across)));
			}
			now.wide = std::clamp(now.wide, 0.75f * m.wide, 1.3f * m.wide);
		}
		for (std::size_t k = 0; k < StreakKind::across; ++k) {
			if (k == kCentre) {
				continue;
			}
			const Vec3 want = at + across * (now.wide * (static_cast<float>(k) / kCentre - 1));
			if (!bodies.Stick(want, now.at[k])) {
				return leave();
			}
			// Where two meshes meet (hand and forearm, foot and calf) their rims overlap or turn inwards, and
			// the nearest skin to one side of the streak can be a bit of rim that faces another way or lies
			// lower: the streak would stand up there as a fin or step aside. Such a side stays on the skin
			// under the middle.
			Vec3 found, faces;
			bodies.Where(now.at[k], found, faces);
			const float turned = Dot(faces, out) / (std::max)(1e-6f, Length(faces) * Length(out));
			if (turned < 0.6f || std::abs(Dot(found - at, out)) > 0.0015f + 0.35f * now.wide || Length(found - want) > 0.002f + 0.5f * now.wide) {
				bodies.On(now.Middle().tri, want, now.at[k]);
			}
		}

		// Half on a wet path counts as on it, or it would lay a second one along the first.
		auto under = static_cast<std::size_t>(now.Middle().tri);
		for (const auto& a : now.at) {
			if (const auto on = static_cast<std::size_t>(a.tri); wetUntil[under] <= clock && wetUntil[on] > clock) {
				under = on;
			}
		}
		const float all = t.TotalVolume();
		const auto take = [&](float some) {
			for (auto& v : t.volume) {
				v *= 1 - some / all;
			}
		};
		if (!line) {
			if (wetUntil[under] <= clock) {
				t.trail = Start(now, true);
				return;
			}
			// On skin that is wet already it follows the streak there, and only tops that up.
			Line* there = Find(wetBy[under] / static_cast<int>(kMarks));
			if (!there) {
				return;
			}
			auto&       m = there->marks[(std::min)(static_cast<std::size_t>(wetBy[under]) % kMarks, there->marks.size() - 1)];
			const float has = m.volume / (std::max)(1e-9f, 2 * m.wide * m.length);
			const float gone = (std::min)(0.05f * all, 2 * now.wide * quick * dt * (kOverWet * coat_(f) + 0.5f * (std::max)(0.0f, coat_(f) - has)));
			if (all > 2 * kLeast && gone > 0 && m.length > 0 && has < 2 * coat_(f)) {
				take(gone);
				m.volume += gone;
				m.born = there->last = clock;
				wetUntil[under] = clock + f.stay;
			}
			return;
		}

		line->tip = now;
		Vec3 last, n;
		bodies.Where(line->marks.back().Middle(), last, n);
		const float gone = Length(at - last), space = std::clamp(0.9f * now.wide, 0.0025f, 0.009f);
		if (gone < space) {
			return;
		}
		// A quick drop drags a thicker layer with it. A small one is used up and stays where it is.
		// A big one leaves more: a layer in step with its size.
		const float layer = coat_(f) * std::clamp(std::sqrt(quick / 0.02f), 0.5f, 1.6f) * std::clamp(now.wide / 0.005f, 1.0f, 4.0f);
		const float give = all > 2 * kLeast ? (std::min)(0.12f * all, 2 * now.wide * gone * layer) : 0.0f;
		now.volume = give;
		now.length = gone;
		take(give);
		line->last = clock;
		// Two marks in a row on another streak: it has run into that one and goes on along it.
		const int  whose = wetBy[under] / static_cast<int>(kMarks);
		const bool shared = wetUntil[under] > clock && whose != line->id && whose != line->before;
		const bool joins = shared && line->shared;
		line->shared = shared;
		const int mine = line->id * static_cast<int>(kMarks) + static_cast<int>(line->marks.size());
		// Everything it covered since the last mark is wet, also triangles smaller than the step.
		const int finely = (std::max)(1, static_cast<int>(std::ceil(gone / 0.002f)));
		for (int i = 1; i <= finely; ++i) {
			const Vec3 there = last + (at - last) * (static_cast<float>(i) / static_cast<float>(finely));
			for (const float side : { -0.8f, -0.4f, 0.0f, 0.4f, 0.8f }) {
				if (Anchor a; bodies.Stick(there + across * (side * now.wide), a)) {
					const auto on = static_cast<std::size_t>(a.tri);
					if (!shared || wetUntil[on] <= clock) {
						wetBy[on] = mine;
					}
					wetUntil[on] = clock + f.stay;
				}
			}
		}
		line->marks.push_back(now);
		if (joins) {
			return leave();
		}
		if (line->marks.size() >= kMarks) {
			line->open = false;
			line->goesOn = true;
			const int full = line->id;
			t.trail = Start(now, false);
			lines.back().before = full;
		}
	}

	void Trails::Age(const Fluid& f, float dt)
	{
		clock += dt;
		for (auto& l : lines) {
			l.open = l.open && l.seen;  // the drop that laid it is gone
			l.seen = false;
			for (auto& m : l.marks) {
				m.dry = DryLook(f, clock - m.born);
				if (const float over = clock - m.born - f.stay; over > 0) {
					const float gone = m.volume * (std::min)(1.0f, dt / (std::max)(dt, kFade - over));
					m.volume -= gone;
					dried += gone;
				}
			}
		}
		for (std::size_t i = lines.size(); i-- > 0;) {
			if (!lines[i].open && (lines[i].marks.size() < 2 || clock - lines[i].last > f.stay + kFade)) {
				Drop(i);
			}
		}
		// Nearly full: the one left alone the longest dries quickly, so it never just vanishes.
		const auto oldest = [&] {
			std::size_t best = 0;
			for (std::size_t i = 1; i < lines.size(); ++i) {
				if (lines[i].last + (lines[i].open ? 1e6f : 0) < lines[best].last + (lines[best].open ? 1e6f : 0)) {
					best = i;
				}
			}
			return best;
		};
		if (lines.size() > kMost - 12) {
			float left = 0;
			auto& l = lines[oldest()];
			for (auto& m : l.marks) {
				const float gone = m.volume * (std::min)(1.0f, dt / 0.15f);
				m.volume -= gone;
				dried += gone;
				left += m.volume;
			}
			if (left < 1e-10f) {
				l.last = -1e6f;
				l.open = false;
			}
		}
		while (lines.size() > kMost) {
			Drop(oldest());
		}
	}
}
