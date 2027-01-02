#include "core/Ground.h"

#include <cstring>

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr int   kStep = 64;        // cells the square moves at a time
		constexpr float kRim = 0.0001f;    // m: thinner than this a cell is dry
		constexpr float kFar = 0.10f;      // m: cells further apart in height than this are not one surface. Less is a
		                                   // slope or rough ground, and the puddle lies over it
		constexpr float kSame = 0.15f;     // m: for what shows of a puddle, a little more: it reaches three cells along a slope

	}

	void Ground::Square(float x, float y, int& firstX, int& firstY) const
	{
		const auto snap = [this](float v) {
			const int middle = Number(v);
			return (middle >= 0 ? middle / kStep : -((-middle + kStep - 1) / kStep)) * kStep - wide / 2;
		};
		firstX = snap(x);
		firstY = snap(y);
	}

	void Ground::Wide(float a_metres)
	{
		const int now = std::clamp(static_cast<int>(a_metres / kCell / static_cast<float>(kStep) + 0.5f) * kStep, 96, 752);
		if (now != wide || deep.empty()) {
			wide = now;
			Size();
		}
	}

	void Ground::Size()
	{
		const std::size_t n = static_cast<std::size_t>(wide) * wide;
		if (deep.size() != n) {
			high.assign(n, kUnknown);
			wall.assign(n, 0);
			deep.assign(n, 0.0f);
			age.assign(n, 0.0f);
			hue.assign(n, Hue{});
			// These are only ever touched where there is liquid, and put back after: the square can be
			// big, and going over all of it every frame is what would cost.
			moved.assign(n, 0.0f);
			cover.assign(n, 0.0f);
			smooth.assign(n, 0.0f);
			number.assign(n, 0xFFFFFFFF);
			fine.assign(4 * n, 0xFFFFFFFF);
			thin.assign(n, 0);
			kind.assign(n, 0);
			rim[0].assign(n, 255);
			rim[1].assign(n, 255);
			over.clear();
			undrawn.clear();
			spills.clear();
			wants.clear();
			near_.clear();
			fineUsed.clear();
			wet.clear();
			known = 0;
			firstX = firstY = 1 << 30;  // nowhere yet: the next Centre places it
		}
	}

	void Ground::Centre(const Vec3& middle, float a_flat)
	{
		Size();
		flat = a_flat;
		int x = 0, y = 0;
		Square(middle.x, middle.y, x, y);
		if (x == firstX && y == firstY) {
			return;
		}
		ClearDrawn();
		if (firstX == 1 << 30) {
			firstX = x;
			firstY = y;
			return;
		}
		const int dx = x - firstX, dy = y - firstY;
		for (const auto i : wet) {  // what the square leaves behind
			const int ox = static_cast<int>(i % wide), oy = static_cast<int>(i / wide);
			if (deep[i] > 0 && (ox - dx < 0 || oy - dy < 0 || ox - dx >= wide || oy - dy >= wide) && left.size() < 400000) {
				left.push_back({ ox + firstX, oy + firstY, high[i], deep[i], age[i], hue[i] });
			}
		}
		firstX = x;
		firstY = y;
		std::vector<float> h(high.size(), kUnknown), d(deep.size(), 0.0f), a(age.size(), 0.0f);
		std::vector<Hue>   hu(hue.size());
		std::vector<std::uint8_t> w(wall.size(), 0), r0(wall.size(), 255), r1(wall.size(), 255);
		for (const auto& [edge, p] : over) {
			missed += p.volume;  // what waited at a rim is gone with the move
		}
		over.clear();
		wants.clear();
		wet.clear();
		known = 0;
		for (int cy = 0; cy < wide; ++cy) {
			for (int cx = 0; cx < wide; ++cx) {
				const int ox = cx + dx, oy = cy + dy;  // where it was
				if (ox < 0 || oy < 0 || ox >= wide || oy >= wide) {
					continue;
				}
				const auto to = Cell(cx, cy), from = Cell(ox, oy);
				h[to] = high[from];
				w[to] = wall[from];
				r0[to] = rim[0][from] == 254 ? 255 : rim[0][from];
				r1[to] = rim[1][from] == 254 ? 255 : rim[1][from];
				d[to] = deep[from];
				a[to] = age[from];
				hu[to] = hue[from];
				known += h[to] > 0.5f * kUnknown;
				if (d[to] > 0) {
					wet.push_back(static_cast<std::uint32_t>(to));
				}
			}
		}
		high.swap(h);
		wall.swap(w);
		rim[0].swap(r0);
		rim[1].swap(r1);
		deep.swap(d);
		age.swap(a);
		hue.swap(hu);
	}

	bool Ground::Holds(int a_x, int a_y, int a_margin) const
	{
		const int cx = a_x - firstX, cy = a_y - firstY;
		return !deep.empty() && cx >= a_margin && cy >= a_margin && cx < wide - a_margin && cy < wide - a_margin;
	}

	bool Ground::Restore(const Kept& a_kept)
	{
		if (!Holds(a_kept.x, a_kept.y, 4) || a_kept.deep <= 0) {
			return false;
		}
		const auto i = Cell(a_kept.x - firstX, a_kept.y - firstY);
		if (!high.empty() && high[i] <= 0.5f * kUnknown && a_kept.high > 0.5f * kNone) {
			high[i] = a_kept.high;  // nobody has looked there since: it lies on what it lay on
			++known;
		}
		if (Pit(i)) {
			missed += a_kept.deep * kCell * kCell;  // what it lay on has been found to be gone
			return true;
		}
		if (deep[i] <= 0) {
			wet.push_back(static_cast<std::uint32_t>(i));
			age[i] = a_kept.age;
			hue[i] = a_kept.hue;
		} else {
			age[i] = (age[i] * deep[i] + a_kept.age * a_kept.deep) / (deep[i] + a_kept.deep);
			hue[i] = Hue::Mixed(hue[i], deep[i], a_kept.hue, a_kept.deep);
		}
		deep[i] += a_kept.deep;
		return true;
	}

	void Ground::Take(int a_firstX, int a_firstY, const std::vector<float>& a_high, const std::vector<std::uint8_t>& a_wall)
	{
		Size();
		if (a_high.size() != high.size() || a_wall.size() != wall.size()) {
			return;
		}
		known = 0;
		for (int cy = 0; cy < wide; ++cy) {
			for (int cx = 0; cx < wide; ++cx) {
				const int ox = cx + firstX - a_firstX, oy = cy + firstY - a_firstY;
				const auto to = Cell(cx, cy);
				if (ox >= 0 && oy >= 0 && ox < wide && oy < wide && a_high[Cell(ox, oy)] > 0.5f * kUnknown) {
					if (!(wall[to] & 4)) {
						high[to] = a_high[Cell(ox, oy)];
						wall[to] = a_wall[Cell(ox, oy)];
					}
				}
				known += high[to] > 0.5f * kUnknown;
			}
		}
	}

	float Ground::Level(std::size_t c) const
	{
		const float h = Height(c);
		const int   cx = static_cast<int>(c % wide), cy = static_cast<int>(c / wide);
		const auto  known_ = [&](std::size_t i) { return high[i] > 0.5f * kUnknown; };
		// Lower than the cells on both sides of it, which are level with each other: a gap between planks
		// that a ray happened to go down. Liquid lies across it.
		if (cx >= 1 && cx < wide - 1 && known_(c - 1) && known_(c + 1) && high[c - 1] - h > kFar && high[c + 1] - h > kFar && std::abs(high[c - 1] - high[c + 1]) <= kFar) {
			return 0.5f * (high[c - 1] + high[c + 1]);
		}
		if (cy >= 1 && cy < wide - 1 && known_(c - wide) && known_(c + wide) && high[c - wide] - h > kFar && high[c + wide] - h > kFar && std::abs(high[c - wide] - high[c + wide]) <= kFar) {
			return 0.5f * (high[c - wide] + high[c + wide]);
		}
		return h;
	}

	float Ground::Own(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		return deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide ? flat : Height(Cell(cx, cy));
	}

	float Ground::At(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide) {
			return flat;
		}
		// Where nobody has looked yet, once any place has been looked at, there is nothing to land on for
		// now: it falls on until the height is known. Taken to be at the height of his feet, what flew out
		// over a hillside came down on thin air there and lay in it as a puddle.
		if (known > 0 && high[Cell(cx, cy)] <= 0.5f * kUnknown) {
			return kNone;
		}
		const float here = Level(Cell(cx, cy));
		if (cx < 1 || cy < 1 || cx >= wide - 1 || cy >= wide - 1 || here < 0.5f * kNone) {
			return here;
		}
		// Sloped from the middle of one cell to the next where they are one surface: flat cell by cell, a
		// string on a slope lay on steps, part of it above the ground and part of it under.
		const float fx = x / kCell - 0.5f - static_cast<float>(firstX), fy = y / kCell - 0.5f - static_cast<float>(firstY);
		const int   x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
		const float ax = fx - static_cast<float>(x0), ay = fy - static_cast<float>(y0);
		const auto  of = [&](int a_x, int a_y) {
			if (a_x < 0 || a_y < 0 || a_x >= wide || a_y >= wide || high[Cell(a_x, a_y)] <= 0.5f * kUnknown) {
				return here;
			}
			const float h = Level(Cell(a_x, a_y));
			return std::abs(h - here) <= kFar ? h : here;
		};
		return (of(x0, y0) * (1 - ax) + of(x0 + 1, y0) * ax) * (1 - ay) + (of(x0, y0 + 1) * (1 - ax) + of(x0 + 1, y0 + 1) * ax) * ay;
	}

	float Ground::At(float x, float y, float z) const
	{
		const float here = At(x, y);
		const int   cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (here > 0.5f * kNone || deep.empty() || cx < 2 || cy < 2 || cx >= wide - 2 || cy >= wide - 2 || high[Cell(cx, cy)] > 0.5f * kUnknown) {
			return here;
		}
		// Not looked at yet. (Falling on through it until somebody had, the long strings of 0.9.5 went
		// through a table top wherever only their lower end had been looked under.)
		float best = kNone;
		for (int k = 0; k < 25; ++k) {
			const float h = high[Cell(cx + k % 5 - 2, cy + k / 5 - 2)];
			if (h > 0.5f * kNone && h <= z + 0.08f && h > best) {
				best = h;
			}
		}
		return best;
	}

	float Ground::Deep(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		return deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide ? 0.0f : deep[Cell(cx, cy)];
	}

	bool Ground::Knows(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		return deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide || high[Cell(cx, cy)] > 0.5f * kUnknown;
	}

	void Ground::Set(float x, float y, float height)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide) {
			return;
		}
		known += high[Cell(cx, cy)] <= 0.5f * kUnknown;
		if (!(wall[Cell(cx, cy)] & 4)) {  // not one that was made part of the surface under it
			high[Cell(cx, cy)] = height;
		}
	}

	void Ground::SetWall(float x, float y, std::uint8_t sides)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (!deep.empty() && cx >= 0 && cy >= 0 && cx < wide && cy < wide && !(wall[Cell(cx, cy)] & 4)) {
			wall[Cell(cx, cy)] = sides;
		}
	}

	void Ground::SetRim(float x, float y, int side, float along)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (!deep.empty() && cx >= 0 && cy >= 0 && cx < wide && cy < wide) {
			rim[side & 1][Cell(cx, cy)] = static_cast<std::uint8_t>(std::clamp(along, 0.0f, 1.0f) * 200.0f + 0.5f);
		}
	}

	void Ground::Unlearn()
	{
		Clear();
		std::fill(high.begin(), high.end(), kUnknown);
		std::fill(wall.begin(), wall.end(), static_cast<std::uint8_t>(0));
		std::fill(rim[0].begin(), rim[0].end(), static_cast<std::uint8_t>(255));
		std::fill(rim[1].begin(), rim[1].end(), static_cast<std::uint8_t>(255));
		known = 0;
		waiting.clear();
		wants.clear();
	}

	float Ground::Lift(float x, float y)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide) {
			return 0;
		}
		const float volume = deep[Cell(cx, cy)] * kCell * kCell;
		lifted = hue[Cell(cx, cy)];
		deep[Cell(cx, cy)] = 0;  // Update takes it off the list of wet cells
		landed -= volume;
		return volume;
	}

	void Ground::Forget(float x, float y)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide) {
			return;
		}
		const auto c = Cell(cx, cy);
		known -= high[c] > 0.5f * kUnknown;
		high[c] = kUnknown;
		wall[c] = 0;
		rim[0][c] = rim[1][c] = 255;
	}

	void Ground::Append(const std::vector<Spot>& a_spots, const std::vector<std::uint16_t>& a_corners)
	{
		if (a_spots.empty() || spots.size() + a_spots.size() > 65000) {
			return;
		}
		const auto first = static_cast<std::uint16_t>(spots.size());
		spots.insert(spots.end(), a_spots.begin(), a_spots.end());
		for (const auto c : a_corners) {
			corners.push_back(static_cast<std::uint16_t>(first + c));
		}
		for (std::size_t k = 0; k < a_spots.size(); k += 7) {
			std::uint32_t bits[2];
			std::memcpy(bits, &a_spots[k].at.x, 8);
			mark = (mark ^ bits[0] ^ (static_cast<std::uint64_t>(bits[1]) << 32)) * 1099511628211ull;
		}
		mark ^= corners.size();
		fresh = true;
	}

	bool Ground::Small(std::size_t cell, float below) const
	{
		const int cx = static_cast<int>(cell % wide), cy = static_cast<int>(cell / wide);
		if (cx < 4 || cy < 4 || cx >= wide - 4 || cy >= wide - 4) {
			return false;
		}
		// The surface it stands on is there again on both sides of it. (Only "not higher" took every step
		// in the leaning face of a wall or a post for a small thing, and levelled the face step by step.)
		// Within two to four cells: at three exactly, a loaf beside the candle or the candle's own foot
		// was in the way and the candle stayed a wall.
		const auto again = [&](std::size_t c) { return high[c] <= 0.5f * kUnknown || std::abs(high[c] - below) <= kFar; };
		const auto side = [&](std::ptrdiff_t step) {
			return again(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(cell) + 2 * step)) || again(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(cell) + 3 * step)) ||
			       again(static_cast<std::size_t>(static_cast<std::ptrdiff_t>(cell) + 4 * step));
		};
		return (side(-1) && side(1)) || (side(-wide) && side(wide));
	}

	bool Ground::Narrow(std::size_t cell) const
	{
		const int cx = static_cast<int>(cell % wide), cy = static_cast<int>(cell / wide);
		if (cx < 4 || cy < 4 || cx >= wide - 4 || cy >= wide - 4 || high[cell] <= 0.5f * kUnknown) {
			return false;
		}
		// How many cells it can lie on in a row through it, along each of four lines, up to three each
		// way. The second shortest of the four: a corner of a table is short one way only, a rail or a
		// step in a face is short all ways but along itself. Straight or slanting.
		// A row ends at a drop, and at a rise that goes on rising (the next step up a leaning face). Not
		// at something that just stands there, a candle's foot, a loaf, a wall: the table between a
		// candle and a loaf is no rail, and 0.9.3 left holes in the puddle there.
		const float here = high[cell];
		int         runs[4];
		const std::ptrdiff_t steps[4] = { 1, wide, wide + 1, wide - 1 };
		const auto  of = [&](std::ptrdiff_t c) { return high[static_cast<std::size_t>(c)]; };
		for (int d = 0; d < 4; ++d) {
			runs[d] = 1;
			for (const int way : { 1, -1 }) {
				for (int k = 1; k <= 3; ++k) {
					const std::ptrdiff_t c = static_cast<std::ptrdiff_t>(cell) + way * k * steps[d];
					const float          h = of(c);
					if (h > 0.5f * kUnknown) {
						if (h < here - kFar) {
							break;  // a drop
						}
						if (const float next = of(c + way * steps[d]); h > here + kFar && next > 0.5f * kUnknown && next > h + 0.02f) {
							break;  // the face goes on up
						}
					}
					++runs[d];
				}
			}
		}
		std::sort(runs, runs + 4);
		return runs[1] < 4;
	}

	bool Ground::Shut(std::size_t from, std::size_t to) const
	{
		const std::size_t low = (std::min)(from, to), high_ = (std::max)(from, to);
		return (wall[low] & (high_ - low == 1 ? 1 : 2)) != 0;
	}

	std::size_t Ground::WetPlace(std::size_t nth, float& x, float& y) const
	{
		if (wet.empty()) {
			return 0;
		}
		const auto i = wet[nth % wet.size()];
		x = (static_cast<float>(static_cast<int>(i % wide) + firstX) + 0.5f) * kCell;
		y = (static_cast<float>(static_cast<int>(i / wide) + firstY) + 0.5f) * kCell;
		return wet.size();
	}

	void Ground::Land(float x, float y, float volume)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || volume <= 0 || cx < 3 || cy < 3 || cx >= wide - 3 || cy >= wide - 3) {
			missed += (std::max)(0.0f, volume);
			return;  // outside the square: it is gone, as all of it was before there was a ground
		}
		if (known > 0 && high[Cell(cx, cy)] <= 0.5f * kUnknown) {
			if (waiting.size() < 4000) {
				waiting.push_back({ { x, y, 0.0f }, {}, volume, landing });  // until somebody has looked there
			} else {
				missed += volume;
			}
			return;
		}
		if (Pit(Cell(cx, cy))) {
			missed += volume;  // nothing there to land on: it falls out of sight
			return;
		}
		landed += volume;
		// It lands as a round splash, wide enough to lie about as deep as it holds itself up, and only
		// on cells that are one surface with where it came down.
		// Three times as deep as it will end up: it lands in a heap and spreads from there, as fast as
		// the liquid runs (see Update).
		const float across = std::clamp(std::sqrt(volume / (3.14f * (std::max)(0.0005f, 3 * holds))), 0.5f * kCell, 2.4f * kCell);
		const float here = Height(Cell(cx, cy));
		float       weights[25];
		float       sum = 0;
		for (int k = 0; k < 25; ++k) {
			const int   qx = cx + k % 5 - 2, qy = cy + k / 5 - 2;
			const float dx = (static_cast<float>(qx + firstX) + 0.5f) * kCell - x, dy = (static_cast<float>(qy + firstY) + 0.5f) * kCell - y;
			const float far_ = std::sqrt(dx * dx + dy * dy);
			// A cell nobody has looked at yet is taken to be like this one: or the splash has the shape of
			// what was looked at.
			const auto  q = Cell(qx, qy);
			bool        one = high.empty() || high[q] <= 0.5f * kUnknown || std::abs(high[q] - here) <= 0.05f;
			// Nor through anything that stands between: along from the middle, then across.
			for (int x = cx; one && x != qx; x += qx > cx ? 1 : -1) {
				one = !Shut(Cell(x, cy), Cell(x + (qx > cx ? 1 : -1), cy));
			}
			for (int y = cy; one && y != qy; y += qy > cy ? 1 : -1) {
				one = !Shut(Cell(qx, y), Cell(qx, y + (qy > cy ? 1 : -1)));
			}
			weights[k] = !one ? 0.0f : (std::max)(0.0f, 1 - far_ / (across + 0.5f * kCell));
			sum += weights[k];
		}
		if (sum <= 0) {
			weights[12] = sum = 1;
		}
		for (int k = 0; k < 25; ++k) {
			if (weights[k] <= 0) {
				continue;
			}
			const auto  i = Cell(cx + k % 5 - 2, cy + k / 5 - 2);
			const float more = volume * weights[k] / sum / (kCell * kCell);
			if (deep[i] <= 0) {
				wet.push_back(static_cast<std::uint32_t>(i));
				age[i] = 0;
				hue[i] = landing;
			} else {
				age[i] *= deep[i] / (deep[i] + more);  // fresh liquid makes it younger
				hue[i] = Hue::Mixed(hue[i], deep[i], landing, more);
			}
			deep[i] += more;
		}
	}

	void Ground::Update(const Fluid& f, float dt)
	{
		// Two liquids in one puddle blend: see Film::Blend.
		mixWait += dt;
		if (mixTime > 0 && mixWait >= 0.2f && !hue.empty()) {
			const float share = std::clamp(mixWait / mixTime, 0.0f, 0.5f);
			mixWait = 0;
			for (const auto i : wet) {
				const int cx = static_cast<int>(i % wide), cy = static_cast<int>(i / wide);
				if (deep[i] <= 0 || cx + 1 >= wide || cy + 1 >= wide) {
					continue;
				}
				for (const std::size_t j : { static_cast<std::size_t>(i) + 1, static_cast<std::size_t>(i) + static_cast<std::size_t>(wide) }) {
					if (deep[j] <= 0 || hue[i] == hue[j]) {
						continue;
					}
					const float goes = share * (std::min)(deep[i], deep[j]);
					const Hue   a = hue[i], b = hue[j];
					hue[i] = Hue::Mixed(a, deep[i] - goes, b, goes);
					hue[j] = Hue::Mixed(b, deep[j] - goes, a, goes);
				}
			}
		}
		for (std::size_t k = 0; k < waiting.size();) {
			auto&     w = waiting[k];
			const int cx = Number(w.at.x) - firstX, cy = Number(w.at.y) - firstY;
			const bool in = cx >= 0 && cy >= 0 && cx < wide && cy < wide;
			w.way.x += dt;
			if (!in || high[Cell(cx, cy)] > 0.5f * kUnknown || w.way.x > 5.0f) {
				const auto now = w;
				waiting[k] = waiting.back();
				waiting.pop_back();
				if (in && high[Cell(cx, cy)] > 0.5f * kUnknown) {
					landing = now.hue;
					Land(now.at.x, now.at.y, now.volume);
				} else {
					missed += now.volume;
				}
				continue;
			}
			++k;
		}
		if (wet.empty() && over.empty()) {
			return;
		}
		// A puddle stands as deep as the liquid holds itself up, and what is over runs to where the top of
		// it is lower: beside it, down a slope, off an edge. Thick liquid does so slowly.
		// How deep it stands before it spreads: by its grip, and by how readily it wets what it lies on
		// (half as deep, so twice as wide, for one that wets fully; twice as deep for one that does not).
		holds = std::clamp(0.35f * f.grip / (f.density * 9.81f), 0.0008f, 0.006f) * std::pow(2.0f, 1.0f - 2.0f * std::clamp(f.wetting, 0.0f, 1.0f));
		const float quick = std::clamp(dt * 12.0f * 20.0f / (20.0f + 3.0f * f.viscosity), 0.0f, 0.2f);  // thin: all but at once. Thick: it creeps for half a minute
		const std::size_t n = wet.size();
		for (std::size_t k = 0; k < n; ++k) {
			const auto  i = wet[k];
			const int   cx = static_cast<int>(i % wide), cy = static_cast<int>(i / wide);
			if (liveWithin > 0) {
				const float px = (static_cast<float>(cx + firstX) + 0.5f) * kCell - liveAt.x, py = (static_cast<float>(cy + firstY) + 0.5f) * kCell - liveAt.y;
				if (px * px + py * py > liveWithin * liveWithin) {
					age[i] += dt;  // too far off to know what is around it: it stands as it is
					continue;
				}
			}
			if (Pit(i)) {
				// Wet, and found since to be over nothing (it lay where nobody knew the height, and that was
				// looked up afterwards: at the edge of the world there is none). It is gone. Left there it
				// was drawn at no height at all: bands from the floor's edge down out of sight.
				missed += deep[i] * kCell * kCell;
				deep[i] = 0;
				continue;
			}
			const float here = Height(i), top = here + deep[i];
			age[i] += dt;
			if (cx < 1 || cy < 1 || cx >= wide - 1 || cy >= wide - 1) {
				continue;
			}
			// Too narrow to lie on: nothing level with it one way or the other. The top of a rail, a step in
			// the face of a wall or of a leaning post. All of it runs off, and no shard of puddle hangs there.
			const bool  narrow = Narrow(i);
			thin[i] = narrow;
			float       left = narrow ? deep[i] : deep[i] - kRim;
			for (const auto j : { i - 1, i + 1, i - wide, i + wide }) {
				// Something small stands there: a candle, a mug, a loaf. No wider than 20 cm one way or the
				// other and less than 40 cm high. From then on it is part of the surface it stands on, and
				// liquid runs under it.
				if (high[j] > 0.5f * kUnknown && high[j] - here > kFar && high[j] - here <= 0.4f && Small(j, here)) {
					high[j] = here;
					wall[j] = static_cast<std::uint8_t>((wall[j] & ~3) | 4);
					wall[j - 1] &= static_cast<std::uint8_t>(~1);
					wall[j - wide] &= static_cast<std::uint8_t>(~2);
				}
				// A gap one cell wide in what it lies on, with the same surface beyond: between two planks.
				// Part of the surface from then on.
				// Or two cells wide.
				for (int across = 1; across <= 2 && high[j] > 0.5f * kUnknown && here - high[j] > kFar; ++across) {
					const std::size_t step = static_cast<std::size_t>(j) - static_cast<std::size_t>(i), beyond = j + static_cast<std::size_t>(across) * step, between_ = j + step;
					if (beyond >= deep.size() || between_ >= deep.size() || j < static_cast<std::size_t>(wide) + 1) {
						break;
					}
					if (high[beyond] > 0.5f * kUnknown && std::abs(high[beyond] - here) <= kFar) {
						for (const std::size_t g : { static_cast<std::size_t>(j), across == 2 ? between_ : static_cast<std::size_t>(j) }) {
							high[g] = 0.5f * (here + high[beyond]);
							wall[g] = static_cast<std::uint8_t>((wall[g] & ~3) | 4);
							wall[g - 1] &= static_cast<std::uint8_t>(~1);
							wall[g - wide] &= static_cast<std::uint8_t>(~2);
						}
						break;
					}
					if (!(high[beyond] > 0.5f * kUnknown && here - high[beyond] > kFar)) {
						break;  // the second cell is neither the surface again nor part of the gap
					}
				}
				if (Shut(i, j)) {
					continue;  // something stands between
				}
				const float there = Height(j), other = there + deep[j];
				const bool  edge = there < here - kFar;  // a rim, with a drop beyond it
				if (other >= top || left <= 0 || (known > 0 && high[j] <= 0.5f * kUnknown)) {  // nor into a cell nobody has looked at yet
					continue;
				}
				// On to dry ground only what it can't hold; into liquid that is lower, until they are level.
				// Over a rim only what it can't hold at the rim itself: half of what it holds on the flat.
				// (A quarter: at half, thick liquid would not leave a table until it stood deep on it.)
				// Down a slope what it can't hold on that slope: thin liquid holds nothing at ten degrees,
				// the thickest still half of what it holds on the flat at thirty. It clings, and creeps.
				const float steep = (here - there) / kCell, most = std::clamp(0.15f + 0.004f * f.viscosity, 0.15f, 1.2f);
				const float clings = holds * std::clamp(1.0f - steep / most, 0.0f, 1.0f);
				// A dry spot with liquid on three sides or all four closes up, however little there is: left
				// alone it stayed, a small hole with corners in the middle of a puddle.
				bool closes = false;
				if (!edge && deep[j] <= 0) {
					const int jx = static_cast<int>(j % wide), jy = static_cast<int>(j / wide);
					int       round = 0;
					if (jx >= 1 && jy >= 1 && jx < wide - 1 && jy < wide - 1) {
						for (const auto q : { j - 1, j + 1, j - wide, j + wide }) {
							round += deep[q] > 0 && std::abs(Height(q) - there) < 0.02f;
						}
					}
					closes = round >= (f.wetting < 0.25f ? 4 : 3);  // one that hardly wets leaves a dry spot unless it is shut in all round
				}
				// How readily a dry cell is taken differs from cell to cell (0.6 to 1.4 of what the liquid
				// holds): no table is evenly clean. Even, a puddle fed at one place grew as the cells are laid
				// out, with straight sides and corners at 45 degrees.
				std::uint32_t mix = static_cast<std::uint32_t>(j) * 2654435761u;
				mix ^= mix >> 15;
				mix *= 2246822519u;
				mix ^= mix >> 13;
				const float uneven = 0.6f + 0.8f * static_cast<float>(mix & 0xFFFF) / 65535.0f;
				const float room = edge ? (narrow ? deep[i] : deep[i] - 0.25f * holds) : there < here - 0.003f ? (std::min)(0.5f * (top - other), deep[i] - clings) : deep[j] > 0 || closes || there < here - 0.003f ? 0.5f * (top - other) : (std::min)(0.5f * (top - other), deep[i] - holds * uneven);
				const float goes = (std::min)(left, (edge ? (std::min)(1.0f, narrow ? 1.0f : 3.0f * quick) : quick) * room);  // over a rim it falls: faster than it creeps along the flat
				if (goes <= 0) {
					continue;
				}
				left -= goes;
				moved[i] -= goes;
				if (edge && spilling && !Pit(j)) {  // (over the edge of the world nothing gathers at the rim to hang and drip: it is gone, below)
					// It does not turn up on the floor below: it gathers at the rim and leaves as strands.
					auto& p = over[static_cast<std::uint32_t>(i) * 4u + (j == i + 1 ? 0u : j + 1 == i ? 1u : j == i + wide ? 2u : 3u)];
					p.hue = Hue::Mixed(p.hue, p.volume, hue[i], goes * kCell * kCell);
					p.volume += goes * kCell * kCell;
					continue;
				}
				if (Pit(j)) {
					missed += goes * kCell * kCell;  // over an edge with nothing below
					continue;
				}
				// What runs over brings its colour: into a dry cell as it is, into a wet one mixed by how much of each.
				const float there_ = deep[j] + moved[j];
				hue[j] = there_ <= 0 ? hue[i] : Hue::Mixed(hue[j], there_, hue[i], goes);
				moved[j] += goes;
			}
		}
		for (std::size_t k = 0; k < n; ++k) {
			const auto i = wet[k];
			for (const auto j : { static_cast<std::size_t>(i), static_cast<std::size_t>(i) - 1, static_cast<std::size_t>(i) + 1, static_cast<std::size_t>(i) - wide, static_cast<std::size_t>(i) + wide }) {
				if (j >= deep.size() || moved[j] == 0) {
					continue;
				}
				if (deep[j] <= 0 && moved[j] > 0) {
					wet.push_back(static_cast<std::uint32_t>(j));
					age[j] = age[i];
				}
				deep[j] = (std::max)(0.0f, deep[j] + moved[j]);
				moved[j] = 0;
			}
		}
		// What has gathered at a rim leaves when it is as much as a drop of this liquid, the more of it the
		// thicker the strand; thick liquid less often. The last little bit goes after a while too.
		if (!over.empty()) {
			const float least = std::clamp(0.6f * DropVolume(f), 0.02e-6f, 0.3e-6f), apart = std::clamp(0.10f + 0.004f * f.viscosity, 0.10f, 1.2f);
			for (auto it = over.begin(); it != over.end();) {
				auto& p = it->second;
				p.wait += dt;
				if (p.volume > 1e-10f && ((p.volume >= least && p.wait >= apart) || p.wait >= 3.0f)) {
					const std::size_t i = it->first / 4u;
					const int         side = static_cast<int>(it->first % 4u);
					const Vec3        way{ side == 0 ? 1.0f : side == 1 ? -1.0f : 0.0f, side == 2 ? 1.0f : side == 3 ? -1.0f : 0.0f, 0.0f };
					// Where the surface ends, if that has been found: or half way to the next cell.
					const std::uint8_t found = side == 0 ? rim[0][i] : side == 1 ? rim[0][i - 1] : side == 2 ? rim[1][i] : rim[1][i - wide];
					const float        along = found > 200 ? 0.5f : (side == 0 || side == 2 ? static_cast<float>(found) : 200.0f - static_cast<float>(found)) / 200.0f;
					Spill s;
					s.volume = (std::min)(p.volume, 4e-6f);
					s.way = way;
					s.hue = p.hue;
					s.at = Vec3{ (static_cast<float>(static_cast<int>(i % wide) + firstX) + 0.5f) * kCell, (static_cast<float>(static_cast<int>(i / wide) + firstY) + 0.5f) * kCell, Height(i) } + way * (along * kCell + 0.01f);
					spills.push_back(s);
					landed -= s.volume;  // it comes down again
					p.volume -= s.volume;
					p.wait = 0;
				}
				it = p.volume <= 1e-10f && p.wait > 3.0f ? over.erase(it) : std::next(it);
			}
		}
		// It dries as the layer on skin does: wet for as long as the liquid stays wet, then down to a thin
		// mark in half a minute, and after as long again the mark goes too. Each patch of ground a little
		// sooner or later than the next, so that puddles do not all go at once.
		const float mark = f.drying > 0 ? 0.0003f : 0.0f;
		for (const auto i : wet) {
			const int   cx = static_cast<int>(i % wide) + firstX, cy = static_cast<int>(i / wide) + firstY;
			const auto  patch = static_cast<std::uint32_t>(Number(static_cast<float>(cx) * kCell * 0.08f) * 73856093) ^ static_cast<std::uint32_t>(Number(static_cast<float>(cy) * kCell * 0.08f) * 19349663);
			const float stays = (std::max)(1.0f, dryAfter > 0 ? dryAfter : f.stay) * (0.75f + 0.5f * static_cast<float>((patch * 2654435761u) >> 24) / 255.0f);
			if (oldest > 0 && age[i] > oldest) {  // the safety net: nothing lies for ever
				dried += deep[i] * kCell * kCell;
				deep[i] = 0;
				continue;
			}
			const float past = age[i] - stays;
			if (past <= 0) {
				continue;
			}
			// Each part takes as long as it stays wet: shrinking to the mark, the mark, and the mark going.
			float gone = 0;
			if (past > 2 * stays) {
				gone = deep[i] * (std::min)(1.0f, dt / (std::max)(dt, 3 * stays - past));
			} else if (deep[i] > mark) {
				gone = (deep[i] - mark) * (std::min)(1.0f, dt / (std::max)(dt, stays - past));
			}
			if (deep[i] - gone < 0.00002f) {
				gone = deep[i];
			}
			deep[i] -= gone;
			dried += gone * kCell * kCell;
		}
		for (const auto i : undrawn) {  // more than can be drawn: see there
			if (i < deep.size() && deep[i] > 0) {
				const float gone = (std::min)(deep[i], deep[i] * (std::min)(1.0f, 2.5f * dt) + 0.00002f);
				deep[i] -= gone;
				dried += gone * kCell * kCell;
				faded += deep[i] <= 0;
			}
		}
		undrawn.clear();
		std::erase_if(wet, [&](std::uint32_t i) {
			if (deep[i] <= 0) {
				deep[i] = age[i] = 0;
				thin[i] = 0;
				return true;
			}
			return false;
		});
	}

	void Ground::Clear()
	{
		std::fill(deep.begin(), deep.end(), 0.0f);
		wet.clear();
		left.clear();
		over.clear();
		spills.clear();
		waiting.clear();
		spots.clear();
		corners.clear();
		mark = 0;
		fresh = true;
	}

	float Ground::Volume() const
	{
		double all = 0;
		for (const auto i : wet) {
			all += deep[i];
		}
		double held = 0;
		for (const auto& [edge, p] : over) {
			held += p.volume;
		}
		for (const auto& w : waiting) {
			held += w.volume;
		}
		return static_cast<float>(all * kCell * kCell + held);
	}

	void Ground::Prepare(const Fluid& f)
	{
		spots.clear();
		corners.clear();
		fresh = true;
		mark = 1469598103934665603ull;
		cut = lent = 0;
		lowest = 1e9f;
		highest = -1e9f;
		if (wet.empty()) {
			return;
		}
		// How much shows at each cell: full where it lies a quarter of a millimetre deep, and smoothed over
		// the cells around, so that a puddle has a round rim and not the corners of its cells.
		ClearDrawn();
		for (const auto i : wet) {
			cover[i] = thin[i] ? 0.0f : std::clamp(deep[i] / 0.00025f, 0.0f, 1.0f);
		}
		for (const auto w : wet) {
			const int cx = static_cast<int>(w % wide), cy = static_cast<int>(w / wide);
			for (int k = 0; k < 25; ++k) {  // two cells out: the outer ones are where it has faded to nothing
				const int qx = cx + k % 5 - 2, qy = cy + k / 5 - 2;
				if (qx < 1 || qy < 1 || qx >= wide - 1 || qy >= wide - 1) {
					continue;
				}
				const auto  q = Cell(qx, qy);
				if (number[q] != 0xFFFFFFFF) {
					continue;
				}
				number[q] = 0xFFFFFFFE;  // listed
				near_.push_back(static_cast<std::uint32_t>(q));
			}
		}
		for (const auto i : near_) {
			const float sides = cover[i - 1] + cover[i + 1] + cover[i - wide] + cover[i + wide];
			const float diagonals = cover[i - 1 - wide] + cover[i + 1 - wide] + cover[i - 1 + wide] + cover[i + 1 + wide];
			smooth[i] = 0.25f * cover[i] + 0.125f * sides + 0.0625f * diagonals;
			// A step right beside this cell: the rim of a table, the foot of a post, the edge of a rock.
			// Where there is one, the squares around are drawn level by level, below. (Not: "the wet cells
			// near here differ in height". On a slope they do, with no step anywhere, and the puddle was
			// cut to pieces as if it lay on several levels.)
			if (high[i] > 0.5f * kUnknown) {
				for (const auto j : { i - 1, i + 1, i - wide, i + wide }) {
					if (high[j] > 0.5f * kUnknown && std::abs(high[j] - high[i]) > kFar) {
						number[i] = 0xFFFFFFFD;
					}
				}
			}
		}
		made.clear();
		// The height of a cell nobody has looked at is that of the wet cell beside it, not of his feet.
		// The height of a cell under the puddle's mesh is that of the wet cell beside it wherever its own is
		// not known, or is further off than a slope would be: something stands there, or the surface ends.
		// So the puddle is drawn a little way under what it meets, and a little way past a rim, at its own
		// height: never up the side of anything, and with no edge cut along the cells.
		const auto height = [&](std::size_t i, std::size_t beside) {
			const float own = Height(beside);
			// (What is more than 3 cm lower is not the same surface for this: the puddle goes on at its own
			// height there. A cell that had a beam under a table top for its height pulled the puddle's
			// corners down through the planks: pieces of puddle hung under the table and left holes in it.)
			return high[i] > 0.5f * kUnknown && high[i] - own <= kFar && own - high[i] <= 0.03f ? high[i] : own;
		};
		// Drawn twice as fine as the cells, with the cover rounded off between them: straight from cell to
		// cell, a puddle's edge is made of 4 cm pieces and looks like shards from close by. A fine place
		// is counted in half cells: even = the middle of a cell, odd = half way to the next.
		const auto curve = [](float a, float b, float c, float d) { return std::clamp((9.0f * (b + c) - a - d) * (1.0f / 16.0f), 0.0f, 1.0f); };
		const auto sample = [&](const std::vector<float>& of, int fx, int fy) {
			const int  cx = fx >> 1, cy = fy >> 1;
			const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= wide || y >= wide ? 0.0f : of[Cell(x, y)]; };
			const auto down = [&](int x) { return (fy & 1) ? curve(at(x, cy - 1), at(x, cy), at(x, cy + 1), at(x, cy + 2)) : at(x, cy); };
			return (fx & 1) ? curve(down(cx - 1), down(cx), down(cx + 1), down(cx + 2)) : down(cx);
		};
		const auto shows = [&](int fx, int fy) { return sample(smooth, fx, fy); };
		// How high the liquid stands there: a heap where it has just come down, flat once it has spread.
		const auto stands = [&](int fx, int fy) { return (std::min)(sample(deep, fx, fy), 0.03f); };
		const auto corner = [&](int fx, int fy, std::size_t beside) -> std::uint32_t {
			auto& n = fine[static_cast<std::size_t>(fy) * 2 * wide + static_cast<std::size_t>(fx)];
			if (n == 0xFFFFFFFF) {
				if (spots.size() >= most) {
					return 0xFFFFFFFF;
				}
				n = static_cast<std::uint32_t>(spots.size());
				fineUsed.push_back(static_cast<std::uint32_t>(&n - fine.data()));
				// Its height, and how deep and old the liquid is: from the one, two or four cells it lies between.
				float tall = 0, old = 0;
				int   of = 0, wetOf = 0;
				for (int y = fy >> 1; y <= (fy >> 1) + (fy & 1); ++y) {
					for (int x = fx >> 1; x <= (fx >> 1) + (fx & 1); ++x) {
						const auto i = Cell(x, y);
						tall += height(i, beside);
						lent += high[i] > 0.5f * kUnknown ? 0 : 1;
						++of;
						if (deep[i] > 0) {
							old += age[i];
							++wetOf;
						}
					}
				}
				Spot s;
				s.at = { (static_cast<float>(fx) * 0.5f + static_cast<float>(firstX) + 0.5f) * kCell, (static_cast<float>(fy) * 0.5f + static_cast<float>(firstY) + 0.5f) * kCell,
					(std::max)(tall / static_cast<float>(of), Height(beside) - 0.03f) + lift + stands(fx, fy) };  // never far under the wet cell it belongs to
				// Which way its top faces, for the light on it. Steeper than it is, or millimetres would not show.
				const float tiltX = (stands(fx + 1, fy) - stands(fx - 1, fy)) / kCell, tiltY = (stands(fx, fy + 1) - stands(fx, fy - 1)) / kCell;
				s.normal = Vec3{ -3.0f * tiltX, -3.0f * tiltY, 1.0f } * (1.0f / std::sqrt(9.0f * (tiltX * tiltX + tiltY * tiltY) + 1.0f));
				// The layer's picture shows liquid from a third of the way across: twice the smoothed
				// cover puts the rim where the cover is a quarter.
				s.deep = 0.001f * std::clamp(2.0f * shows(fx, fy), 0.0f, 1.0f);
				// As dry as it looks goes by its own time, when it has one.
				const float lain = wetOf ? old / static_cast<float>(wetOf) : age[beside];
				s.dry = DryLook(f, dryAfter > 0 ? lain * (std::max)(1.0f, f.stay) / dryAfter : lain);
				s.hue = hue[beside];
				lowest = (std::min)(lowest, s.at.z);
				highest = (std::max)(highest, s.at.z);
				spots.push_back(s);
			}
			return n;
		};
		// Where levels meet, each level's puddle by itself: what shows of it is worked out from the cells of
		// that level only, so it is full up to where its surface ends and no part of it is drawn at the
		// height of another. Its corners past the end of the surface are pulled back to it: to the rim of
		// a table, as far as that has been found between the cells, and a little way under what stands on it.
		const auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < wide && y < wide; };
		// Which cells around a square are one surface with a given cell: those that can be reached from it
		// cell by cell with no step of more than 7 cm between two of them. So a slope is one surface however
		// far it rises, and a table is not one with the floor however low it is. Eight cells by eight
		// around the square, one bit each.
		struct Reach
		{
			int           x0 = 0, y0 = 0;
			std::uint64_t cells = 0;
			bool          Has(int x, int y) const { return x >= x0 && y >= y0 && x < x0 + 8 && y < y0 + 8 && ((cells >> ((y - y0) * 8 + (x - x0))) & 1); }
		};
		const auto reached = [&](int qx, int qy, std::size_t a_from) {
			Reach r;
			r.x0 = qx - 3;
			r.y0 = qy - 3;
			const int sx = static_cast<int>(a_from % wide) - r.x0, sy = static_cast<int>(a_from / wide) - r.y0;
			if (sx < 0 || sy < 0 || sx >= 8 || sy >= 8) {
				return r;
			}
			float         at[64];  // the height each was reached at: its own, or for one nobody has looked at, that of the cell it was reached from
			std::uint8_t  todo[64];
			int           count = 0;
			at[sy * 8 + sx] = Height(a_from);
			r.cells = 1ull << (sy * 8 + sx);
			todo[count++] = static_cast<std::uint8_t>(sy * 8 + sx);
			while (count > 0) {
				const int c = todo[--count], cx = c % 8, cy = c / 8;
				for (const int d : { -1, 1, -8, 8 }) {
					const int nx = cx + (d == -1 ? -1 : d == 1 ? 1 : 0), ny = cy + (d == -8 ? -1 : d == 8 ? 1 : 0);
					if (nx < 0 || ny < 0 || nx >= 8 || ny >= 8 || !inside(r.x0 + nx, r.y0 + ny) || ((r.cells >> (ny * 8 + nx)) & 1)) {
						continue;
					}
					const float h = high[Cell(r.x0 + nx, r.y0 + ny)];
					if (h > 0.5f * kUnknown && std::abs(h - at[c]) > 0.07f) {
						continue;
					}
					at[ny * 8 + nx] = h > 0.5f * kUnknown ? h : at[c];
					r.cells |= 1ull << (ny * 8 + nx);
					todo[count++] = static_cast<std::uint8_t>(ny * 8 + nx);
				}
			}
			return r;
		};
		Reach      one_;  // of the level being drawn
		const auto onLevel = [&](int x, int y, float, float) { return one_.Has(x, y); };
		const auto showsOn = [&](int cx, int cy, float level) {
			float sum = 0, weight = 0;
			for (int k = 0; k < 9; ++k) {
				const int x = cx + k % 3 - 1, y = cy + k / 3 - 1;
				if (!onLevel(x, y, level, kSame)) {
					continue;  // not this surface: it counts neither as wet nor as dry
				}
				const float w = k == 4 ? 0.25f : (k & 1) ? 0.125f : 0.0625f;
				weight += w;
				sum += thin[Cell(x, y)] ? 0.0f : w * std::clamp(deep[Cell(x, y)] / 0.00025f, 0.0f, 1.0f);
			}
			return weight > 0 ? sum / weight : 0.0f;
		};
		const auto between = [&](int fx, int fy, const auto& at) {
			const int  cx = fx >> 1, cy = fy >> 1;
			const auto down = [&](int x) { return (fy & 1) ? curve(at(x, cy - 1), at(x, cy), at(x, cy + 1), at(x, cy + 2)) : at(x, cy); };
			return (fx & 1) ? curve(down(cx - 1), down(cx), down(cx + 1), down(cx + 2)) : down(cx);
		};
		// How far from the middle of a cell towards the next the puddle may be drawn, in cells.
		const auto reach = [&](int cx, int cy, int side, bool forward, float level) {
			const int         lx = forward ? cx : cx - (side == 0 ? 1 : 0), ly = forward ? cy : cy - (side == 1 ? 1 : 0);  // the lower-numbered of the two
			const std::size_t at = Cell(lx, ly);
			auto&             found = rim[side][at];
			if (found == 255 && wants.size() < 512) {
				found = 254;
				wants.push_back({ (static_cast<float>(lx + firstX) + 0.5f) * kCell, (static_cast<float>(ly + firstY) + 0.5f) * kCell, side });
			}
			const float       along = found > 200 ? 0.5f : static_cast<float>(found) / 200.0f;
			const std::size_t other = Cell(cx + (side == 0 ? (forward ? 1 : -1) : 0), cy + (side == 1 ? (forward ? 1 : -1) : 0));
			// Under what stands higher by a centimetre; past the end of its own surface by next to nothing.
			// (Two centimetres under: at one, the foot of a rough wall showed dark notches along it.)
			return (std::max)(0.05f, (forward ? along : 1.0f - along) + (Height(other) > Height(Cell(cx, cy)) ? 0.5f : 0.06f));
		};
		const auto cornerOn = [&](int fx, int fy, float level, std::size_t beside) -> std::uint32_t {
			const std::uint64_t key = ((static_cast<std::uint64_t>(fy) * 2 * wide + static_cast<std::uint64_t>(fx)) << 12) | (static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(level / 0.05f))) & 0xFFF);
			if (const auto it = made.find(key); it != made.end()) {
				return it->second;
			}
			if (spots.size() >= most) {
				return 0xFFFFFFFF;
			}
			const int x0 = fx >> 1, x1 = x0 + (fx & 1), y0 = fy >> 1, y1 = y0 + (fy & 1);
			float     tall = 0, old = 0;
			int       of = 0, wetOf = 0;
			bool      all = true;
			for (int y = y0; y <= y1; ++y) {
				for (int x = x0; x <= x1; ++x) {
					const auto i = Cell(x, y);
					const bool one = onLevel(x, y, level, kFar);
					all = all && one;
					if (one && high[i] > 0.5f * kUnknown) {
						tall += high[i];
						++of;
					}
					if (deep[i] > 0 && one) {
						old += age[i];
						++wetOf;
					}
				}
			}
			float px = 0.5f * static_cast<float>(fx), py = 0.5f * static_cast<float>(fy);  // in cells, a whole number at a cell's middle
			if (!all) {
				int   ax = -1, ay = -1;
				float nearest = 1e9f;
				for (int y = y0 - 1; y <= y1 + 1; ++y) {
					for (int x = x0 - 1; x <= x1 + 1; ++x) {
						const float d = (static_cast<float>(x) - px) * (static_cast<float>(x) - px) + (static_cast<float>(y) - py) * (static_cast<float>(y) - py);
						if (d < nearest && x >= 1 && y >= 1 && x < wide - 1 && y < wide - 1 && onLevel(x, y, level, kFar)) {
							nearest = d;
							ax = x;
							ay = y;
						}
					}
				}
				if (ax >= 0) {
					float       dx = px - static_cast<float>(ax), dy = py - static_cast<float>(ay);
					const float mx = dx > 0 && !onLevel(ax + 1, ay, level, kFar) ? reach(ax, ay, 0, true, level) : dx < 0 && !onLevel(ax - 1, ay, level, kFar) ? reach(ax, ay, 0, false, level) : 1e9f;
					const float my = dy > 0 && !onLevel(ax, ay + 1, level, kFar) ? reach(ax, ay, 1, true, level) : dy < 0 && !onLevel(ax, ay - 1, level, kFar) ? reach(ax, ay, 1, false, level) : 1e9f;
					// Past the end both ways: across the corner, not out to its point.
					const float ex = std::abs(dx) / mx, ey = std::abs(dy) / my;
					const float past = mx < 1e8f && my < 1e8f ? ex + ey : (std::max)(ex, ey);
					if (past > 1) {
						dx /= past;
						dy /= past;
					}
					px = static_cast<float>(ax) + dx;
					py = static_cast<float>(ay) + dy;
					if (of == 0 && high[Cell(ax, ay)] > 0.5f * kUnknown) {
						tall = high[Cell(ax, ay)];  // past the end of its surface: at the height of the last cell of it
						of = 1;
					}
				}
			}
			if (of == 0) {
				tall = level;
				of = 1;
			}
			const auto standsOn = [&](int a_fx, int a_fy) {
				return (std::min)(between(a_fx, a_fy, [&](int x, int y) { return inside(x, y) && onLevel(x, y, level, kSame) ? deep[Cell(x, y)] : 0.0f; }), 0.03f);
			};
			Spot s;
			s.at = { (px + static_cast<float>(firstX) + 0.5f) * kCell, (py + static_cast<float>(firstY) + 0.5f) * kCell, std::clamp(of > 0 ? tall / static_cast<float>(of) : level, level - 0.03f, level + 0.1f) + lift + standsOn(fx, fy) };  // never far from the level it is drawn for, and never from no cell at all (0 / 0: a corner nowhere, and a band of puddle from the edge of the world down out of sight)
			const float tiltX = (standsOn(fx + 1, fy) - standsOn(fx - 1, fy)) / kCell, tiltY = (standsOn(fx, fy + 1) - standsOn(fx, fy - 1)) / kCell;
			s.normal = Vec3{ -3.0f * tiltX, -3.0f * tiltY, 1.0f } * (1.0f / std::sqrt(9.0f * (tiltX * tiltX + tiltY * tiltY) + 1.0f));
			s.deep = 0.001f * std::clamp(2.0f * between(fx, fy, [&](int x, int y) { return inside(x, y) ? showsOn(x, y, level) : 0.0f; }), 0.0f, 1.0f);
			const float lain = wetOf ? old / static_cast<float>(wetOf) : age[beside];
			s.dry = DryLook(f, dryAfter > 0 ? lain * (std::max)(1.0f, f.stay) / dryAfter : lain);
			s.hue = hue[beside];
			lowest = (std::min)(lowest, s.at.z);
			highest = (std::max)(highest, s.at.z);
			const auto n = static_cast<std::uint32_t>(spots.size());
			spots.push_back(s);
			made.emplace(key, n);
			return n;
		};
		// What kind each square of the mesh is, before any is made: 3 where levels meet, 2 in the middle of a
		// puddle, where all four cells are fully covered, 1 the rest. In the middle a square is four
		// triangles round its centre and not eight between nine corners: a puddle of litres ran out of
		// corners at half-cell fineness everywhere, and squares of it were left out.
		int kinds[4] = { 0, 0, 0, 0 };
		// The squares nearest to him first: when there are more than the mesh can draw, the ones left out
		// are the furthest, and not a straight cut through the middle of the puddle.
		if (near_.size() > 1000) {  // (only when nearly full, the newest puddles were the ones left out: 0.9.8)
			const int mx = Number(from.x) - firstX, my = Number(from.y) - firstY;
			std::sort(near_.begin(), near_.end(), [&](std::uint32_t a, std::uint32_t b) {
				const int ax = static_cast<int>(a % wide) - mx, ay = static_cast<int>(a / wide) - my, bx = static_cast<int>(b % wide) - mx, by = static_cast<int>(b / wide) - my;
				return ax * ax + ay * ay < bx * bx + by * by;
			});
		}
		for (const auto w : near_) {
			const int qx = static_cast<int>(w % wide), qy = static_cast<int>(w / wide);
			if (qx >= wide - 2 || qy >= wide - 2) {
				continue;
			}
			bool levels = false;
			for (int y = (std::max)(0, qy - 2); y <= (std::min)(wide - 1, qy + 4) && !levels; ++y) {
				for (int x = (std::max)(0, qx - 2); x <= (std::min)(wide - 1, qx + 4); ++x) {
					levels = levels || number[Cell(x, y)] == 0xFFFFFFFD;
				}
			}
			bool full = true;
			for (const auto i : { Cell(qx, qy), Cell(qx + 1, qy), Cell(qx + 1, qy + 1), Cell(qx, qy + 1) }) {
				full = full && number[i] != 0xFFFFFFFF && smooth[i] >= 0.999f;
			}
			kind[w] = levels ? 3 : full ? 2 : 1;
			++kinds[kind[w]];
		}
		// And when even that is more corners than one piece of the mesh can hold (litres, over many square
		// metres): every square as two triangles between the middles of its cells. Coarser at the rim,
		// and all of it drawn.
		const bool plain = 4 * kinds[1] + 2 * kinds[2] + 6 * kinds[3] > static_cast<int>(most * 9 / 10);
		// A square between four cells is drawn when one of them is wet and they are one surface.
		std::size_t nth = 0, cutAt = near_.size();
		for (const auto w : near_) {
			if (cutAt == near_.size() && spots.size() + 16 >= most) {
				cutAt = nth;  // from here on (the furthest from him) nothing more can be drawn
			}
			++nth;
			const int qx = static_cast<int>(w % wide), qy = static_cast<int>(w / wide);
			if (qx >= wide - 2 || qy >= wide - 2) {
				continue;
			}
			const std::size_t q[4] = { Cell(qx, qy), Cell(qx + 1, qy), Cell(qx + 1, qy + 1), Cell(qx, qy + 1) };
			const bool        levels = kind[w] == 3;
			if (levels) {
				// One square for each level that has liquid here or right beside.
				float       level[4];
				std::size_t from[4];
				Reach       all[4];
				int         count = 0;
				const auto  add = [&](std::size_t i) {
					if (i >= deep.size() || deep[i] <= 0 || thin[i] || count >= 4) {
						return;
					}
					for (int k = 0; k < count; ++k) {
						if (all[k].Has(static_cast<int>(i % wide), static_cast<int>(i / wide))) {
							return;  // one surface with a level already listed
						}
					}
					level[count] = Height(i);
					all[count] = reached(qx, qy, i);
					from[count++] = i;
				};
				for (const auto i : q) {
					add(i);
				}
				for (const auto i : q) {
					for (const auto j : { i - 1, i + 1, i - wide, i + wide, i - 1 - wide, i + 1 - wide, i - 1 + wide, i + 1 + wide }) {
						add(j);
					}
				}
				for (int k = 0; k < count; ++k) {
					one_ = all[k];
					bool  any = false;
					float most = 0;
					for (const auto i : q) {
						const int x = static_cast<int>(i % wide), y = static_cast<int>(i / wide);
						if (onLevel(x, y, level[k], kFar)) {
							any = true;
							most = (std::max)(most, showsOn(x, y, level[k]));
						}
					}
					if (!any || most <= 0.01f || corners.size() + 24 > 65000 * 3) {
						continue;  // all four are past the end of this level: the square before reaches the end
					}
					std::uint32_t c[9];
					bool          fits = true;
					for (int n = 0; n < 9; ++n) {
						c[n] = cornerOn(2 * qx + n % 3, 2 * qy + n / 3, level[k], from[k]);
						fits = fits && c[n] != 0xFFFFFFFF;
					}
					if (!fits) {
						continue;
					}
					for (const int n : { 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4, 3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7 }) {
						corners.push_back(static_cast<std::uint16_t>(c[n]));
						mark = (mark ^ c[n]) * 1099511628211ull;
					}
				}
				continue;
			}
			std::size_t       beside = deep.size();
			float             most = 0;
			for (const auto i : q) {
				beside = beside == deep.size() && deep[i] > 0 ? i : beside;
				most = (std::max)(most, number[i] == 0xFFFFFFFF ? 0.0f : smooth[i]);
			}
			if (most <= 0.01f || corners.size() + 24 > 65000 * 3) {
				continue;
			}
			if (beside == deep.size()) {  // none of the four is wet itself: the nearest that is
				for (const auto i : q) {
					for (const auto j : { i - 1, i + 1, i - wide, i + wide, i - 1 - wide, i + 1 - wide, i - 1 + wide, i + 1 + wide }) {
						beside = beside == deep.size() && deep[j] > 0 ? j : beside;
					}
				}
				if (beside == deep.size()) {
					continue;
				}
			}
			float low = 1e9f, tall = -1e9f;
			bool  listed = true;
			for (const auto i : q) {
				low = (std::min)(low, height(i, beside));
				tall = (std::max)(tall, height(i, beside));
				listed = listed && number[i] != 0xFFFFFFFF;
			}
			if (!listed || tall - low > kFar) {
				cut += listed ? 1 : 0;
				continue;
			}
			std::uint32_t c[9];
			bool          fits = true;
			// In the middle of a puddle: its four corners, its centre, and the middle of a side only where
			// the square beyond that side has one (so the two meet with no slit between them).
			const bool middle = kind[w] == 2 || plain;
			const bool has[9] = { true, !plain && (!middle || kind[w - wide] != 2), true, !plain && (!middle || kind[w - 1] != 2), !plain, !plain && (!middle || kind[w + 1] != 2), true,
				!plain && (!middle || kind[w + wide] != 2), true };
			for (int k = 0; k < 9; ++k) {
				c[k] = has[k] ? corner(2 * qx + k % 3, 2 * qy + k / 3, beside) : 0;
				fits = fits && c[k] != 0xFFFFFFFF;
			}
			if (!fits) {
				++cut;  // no room left in the mesh
				continue;
			}
			if (plain) {
				for (const int k : { 0, 2, 8, 0, 8, 6 }) {
					corners.push_back(static_cast<std::uint16_t>(c[k]));
					mark = (mark ^ c[k]) * 1099511628211ull;
				}
				continue;
			}
			if (middle) {
				static constexpr int round[8] = { 0, 1, 2, 5, 8, 7, 6, 3 };  // the rim of the square, the way the triangles turn
				int                  first = -1, before = -1;
				const auto           three = [&](int a_k, int b_k) {
					for (const int k : { 4, a_k, b_k }) {
						corners.push_back(static_cast<std::uint16_t>(c[k]));
						mark = (mark ^ c[k]) * 1099511628211ull;
					}
				};
				for (const int k : round) {
					if (!has[k]) {
						continue;
					}
					if (before >= 0) {
						three(before, k);
					} else {
						first = k;
					}
					before = k;
				}
				three(before, first);
				continue;
			}
			for (const int k : { 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4, 3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7 }) {
				corners.push_back(static_cast<std::uint16_t>(c[k]));
				mark = (mark ^ c[k]) * 1099511628211ull;
			}
		}
		undrawn.clear();
		for (std::size_t n = cutAt; n < near_.size(); ++n) {
			if (deep[near_[n]] > 0) {
				undrawn.push_back(near_[n]);
			}
		}
		mark ^= corners.size();
	}

	// Puts back what the last Prepare wrote into the big lists, cell by cell.
	void Ground::ClearDrawn()
	{
		for (const auto i : near_) {
			if (i < cover.size()) {
				kind[i] = 0;
				cover[i] = smooth[i] = 0;
				number[i] = 0xFFFFFFFF;
			}
		}
		near_.clear();
		for (const auto i : fineUsed) {
			if (i < fine.size()) {
				fine[i] = 0xFFFFFFFF;
			}
		}
		fineUsed.clear();
	}

	void Ground::Show()
	{
		if (fresh && !frozen) {
			spots.swap(shown.spots);
			corners.swap(shown.corners);
			shown.mark = mark;
			fresh = false;
		}
	}
}
