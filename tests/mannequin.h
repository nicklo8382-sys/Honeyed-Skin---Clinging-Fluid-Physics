// A simple standing figure for the offline tests, made of rounded rods. Hand-made numbers.
#pragma once

#include "core/BodyShape.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace hs
{
	inline std::vector<BoneSkin> Mannequin()
	{
		struct Rod
		{
			const char* name;
			Vec3        a, b;
			float       ra, rb;
		};
		const Rod rods[] = {
			{ "Head", { 0, 0.03f, 1.62f }, { 0, 0.03f, 1.72f }, 0.085f, 0.09f },
			{ "Neck", { 0, 0, 1.48f }, { 0, 0.01f, 1.60f }, 0.06f, 0.055f },
			{ "Spine2", { -0.08f, 0, 1.36f }, { 0.08f, 0, 1.36f }, 0.13f, 0.13f },
			{ "Spine1", { 0, 0, 1.05f }, { 0, 0, 1.28f }, 0.13f, 0.14f },
			{ "Pelvis", { -0.06f, 0, 0.95f }, { 0.06f, 0, 0.95f }, 0.12f, 0.12f },
			{ "R Clavicle", { 0.06f, -0.02f, 1.44f }, { 0.17f, -0.03f, 1.43f }, 0.06f, 0.06f },
			{ "L Clavicle", { -0.06f, -0.02f, 1.44f }, { -0.17f, -0.03f, 1.43f }, 0.06f, 0.06f },
			{ "R UpperArm", { 0.20f, -0.03f, 1.42f }, { 0.34f, -0.03f, 1.16f }, 0.06f, 0.045f },
			{ "L UpperArm", { -0.20f, -0.03f, 1.42f }, { -0.34f, -0.03f, 1.16f }, 0.06f, 0.045f },
			{ "R Forearm", { 0.34f, -0.03f, 1.16f }, { 0.44f, 0.04f, 0.94f }, 0.042f, 0.032f },
			{ "L Forearm", { -0.34f, -0.03f, 1.16f }, { -0.44f, 0.04f, 0.94f }, 0.042f, 0.032f },
			{ "R Hand", { 0.45f, 0.05f, 0.92f }, { 0.47f, 0.08f, 0.82f }, 0.03f, 0.025f },
			{ "L Hand", { -0.45f, 0.05f, 0.92f }, { -0.47f, 0.08f, 0.82f }, 0.03f, 0.025f },
			{ "R Thigh", { 0.10f, 0, 0.90f }, { 0.13f, 0, 0.50f }, 0.09f, 0.06f },
			{ "L Thigh", { -0.10f, 0, 0.90f }, { -0.13f, 0, 0.50f }, 0.09f, 0.06f },
			{ "R Calf", { 0.13f, 0, 0.50f }, { 0.15f, -0.03f, 0.10f }, 0.058f, 0.04f },
			{ "L Calf", { -0.13f, 0, 0.50f }, { -0.15f, -0.03f, 0.10f }, 0.058f, 0.04f },
			{ "Genitals", { 0, 0.13f, 0.90f }, { 0, 0.25f, 0.90f }, 0.02f, 0.02f },
		};
		std::vector<BoneSkin> out;
		for (const auto& r : rods) {
			BoneSkin s;
			s.name = r.name;
			s.rest.at = r.a;
			const Vec3 d = r.b - r.a;
			const Vec3 z = d * (1 / Length(d));
			Vec3       x = std::abs(z.x) < 0.7f ? Cross(z, { 1, 0, 0 }) : Cross(z, { 0, 1, 0 });
			x = x * (1 / Length(x));
			const Vec3 y = Cross(z, x);
			for (int i = -6; i <= 26; ++i) {
				const float t = static_cast<float>(i) / 20, u = std::fmin(1.0f, std::fmax(0.0f, t));
				const float R = r.ra + (r.rb - r.ra) * u;
				const float past = t < 0 ? -t / 0.3f : t > 1 ? (t - 1) / 0.3f : 0;  // the round ends
				const float ring = R * std::sqrt(std::fmax(0.0f, 1 - past * past));
				const Vec3  c = d * u + z * (past * R * (t < 0 ? -1.0f : 1.0f));
				for (int k = 0; k < 24; ++k) {
					const float a = 6.2831853f * static_cast<float>(k) / 24;
					s.points.push_back(c + x * (ring * std::cos(a)) + y * (ring * std::sin(a)));
				}
			}
			out.push_back(std::move(s));
		}
		return out;
	}

	// Private check against real bodies: a file of bones, each with its place and skin points.
	inline std::vector<BoneSkin> LoadSkin(const char* a_path)
	{
		std::ifstream         f(a_path, std::ios::binary);
		std::vector<BoneSkin> out;
		char                  name[64];
		while (f.read(name, 64)) {
			BoneSkin      s;
			std::uint32_t n = 0;
			s.name = name;
			f.read(reinterpret_cast<char*>(&s.rest), sizeof(s.rest));
			f.read(reinterpret_cast<char*>(&n), 4);
			s.points.resize(n);
			f.read(reinterpret_cast<char*>(s.points.data()), static_cast<std::streamsize>(n * sizeof(Vec3)));
			out.push_back(std::move(s));
		}
		return out;
	}
}
