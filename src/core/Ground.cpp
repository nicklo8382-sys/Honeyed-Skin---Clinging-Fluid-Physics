#include "core/Ground.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr int   kStep = 64;        // cells the square moves at a time
		constexpr float kRim = 0.0001f;    // m: thinner than this a cell is dry
		constexpr float kLift = 0.003f;    // m above what it lies on, so that it does not flicker in it
		constexpr float kFar = 0.10f;      // m: cells further apart in height than this are not one surface. Less is a
		                                   // slope or rough ground, and the puddle lies over it
		constexpr std::size_t kMost = 30000;  // corners one piece of the mesh can draw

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
			// These are only ever touched where there is liquid, and put back after: the square can be
			// big, and going over all of it every frame is what would cost.
			moved.assign(n, 0.0f);
			cover.assign(n, 0.0f);
			smooth.assign(n, 0.0f);
			number.assign(n, 0xFFFFFFFF);
			fine.assign(4 * n, 0xFFFFFFFF);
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
		firstX = x;
		firstY = y;
		std::vector<float> h(high.size(), kUnknown), d(deep.size(), 0.0f), a(age.size(), 0.0f);
		std::vector<std::uint8_t> w(wall.size(), 0);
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
				d[to] = deep[from];
				a[to] = age[from];
				known += h[to] > 0.5f * kUnknown;
				if (d[to] > 0) {
					wet.push_back(static_cast<std::uint32_t>(to));
				}
			}
		}
		high.swap(h);
		wall.swap(w);
		deep.swap(d);
		age.swap(a);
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

	float Ground::At(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= wide || cy >= wide) {
			return flat;
		}
		return Height(Cell(cx, cy));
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

	bool Ground::Small(std::size_t cell, float below) const
	{
		const int cx = static_cast<int>(cell % wide), cy = static_cast<int>(cell / wide);
		if (cx < 4 || cy < 4 || cx >= wide - 4 || cy >= wide - 4) {
			return false;
		}
		const auto raised = [&](std::size_t c) { return high[c] > 0.5f * kUnknown && high[c] - below > kFar; };
		return (!raised(cell - 3) && !raised(cell + 3)) || (!raised(cell - 3 * wide) && !raised(cell + 3 * wide));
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
			} else {
				age[i] *= deep[i] / (deep[i] + more);  // fresh liquid makes it younger
			}
			deep[i] += more;
		}
	}

	void Ground::Update(const Fluid& f, float dt)
	{
		if (wet.empty()) {
			return;
		}
		// A puddle stands as deep as the liquid holds itself up, and what is over runs to where the top of
		// it is lower: beside it, down a slope, off an edge. Thick liquid does so slowly.
		holds = std::clamp(0.35f * f.grip / (f.density * 9.81f), 0.0008f, 0.006f);
		const float quick = std::clamp(dt * 12.0f * 20.0f / (20.0f + 3.0f * f.viscosity), 0.0f, 0.2f);  // thin: all but at once. Thick: it creeps for half a minute
		const std::size_t n = wet.size();
		for (std::size_t k = 0; k < n; ++k) {
			const auto  i = wet[k];
			const int   cx = static_cast<int>(i % wide), cy = static_cast<int>(i / wide);
			const float here = Height(i), top = here + deep[i];
			age[i] += dt;
			if (cx < 1 || cy < 1 || cx >= wide - 1 || cy >= wide - 1) {
				continue;
			}
			float       left = deep[i] - kRim;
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
				if (Shut(i, j)) {
					continue;  // something stands between
				}
				const float there = Height(j), other = there + deep[j];
				if (other >= top || left <= 0 || (known > 0 && high[j] <= 0.5f * kUnknown)) {  // nor into a cell nobody has looked at yet
					continue;
				}
				// On to dry ground only what it can't hold; into liquid that is lower, until they are level.
				const float room = deep[j] > 0 || there < here - 0.003f ? 0.5f * (top - other) : (std::min)(0.5f * (top - other), deep[i] - holds);
				const float goes = (std::min)(left, quick * room);
				if (goes <= 0) {
					continue;
				}
				left -= goes;
				moved[i] -= goes;
				if (Pit(j)) {
					missed += goes * kCell * kCell;  // over an edge with nothing below
					continue;
				}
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
		// It dries as the layer on skin does: wet for as long as the liquid stays wet, then down to a thin
		// mark in half a minute, and after as long again the mark goes too. Each patch of ground a little
		// sooner or later than the next, so that puddles do not all go at once.
		const float mark = f.drying > 0 ? 0.0003f : 0.0f;
		for (const auto i : wet) {
			const int   cx = static_cast<int>(i % wide) + firstX, cy = static_cast<int>(i / wide) + firstY;
			const auto  patch = static_cast<std::uint32_t>(Number(static_cast<float>(cx) * kCell * 0.08f) * 73856093) ^ static_cast<std::uint32_t>(Number(static_cast<float>(cy) * kCell * 0.08f) * 19349663);
			const float stays = (std::max)(1.0f, dryAfter > 0 ? dryAfter : f.stay) * (0.75f + 0.5f * static_cast<float>((patch * 2654435761u) >> 24) / 255.0f);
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
		std::erase_if(wet, [&](std::uint32_t i) {
			if (deep[i] <= 0) {
				deep[i] = age[i] = 0;
				return true;
			}
			return false;
		});
	}

	void Ground::Clear()
	{
		std::fill(deep.begin(), deep.end(), 0.0f);
		wet.clear();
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
		return static_cast<float>(all * kCell * kCell);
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
			cover[i] = std::clamp(deep[i] / 0.00025f, 0.0f, 1.0f);
		}
		for (const auto w : wet) {
			const int cx = static_cast<int>(w % wide), cy = static_cast<int>(w / wide);
			for (int k = 0; k < 25; ++k) {  // two cells out: the outer ones are where it has faded to nothing
				const int qx = cx + k % 5 - 2, qy = cy + k / 5 - 2;
				if (qx < 1 || qy < 1 || qx >= wide - 1 || qy >= wide - 1 || number[Cell(qx, qy)] != 0xFFFFFFFF) {
					continue;
				}
				number[Cell(qx, qy)] = 0xFFFFFFFE;  // listed
				near_.push_back(static_cast<std::uint32_t>(Cell(qx, qy)));
			}
		}
		for (const auto i : near_) {
			const float sides = cover[i - 1] + cover[i + 1] + cover[i - wide] + cover[i + wide];
			const float diagonals = cover[i - 1 - wide] + cover[i + 1 - wide] + cover[i - 1 + wide] + cover[i + 1 + wide];
			smooth[i] = 0.25f * cover[i] + 0.125f * sides + 0.0625f * diagonals;
		}
		// The height of a cell nobody has looked at is that of the wet cell beside it, not of his feet.
		// The height of a cell under the puddle's mesh is that of the wet cell beside it wherever its own is
		// not known, or is further off than a slope would be: something stands there, or the surface ends.
		// So the puddle is drawn a little way under what it meets, and a little way past a rim, at its own
		// height: never up the side of anything, and with no edge cut along the cells.
		const auto height = [&](std::size_t i, std::size_t beside) {
			const float own = Height(beside);
			return high[i] > 0.5f * kUnknown && std::abs(high[i] - own) <= kFar ? high[i] : own;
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
				if (spots.size() >= kMost) {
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
					tall / static_cast<float>(of) + kLift + stands(fx, fy) };
				// Which way its top faces, for the light on it. Steeper than it is, or millimetres would not show.
				const float tiltX = (stands(fx + 1, fy) - stands(fx - 1, fy)) / kCell, tiltY = (stands(fx, fy + 1) - stands(fx, fy - 1)) / kCell;
				s.normal = Vec3{ -3.0f * tiltX, -3.0f * tiltY, 1.0f } * (1.0f / std::sqrt(9.0f * (tiltX * tiltX + tiltY * tiltY) + 1.0f));
				// The layer's picture shows liquid from a third of the way across: twice the smoothed
				// cover puts the rim where the cover is a quarter.
				s.deep = 0.001f * std::clamp(2.0f * shows(fx, fy), 0.0f, 1.0f);
				// As dry as it looks goes by its own time, when it has one.
				const float lain = wetOf ? old / static_cast<float>(wetOf) : age[beside];
				s.dry = DryLook(f, dryAfter > 0 ? lain * (std::max)(1.0f, f.stay) / dryAfter : lain);
				lowest = (std::min)(lowest, s.at.z);
				highest = (std::max)(highest, s.at.z);
				spots.push_back(s);
			}
			return n;
		};
		// A square between four cells is drawn when one of them is wet and they are one surface.
		for (const auto w : near_) {
			const int qx = static_cast<int>(w % wide), qy = static_cast<int>(w / wide);
			if (qx >= wide - 2 || qy >= wide - 2) {
				continue;
			}
			const std::size_t q[4] = { Cell(qx, qy), Cell(qx + 1, qy), Cell(qx + 1, qy + 1), Cell(qx, qy + 1) };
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
			for (int k = 0; k < 9; ++k) {
				c[k] = corner(2 * qx + k % 3, 2 * qy + k / 3, beside);
				fits = fits && c[k] != 0xFFFFFFFF;
			}
			if (!fits) {
				continue;
			}
			for (const int k : { 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4, 3, 4, 7, 3, 7, 6, 4, 5, 8, 4, 8, 7 }) {
				corners.push_back(static_cast<std::uint16_t>(c[k]));
				mark = (mark ^ c[k]) * 1099511628211ull;
			}
		}
		mark ^= corners.size();
	}

	// Puts back what the last Prepare wrote into the big lists, cell by cell.
	void Ground::ClearDrawn()
	{
		for (const auto i : near_) {
			if (i < cover.size()) {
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
		if (fresh) {
			spots.swap(shown.spots);
			corners.swap(shown.corners);
			shown.mark = mark;
			fresh = false;
		}
	}
}
