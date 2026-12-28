#include "core/Ground.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr int   kStep = 16;        // cells the square moves at a time
		constexpr float kRim = 0.0001f;    // m: thinner than this a cell is dry
		constexpr float kLift = 0.004f;    // m above what it lies on, so that it does not flicker in it
		constexpr float kFar = 0.05f;      // m: cells further apart in height than this are not one surface
		constexpr std::size_t kMost = 30000;  // corners one piece of the mesh can draw

		std::size_t Cell(int x, int y) { return static_cast<std::size_t>(y) * Ground::kWide + static_cast<std::size_t>(x); }
	}

	void Ground::Square(float x, float y, int& firstX, int& firstY)
	{
		const auto snap = [](float v) {
			const int middle = Number(v);
			return (middle >= 0 ? middle / kStep : -((-middle + kStep - 1) / kStep)) * kStep - kWide / 2;
		};
		firstX = snap(x);
		firstY = snap(y);
	}

	void Ground::Size()
	{
		const std::size_t n = static_cast<std::size_t>(kWide) * kWide;
		if (deep.size() != n) {
			high.assign(n, kUnknown);
			deep.assign(n, 0.0f);
			age.assign(n, 0.0f);
			wet.clear();
			known = 0;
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
		const int dx = x - firstX, dy = y - firstY;
		firstX = x;
		firstY = y;
		std::vector<float> h(high.size(), kUnknown), d(deep.size(), 0.0f), a(age.size(), 0.0f);
		wet.clear();
		known = 0;
		for (int cy = 0; cy < kWide; ++cy) {
			for (int cx = 0; cx < kWide; ++cx) {
				const int ox = cx + dx, oy = cy + dy;  // where it was
				if (ox < 0 || oy < 0 || ox >= kWide || oy >= kWide) {
					continue;
				}
				const auto to = Cell(cx, cy), from = Cell(ox, oy);
				h[to] = high[from];
				d[to] = deep[from];
				a[to] = age[from];
				known += h[to] > 0.5f * kUnknown;
				if (d[to] > 0) {
					wet.push_back(static_cast<std::uint32_t>(to));
				}
			}
		}
		high.swap(h);
		deep.swap(d);
		age.swap(a);
	}

	void Ground::Take(int a_firstX, int a_firstY, const std::vector<float>& a_high)
	{
		Size();
		if (a_high.size() != high.size()) {
			return;
		}
		known = 0;
		for (int cy = 0; cy < kWide; ++cy) {
			for (int cx = 0; cx < kWide; ++cx) {
				const int ox = cx + firstX - a_firstX, oy = cy + firstY - a_firstY;
				const auto to = Cell(cx, cy);
				if (ox >= 0 && oy >= 0 && ox < kWide && oy < kWide && a_high[Cell(ox, oy)] > 0.5f * kUnknown) {
					high[to] = a_high[Cell(ox, oy)];
				}
				known += high[to] > 0.5f * kUnknown;
			}
		}
	}

	float Ground::At(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= kWide || cy >= kWide) {
			return flat;
		}
		return Height(Cell(cx, cy));
	}

	bool Ground::Knows(float x, float y) const
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		return deep.empty() || cx < 0 || cy < 0 || cx >= kWide || cy >= kWide || high[Cell(cx, cy)] > 0.5f * kUnknown;
	}

	void Ground::Set(float x, float y, float height)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || cx < 0 || cy < 0 || cx >= kWide || cy >= kWide) {
			return;
		}
		known += high[Cell(cx, cy)] <= 0.5f * kUnknown;
		high[Cell(cx, cy)] = height;
	}

	std::size_t Ground::WetPlace(std::size_t nth, float& x, float& y) const
	{
		if (wet.empty()) {
			return 0;
		}
		const auto i = wet[nth % wet.size()];
		x = (static_cast<float>(static_cast<int>(i % kWide) + firstX) + 0.5f) * kCell;
		y = (static_cast<float>(static_cast<int>(i / kWide) + firstY) + 0.5f) * kCell;
		return wet.size();
	}

	void Ground::Land(float x, float y, float volume)
	{
		const int cx = Number(x) - firstX, cy = Number(y) - firstY;
		if (deep.empty() || volume <= 0 || cx < 1 || cy < 1 || cx >= kWide - 1 || cy >= kWide - 1) {
			missed += (std::max)(0.0f, volume);
			return;  // outside the square: it is gone, as all of it was before there was a ground
		}
		landed += volume;
		const auto i = Cell(cx, cy);
		const float more = volume / (kCell * kCell);
		if (deep[i] <= 0) {
			wet.push_back(static_cast<std::uint32_t>(i));
			age[i] = 0;
		} else {
			age[i] *= deep[i] / (deep[i] + more);  // fresh liquid makes it younger
		}
		deep[i] += more;
	}

	void Ground::Update(const Fluid& f, float dt)
	{
		if (wet.empty()) {
			return;
		}
		// A puddle stands as deep as the liquid holds itself up, and what is over runs to where the top of
		// it is lower: beside it, down a slope, off an edge. Thick liquid does so slowly.
		const float holds = std::clamp(0.35f * f.grip / (f.density * 9.81f), 0.0008f, 0.0035f);
		const float quick = std::clamp(dt * 12.0f * 20.0f / (20.0f + f.viscosity), 0.0f, 0.2f);
		moved.assign(deep.size(), 0.0f);
		const std::size_t n = wet.size();
		for (std::size_t k = 0; k < n; ++k) {
			const auto  i = wet[k];
			const int   cx = static_cast<int>(i % kWide), cy = static_cast<int>(i / kWide);
			const float here = Height(i), top = here + deep[i];
			age[i] += dt;
			if (cx < 1 || cy < 1 || cx >= kWide - 1 || cy >= kWide - 1) {
				continue;
			}
			float       left = deep[i] - kRim;
			for (const auto j : { i - 1, i + 1, i - kWide, i + kWide }) {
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
				moved[j] += goes;
			}
		}
		for (std::size_t k = 0; k < n; ++k) {
			const auto i = wet[k];
			for (const auto j : { static_cast<std::size_t>(i), static_cast<std::size_t>(i) - 1, static_cast<std::size_t>(i) + 1, static_cast<std::size_t>(i) - kWide, static_cast<std::size_t>(i) + kWide }) {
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
		if (wet.empty()) {
			return;
		}
		number.assign(deep.size(), 0xFFFFFFFF);
		const auto corner = [&](std::size_t i) -> std::uint32_t {
			if (number[i] == 0xFFFFFFFF) {
				if (spots.size() >= kMost) {
					return 0xFFFFFFFF;
				}
				number[i] = static_cast<std::uint32_t>(spots.size());
				const int cx = static_cast<int>(i % kWide), cy = static_cast<int>(i / kWide);
				Spot      s;
				s.at = { (static_cast<float>(cx + firstX) + 0.5f) * kCell, (static_cast<float>(cy + firstY) + 0.5f) * kCell, Height(i) + kLift + (std::min)(deep[i], 0.004f) };
				s.deep = (std::min)(deep[i], 0.001f);
				s.dry = DryLook(f, age[i]);
				spots.push_back(s);
			}
			return number[i];
		};
		// A square between four cells is drawn when one of them is wet and they are one surface.
		for (const auto w : wet) {
			const int cx = static_cast<int>(w % kWide), cy = static_cast<int>(w / kWide);
			for (int qy = cy - 1; qy <= cy; ++qy) {
				for (int qx = cx - 1; qx <= cx; ++qx) {
					if (qx < 0 || qy < 0 || qx >= kWide - 1 || qy >= kWide - 1) {
						continue;
					}
					const std::size_t q[4] = { Cell(qx, qy), Cell(qx + 1, qy), Cell(qx + 1, qy + 1), Cell(qx, qy + 1) };
					// Each square once: by the first of its cells that is wet.
					std::size_t first = 4;
					float       low = 1e9f, tall = -1e9f;
					for (std::size_t k = 0; k < 4; ++k) {
						first = first == 4 && deep[q[k]] > 0 ? k : first;
						low = (std::min)(low, Height(q[k]));
						tall = (std::max)(tall, Height(q[k]));
					}
					if (q[first] != w || tall - low > kFar || corners.size() + 6 > 65000 * 3) {
						continue;
					}
					std::uint32_t c[4];
					bool          fits = true;
					for (std::size_t k = 0; k < 4; ++k) {
						c[k] = corner(q[k]);
						fits = fits && c[k] != 0xFFFFFFFF;
					}
					if (!fits) {
						continue;
					}
					for (const int k : { 0, 1, 2, 0, 2, 3 }) {
						corners.push_back(static_cast<std::uint16_t>(c[k]));
						mark = (mark ^ c[k]) * 1099511628211ull;
					}
				}
			}
		}
		// The age of a cell beside a puddle is the puddle's, or its rim would look dry.
		for (auto& s : spots) {
			if (s.deep <= 0) {
				s.dry = 0;
			}
		}
		mark ^= corners.size();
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
