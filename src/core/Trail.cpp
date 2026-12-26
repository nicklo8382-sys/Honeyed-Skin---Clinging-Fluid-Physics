#include "core/Trail.h"

#include "core/BodyShape.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr float kLeast = 8e-9f;     // m3: a drop this small leaves nothing more
		constexpr float kFade = 6.0f;       // s that drying takes at the end
		constexpr float kOverWet = 0.12f;   // share of the usual layer left on skin that is wet already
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

	int Trails::Start(const Mark& at, bool fresh)
	{
		Line l;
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

	void Trails::Ribs(const Line& line, const Bodies& bodies, std::vector<Rib>& out) const
	{
		out.clear();
		if (line.marks.empty()) {
			return;
		}
		const auto add = [&](const Mark& m, float layer) {
			Rib  r;
			Vec3 unused;
			bodies.Where(m.middle, r.middle, r.out);
			bodies.Where(m.left, r.left, unused);
			bodies.Where(m.right, r.right, unused);
			// Real layers are too thin to see from the side, so a little is added while there is any.
			const float some = (std::min)(1.0f, layer / 2e-5f);
			r.high = 0.0002f + 0.00025f * some + 1.5f * layer;
			r.solid = some * (0.45f + 0.5f * (std::min)(1.0f, layer / 4e-4f));
			out.push_back(r);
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
		const Vec3 last = out.back().middle;
		add(line.tip, layer(m.size() - 1));
		if (out.size() > 2 && Length(out.back().middle - last) < 0.0008f) {
			out.erase(out.end() - 2);  // the drop has only just left a mark there
		}
		const auto round = [](Rib& r, float share) {
			r.left = r.middle + (r.left - r.middle) * share;
			r.right = r.middle + (r.right - r.middle) * share;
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
		const auto leave = [&] {
			if (auto* l = Find(t.trail)) {
				l->open = false;
			}
			t.trail = -1;
		};
		if (!t.bead || t.hangs || t.Segments() != 2 || t.touch[1].shape < 0 || f.coat <= 0) {
			return leave();
		}
		const std::size_t skin = bodies.Triangles();
		if (wetUntil.size() != skin) {
			wetUntil.assign(skin, 0.0f);
			wetBy.assign(skin, -1);
		}
		const auto& c = t.touch[1];
		const float quick = Length(c.slide);
		Line*       line = Find(t.trail);
		if (line) {
			line->seen = true;
		}
		if (quick < 0.0005f && !line) {
			return;  // it has not set off yet
		}

		// Where it is on the skin, and across which way it runs.
		Mark now;
		const Vec3 middle = t.pos[1];
		bodies.Look(t, dt);
		if (!bodies.Stick(middle, now.middle)) {
			return leave();
		}
		Vec3 at, out;
		bodies.Where(now.middle, at, out);
		Vec3 way = c.slide;
		if (quick < 0.0005f) {
			way = t.pos[2] - t.pos[0];
		}
		Vec3        across = Cross(out, way);
		const float l = Length(across);
		if (l < 1e-7f) {
			return;
		}
		across = across * (1 / l);
		if (line) {
			// It turns gradually, or the ribbon folds over itself. Running back the way it came lays
			// nothing new: that is a wet path like any other.
			const auto& m = line->marks.back();
			Vec3        a, b, unused;
			bodies.Where(m.left, a, unused);
			bodies.Where(m.right, b, unused);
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
		}
		const float r = t.PointRadius(1);
		now.wide = 0.95f * r;
		now.born = clock;
		if (!bodies.Stick(at - across * now.wide, now.left) || !bodies.Stick(at + across * now.wide, now.right)) {
			return leave();
		}

		// Half on a wet path counts as on it, or it would lay a second one along the first.
		auto under = static_cast<std::size_t>(now.middle.tri);
		for (const auto* a : { &now.left, &now.right }) {
			if (const auto on = static_cast<std::size_t>(a->tri); wetUntil[under] <= clock && wetUntil[on] > clock) {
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
			const float gone = (std::min)(0.05f * all, 2 * now.wide * quick * dt * (kOverWet * f.coat + 0.5f * (std::max)(0.0f, f.coat - has)));
			if (all > 2 * kLeast && gone > 0 && m.length > 0 && has < 2 * f.coat) {
				take(gone);
				m.volume += gone;
				m.born = there->last = clock;
				wetUntil[under] = clock + f.stay;
			}
			return;
		}

		line->tip = now;
		Vec3 last, n;
		bodies.Where(line->marks.back().middle, last, n);
		const float gone = Length(at - last), space = std::clamp(0.9f * now.wide, 0.0025f, 0.007f);
		if (gone < space) {
			return;
		}
		// A quick drop drags a thicker layer with it. A small one is used up and stays where it is.
		const float layer = f.coat * std::clamp(std::sqrt(quick / 0.02f), 0.5f, 1.6f);
		const float give = all > 2 * kLeast ? (std::min)(0.12f * all, 2 * now.wide * gone * layer) : 0.0f;
		now.volume = give;
		now.length = gone;
		take(give);
		line->last = clock;
		// Two marks in a row on another streak: it has run into that one and goes on along it.
		const bool shared = wetUntil[under] > clock && wetBy[under] / static_cast<int>(kMarks) != line->id;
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
			t.trail = Start(now, false);
		}
	}

	void Trails::Age(const Fluid& f, float dt)
	{
		clock += dt;
		for (auto& l : lines) {
			l.open = l.open && l.seen;  // the drop that laid it is gone
			l.seen = false;
			for (auto& m : l.marks) {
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
