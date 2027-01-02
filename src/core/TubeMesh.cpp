#include "core/TubeMesh.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr float         kPi = 3.14159265f;
		constexpr float         kFlat = 0.55f;  // height of liquid resting on skin, against a round strand
		constexpr float         kWide = 1.35f;  // and its width

		std::uint8_t Pack(float a_v)
		{
			return static_cast<std::uint8_t>(std::clamp((a_v * 0.5f + 0.5f) * 255.0f + 0.5f, 0.0f, 255.0f));
		}

		// Exact enough for 0..1, which is all the texture coordinates use.
		std::uint16_t Half(float a_v)
		{
			if (a_v < 6.2e-5f) {
				return 0;
			}
			int         e = 0;
			const float m = std::frexp(a_v, &e);  // m in [0.5, 1)
			const auto  bits = static_cast<int>(std::lround((m * 2.0f - 1.0f) * 1024.0f));
			return static_cast<std::uint16_t>(((e + 14) << 10) + bits);
		}

		struct Table
		{
			std::vector<float>         c, s;
			explicit Table(const TubeKind& k)
			{
				for (std::uint32_t i = 0; i < k.RingVerts(); ++i) {
					const float a = 2.0f * kPi * static_cast<float>(i % k.sides) / static_cast<float>(k.sides);
					c.push_back(std::cos(a));
					s.push_back(std::sin(a));
				}
			}
		};
		const Table& For(const TubeKind& k)
		{
			static const Table table[2] = { Table(kLong), Table(kShort) };
			return table[k.rings == kLong.rings ? 0 : 1];
		}

		Vec3 Unit(const Vec3& a, const Vec3& other)
		{
			const float l = Length(a);
			return l > 1e-6f ? a * (1.0f / l) : other;
		}

		Vec3 AnySide(const Vec3& d)
		{
			const Vec3 pick = std::abs(d.x) < 0.7f ? Vec3{ 1, 0, 0 } : Vec3{ 0, 1, 0 };
			return Unit(pick - d * Dot(pick, d), { 0, 0, 1 });
		}
	}

	void PointRadii(const Thread& t, std::vector<float>& out)
	{
		const std::size_t n = t.Segments();
		out.resize(n + 1);
		for (std::size_t i = 0; i <= n; ++i) {
			out[i] = t.PointRadius(i);
		}
		if (t.bead && !t.hangs && n == 2) {
			// A drop running over skin: round in front, thin behind.
			const float runs = std::clamp(Dot(t.touch[1].slide, Unit(t.pos[2] - t.pos[0], {})) / 0.012f, -1.0f, 1.0f);
			const float r = out[1];
			out[0] = r * (0.80f - 0.20f * runs);
			out[2] = r * (0.80f + 0.20f * runs);
			out[1] = r * (1.02f - 0.08f * std::abs(runs));
			return;
		}
		if (n == 2 && !t.bead && !t.held[0] && !t.held[1] && !t.feeding && t.Touching() == 0 && t.len[0] + t.len[1] < 3 * out[1]) {
			out[0] = out[2] = 0.65f * out[1];  // a drop in the air: round, not a pill
			return;
		}
		// Rounds off single-point lumps. Only what is drawn: the liquid itself is not touched.
		float before = out[0];
		for (std::size_t i = 1; i < n; ++i) {
			const float own = out[i];
			out[i] = 0.25f * before + 0.5f * own + 0.25f * out[i + 1];
			before = own;
		}
	}

	void HideTube(const TubeKind& kind, Vertex* v)
	{
		for (std::uint32_t i = 0; i < kind.rings; ++i) {
			for (std::uint32_t k = 0; k < kind.RingVerts(); ++k, ++v) {
				*v = { { 0, 0, 0 }, 0.0f, { 0, 0 }, { 128, 128, 255 }, 128, { 255, 128, 128 }, 128, { 255, 255, 255, 255 } };
			}
		}
	}

	void BuildStreak(Vertex* v, std::span<const Rib> ribs)
	{
		constexpr auto  rings = StreakKind::rings;
		constexpr float height[5] = { 0.15f, 0.8f, 1.0f, 0.8f, 0.15f };  // a low dome
		constexpr float lean[5] = { -0.55f, -0.28f, 0.0f, 0.28f, 0.55f };
		constexpr float solid[5] = { 0.0f, 0.85f, 1.0f, 0.85f, 0.0f };
		if (ribs.size() < 2) {
			for (std::uint32_t i = 0; i < StreakKind::kEach; ++i, ++v) {
				*v = { { 0, 0, 0 }, 0.0f, { 0, 0 }, { 128, 128, 255 }, 128, { 255, 128, 128 }, 128, { 255, 255, 255, 255 } };
			}
			return;
		}
		const std::size_t most = (std::min)(ribs.size(), static_cast<std::size_t>(rings));
		for (std::uint32_t i = 0; i < rings; ++i) {
			const std::size_t j = (std::min)(static_cast<std::size_t>(i), most - 1);  // rings left over fold up on the last
			const Rib&        r = ribs[j];
			const Vec3        along = Unit(ribs[(std::min)(j + 1, most - 1)].Middle() - ribs[j > 0 ? j - 1 : 0].Middle(), { 0, 0, -1 });
			const Vec3        side = Unit(r.at[4] - r.at[0], AnySide(along));
			for (int k = 0; k < 5; ++k, ++v) {
				const Vec3 p = r.at[k] + r.out * (r.high * height[k]);
				const Vec3 n = Unit(r.out + side * lean[k], r.out);
				v->pos[0] = p.x;
				v->pos[1] = p.y;
				v->pos[2] = p.z;
				// Half a texel in, so the ends never wrap round to the other side.
				v->uv[0] = Half(0.01f + 0.98f * std::clamp(r.solid * solid[k], 0.0f, 1.0f));
				v->uv[1] = Half(0.05f + 0.9f * std::clamp(r.dry, 0.0f, 1.0f));
				r.hue.At(r.dry, v->colour);
				v->colour[3] = r.hue.see;
				v->normal[0] = Pack(n.x);
				v->normal[1] = Pack(n.y);
				v->normal[2] = Pack(n.z);
				v->tangent[0] = Pack(side.x);
				v->tangent[1] = Pack(side.y);
				v->tangent[2] = Pack(side.z);
				v->bitangentX = along.x;
				v->bitangentY = Pack(along.y);
				v->bitangentZ = Pack(along.z);
			}
		}
	}

	void BuildSpot(Vertex& v, const Vec3& p, const Vec3& n, float deep, float dry, const Hue& hue)
	{
		hue.At(dry > 1.5f ? 1.0f : dry, v.colour);
		v.colour[3] = hue.see;
		const Vec3 side = AnySide(n), along = Cross(n, side);
		v.pos[0] = p.x;
		v.pos[1] = p.y;
		v.pos[2] = p.z;
		v.uv[0] = Half(0.002f + 0.996f * std::clamp(deep / kDeepest, 0.0f, 1.0f));
		// Down the picture: fresh to dry over its first twelve rows (the middle of the first to the middle of
		// the twelfth), and the last three for a stain in cloth.
		// A stain in cloth is given as 2 (just soaked in) to 3 (dry): the middles of the last three rows.
		v.uv[1] = Half(dry > 1.5f ? (13.5f + 2.0f * std::clamp(dry - 2.0f, 0.0f, 1.0f)) / 16.0f : (0.5f + 11.0f * std::clamp(dry, 0.0f, 1.0f)) / 16.0f);
		v.normal[0] = Pack(n.x);
		v.normal[1] = Pack(n.y);
		v.normal[2] = Pack(n.z);
		v.tangent[0] = Pack(side.x);
		v.tangent[1] = Pack(side.y);
		v.tangent[2] = Pack(side.z);
		v.bitangentX = along.x;
		v.bitangentY = Pack(along.y);
		v.bitangentZ = Pack(along.z);
	}

	void BuildTube(const TubeKind& kind, Vertex* v, std::span<const Vec3> pts, std::span<const float> radii, std::span<const Vec3> press, std::span<const float> solid, float dry, const Hue& hue)
	{
		std::uint8_t tone[3];
		hue.At(dry, tone);
		const Table& table = For(kind);
		const std::uint32_t rings = kind.rings, cap = kind.cap;
		if (pts.size() < 2) {
			return HideTube(kind, v);
		}
		const auto  last = static_cast<int>(pts.size()) - 1;
		const auto  at = [&](int i) { return pts[static_cast<std::size_t>(std::clamp(i, 0, last))]; };
		const Vec3  first = Unit(pts[1] - pts[0], { 0, 0, -1 });
		const Vec3  final = Unit(pts[static_cast<std::size_t>(last)] - pts[static_cast<std::size_t>(last) - 1], first);

		// A drop is one smooth egg, however few points it has. Drawn out, it turns into a string bit by bit.
		float egg = 0, R0 = 0, reach = 0, lean = 0;
		if (pts.size() == 3) {
			R0 = (std::max)({ radii[0], radii[1], radii[2] });
			const float run = Length(pts[1] - pts[0]) + Length(pts[2] - pts[1]), x = std::clamp((run / (std::max)(1e-6f, R0) - 2.6f) / 1.4f, 0.0f, 1.0f);
			egg = 1 - x * x * (3 - 2 * x);
			reach = 0.5f * Length(pts[2] - pts[0]) + 0.75f * (std::max)(radii[0], radii[2]);
			lean = std::clamp((radii[2] - radii[0]) / (std::max)(1e-6f, R0), -0.6f, 0.6f);
		}
		const Vec3 through = egg > 0 ? Unit(pts[2] - pts[0], first) : first;

		const auto down = Half(0.05f + 0.9f * std::clamp(dry, 0.0f, 1.0f));
		Vec3       dir = first;
		Vec3 side = AnySide(dir);
		for (std::uint32_t i = 0; i < rings; ++i) {
			Vec3  p, d;
			Vec3  up;        // away from the skin, as long as it is flattened
			float r, slope;  // slope: how fast the radius changes along the strand
			if (i < cap || i >= rings - cap) {
				const bool  start = i < cap;
				const float a = 0.5f * kPi * static_cast<float>(start ? cap - i : i - (rings - cap - 1)) / cap;
				const float R = start ? radii.front() : radii[static_cast<std::size_t>(last)];
				d = start ? first : final;
				p = (start ? pts[0] : pts[static_cast<std::size_t>(last)]) + d * ((start ? -R : R) * std::sin(a));
				r = R * std::cos(a);
				up = press.empty() ? Vec3{} : press[start ? 0 : static_cast<std::size_t>(last)];
				slope = (start ? 1.0f : -1.0f) * (std::min)(50.0f, std::tan((std::min)(a, 1.55f)));
			} else {
				const float x = static_cast<float>(i - cap) / (rings - 2 * cap - 1) * static_cast<float>(last);
				const int   j = (std::min)(static_cast<int>(x), last - 1);
				const float f = x - static_cast<float>(j), f2 = f * f, f3 = f2 * f;
				const Vec3  a = at(j - 1), b = at(j), c = at(j + 1), e = at(j + 2);
				p = (b * 2.0f + (c - a) * f + (a * 2.0f - b * 5.0f + c * 4.0f - e) * f2 + (b * 3.0f - a - c * 3.0f + e) * f3) * 0.5f;
				d = Unit(((c - a) + (a * 2.0f - b * 5.0f + c * 4.0f - e) * (2.0f * f) + (b * 3.0f - a - c * 3.0f + e) * (3.0f * f2)) * 0.5f, dir);
				// The radius follows a smooth curve through the points too. Easing in and out of every
				// point instead makes a wide blob look like a stack of rings.
				const auto  R = [&](int i) { return radii[static_cast<std::size_t>(std::clamp(i, 0, last))]; };
				const float r0 = R(j - 1), r1 = R(j), r2 = R(j + 1), r3 = R(j + 2);
				const float lowest = (std::min)(r1, r2), highest = (std::max)(r1, r2);
				const float gap = (std::max)(1e-5f, Length(c - b));
				r = 0.5f * (2 * r1 + (r2 - r0) * f + (2 * r0 - 5 * r1 + 4 * r2 - r3) * f2 + (3 * r1 - r0 - 3 * r2 + r3) * f3);
				r = std::clamp(r, 0.8f * lowest, 1.15f * highest);
				slope = 0.5f * ((r2 - r0) + 2 * (2 * r0 - 5 * r1 + 4 * r2 - r3) * f + 3 * (3 * r1 - r0 - 3 * r2 + r3) * f2) / gap;
				slope = std::clamp(slope, -4.0f, 4.0f);
				if (!press.empty()) {
					up = press[static_cast<std::size_t>(j)] * (1 - f) + press[static_cast<std::size_t>(j) + 1] * f;
				}
			}
			if (egg > 0) {
				const float a = kPi * static_cast<float>(i) / static_cast<float>(rings - 1), x = -std::cos(a), round = std::sin(a);
				const Vec3  bent = (pts[0] + pts[2]) * 0.5f - pts[1];
				const Vec3  p_ = pts[1] + through * (reach * x) + bent * (x * x);
				const Vec3  d_ = Unit(through * reach + bent * (2 * x), through);
				const float fat = 1 + 0.25f * lean * x;
				p += (p_ - p) * egg;
				d = Unit(d + (d_ - d) * egg, d_);
				const float s_ = std::clamp(R0 * (0.25f * lean * round - fat * x / (std::max)(0.02f, round)) / (std::max)(1e-6f, reach), -50.0f, 50.0f);
				slope += (s_ - slope) * egg;
				r += (R0 * round * fat - r) * egg;
				if (!press.empty()) {
					up += (press[1] - up) * egg;
				}
			}
			float clear = 1;
			if (!solid.empty()) {
				const float x = std::clamp((static_cast<float>(i) - static_cast<float>(cap)) / static_cast<float>(rings - 2 * cap - 1), 0.0f, 1.0f) * static_cast<float>(last);
				const int   j = (std::min)(static_cast<int>(x), last - 1);
				clear = solid[static_cast<std::size_t>(j)] + (solid[static_cast<std::size_t>(j) + 1] - solid[static_cast<std::size_t>(j)]) * (x - static_cast<float>(j));
			}
			const auto across = Half(0.01f + 0.98f * std::clamp(clear, 0.0f, 1.0f));
			// Carry the previous ring's side along, so the tube never twists.
			side = side - d * Dot(side, d);
			side = Length(side) > 0.05f ? Unit(side, side) : AnySide(d);
			dir = d;
			const Vec3  w = Cross(d, side);
			const float flat = Length(up);
			const bool  sits = flat > 0.02f;
			const Vec3  n0 = sits ? up * (1 / flat) : Vec3{};
			const float tall = 1 + (kFlat - 1) * (std::min)(1.0f, flat);
			const float wide = 1 + (kWide - 1) * (std::min)(1.0f, flat);
			const float nl = 1.0f / std::sqrt(1.0f + slope * slope);
			for (std::uint32_t k = 0; k < kind.RingVerts(); ++k, ++v) {
				Vec3       o = side * table.c[k] + w * table.s[k];
				const Vec3 g = w * table.c[k] - side * table.s[k];
				Vec3       n = (o - d * slope) * nl;
				const Vec3 b = (d + o * slope) * nl;
				if (sits) {
					const float h = Dot(o, n0), m = Dot(n, n0);
					o = (o - n0 * h) * wide + n0 * (h * tall);
					n = Unit((n - n0 * m) * (1 / wide) + n0 * (m / tall), n);
				}
				v->pos[0] = p.x + o.x * r;
				v->pos[1] = p.y + o.y * r;
				v->pos[2] = p.z + o.z * r;
				v->uv[0] = across;
				v->uv[1] = down;
				v->colour[0] = tone[0], v->colour[1] = tone[1], v->colour[2] = tone[2], v->colour[3] = hue.see;
				v->normal[0] = Pack(n.x);
				v->normal[1] = Pack(n.y);
				v->normal[2] = Pack(n.z);
				v->tangent[0] = Pack(g.x);
				v->tangent[1] = Pack(g.y);
				v->tangent[2] = Pack(g.z);
				v->bitangentX = b.x;
				v->bitangentY = Pack(b.y);
				v->bitangentZ = Pack(b.z);
			}
		}
	}
}
