#include "core/TubeMesh.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr float         kPi = 3.14159265f;
		constexpr std::uint32_t kCap = 6;  // rings spent on each rounded end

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

		struct Uv
		{
			std::array<std::uint16_t, kRingVerts> u{};
			std::array<std::uint16_t, kRings>     v{};
			std::array<float, kRingVerts>         c{}, s{};
			Uv()
			{
				for (std::uint32_t k = 0; k < kRingVerts; ++k) {
					u[k] = Half(static_cast<float>(k) / kSides);
					const float a = 2.0f * kPi * static_cast<float>(k % kSides) / kSides;
					c[k] = std::cos(a);
					s[k] = std::sin(a);
				}
				for (std::uint32_t i = 0; i < kRings; ++i) {
					v[i] = Half(static_cast<float>(i) / (kRings - 1));
				}
			}
		};
		const Uv kTable;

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
			const std::size_t a = i ? i - 1 : 0;
			const std::size_t b = i < n ? i : n - 1;
			out[i] = std::sqrt((t.volume[a] + t.volume[b]) / (kPi * (t.len[a] + t.len[b])));
		}
		// Rounds off single-point lumps. Only what is drawn: the liquid itself is not touched.
		float before = out[0];
		for (std::size_t i = 1; i < n; ++i) {
			const float own = out[i];
			out[i] = 0.25f * before + 0.5f * own + 0.25f * out[i + 1];
			before = own;
		}
	}

	void HideTube(Vertex* v)
	{
		for (std::uint32_t i = 0; i < kRings; ++i) {
			for (std::uint32_t k = 0; k < kRingVerts; ++k, ++v) {
				*v = { { 0, 0, 0 }, 0.0f, { kTable.u[k], kTable.v[i] }, { 128, 128, 255 }, 128, { 255, 128, 128 }, 128 };
			}
		}
	}

	void BuildTube(Vertex* v, std::span<const Vec3> pts, std::span<const float> radii)
	{
		if (pts.size() < 2) {
			return HideTube(v);
		}
		const auto  last = static_cast<int>(pts.size()) - 1;
		const auto  at = [&](int i) { return pts[static_cast<std::size_t>(std::clamp(i, 0, last))]; };
		const Vec3  first = Unit(pts[1] - pts[0], { 0, 0, -1 });
		const Vec3  final = Unit(pts[static_cast<std::size_t>(last)] - pts[static_cast<std::size_t>(last) - 1], first);

		Vec3 dir = first;
		Vec3 side = AnySide(dir);
		for (std::uint32_t i = 0; i < kRings; ++i) {
			Vec3  p, d;
			float r, slope;  // slope: how fast the radius changes along the strand
			if (i < kCap || i >= kRings - kCap) {
				const bool  start = i < kCap;
				const float a = 0.5f * kPi * static_cast<float>(start ? kCap - i : i - (kRings - kCap - 1)) / kCap;
				const float R = start ? radii.front() : radii[static_cast<std::size_t>(last)];
				d = start ? first : final;
				p = (start ? pts[0] : pts[static_cast<std::size_t>(last)]) + d * ((start ? -R : R) * std::sin(a));
				r = R * std::cos(a);
				slope = (start ? 1.0f : -1.0f) * (std::min)(50.0f, std::tan((std::min)(a, 1.55f)));
			} else {
				const float x = static_cast<float>(i - kCap) / (kRings - 2 * kCap - 1) * static_cast<float>(last);
				const int   j = (std::min)(static_cast<int>(x), last - 1);
				const float f = x - static_cast<float>(j), f2 = f * f, f3 = f2 * f;
				const Vec3  a = at(j - 1), b = at(j), c = at(j + 1), e = at(j + 2);
				p = (b * 2.0f + (c - a) * f + (a * 2.0f - b * 5.0f + c * 4.0f - e) * f2 + (b * 3.0f - a - c * 3.0f + e) * f3) * 0.5f;
				d = Unit(((c - a) + (a * 2.0f - b * 5.0f + c * 4.0f - e) * (2.0f * f) + (b * 3.0f - a - c * 3.0f + e) * (3.0f * f2)) * 0.5f, dir);
				const float ra = radii[static_cast<std::size_t>(j)], rb = radii[static_cast<std::size_t>(j) + 1];
				const float gap = (std::max)(1e-5f, Length(c - b));
				r = ra + (rb - ra) * (3.0f * f2 - 2.0f * f3);
				slope = std::clamp((rb - ra) * 6.0f * (f - f2) / gap, -4.0f, 4.0f);
			}
			// Carry the previous ring's side along, so the tube never twists.
			side = side - d * Dot(side, d);
			side = Length(side) > 0.05f ? Unit(side, side) : AnySide(d);
			dir = d;
			const Vec3  w = Cross(d, side);
			const float nl = 1.0f / std::sqrt(1.0f + slope * slope);
			for (std::uint32_t k = 0; k < kRingVerts; ++k, ++v) {
				const Vec3 o = side * kTable.c[k] + w * kTable.s[k];
				const Vec3 g = w * kTable.c[k] - side * kTable.s[k];
				const Vec3 n = (o - d * slope) * nl;
				const Vec3 b = (d + o * slope) * nl;
				v->pos[0] = p.x + o.x * r;
				v->pos[1] = p.y + o.y * r;
				v->pos[2] = p.z + o.z * r;
				v->uv[0] = kTable.u[k];
				v->uv[1] = kTable.v[i];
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
