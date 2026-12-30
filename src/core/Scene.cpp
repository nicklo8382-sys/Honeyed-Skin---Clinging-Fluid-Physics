#include "core/Scene.h"

#include <algorithm>
#include <cmath>

namespace hs
{
	void Scene::Clear()
	{
		tris.clear();
		cells.clear();
		starts.clear();
		items.clear();
	}

	void Scene::Add(const Vec3& a, const Vec3& b, const Vec3& c, std::uint32_t owner, bool loose, bool soft)
	{
		Vec3        n = Cross(b - a, c - a);
		const float l = Length(n);
		if (!(l > 1e-10f) || !std::isfinite(l)) {
			return;  // no area
		}
		Tri t;
		t.a = a;
		t.b = b;
		t.c = c;
		t.n = n * (1.0f / l);
		t.owner = owner;
		t.loose = loose;
		t.soft = soft;
		tris.push_back(t);
	}

	void Scene::Build()
	{
		cells.clear();
		starts.clear();
		items.clear();
		// Twice over the triangles: how many each cell gets, then which.
		std::vector<std::uint32_t> count;
		const auto                 each = [&](const Tri& t, auto&& a_do) {
			const std::int32_t x0 = Along((std::min)({ t.a.x, t.b.x, t.c.x }) - 0.002f), x1 = Along((std::max)({ t.a.x, t.b.x, t.c.x }) + 0.002f);
			const std::int32_t y0 = Along((std::min)({ t.a.y, t.b.y, t.c.y }) - 0.002f), y1 = Along((std::max)({ t.a.y, t.b.y, t.c.y }) + 0.002f);
			const std::int32_t z0 = Along((std::min)({ t.a.z, t.b.z, t.c.z }) - 0.002f), z1 = Along((std::max)({ t.a.z, t.b.z, t.c.z }) + 0.002f);
			if (static_cast<std::int64_t>(x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 400000) {
				return;  // bigger than anything that stands near him: the sky, a far hill
			}
			const bool  one = x0 == x1 && y0 == y1 && z0 == z1;
			const float half = 0.5f * kCell * (std::abs(t.n.x) + std::abs(t.n.y) + std::abs(t.n.z)) + 0.003f;
			for (std::int32_t z = z0; z <= z1; ++z) {
				for (std::int32_t y = y0; y <= y1; ++y) {
					for (std::int32_t x = x0; x <= x1; ++x) {
						// Only the cells its own plane goes through.
						if (!one && std::abs(Dot(Vec3{ (static_cast<float>(x) + 0.5f) * kCell, (static_cast<float>(y) + 0.5f) * kCell, (static_cast<float>(z) + 0.5f) * kCell } - t.a, t.n)) > half) {
							continue;
						}
						a_do(Key(x, y, z));
					}
				}
			}
		};
		for (const auto& t : tris) {
			each(t, [&](std::uint64_t key) {
				const auto [it, fresh] = cells.try_emplace(key, static_cast<std::uint32_t>(count.size()));
				if (fresh) {
					count.push_back(0);
				}
				++count[it->second];
			});
		}
		starts.assign(count.size() + 1, 0);
		for (std::size_t k = 0; k < count.size(); ++k) {
			starts[k + 1] = starts[k] + count[k];
		}
		items.assign(starts.back(), 0);
		std::vector<std::uint32_t> filled(count.size(), 0);
		for (std::size_t i = 0; i < tris.size(); ++i) {
			each(tris[i], [&](std::uint64_t key) {
				const auto c = cells.find(key)->second;
				items[starts[c] + filled[c]++] = static_cast<std::uint32_t>(i);
			});
		}
	}

	float Scene::Under(float x, float y, float z, Vec3* normal, float down, std::uint32_t* owner, bool withLoose, bool* isLoose, float least) const
	{
		// (A place that is not a number, or far out of the world, made the walk down below run for minutes:
		// the freeze of 0.9.9.)
		if (tris.empty() || !(std::abs(x) < 1e6f && std::abs(y) < 1e6f && std::abs(z) < 1e6f) || !(down >= 0 && down < 100.0f)) {
			return kNone;
		}
		const std::int32_t cx = Along(x), cy = Along(y), top = Along(z), last = Along(z - down);
		for (std::int32_t cz = top; cz >= last; --cz) {
			float               best = kNone;
			const float         floor = static_cast<float>(cz) * kCell - 0.0005f;
			Each(cx, cy, cz, [&](std::uint32_t i) {
				const Tri& t = tris[i];
				if (t.n.z < least || ((t.loose || t.soft) && !withLoose)) {
					return;
				}
				// Seen from above: is the place inside the triangle, or within a tenth of a millimetre of it.
				// (Without that margin a place right over the edge two triangles share was in neither: rounding.
				// Cells of a table top with their middle on such an edge had the floor for a height.)
				const float margin = 1e-4f;
				if (x < (std::min)({ t.a.x, t.b.x, t.c.x }) - margin || x > (std::max)({ t.a.x, t.b.x, t.c.x }) + margin || y < (std::min)({ t.a.y, t.b.y, t.c.y }) - margin || y > (std::max)({ t.a.y, t.b.y, t.c.y }) + margin) {
					return;
				}
				const float d0 = ((t.b.x - t.a.x) * (y - t.a.y) - (t.b.y - t.a.y) * (x - t.a.x)) / (std::max)(1e-9f, std::hypot(t.b.x - t.a.x, t.b.y - t.a.y));
				const float d1 = ((t.c.x - t.b.x) * (y - t.b.y) - (t.c.y - t.b.y) * (x - t.b.x)) / (std::max)(1e-9f, std::hypot(t.c.x - t.b.x, t.c.y - t.b.y));
				const float d2 = ((t.a.x - t.c.x) * (y - t.c.y) - (t.a.y - t.c.y) * (x - t.c.x)) / (std::max)(1e-9f, std::hypot(t.a.x - t.c.x, t.a.y - t.c.y));
				if (!((d0 >= -margin && d1 >= -margin && d2 >= -margin) || (d0 <= margin && d1 <= margin && d2 <= margin))) {
					return;
				}
				const float h = t.a.z - ((x - t.a.x) * t.n.x + (y - t.a.y) * t.n.y) / t.n.z;
				if (h <= z + 1e-4f && h >= floor && h > best) {
					best = h;
					if (normal) {
						*normal = t.n;
					}
					if (owner) {
						*owner = t.owner;
					}
					if (isLoose) {
						*isLoose = t.loose || t.soft;
					}
				}
			});
			if (best > 0.5f * kNone) {
				return best;
			}
		}
		return kNone;
	}

	bool Scene::Through(const Vec3& from, const Vec3& to, Hit& hit, bool floors, bool backs) const
	{
		if (tris.empty() || !(std::abs(from.x) < 1e6f && std::abs(from.y) < 1e6f && std::abs(from.z) < 1e6f && std::abs(to.x) < 1e6f && std::abs(to.y) < 1e6f && std::abs(to.z) < 1e6f)) {
			return false;
		}
		const Vec3         way = to - from;
		const std::int32_t x0 = Along((std::min)(from.x, to.x)), x1 = Along((std::max)(from.x, to.x));
		const std::int32_t y0 = Along((std::min)(from.y, to.y)), y1 = Along((std::max)(from.y, to.y));
		const std::int32_t z0 = Along((std::min)(from.z, to.z)), z1 = Along((std::max)(from.z, to.z));
		if (static_cast<std::int64_t>(x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 4096) {
			return false;  // too long a way for this: nothing here asks for one
		}
		float best = 2.0f;
		for (std::int32_t z = z0; z <= z1; ++z) {
			for (std::int32_t y = y0; y <= y1; ++y) {
				for (std::int32_t x = x0; x <= x1; ++x) {
					Each(x, y, z, [&](std::uint32_t i) {
						const Tri&  t = tris[i];
						const float into = Dot(way, t.n);
						if (std::abs(into) < 1e-9f || (!floors && t.n.z >= kFlat && into < 0) || (!backs && into > 0)) {
							return;
						}
						const float s = Dot(t.a - from, t.n) / into;
						if (s < 0 || s > 1 || s >= best) {
							return;
						}
						const Vec3 p = from + way * s;
						// Inside it: on the same side of all three edges
						const float e0 = Dot(Cross(t.b - t.a, p - t.a), t.n), e1 = Dot(Cross(t.c - t.b, p - t.b), t.n), e2 = Dot(Cross(t.a - t.c, p - t.c), t.n);
						if (e0 < -1e-9f || e1 < -1e-9f || e2 < -1e-9f) {
							return;
						}
						best = s;
						hit.at = p;
						hit.along = s;
						hit.normal = into > 0 ? t.n * -1.0f : t.n;
						hit.tri = i;
						hit.loose = t.loose || t.soft;
						hit.soft = t.soft;
					});
				}
			}
		}
		return best <= 1.0f;
	}

	namespace
	{
		// The place on a triangle nearest to one beside it.
		Vec3 Nearest(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c)
		{
			const Vec3  ab = b - a, ac = c - a, ap = p - a;
			const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
			if (d1 <= 0 && d2 <= 0) {
				return a;
			}
			const Vec3  bp = p - b;
			const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
			if (d3 >= 0 && d4 <= d3) {
				return b;
			}
			const float vc = d1 * d4 - d3 * d2;
			if (vc <= 0 && d1 >= 0 && d3 <= 0) {
				return a + ab * (d1 / (d1 - d3));
			}
			const Vec3  cp = p - c;
			const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
			if (d6 >= 0 && d5 <= d6) {
				return c;
			}
			const float vb = d5 * d2 - d1 * d6;
			if (vb <= 0 && d2 >= 0 && d6 <= 0) {
				return a + ac * (d2 / (d2 - d6));
			}
			const float va = d3 * d6 - d5 * d4;
			if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
				return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
			}
			const float all = 1.0f / (va + vb + vc);
			return a + ab * (vb * all) + ac * (vc * all);
		}
	}

	bool Scene::Beside(const Vec3& at, float within, Hit& hit) const
	{
		if (tris.empty() || !(within >= 0 && within <= 1.0f) || !(std::abs(at.x) < 1e6f && std::abs(at.y) < 1e6f && std::abs(at.z) < 1e6f)) {
			return false;
		}
		float best = within * within;
		bool  found = false;
		for (std::int32_t z = Along(at.z - within); z <= Along(at.z + within); ++z) {
			for (std::int32_t y = Along(at.y - within); y <= Along(at.y + within); ++y) {
				for (std::int32_t x = Along(at.x - within); x <= Along(at.x + within); ++x) {
					Each(x, y, z, [&](std::uint32_t i) {
						const Tri&  t = tris[i];
						const Vec3  q = Nearest(at, t.a, t.b, t.c);
						const float d = Dot(at - q, at - q);
						if (d < best) {
							best = d;
							found = true;
							hit.at = q;
							hit.normal = Dot(at - q, t.n) < 0 ? t.n * -1.0f : t.n;
							hit.tri = i;
							hit.loose = t.loose || t.soft;
							hit.soft = t.soft;
							hit.along = std::sqrt(d);
						}
					});
				}
			}
		}
		return found;
	}
}
