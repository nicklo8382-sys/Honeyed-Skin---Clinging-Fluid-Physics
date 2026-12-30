#include "core/Look.h"

#include <algorithm>
#include <cmath>

namespace hs::Look
{
	namespace
	{
		double Soft(double x, double a, double b)
		{
			x = std::clamp((x - a) / (b - a), 0.0, 1.0);
			return x * x * (3 - 2 * x);
		}

		std::uint8_t Byte(double v) { return static_cast<std::uint8_t>(std::clamp(std::nearbyint(v), 0.0, 255.0)); }

		struct Tones
		{
			double fresh[3], dry[3], stain[3];  // blue, green, red
		};
		Tones Of(const Fluid& f)
		{
			Tones       t;
			const float much = std::clamp(f.changes, 0.0f, 1.0f);
			for (int k = 0; k < 3; ++k) {
				const double fresh = std::clamp(f.colour[2 - k], 0.0f, 255.0f), dried = std::clamp(f.dried[2 - k], 0.0f, 255.0f);
				t.fresh[k] = fresh;
				t.dry[k] = fresh + (dried - fresh) * much;
				// In cloth: its own colour if it has one, or what it dries to, darker and duller
				t.stain[k] = f.stainOwn >= 0.5f ? std::clamp(f.stain[2 - k], 0.0f, 255.0f) : 0.78 * t.dry[k];
			}
			return t;
		}

		template <class F>
		void Fill(std::vector<std::uint8_t>& out, int wide, F&& bgra)
		{
			out.resize(static_cast<std::size_t>(wide) * kHigh * 4);
			for (int y = 0; y < kHigh; ++y) {
				for (int x = 0; x < wide; ++x) {
					double c[4];
					bgra(static_cast<double>(x) / (wide - 1), static_cast<double>(y) / (kHigh - 1), c);
					for (int k = 0; k < 4; ++k) {
						out[(static_cast<std::size_t>(y) * wide + x) * 4 + k] = Byte(c[k]);
					}
				}
			}
		}

		// Fresh to dry, when it turns paler and a little see-through.
		template <class A>
		void Plain(const Fluid& f, std::vector<std::uint8_t>& out, A&& solid)
		{
			const Tones t = Of(f);
			Fill(out, kStringWide, [&](double x, double y, double* c) {
				for (int k = 0; k < 3; ++k) {
					c[k] = t.fresh[k] + (t.dry[k] - t.fresh[k]) * y;
				}
				c[3] = 255 * solid(x) * (1 - 0.15 * y);
			});
		}
	}

	void Layer(const Fluid& f, std::vector<std::uint8_t>& out)
	{
		// Barely covered: only a wet sheen, clear and a little darker than dry skin. More: the liquid
		// itself, fading in with no line at its edge. Dry: the sheen goes, and what is left is paler,
		// thinner and dull.
		constexpr double sheenTone[3] = { 48, 56, 66 };
		const Tones      t = Of(f);
		// The rows from the top: fresh to dry over the first twelve, then one more of dry, then three for what
		// has soaked into cloth (see BuildSpot): flat and dull, with no sheen, in the stain's colour.
		Fill(out, kLayerWide, [&](double x, double row, double* c) {
			const double at = row * (kHigh - 1);
			if (at > 12.5) {
				// Its three rows: just soaked in (darker, and more of it shows), half dry, dry (its colour, dull)
				const double wet = std::clamp((15.0 - at) / 2.0, 0.0, 1.0);
				for (int k = 0; k < 3; ++k) {
					c[k] = t.stain[k] * (1 - 0.3 * wet);
				}
				c[3] = 255 * (0.68 + 0.24 * wet) * Soft(x, 0.0, 0.9 - 0.25 * wet);
				return;
			}
			const double y = (std::min)(1.0, at / 11.0);
			const double body = 0.85 * Soft(x, 0.32, 0.62) + 0.15 * Soft(x, 0.6, 0.95);
			const double sheen = 0.22 * Soft(x, 0.03, 0.2) * (1 - 0.85 * y);
			const double mark = 0.25 * y * Soft(x, 0.05, 0.3) * (1 - body);
			const double alpha = ((std::max)(sheen, body) + mark) * (1 - 0.3 * y);
			const double mix = (std::max)(Soft(x, 0.3, 0.55), y * Soft(x, 0.05, 0.3));
			for (int k = 0; k < 3; ++k) {
				const double liquid = t.fresh[k] + (t.dry[k] - t.fresh[k]) * y;
				c[k] = sheenTone[k] + (liquid - sheenTone[k]) * mix;
			}
			c[3] = 255 * alpha;
		});
	}

	void String(const Fluid& f, std::vector<std::uint8_t>& out)
	{
		Plain(f, out, [](double x) { return 0.3 + 0.7 * Soft(x, 0.1, 0.8); });  // fine strings are like glass, fat ones solid
	}

	void Streak(const Fluid& f, std::vector<std::uint8_t>& out)
	{
		Plain(f, out, [](double x) { return x; });
	}

	std::uint32_t Key(const Fluid& f)
	{
		std::uint32_t h = 2166136261u;
		const auto    add = [&](float v) { h = (h ^ static_cast<std::uint32_t>(std::clamp(v, 0.0f, 255.0f) * 16.0f)) * 16777619u; };
		for (int k = 0; k < 3; ++k) {
			add(f.colour[k]);
			add(f.dried[k]);
			add(f.stain[k]);
		}
		add(std::clamp(f.changes, 0.0f, 1.0f) * 255.0f);
		add(f.stainOwn >= 0.5f ? 255.0f : 0.0f);
		return h;
	}
}
