#include "core/BodyShape.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace hs
{
	namespace
	{
		constexpr float kPi = 3.14159265f;

		Vec3 Unit(const Vec3& a)
		{
			const float l = Length(a);
			return l > 1e-9f ? a * (1 / l) : Vec3{ 0, 0, 1 };
		}

		// Fast enough for thousands of calls a frame; off by less than half a degree.
		float Angle(float y, float x)
		{
			const float ax = std::abs(x), ay = std::abs(y);
			const float a = (std::min)(ax, ay) / ((std::max)(ax, ay) + 1e-12f);
			float       r = a * (kPi / 4 + 0.273f * (1 - a));
			r = ay > ax ? kPi / 2 - r : r;
			r = x < 0 ? kPi - r : r;
			return y < 0 ? -r : r;
		}
	}

	Region RegionOf(const std::string& a_bone)
	{
		std::string n;
		for (const char c : a_bone) {
			n += static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
		}
		const auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
		if (has("genital") || has("penis") || has("schlong")) {
			return Region::kShaft;
		}
		if (has("finger") || has("thumb") || has("toe")) {
			return has("toe") ? Region::kFoot : Region::kFinger;
		}
		if (has("forearm") || has("upperarm") || has("clavicle")) {
			return Region::kArm;
		}
		if (has("hand")) {
			return Region::kHand;
		}
		if (has("foot")) {
			return Region::kFoot;
		}
		if (has("thigh") || has("calf")) {
			return Region::kLeg;
		}
		if (has("head") || has("neck") || has("jaw") || has("lip") || has("tongue") || has("snout")) {
			return Region::kHead;
		}
		return Region::kTorso;
	}

	bool FitBone(BoneShape& s, const std::vector<Vec3>& pts)
	{
		if (pts.size() < 12) {
			return false;
		}
		Vec3 mean;
		for (const auto& p : pts) {
			mean += p;
		}
		mean = mean * (1.0f / pts.size());
		// The longest direction becomes the axis.
		float c[3][3]{};
		for (const auto& p : pts) {
			const Vec3  d = p - mean;
			const float v[3] = { d.x, d.y, d.z };
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) {
					c[i][j] += v[i] * v[j];
				}
			}
		}
		Vec3 axis{ 0.41f, 0.53f, 0.74f };
		for (int i = 0; i < 60; ++i) {
			axis = Unit({ c[0][0] * axis.x + c[0][1] * axis.y + c[0][2] * axis.z, c[1][0] * axis.x + c[1][1] * axis.y + c[1][2] * axis.z, c[2][0] * axis.x + c[2][1] * axis.y + c[2][2] * axis.z });
		}
		s.axis = axis;
		s.side = Unit(std::abs(axis.x) < 0.7f ? Cross(axis, { 1, 0, 0 }) : Cross(axis, { 0, 1, 0 }));
		s.other = Cross(axis, s.side);

		s.from = 1e9f;
		s.to = -1e9f;
		float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
		for (const auto& p : pts) {
			const Vec3  d = p - mean;
			const float z = Dot(d, s.axis), a = Dot(d, s.side), b = Dot(d, s.other);
			s.from = (std::min)(s.from, z);
			s.to = (std::max)(s.to, z);
			a0 = (std::min)(a0, a);
			a1 = (std::max)(a1, a);
			b0 = (std::min)(b0, b);
			b1 = (std::max)(b1, b);
		}
		// The middle of the box, not the mean, which leans towards finely modelled parts.
		s.centre = mean + s.side * (0.5f * (a0 + a1)) + s.other * (0.5f * (b0 + b1));
		if (s.to - s.from < 1e-4f) {
			return false;
		}

		// Cells of about a centimetre, but never more of them than there are points to fill them.
		constexpr float cell = 0.011f;
		const float     wide = 0.5f * (std::max)(a1 - a0, b1 - b0);
		float           rows = std::clamp((s.to - s.from) / cell, 6.0f, 32.0f);
		float           turns = std::clamp(2 * kPi * wide / cell, 10.0f, 48.0f);
		if (const float few = static_cast<float>(pts.size()) / (1.5f * rows * turns); few < 1) {
			rows *= std::sqrt(few);
			turns *= std::sqrt(few);
		}
		s.rows = (std::max)(4, static_cast<int>(rows));
		s.turns = (std::max)(8, static_cast<int>(turns));
		const auto cells = static_cast<std::size_t>(s.rows * s.turns);
		const auto at = [&](int i, int k) { return static_cast<std::size_t>(i * s.turns + k); };

		// The skin's average distance from the axis in every cell, the outermost part of it.
		std::vector<float> outermost(cells, 0.0f);
		for (const auto& p : pts) {
			const Vec3  d = p - s.centre;
			const float z = Dot(d, s.axis), a = Dot(d, s.side), b = Dot(d, s.other);
			const int   i = std::clamp(static_cast<int>((z - s.from) / (s.to - s.from) * s.rows), 0, s.rows - 1);
			const int   k = static_cast<int>((Angle(b, a) + kPi) / (2 * kPi) * s.turns) % s.turns;
			outermost[at(i, k)] = (std::max)(outermost[at(i, k)], std::sqrt(a * a + b * b));
		}
		std::vector<float> sum(cells, 0.0f);
		std::vector<int>   count(cells, 0);
		for (const auto& p : pts) {
			const Vec3  d = p - s.centre;
			const float z = Dot(d, s.axis), a = Dot(d, s.side), b = Dot(d, s.other), r = std::sqrt(a * a + b * b);
			const int   i = std::clamp(static_cast<int>((z - s.from) / (s.to - s.from) * s.rows), 0, s.rows - 1);
			const int   k = static_cast<int>((Angle(b, a) + kPi) / (2 * kPi) * s.turns) % s.turns;
			if (r > 0.75f * outermost[at(i, k)]) {  // leaves out linings and anything else underneath
				sum[at(i, k)] += r;
				++count[at(i, k)];
			}
		}
		// Empty cells take the average of their neighbours, over and over until all are filled.
		bool empty = true;
		for (int round = 0; round < 64 && empty; ++round) {
			empty = false;
			std::vector<float> add(cells, 0.0f);
			for (int i = 0; i < s.rows; ++i) {
				for (int k = 0; k < s.turns; ++k) {
					if (count[at(i, k)]) {
						continue;
					}
					float t = 0;
					int   n = 0;
					const auto look = [&](int a, int b) {
						if (a >= 0 && a < s.rows && count[at(a, (b + s.turns) % s.turns)]) {
							const int w = (b + s.turns) % s.turns;
							t += sum[at(a, w)] / count[at(a, w)];
							++n;
						}
					};
					look(i - 1, k);
					look(i + 1, k);
					look(i, k - 1);
					look(i, k + 1);
					if (n) {
						add[at(i, k)] = t / n;
					}
					empty = true;
				}
			}
			for (int i = 0; i < s.rows; ++i) {
				for (int k = 0; k < s.turns; ++k) {
					if (!count[at(i, k)] && add[at(i, k)] > 0) {
						sum[at(i, k)] = add[at(i, k)];
						count[at(i, k)] = 1;
					}
				}
			}
		}
		s.reach = 0;
		s.radius.resize(cells);
		const float half = (std::max)(std::abs(s.from), std::abs(s.to));
		for (int i = 0; i < s.rows; ++i) {
			for (int k = 0; k < s.turns; ++k) {
				s.radius[at(i, k)] = count[at(i, k)] ? (std::max)(0.001f, sum[at(i, k)] / count[at(i, k)]) : 0.001f;
				s.reach = (std::max)(s.reach, std::sqrt(half * half + s.radius[at(i, k)] * s.radius[at(i, k)]));
			}
		}
		return true;
	}

	float BoneShape::Distance(const Vec3& local, Vec3* normal) const
	{
		const Vec3  d = local - centre;
		const float z = Dot(d, axis), a = Dot(d, side), b = Dot(d, other);
		const float r = std::sqrt(a * a + b * b);
		if (!(std::abs(z) + r < 1e6f)) {  // not a usable number: it touches nothing
			if (normal) {
				*normal = axis;
			}
			return 1e9f;
		}
		const float step = (to - from) / rows;

		const float x = std::clamp((z - from) / step - 0.5f, 0.0f, static_cast<float>(rows - 1));
		const int   i = (std::min)(static_cast<int>(x), rows - 2);
		const float f = x - static_cast<float>(i);
		const float y = (Angle(b, a) + kPi) / (2 * kPi) * turns - 0.5f + turns;
		const int   k = static_cast<int>(y);
		const float g = y - static_cast<float>(k);
		const int   k0 = k % turns, k1 = (k + 1) % turns;
		const float* row = radius.data() + static_cast<std::size_t>(i * turns);
		const float  r00 = row[k0], r01 = row[k1], r10 = row[turns + k0], r11 = row[turns + k1];
		const float low = r00 + (r01 - r00) * g, high = r10 + (r11 - r10) * g;
		const float skin = low + (high - low) * f;

		// How the radius changes along and around: tilts the surface, so distances come out right.
		const bool  ends = z < from || z > to;
		const float along = ends ? 0 : std::clamp((high - low) / step, -1.5f, 1.5f);
		const float turn = ((r01 - r00) * (1 - f) + (r11 - r10) * f) * turns / (2 * kPi);
		const float around = std::clamp(turn / (std::max)(skin, 0.002f), -1.5f, 1.5f);
		const float tilt = 1 / std::sqrt(1 + along * along + around * around);

		const Vec3 out = r > 1e-6f ? (side * a + other * b) * (1 / r) : side;
		float      dist = (r - skin) * tilt;
		Vec3       n = (out - axis * along - Cross(axis, out) * around) * tilt;
		if (ends) {
			const float past = z < from ? from - z : z - to;
			const Vec3  cap = axis * (z < from ? -1.0f : 1.0f);
			if (dist <= 0) {
				dist = past;
				n = cap;
			} else {
				const float whole = std::sqrt(past * past + dist * dist);
				n = Unit(cap * past + n * dist);
				dist = whole;
			}
		} else if (dist < 0) {
			// Inside, the way out may be through an end rather than the side.
			const float end = (std::max)(from - z, z - to);
			if (end > dist) {
				dist = end;
				n = axis * (from - z > z - to ? -1.0f : 1.0f);
			}
		}
		if (normal) {
			*normal = n;
		}
		return dist;
	}

	void BoneShape::Cell(const Vec3& local, int& row, int& turn) const
	{
		const Vec3 d = local - centre;
		row = std::clamp(static_cast<int>((Dot(d, axis) - from) / (to - from) * rows), 0, rows - 1);
		turn = static_cast<int>((Angle(Dot(d, other), Dot(d, side)) + kPi) / (2 * kPi) * turns) % turns;
	}

	std::vector<BoneShape> FitBody(const std::vector<BoneSkin>& skin)
	{
		BoneSet             body;
		std::vector<int> from;  // which entry of skin each shape came from
		for (std::size_t i = 0; i < skin.size(); ++i) {
			BoneShape s;
			if (FitBone(s, skin[i].points)) {
				s.name = skin[i].name;
				s.region = RegionOf(s.name);
				s.pose = skin[i].rest;
				body.bones.push_back(std::move(s));
				from.push_back(static_cast<int>(i));
			}
		}
		body.Settle();

		// Every outer skin point must lie on or outside every shape. Where one is buried, the shape
		// over it is too fat there, usually where it has no skin of its own.
		std::vector<Vec3> outer;
		for (std::size_t b = 0; b < body.bones.size(); ++b) {
			const auto&       s = body.bones[b];
			const auto&       pts = skin[static_cast<std::size_t>(from[b])].points;
			const std::size_t stride = (std::max<std::size_t>)(1, pts.size() / 500);
			for (std::size_t i = 0; i < pts.size(); i += stride) {
				if (s.Distance(pts[i]) > -0.004f) {  // deeper ones are linings, not skin
					outer.push_back(s.pose.Out(pts[i]));
				}
			}
		}
		for (int round = 0; round < 6; ++round) {
			for (std::size_t b = 0; b < body.bones.size(); ++b) {
				auto& s = body.bones[b];
				std::vector<float> sum(s.radius.size(), 0.0f);
				std::vector<int>   count(s.radius.size(), 0);
				for (const auto& p : outer) {
					const Vec3  d = p - body.centres[b];
					const float reach = s.reach * s.pose.scale;
					if (Dot(d, d) > reach * reach) {
						continue;
					}
					const Vec3  local = s.pose.In(p);
					const float depth = -s.Distance(local);
					if (depth <= 0.0005f) {
						continue;
					}
					int row, turn;
					s.Cell(local, row, turn);
					const auto at = static_cast<std::size_t>(row * s.turns + turn);
					sum[at] += depth;
					++count[at];
				}
				for (std::size_t i = 0; i < count.size(); ++i) {
					if (count[i]) {
						s.radius[i] = (std::max)(0.001f, s.radius[i] - 1.2f * sum[i] / static_cast<float>(count[i]));
					}
				}
			}
		}
		// The other way round: no shape may stand out over the skin where it has none of its own.
		// There its surface is only a guess, and liquid would catch on something nobody can see.
		struct Skin
		{
			Vec3 at, out;
		};
		constexpr float                              box = 0.03f;
		std::unordered_map<std::int64_t, std::vector<Skin>> grid;
		const auto key = [](int x, int y, int z) { return ((static_cast<std::int64_t>(x) & 0xFFFFF) << 40) | ((static_cast<std::int64_t>(y) & 0xFFFFF) << 20) | (static_cast<std::int64_t>(z) & 0xFFFFF); };
		const auto cellOf = [](float v) { return static_cast<int>(std::floor(v / box)); };
		for (std::size_t b = 0; b < body.bones.size(); ++b) {
			const auto&       s = body.bones[b];
			const auto&       pts = skin[static_cast<std::size_t>(from[b])].points;
			const std::size_t stride = (std::max<std::size_t>)(1, pts.size() / 800);
			for (std::size_t i = 0; i < pts.size(); i += stride) {
				Vec3 n;
				if (std::abs(s.Distance(pts[i], &n)) < 0.006f) {
					const Vec3 w = s.pose.Out(pts[i]);
					grid[key(cellOf(w.x), cellOf(w.y), cellOf(w.z))].push_back({ w, s.pose.turn * n });
				}
			}
		}
		for (int round = 0; round < 5; ++round) {
			for (auto& s : body.bones) {
				for (int i = 0; i < s.rows; ++i) {
					for (int k = 0; k < s.turns; ++k) {
						float&      r = s.radius[static_cast<std::size_t>(i * s.turns + k)];
						const float z = s.from + (static_cast<float>(i) + 0.5f) * (s.to - s.from) / static_cast<float>(s.rows);
						const float a = (static_cast<float>(k) + 0.5f) / static_cast<float>(s.turns) * 2 * kPi - kPi;
						const Vec3  ray = s.side * std::cos(a) + s.other * std::sin(a);
						const Vec3  w = s.pose.Out(s.centre + s.axis * z + ray * r);
						const Vec3  outward = s.pose.turn * ray;
						// The four nearest skin points, and how far out over each of them this is.
						constexpr int most = 4;
						float         d[most] = { 1, 1, 1, 1 }, over[most] = {};
						const Skin*   near_[most] = {};
						for (int wide_ = 1; wide_ <= 2 && !near_[most - 1]; ++wide_) {
						for (int x = -wide_; x <= wide_; ++x) {
							for (int y = -wide_; y <= wide_; ++y) {
								for (int q = -wide_; q <= wide_; ++q) {
									if (wide_ == 2 && (std::max)({ std::abs(x), std::abs(y), std::abs(q) }) < 2) {
										continue;
									}
									const auto it = grid.find(key(cellOf(w.x) + x, cellOf(w.y) + y, cellOf(w.z) + q));
									if (it == grid.end()) {
										continue;
									}
									for (const auto& p : it->second) {
										float dist = Length(w - p.at);
										if (dist >= d[most - 1]) {
											continue;
										}
										int put = most - 1;
										for (; put > 0 && d[put - 1] > dist; --put) {
											d[put] = d[put - 1];
											near_[put] = near_[put - 1];
										}
										d[put] = dist;
										near_[put] = &p;
									}
								}
							}
						}
						}
						if (!near_[most - 1]) {
							continue;
						}
						for (int m = 0; m < most; ++m) {
							over[m] = Dot(w - near_[m]->at, near_[m]->out);
						}
						std::sort(over, over + most);
						const float least = over[1];  // one of the four may face another way
						if (least > 0.002f) {
							const float facing = (std::max)(0.4f, Dot(outward, near_[0]->out));
							r = (std::max)(0.001f, r - (std::min)(0.015f, least / facing));
						}
					}
				}
			}
		}
		return body.bones;
	}

	void BoneSet::Settle()
	{
		centres.resize(bones.size());
		for (std::size_t i = 0; i < bones.size(); ++i) {
			centres[i] = bones[i].pose.Out(bones[i].centre);
		}
	}

	SkinHit BoneSet::Nearest(const Vec3& p, float within) const
	{
		SkinHit t;
		t.distance = within;
		for (std::size_t i = 0; i < bones.size(); ++i) {
			const BoneShape& b = bones[i];
			const Vec3       d = p - centres[i];
			const float      far2 = b.reach * b.pose.scale + (std::max)(0.0f, t.distance);
			if (Dot(d, d) > far2 * far2) {
				continue;
			}
			Vec3        n;
			const float dist = b.Distance(b.pose.In(p), &n) * b.pose.scale;
			if (dist < t.distance) {
				t.distance = dist;
				t.bone = static_cast<int>(i);
				t.normal = n;
			}
		}
		if (t.bone >= 0) {
			const BoneShape& b = bones[static_cast<std::size_t>(t.bone)];
			t.normal = b.pose.turn * t.normal;
		}
		return t;
	}
}
