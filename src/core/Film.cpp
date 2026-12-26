#include "core/Film.h"

#include "core/BodyShape.h"
#include "core/Jobs.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace hs
{
	namespace
	{
		constexpr float kFinest = 0.0045f;  // m: sides of the skin longer than this are cut in two
		constexpr float kNothing = 2e-6f;   // m: thinner than this is dry
		constexpr float kDry = 6.0f;        // s that drying takes at the end
		constexpr std::size_t kRoom = Film::kSpots * 7 / 10;  // spots with liquid, so that their edges can be drawn too
		constexpr float kPuddle = 2.5e-6f;  // m3: what a drop on skin has above this spreads out

		// How thick a layer can get before it runs off as a drop.
		float Heaviest(const Fluid& f) { return (std::max)(0.2f, f.puddle) * std::clamp(0.35f * f.grip / (f.density * 9.81f), 0.0008f, 0.0035f); }
	}

	FineSkin MakeFine(const Body& body, const std::vector<Vec3>& standing)
	{
		FineSkin fine;
		fine.spots.resize(body.points.size());
		std::vector<Vec3> at(body.rest), stands(standing);
		for (std::uint32_t t = 0; t < body.tris.size(); ++t) {
			for (int k = 0; k < 3; ++k) {
				auto& s = fine.spots[body.tris[t].p[k]];
				s = {};
				s.tri = static_cast<int>(t);
				s.w[0] = s.w[1] = s.w[2] = 0;
				s.w[k] = 1;
			}
		}
		struct Bit
		{
			std::uint32_t p[3];
			float         w[3][3];  // where its corners are on the body's triangle
			std::uint32_t of;
		};
		std::vector<Bit> bits, next;
		for (std::uint32_t t = 0; t < body.tris.size(); ++t) {
			const auto& p = body.tris[t].p;
			bits.push_back({ { p[0], p[1], p[2] }, { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, t });
		}
		// Long sides are cut in the middle. Whoever shares one cuts it in the same place, so nothing gapes.
		for (int pass = 0; pass < 5; ++pass) {
			std::unordered_map<std::uint64_t, std::uint32_t> cuts;
			next.clear();
			for (const auto& b : bits) {
				std::uint32_t mid[3];
				float         w[3][3];
				int           cut = 0;
				for (int k = 0; k < 3; ++k) {
					const auto a = b.p[k], c = b.p[(k + 1) % 3];
					mid[k] = 0xFFFFFFFF;
					if (Length(at[a] - at[c]) <= kFinest) {
						continue;
					}
					++cut;
					for (int i = 0; i < 3; ++i) {
						w[k][i] = 0.5f * (b.w[k][i] + b.w[(k + 1) % 3][i]);
					}
					const auto [it, fresh] = cuts.try_emplace((static_cast<std::uint64_t>((std::min)(a, c)) << 32) | (std::max)(a, c), static_cast<std::uint32_t>(at.size()));
					if (fresh) {
						at.push_back((at[a] + at[c]) * 0.5f);
						stands.push_back((stands[a] + stands[c]) * 0.5f);
						Anchor s;
						s.tri = static_cast<int>(b.of);
						std::copy(w[k], w[k] + 3, s.w);
						fine.spots.push_back(s);
					}
					mid[k] = it->second;
				}
				const auto add = [&](int x, int y, int z) {  // 0..2: corners, 3..5: middles
					Bit n;
					n.of = b.of;
					int i = 0;
					for (const int q : { x, y, z }) {
						n.p[i] = q < 3 ? b.p[q] : mid[q - 3];
						std::copy(q < 3 ? b.w[q] : w[q - 3], (q < 3 ? b.w[q] : w[q - 3]) + 3, n.w[i]);
						++i;
					}
					next.push_back(n);
				};
				if (cut == 0) {
					next.push_back(b);
				} else if (cut == 3) {
					add(0, 3, 5);
					add(3, 1, 4);
					add(5, 4, 2);
					add(3, 4, 5);
				} else {
					for (int k = 0; k < 3; ++k) {
						const int l = (k + 1) % 3, m = (k + 2) % 3;
						if (cut == 1 && mid[k] != 0xFFFFFFFF) {
							add(k, 3 + k, m);
							add(3 + k, l, m);
						} else if (cut == 2 && mid[k] == 0xFFFFFFFF) {
							// The corner opposite the whole side comes off, the rest is split the short way.
							add(3 + l, m, 3 + m);
							if (Length(at[b.p[k]] - at[mid[l]]) < Length(at[b.p[l]] - at[mid[m]])) {
								add(k, l, 3 + l);
								add(k, 3 + l, 3 + m);
							} else {
								add(k, l, 3 + m);
								add(l, 3 + l, 3 + m);
							}
						}
					}
				}
			}
			const bool done = cuts.empty();
			bits.swap(next);
			if (done) {
				break;
			}
		}
		// Children were added in the order of their parents, so they are sorted already.
		const auto n = fine.spots.size();
		fine.area.assign(n, 0.0f);
		fine.trisAt.assign(body.tris.size() + 1, 0);
		std::unordered_map<std::uint64_t, std::pair<float, int>> widths;  // and how many triangles share the side
		widths.reserve(bits.size() * 2);
		fine.aroundAt.assign(n + 1, 0);
		for (const auto& b : bits) {
			fine.tris.push_back({ { b.p[0], b.p[1], b.p[2] } });
			++fine.trisAt[b.of + 1];
			const float twice = Length(Cross(at[b.p[1]] - at[b.p[0]], at[b.p[2]] - at[b.p[0]]));
			for (int k = 0; k < 3; ++k) {
				const auto  a = b.p[k], c = b.p[(k + 1) % 3], o = b.p[(k + 2) % 3];
				const float cot = std::clamp(Dot(at[a] - at[o], at[c] - at[o]) / (std::max)(1e-12f, twice), 0.05f, 3.0f);
				auto& width = widths[(static_cast<std::uint64_t>((std::min)(a, c)) << 32) | (std::max)(a, c)];
				width.first += 0.5f * cot * Length(at[a] - at[c]);
				++width.second;
				fine.area[a] += twice / 6;
				++fine.aroundAt[a + 1];
			}
		}
		for (std::size_t i = 0; i + 1 < fine.trisAt.size(); ++i) {
			fine.trisAt[i + 1] += fine.trisAt[i];
		}
		for (std::size_t i = 0; i < n; ++i) {
			fine.aroundAt[i + 1] += fine.aroundAt[i];
			fine.area[i] = (std::max)(fine.area[i], 2e-8f);
		}
		fine.around.resize(fine.aroundAt.back());
		auto put = fine.aroundAt;
		for (std::uint32_t t = 0; t < fine.tris.size(); ++t) {
			for (const auto p : fine.tris[t].p) {
				fine.around[put[p]++] = t;
			}
		}
		// Head, body, hands and feet are separate meshes that only meet. Liquid crosses where they do.
		{
			constexpr float                                              reach = 0.004f;
			std::vector<std::uint32_t>                                   rim;
			std::vector<bool>                                            seen(n, false);
			std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
			const auto cell = [&](const Vec3& p, int x, int y, int z) {
				const auto part = [&](float v, int by) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v / reach)) + by + (1 << 20)) & 0x1FFFFF; };
				return part(p.x, x) << 42 | part(p.y, y) << 21 | part(p.z, z);
			};
			for (const auto& [side, width] : widths) {
				if (width.second == 1) {
					for (const auto i : { static_cast<std::uint32_t>(side >> 32), static_cast<std::uint32_t>(side) }) {
						if (!seen[i]) {
							seen[i] = true;
							rim.push_back(i);
						}
					}
				}
			}
			std::sort(rim.begin(), rim.end());
			const auto mesh = [&](std::uint32_t i) { return body.points[body.tris[static_cast<std::size_t>(fine.spots[i].tri)].p[0]].mesh; };
			for (const auto i : rim) {
				grid[cell(stands[i], 0, 0, 0)].push_back(i);
			}
			for (const auto i : rim) {
				std::uint32_t best = 0xFFFFFFFF;
				float         off = reach;
				for (int k = 0; k < 27; ++k) {
					if (const auto it = grid.find(cell(stands[i], k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1)); it != grid.end()) {
						for (const auto j : it->second) {
							if (const float d = Length(stands[i] - stands[j]); mesh(j) != mesh(i) && d < off) {
								off = d;
								best = j;
							}
						}
					}
				}
				if (best != 0xFFFFFFFF) {
					widths.try_emplace((static_cast<std::uint64_t>((std::min)(i, best)) << 32) | (std::max)(i, best), 0.0025f, 2);
				}
			}
		}
		fine.sidesAt.assign(n + 1, 0);
		for (const auto& [side, width] : widths) {
			++fine.sidesAt[(side >> 32) + 1];
			++fine.sidesAt[(side & 0xFFFFFFFF) + 1];
		}
		for (std::size_t i = 0; i < n; ++i) {
			fine.sidesAt[i + 1] += fine.sidesAt[i];
		}
		fine.sides.resize(fine.sidesAt.back());
		put = fine.sidesAt;
		for (const auto& [side, width] : widths) {
			const auto a = static_cast<std::uint32_t>(side >> 32), c = static_cast<std::uint32_t>(side);
			fine.sides[put[a]++] = { c, width.first };
			fine.sides[put[c]++] = { a, width.first };
		}
		for (std::size_t i = 0; i < n; ++i) {  // always in the same order, whatever the table did
			std::sort(fine.sides.begin() + fine.sidesAt[i], fine.sides.begin() + fine.sidesAt[i + 1], [](const auto& x, const auto& y) { return x.to < y.to; });
		}
		return fine;
	}

	void Film::Clear()
	{
		body = nullptr;
		wet.clear();
		drawn.clear();
		corners.clear();
		++serial;
		dried = 0;
		shed = taken = 0;
		wait = waited = 0;
		rest = 0;
	}

	void Film::Use(const Body& b)
	{
		if (body == &b && deep.size() == b.fine.spots.size()) {
			return;
		}
		const float gone = dried;
		Clear();
		dried = gone;
		body = &b;
		const auto n = b.fine.spots.size();
		deep.assign(n, 0.0f);
		age.assign(n, 0.0f);
		known.assign(n, 0);
		mark.assign(n, 0);
		at.assign(n, {});
		out.assign(n, {});
		push.assign(n, 0.0f);
		gives.assign(n, 0.0f);
		step = turn = 0;
	}

	float Film::Volume() const
	{
		double v = 0;
		for (const auto i : wet) {
			v += static_cast<double>(deep[i]) * body->fine.area[i];
		}
		return static_cast<float>(v);
	}

	float Film::Thickest() const
	{
		float most = 0;
		for (const auto i : wet) {
			most = (std::max)(most, deep[i]);
		}
		return most;
	}

	void Film::Move(const Body& from, const Body& to)
	{
		if (wet.empty() || body != &from) {
			return;
		}
		struct Was
		{
			std::uint32_t spot;
			float         volume, age;
		};
		std::vector<Was> was;
		for (const auto i : wet) {
			was.push_back({ i, deep[i] * from.fine.area[i], age[i] });
		}
		std::vector<Anchor> where;
		for (const auto& w : was) {
			where.push_back(from.fine.spots[w.spot]);
		}
		const int left = shed, in = taken;
		Use(to);
		shed = left;
		taken = in;
		for (std::size_t i = 0; i < was.size(); ++i) {
			const auto&   a = where[i];
			const int     tri = to.Find(from.keys[static_cast<std::size_t>(a.tri)]);
			std::uint32_t best = 0xFFFFFFFF;
			float         off = 0.3f;
			if (tri >= 0) {
				const auto& corner = to.tris[static_cast<std::size_t>(tri)].p;
				for (auto t = to.fine.trisAt[static_cast<std::size_t>(tri)]; t < to.fine.trisAt[static_cast<std::size_t>(tri) + 1]; ++t) {
					for (const auto p : to.fine.tris[t].p) {
						// A corner's own spot may hang on another triangle: then it is known by its number.
						const auto& s = to.fine.spots[p];
						float       w[3]{};
						if (s.tri == tri) {
							std::copy(s.w, s.w + 3, w);
						} else if (const auto* c = std::find(corner, corner + 3, p); c != corner + 3) {
							w[c - corner] = 1;
						} else {
							continue;
						}
						if (const float d = std::abs(w[0] - a.w[0]) + std::abs(w[1] - a.w[1]) + std::abs(w[2] - a.w[2]); d < off) {
							off = d;
							best = p;
						}
					}
				}
			}
			if (best == 0xFFFFFFFF) {
				dried += was[i].volume;  // it came off with what he took off
			} else {
				Pour(best, was[i].volume, was[i].age);
			}
		}
	}

	void Film::Place(std::uint32_t i, const Bodies& bodies)
	{
		if (known[i] != step) {
			known[i] = step;
			bodies.Where(body->fine.spots[i], at[i], out[i]);
		}
	}

	void Film::Pour(std::uint32_t i, float volume, float old)
	{
		if (volume <= 0) {
			return;
		}
		const float more = volume / body->fine.area[i];
		if (deep[i] <= 0) {
			wet.push_back(i);
			age[i] = old;
		} else {
			age[i] += (old - age[i]) * more / (more + deep[i]);
		}
		deep[i] += more;
	}

	bool Film::Lay(int tri, const Vec3& p, float radius, float volume, const Bodies& bodies)
	{
		if (tri < 0 || static_cast<std::size_t>(tri) >= body->tris.size()) {
			return false;
		}
		// The nearest spot of that triangle, and from there outwards over the skin.
		const auto&   fine = body->fine;
		std::uint32_t first = fine.tris[fine.trisAt[static_cast<std::size_t>(tri)]].p[0];
		float         best = 1e9f;
		for (auto t = fine.trisAt[static_cast<std::size_t>(tri)]; t < fine.trisAt[static_cast<std::size_t>(tri) + 1]; ++t) {
			for (const auto i : fine.tris[t].p) {
				Place(i, bodies);
				if (const float d = Length(at[i] - p); d < best) {
					best = d;
					first = i;
				}
			}
		}
		radius = (std::max)(radius, best + 0.0005f);
		static thread_local std::vector<std::uint32_t> some;
		static thread_local std::vector<float>         share;
		++turn;
		some.assign(1, first);
		mark[first] = turn;
		for (std::size_t k = 0; k < some.size() && some.size() < 400; ++k) {
			for (auto s = fine.sidesAt[some[k]]; s < fine.sidesAt[some[k] + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (mark[j] == turn) {
					continue;
				}
				mark[j] = turn;
				Place(j, bodies);
				if (Length(at[j] - p) < radius) {
					some.push_back(j);
				}
			}
		}
		float all = 0;
		share.clear();
		for (const auto i : some) {
			const float x = Length(at[i] - p) / radius;
			share.push_back(fine.area[i] * (std::max)(0.02f, 1 - x * x));
			all += share.back();
		}
		for (std::size_t k = 0; k < some.size(); ++k) {
			Pour(some[k], volume * share[k] / all, 0);
		}
		return true;
	}

	float Film::Under(int tri) const
	{
		if (tri < 0 || static_cast<std::size_t>(tri) >= body->tris.size()) {
			return 0;
		}
		const auto& p = body->tris[static_cast<std::size_t>(tri)].p;
		return (deep[p[0]] + deep[p[1]] + deep[p[2]]) / 3;
	}

	void Film::TakeIn(std::vector<Thread>& liquid, const Fluid& f, const Bodies& bodies, float dt)
	{
		const float full = Heaviest(f);
		for (auto& t : liquid) {
			const auto n = t.Segments();
			if (n == 0 || t.held[0] || t.held[1] || t.feeding || t.hangs) {
				continue;
			}
			const float all = t.TotalVolume();
			float       rate = 0;  // a second
			if (t.bead && n == 2) {
				const float under = Under(t.touch[1].shape);
				if (t.leaving) {
					// Once it is off the thick part it is a drop like any other.
					t.leaving = under > 0.3f * full || t.age < 0.5f;
				} else if (under > 0.15f * full) {
					rate = 5 * (std::min)(1.0f, under / full);  // it runs into a puddle and is part of it
				}
				if (all > kPuddle && t.touch[1].grown >= 1) {
					rate = (std::max)(rate, 3 * (all - kPuddle) / all);
				}
			} else if (n > 2 && t.age > 0.5f && static_cast<std::size_t>(t.Touching()) == n + 1) {
				// A strand that has come to lie on the skin sinks into a layer, the quicker the runnier.
				float quick = 0;
				for (const auto& c : t.touch) {
					quick = (std::max)(quick, Length(c.slide));
				}
				rate = quick < 0.03f ? std::clamp(8 / f.skin, 0.3f, 2.0f) : 0.0f;
			}
			if (rate <= 0) {
				continue;
			}
			float share = 1 - std::exp(-rate * dt);
			if (all * (1 - share) < 4e-8f) {
				share = 1;
			}
			bool ok = true;
			for (std::size_t s = 0; s < n; ++s) {
				const auto  k = t.bead ? 1 : s;
				const float some = t.volume[s] * share;
				const Vec3  p = t.bead ? t.pos[1] : (t.pos[s] + t.pos[s + 1]) * 0.5f;
				// A drop spreads until the layer is about as thick as the skin can hold.
				const float r = t.bead ? (std::max)(t.PointRadius(1), std::sqrt(all / (3.14f * 0.8f * full)) / 1.3f) : t.Radius(s);
				if (Lay(t.touch[k].shape, p, (std::max)({ 1.3f * r, 0.6f * t.len[s], 0.0045f }), some, bodies)) {
					t.volume[s] -= some;
				} else {
					ok = false;
				}
			}
			if (share >= 1 && ok) {
				t.volume.clear();  // all of it
				++taken;
			}
		}
		std::erase_if(liquid, [](const Thread& t) { return t.volume.empty(); });
	}

	void Film::Flow(const Fluid& f, const Vec3& g, float dt)
	{
		const auto& fine = body->fine;
		const float full = Heaviest(f);
		const float edge = 0.22f * full;              // a dry spot is only covered by more than this
		const float stays = 0.5f * (std::min)(f.coat, 0.3f * full);  // and this much stays behind for good
		const float ease = dt / (3 * f.skin);
		// Pressure: the weight of the layer on the skin, less if it hangs under it, and surface tension.
		// That is higher where skin or liquid bulge and lower in a crease, so creases fill up.
		for (const auto i : near_) {
			float curl = 0, bump = 0;
			for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
				const auto& side = fine.sides[s];
				if (known[side.to] != step) {
					continue;
				}
				const Vec3  way = at[side.to] - at[i];
				const float w = side.width / (std::max)(3e-4f, Length(way));
				curl += w * Dot(out[side.to] - out[i], way);
				bump += w * (deep[side.to] - deep[i]);
			}
			const float a = 1 / fine.area[i];
			push[i] = -f.density * Dot(g, out[i]) * deep[i] + f.surfaceTension * std::clamp((curl - bump) * a, -400.0f, 400.0f);
			gives[i] = 0;
		}
		struct Move
		{
			std::uint32_t from, to;
			float         volume;
		};
		static thread_local std::vector<Move> moves;
		moves.clear();
		for (const auto i : wet) {
			const float has = deep[i] - stays;
			if (has <= 0) {
				continue;
			}
			for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
				const auto& side = fine.sides[s];
				const auto  j = side.to;
				const Vec3  way = at[j] - at[i];
				const float l = (std::max)(3e-4f, Length(way));
				const float drive = (f.density * Dot(g, way) + push[i] - push[j]) / l;
				float some = 0;
				if (drive > 0 && (deep[j] >= kNothing || (deep[i] >= edge && wet.size() < kRoom))) {
					// Flow grows with the third power of the thickness: thick places run, a thin rest hardly moves.
					some = drive * has * has * has * ease * side.width;
				}
				if (deep[i] > 3 * full && deep[j] < deep[i]) {  // it does not pile up on one spot, whatever the shape there
					some = (std::max)(some, 0.15f * (deep[i] - (std::max)(3 * full, deep[j])) * fine.area[i]);
				}
				if (some > 0) {
					moves.push_back({ i, j, some });
					gives[i] += some;
				}
			}
		}
		for (auto& m : moves) {
			const float most = 0.4f * (deep[m.from] - stays) * fine.area[m.from];
			m.volume *= gives[m.from] > most ? most / gives[m.from] : 1.0f;
		}
		for (const auto& m : moves) {
			const float old = age[m.from];
			deep[m.from] -= m.volume / fine.area[m.from];
			Pour(m.to, m.volume, old);
		}
	}

	void Film::Drip(std::vector<Thread>& liquid, std::size_t most, const Fluid& f, const Bodies& bodies, const Vec3& g, float dt)
	{
		wait -= dt;
		if (wait > 0 || liquid.size() >= most) {
			return;
		}
		// Where it is thickest compared with what the skin holds there: least on the underside, most on top.
		const auto& fine = body->fine;
		const float full = Heaviest(f), pull = (std::max)(1e-3f, Length(g));
		float         worst = 1;
		std::uint32_t where = 0xFFFFFFFF;
		for (const auto i : wet) {
			const float hangs = Dot(out[i], g) / pull;  // 1: under him, -1: on top
			if (known[i] != step) {
				continue;
			}
			const float over = deep[i] / (full * (hangs > 0 ? 1 - 0.35f * hangs : 1 - 1.5f * hangs));
			if (over > worst) {
				worst = over;
				where = i;
			}
		}
		if (where == 0xFFFFFFFF) {
			return;
		}
		// The liquid around it gathers into one drop. A thin layer stays.
		static thread_local std::vector<std::uint32_t> some;
		const float   reach = 0.011f, low = 0.45f * full;
		++turn;
		some.assign(1, where);
		mark[where] = turn;
		float volume = 0;
		for (std::size_t k = 0; k < some.size(); ++k) {
			for (auto s = fine.sidesAt[some[k]]; s < fine.sidesAt[some[k] + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (mark[j] != turn && deep[j] > low && Length(at[j] - at[where]) < reach) {
					mark[j] = turn;
					some.push_back(j);
				}
			}
		}
		for (const auto i : some) {
			volume += (deep[i] - low) * fine.area[i];
		}
		if (volume < 6e-8f) {
			return;
		}
		const float part = (std::min)(1.0f, 1.2e-6f / volume);
		for (const auto i : some) {
			deep[i] -= part * (deep[i] - low);
		}
		volume *= part;
		Thread      drop = MakeDrop(at[where], bodies.Moved(fine.spots[where].tri) * (1 / (std::max)(1e-4f, frame)), volume);
		const float r = drop.BallRadius();
		for (auto& p : drop.pos) {
			p += out[where] * (0.6f * r);
		}
		drop.spray = true;  // it does not splash
		drop.leaving = true;
		liquid.push_back(std::move(drop));
		++shed;
		wait = 0.05f;
	}

	void Film::Update(std::vector<Thread>& liquid, std::size_t most, const Fluid& f, const Bodies& bodies, const Vec3& g, float dt)
	{
		if (!bodies.Skin()) {
			return;
		}
		Use(*bodies.Skin());
		// It creeps, and what is drawn is kept in terms of the skin under it. So a big one takes its
		// steps every second or third frame, and nobody can tell.
		waited += dt;
		if (--rest > 0) {
			return;
		}
		frame = dt;
		dt = waited;
		waited = 0;
		rest = 1 + (std::min)(3, static_cast<int>(wet.size() / 4000));
		++step;
		if (f.puddle > 0) {
			TakeIn(liquid, f, bodies, dt);
		}
		if (wet.empty()) {
			return Prepare(bodies);
		}
		++step;
		near_.clear();
		for (const auto i : wet) {
			for (auto s = body->fine.sidesAt[i]; s <= body->fine.sidesAt[i + 1]; ++s) {
				const auto j = s < body->fine.sidesAt[i + 1] ? body->fine.sides[s].to : i;
				if (known[j] != step) {
					known[j] = step;
					near_.push_back(j);
				}
			}
		}
		constexpr int each = 256;
		Jobs::Run((static_cast<int>(near_.size()) + each - 1) / each, [&](int b) {
			for (auto k = static_cast<std::size_t>(b) * each; k < (std::min)(near_.size(), static_cast<std::size_t>(b + 1) * each); ++k) {
				const auto i = near_[k];
				bodies.Where(body->fine.spots[i], at[i], out[i]);
			}
		});
		Flow(f, g, dt);
		Drip(liquid, most, f, bodies, g, dt);

		// Nearly more than can be drawn: what has been there longest dries first.
		float old = 1e9f;
		if (wet.size() > kRoom) {
			static thread_local std::vector<float> ages;
			ages.clear();
			for (const auto i : wet) {
				ages.push_back(age[i]);
			}
			const auto at_ = ages.begin() + static_cast<std::ptrdiff_t>(kRoom * 9 / 10);
			std::nth_element(ages.begin(), at_, ages.end());
			old = *at_;
		}
		for (const auto i : wet) {
			age[i] += dt;
			float gone = age[i] > old ? deep[i] * (std::min)(1.0f, 3 * dt) + 2e-5f * dt : 0.0f;
			if (const float over = age[i] - f.stay; over > 0) {
				gone = (std::max)(gone, deep[i] * (std::min)(1.0f, dt / (std::max)(dt, kDry - over)));
			}
			if (deep[i] - gone < (age[i] > old ? 10 * kNothing : kNothing)) {
				gone = deep[i];
			}
			dried += gone * body->fine.area[i];
			deep[i] -= gone;
		}
		std::erase_if(wet, [&](std::uint32_t i) {
			if (deep[i] <= 0) {
				deep[i] = 0;
				return true;
			}
			return false;
		});
		Prepare(bodies);
	}

	void Film::Wet(std::vector<float>& until, std::vector<int>& by, float when) const
	{
		if (!body || until.size() != body->tris.size()) {
			return;
		}
		for (const auto i : wet) {
			if (deep[i] > 5e-5f) {
				const auto t = static_cast<std::size_t>(body->fine.spots[i].tri);
				if (until[t] <= when) {
					by[t] = -1;
				}
				until[t] = (std::max)(until[t], when + 0.5f);
			}
		}
	}

	void Film::Prepare(const Bodies& bodies)
	{
		const auto had = drawn.size();
		drawn.clear();
		made.clear();
		if (body && !wet.empty() && bodies.Skin() == body) {
			++turn;
			list.clear();
			sorted.assign(wet.begin(), wet.end());
			std::sort(sorted.begin(), sorted.end());  // the same order each frame, whatever got wet when
			const auto& fine = body->fine;
			const auto add = [&](std::uint32_t j) {
				if (mark[j] != turn && list.size() < kSpots) {
					mark[j] = turn;
					list.push_back(j);
				}
			};
			for (const auto i : sorted) {
				add(i);
			}
			// And two rows around it, so that it can thin out to nothing.
			std::size_t from = 0;
			for (int row = 0; row < 2; ++row) {
				const auto to = list.size();
				for (; from < to; ++from) {
					const auto i = list[from];
					for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
						add(fine.sides[s].to);
					}
				}
			}
			number.resize(mark.size());
			for (std::size_t k = 0; k < list.size(); ++k) {
				number[list[k]] = static_cast<std::uint16_t>(k);
			}
			for (const auto i : list) {
				for (auto a = fine.aroundAt[i]; a < fine.aroundAt[i + 1]; ++a) {
					const auto& t = fine.tris[fine.around[a]];
					// Once for each triangle: by its lowest corner. All three must be there.
					if (i != (std::min)({ t.p[0], t.p[1], t.p[2] }) || mark[t.p[0]] != turn || mark[t.p[1]] != turn || mark[t.p[2]] != turn ||
						made.size() >= kTriangles * 3) {
						continue;
					}
					for (const auto p : t.p) {
						made.push_back(number[p]);
					}
				}
			}
			drawn.resize(list.size());
			const auto spread = [&](const auto& work) {
				constexpr int each = 256;
				Jobs::Run((static_cast<int>(list.size()) + each - 1) / each, [&](int b) {
					for (auto k = static_cast<std::size_t>(b) * each; k < (std::min)(list.size(), static_cast<std::size_t>(b + 1) * each); ++k) {
						work(k, list[k]);
					}
				});
			};
			// Evened out a little for the eye: it is worked out in spots, but should not look like it.
			const auto even = [&](const std::vector<float>& from, std::vector<float>& to, std::uint32_t i) {
				float sum = 0, all = 0;
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					if (const auto j = fine.sides[s].to; mark[j] == turn) {
						sum += from[j];
					}
					++all;
				}
				to[i] = all > 0 ? 0.5f * from[i] + 0.5f * sum / all : from[i];
			};
			spread([&](std::size_t, std::uint32_t i) {
				even(deep, push, i);
				if (known[i] != step) {
					bodies.Where(fine.spots[i], at[i], out[i]);
				}
			});
			spread([&](std::size_t, std::uint32_t i) { even(push, gives, i); });
			const auto high = [&](std::uint32_t i) { return 0.00025f + 1.4f * (std::min)(gives[i], 0.004f); };
			spread([&](std::size_t k, std::uint32_t i) {
				// It leans the way its surface slopes: the plane that fits the thickness beside it best.
				const Vec3 x_ = Cross(out[i], std::abs(out[i].z) < 0.8f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
				const Vec3 e = x_ * (1 / (std::max)(1e-6f, Length(x_))), q = Cross(out[i], e);
				float      aa = 0, ab = 0, bb = 0, ah = 0, bh = 0;
				bool       rim = false;
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					const auto j = fine.sides[s].to;
					if (mark[j] == turn) {
						const Vec3  way = at[j] - at[i];
						const float a = Dot(way, e), b = Dot(way, q), more = gives[j] - gives[i];
						const float w = 1 / (1e-8f + a * a + b * b);
						aa += w * a * a;
						ab += w * a * b;
						bb += w * b * b;
						ah += w * a * more;
						bh += w * b * more;
					} else {
						rim = true;
					}
				}
				const float det = aa * bb - ab * ab;
				Vec3        n = out[i];
				if (det > 1e-3f) {
					n = n - (e * (ah * bb - bh * ab) + q * (bh * aa - ah * ab)) * (1.6f / det);
				}
				n = n * (1 / (std::max)(1e-6f, Length(n)));
				const Pose p = bodies.Settled(fine.spots[i].tri);
				auto&      d = drawn[k];
				d.tri = fine.spots[i].tri;
				d.at = p.ToLocal(at[i] + out[i] * high(i));
				d.out = p.ToLocal(p.a + n);
				const float x = gives[i];
				d.solid = rim ? 0.0f : (std::min)(1.0f, x / 1.2e-4f) * (0.6f + 0.4f * (std::min)(1.0f, x / 6e-4f));
			});
		}
		if (made != corners || had != drawn.size()) {
			corners = made;
			++serial;
		}
	}
}
