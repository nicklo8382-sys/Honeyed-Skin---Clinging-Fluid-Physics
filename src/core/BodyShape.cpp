#include "core/BodyShape.h"

#include <algorithm>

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

		// The skin's average distance from the axis in every cell, the outermost part of it.
		float outermost[BoneShape::kRows][BoneShape::kTurns]{};
		for (const auto& p : pts) {
			const Vec3  d = p - s.centre;
			const float z = Dot(d, s.axis), a = Dot(d, s.side), b = Dot(d, s.other);
			const int   i = std::clamp(static_cast<int>((z - s.from) / (s.to - s.from) * BoneShape::kRows), 0, BoneShape::kRows - 1);
			const int   k = static_cast<int>((Angle(b, a) + kPi) / (2 * kPi) * BoneShape::kTurns) % BoneShape::kTurns;
			outermost[i][k] = (std::max)(outermost[i][k], std::sqrt(a * a + b * b));
		}
		float sum[BoneShape::kRows][BoneShape::kTurns]{};
		int   count[BoneShape::kRows][BoneShape::kTurns]{};
		for (const auto& p : pts) {
			const Vec3  d = p - s.centre;
			const float z = Dot(d, s.axis), a = Dot(d, s.side), b = Dot(d, s.other), r = std::sqrt(a * a + b * b);
			const int   i = std::clamp(static_cast<int>((z - s.from) / (s.to - s.from) * BoneShape::kRows), 0, BoneShape::kRows - 1);
			const int   k = static_cast<int>((Angle(b, a) + kPi) / (2 * kPi) * BoneShape::kTurns) % BoneShape::kTurns;
			if (r > 0.75f * outermost[i][k]) {  // leaves out linings and anything else underneath
				sum[i][k] += r;
				++count[i][k];
			}
		}
		// Empty cells take the average of their neighbours, over and over until all are filled.
		bool empty = true;
		for (int round = 0; round < 64 && empty; ++round) {
			empty = false;
			float add[BoneShape::kRows][BoneShape::kTurns]{};
			for (int i = 0; i < BoneShape::kRows; ++i) {
				for (int k = 0; k < BoneShape::kTurns; ++k) {
					if (count[i][k]) {
						continue;
					}
					float t = 0;
					int   n = 0;
					const auto look = [&](int a, int b) {
						if (a >= 0 && a < BoneShape::kRows && count[a][(b + BoneShape::kTurns) % BoneShape::kTurns]) {
							const int w = (b + BoneShape::kTurns) % BoneShape::kTurns;
							t += sum[a][w] / count[a][w];
							++n;
						}
					};
					look(i - 1, k);
					look(i + 1, k);
					look(i, k - 1);
					look(i, k + 1);
					if (n) {
						add[i][k] = t / n;
					}
					empty = true;
				}
			}
			for (int i = 0; i < BoneShape::kRows; ++i) {
				for (int k = 0; k < BoneShape::kTurns; ++k) {
					if (!count[i][k] && add[i][k] > 0) {
						sum[i][k] = add[i][k];
						count[i][k] = 1;
					}
				}
			}
		}
		s.reach = 0;
		const float half = (std::max)(std::abs(s.from), std::abs(s.to));
		for (int i = 0; i < BoneShape::kRows; ++i) {
			for (int k = 0; k < BoneShape::kTurns; ++k) {
				s.radius[i][k] = count[i][k] ? (std::max)(0.001f, sum[i][k] / count[i][k]) : 0.001f;
				s.reach = (std::max)(s.reach, std::sqrt(half * half + s.radius[i][k] * s.radius[i][k]));
			}
		}
		return true;
	}

	float BoneShape::Distance(const Vec3& local, Vec3* normal) const
	{
		const Vec3  d = local - centre;
		const float z = Dot(d, axis), a = Dot(d, side), b = Dot(d, other);
		const float r = std::sqrt(a * a + b * b);
		const float step = (to - from) / kRows;

		const float x = std::clamp((z - from) / step - 0.5f, 0.0f, static_cast<float>(kRows - 1));
		const int   i = (std::min)(static_cast<int>(x), kRows - 2);
		const float f = x - static_cast<float>(i);
		const float y = (Angle(b, a) + kPi) / (2 * kPi) * kTurns - 0.5f + kTurns;
		const int   k = static_cast<int>(y);
		const float g = y - static_cast<float>(k);
		const int   k0 = k % kTurns, k1 = (k + 1) % kTurns;
		const float r00 = radius[i][k0], r01 = radius[i][k1], r10 = radius[i + 1][k0], r11 = radius[i + 1][k1];
		const float low = r00 + (r01 - r00) * g, high = r10 + (r11 - r10) * g;
		const float skin = low + (high - low) * f;

		// How the radius changes along and around: tilts the surface, so distances come out right.
		const bool  ends = z < from || z > to;
		const float along = ends ? 0 : std::clamp((high - low) / step, -1.5f, 1.5f);
		const float turn = ((r01 - r00) * (1 - f) + (r11 - r10) * f) * kTurns / (2 * kPi);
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
		row = std::clamp(static_cast<int>((Dot(d, axis) - from) / (to - from) * kRows), 0, kRows - 1);
		turn = static_cast<int>((Angle(Dot(d, other), Dot(d, side)) + kPi) / (2 * kPi) * kTurns) % kTurns;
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
				float sum[BoneShape::kRows][BoneShape::kTurns]{};
				int   count[BoneShape::kRows][BoneShape::kTurns]{};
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
					sum[row][turn] += depth;
					++count[row][turn];
				}
				for (int i = 0; i < BoneShape::kRows; ++i) {
					for (int k = 0; k < BoneShape::kTurns; ++k) {
						if (count[i][k]) {
							s.radius[i][k] = (std::max)(0.001f, s.radius[i][k] - 1.2f * sum[i][k] / count[i][k]);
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
