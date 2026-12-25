#include "core/TubeMesh.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace hs
{
	namespace
	{
		constexpr float kLength = 70.0f;
		constexpr float kPi = 3.14159265f;

		struct V3
		{
			float x, y, z;
		};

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

		V3 Centre(float a_t, float a_time)
		{
			const float swing = a_t * a_t;
			return { 9.0f * swing * std::sin(a_time * 2.1f - a_t * 1.5f),
				7.0f * swing * std::sin(a_time * 1.4f - a_t),
				-kLength * a_t };
		}

		float Radius(float a_t, float a_time, bool a_bead)
		{
			// Rounded ends, thinner in the middle, like a hanging string of thick liquid.
			const float ends = std::sqrt((std::max)(0.0f, 1.0f - std::pow(std::abs(2.0f * a_t - 1.0f), 12.0f)));
			float       r = 1.4f + 1.2f * a_t * a_t;
			if (a_bead) {
				const float at = std::fmod(a_time * 0.25f, 1.0f);
				const float d = (a_t - at) / 0.06f;
				r += 2.2f * std::exp(-d * d);
			}
			return r * ends;
		}
	}

	void BuildTube(std::vector<Vertex>& a_out, float a_time, bool a_bead)
	{
		a_out.resize(kVerts);

		std::array<float, kRingVerts> c{}, s{};
		for (std::uint32_t k = 0; k < kRingVerts; ++k) {
			const float a = 2.0f * kPi * static_cast<float>(k % kSides) / kSides;
			c[k] = std::cos(a);
			s[k] = std::sin(a);
		}

		Vertex* v = a_out.data();
		for (std::uint32_t n = 0; n < kStrands; ++n) {
			for (std::uint32_t i = 0; i < kRings; ++i) {
				const float t = static_cast<float>(i) / (kRings - 1);
				const V3    p = Centre(t, a_time);
				const V3    a = Centre((std::max)(0.0f, t - 0.01f), a_time);
				const V3    b = Centre((std::min)(1.0f, t + 0.01f), a_time);
				V3          d{ b.x - a.x, b.y - a.y, b.z - a.z };
				const float dl = 1.0f / std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
				d = { d.x * dl, d.y * dl, d.z * dl };

				// The tube always hangs, so the X axis is never along it.
				V3          u{ 1.0f - d.x * d.x, -d.x * d.y, -d.x * d.z };
				const float ul = 1.0f / std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z);
				u = { u.x * ul, u.y * ul, u.z * ul };
				const V3 w{ d.y * u.z - d.z * u.y, d.z * u.x - d.x * u.z, d.x * u.y - d.y * u.x };

				const float r = Radius(t, a_time, a_bead) * (n == 0 ? 1.0f : 0.15f);
				for (std::uint32_t k = 0; k < kRingVerts; ++k, ++v) {
					const V3 o{ u.x * c[k] + w.x * s[k], u.y * c[k] + w.y * s[k], u.z * c[k] + w.z * s[k] };
					v->pos[0] = p.x + o.x * r;
					v->pos[1] = p.y + o.y * r;
					v->pos[2] = p.z + o.z * r;
					v->uv[0] = Half(static_cast<float>(k) / kSides);
					v->uv[1] = Half(t);
					v->normal[0] = Pack(o.x);
					v->normal[1] = Pack(o.y);
					v->normal[2] = Pack(o.z);
					const V3 g{ -u.x * s[k] + w.x * c[k], -u.y * s[k] + w.y * c[k], -u.z * s[k] + w.z * c[k] };
					v->tangent[0] = Pack(g.x);
					v->tangent[1] = Pack(g.y);
					v->tangent[2] = Pack(g.z);
					v->bitangentX = d.x;
					v->bitangentY = Pack(d.y);
					v->bitangentZ = Pack(d.z);
				}
			}
		}
	}
}
