#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// The colour a bit of liquid has, how strongly it colours what it mixes with, and which liquid it
// behaves as. Every string, drop, streak, spot of the layer, cell of a puddle and drop on a wall has
// one, so that several liquids can be about at once and mix where they meet. No Skyrim code here.
namespace hs
{
	struct Fluid;

	struct Hue
	{
		std::uint8_t fresh[3] = { 236, 230, 214 };  // red, green, blue
		std::uint8_t power = 64;                    // 1..255: see Fluid::strength
		std::uint8_t dry[3] = { 236, 230, 214 };    // what it turns to as it dries
		std::uint8_t kind = 0;                      // which of the liquids in use it behaves as (strings and drops)
		std::uint8_t see = 255;                     // how solid it looks: 255 not see-through at all, low: clear as water

		bool operator==(const Hue&) const = default;

		// a_va of one with a_vb of the other. Each counts for its amount times its strength: two strong
		// colours meet in the middle, a pale liquid gives way to a strong one, a clear one only thins it.
		static Hue Mixed(const Hue& a_a, float a_va, const Hue& a_b, float a_vb)
		{
			if (a_a == a_b || a_vb <= 0) {
				return a_a;
			}
			if (a_va <= 0) {
				return a_b;
			}
			const float wa = a_va * static_cast<float>(a_a.power), wb = a_vb * static_cast<float>(a_b.power), all = wa + wb;
			Hue         h = a_va >= a_vb ? a_a : a_b;  // it behaves as the one there is more of
			const auto  of = [&](std::uint8_t a_x, std::uint8_t a_y) {
				return static_cast<std::uint8_t>(std::clamp(std::nearbyint((static_cast<float>(a_x) * wa + static_cast<float>(a_y) * wb) / all), 0.0f, 255.0f));
			};
			for (int k = 0; k < 3; ++k) {
				h.fresh[k] = of(a_a.fresh[k], a_b.fresh[k]);
				h.dry[k] = of(a_a.dry[k], a_b.dry[k]);
			}
			h.power = static_cast<std::uint8_t>(std::clamp(std::nearbyint((static_cast<float>(a_a.power) * a_va + static_cast<float>(a_b.power) * a_vb) / (a_va + a_vb)), 1.0f, 255.0f));
			// (A clear liquid with a coloured one: as see-through as the colour lets it be.)
			h.see = static_cast<std::uint8_t>(std::clamp(std::nearbyint((static_cast<float>(a_a.see) * wa + static_cast<float>(a_b.see) * wb) / all), 1.0f, 255.0f));
			return h;
		}

		// Red, green, blue as it looks when this dry (0 fresh .. 1 dry).
		void At(float a_dry, std::uint8_t a_out[3]) const
		{
			const float y = std::clamp(a_dry, 0.0f, 1.0f);
			for (int k = 0; k < 3; ++k) {
				a_out[k] = static_cast<std::uint8_t>(std::nearbyint(static_cast<float>(fresh[k]) + (static_cast<float>(dry[k]) - static_cast<float>(fresh[k])) * y));
			}
		}
		// How far apart two colours are, for "the nearest to it".
		static int Apart(const Hue& a_a, const Hue& a_b)
		{
			int d = 0;
			for (int k = 0; k < 3; ++k) {
				d += (a_a.fresh[k] - a_b.fresh[k]) * (a_a.fresh[k] - a_b.fresh[k]);
			}
			return d;
		}
	};

	Hue HueOf(const Fluid& a_f, int a_kind = 0);  // in Strand.cpp
}
