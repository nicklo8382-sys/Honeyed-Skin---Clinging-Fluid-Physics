#include "core/Film.h"

#include "core/BodyShape.h"
#include "core/Jobs.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace hs
{
	namespace
	{
		constexpr float kFinest = 0.0045f;  // m: sides of the skin longer than this are cut in two
		constexpr float kWorn = 0.008f;     // m: clothing and armour. Its big flat triangles cut as fine as skin took
		                                    // most of the time a clothed body needs to be read
		constexpr float kNarrow = 0.0028f;  // m: and on fingers and the shaft, where an edge has less room
		constexpr float kNothing = 2e-6f;   // m: thinner than this is dry
		constexpr float kDry = 6.0f;        // s that drying takes at the end
		constexpr float kFull = 0.93f;      // no new skin is covered when more than this of what can be drawn is in use
		constexpr float kSeen = 4.5e-5f;    // m: thinner than this is not drawn
		constexpr float kPuddle = 2.5e-6f;  // m3: what a drop on skin has above this spreads out

		// How thick a layer can get before it runs off as a drop.
		float Heaviest(const Fluid& f) { return (std::max)(0.2f, f.puddle) * std::clamp(0.35f * f.grip / (f.density * 9.81f), 0.0008f, 0.0035f); }
		// And how much of it stays behind when the rest runs off.
		float Stays(const Fluid& f)
		{
			const float full = Heaviest(f), thin = 0.5f * (std::min)(f.coat, 0.3f * full);
			return thin + (0.55f * full - thin) * f.coating;
		}
	}

	namespace
	{
		// A table from a side of a triangle (its two points as one number) to something. The standard one
		// took most of the time it takes to make the finer skin.
		template <class V>
		struct Table
		{
			std::vector<std::uint64_t> keys;
			std::vector<V>             values;
			std::size_t                used = 0;
			int                        shift = 64;

			static constexpr std::uint64_t kNone = ~0ull;

			void Room(std::size_t a_most)
			{
				std::size_t size = 64;
				shift = 58;
				while (size < a_most * 2) {
					size *= 2;
					--shift;
				}
				keys.assign(size, kNone);
				values.assign(size, V{});
				used = 0;
			}
			std::pair<V*, bool> Add(std::uint64_t a_key, const V& a_value)
			{
				if ((used + 1) * 2 > keys.size()) {
					Table bigger;
					bigger.Room(keys.size());
					for (std::size_t i = 0; i < keys.size(); ++i) {
						if (keys[i] != kNone) {
							bigger.Add(keys[i], values[i]);
						}
					}
					*this = std::move(bigger);
				}
				auto i = static_cast<std::size_t>((a_key * 0x9E3779B97F4A7C15ull) >> shift);
				while (keys[i] != kNone && keys[i] != a_key) {
					i = (i + 1) & (keys.size() - 1);
				}
				const bool fresh = keys[i] == kNone;
				if (fresh) {
					keys[i] = a_key;
					values[i] = a_value;
					++used;
				}
				return { &values[i], fresh };
			}
			template <class F>
			void Each(F&& a_do) const
			{
				for (std::size_t i = 0; i < keys.size(); ++i) {
					if (keys[i] != kNone) {
						a_do(keys[i], values[i]);
					}
				}
			}
		};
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
		std::vector<char> worn(body.points.size(), 0);
		for (std::size_t i = 0; i < body.points.size(); ++i) {
			worn[i] = body.points[i].worn;
		}
		std::vector<char> narrow(body.points.size(), 0);
		for (const auto& t : body.tris) {
			if (t.region == Region::kShaft || t.region == Region::kFinger) {
				for (const auto p : t.p) {
					narrow[p] = 1;
				}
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
			Table<std::uint32_t> cuts;
			cuts.Room(bits.size());
			next.clear();
			for (const auto& b : bits) {
				std::uint32_t mid[3];
				float         w[3][3];
				int           cut = 0;
				for (int k = 0; k < 3; ++k) {
					const auto a = b.p[k], c = b.p[(k + 1) % 3];
					mid[k] = 0xFFFFFFFF;
					if (Length(at[a] - at[c]) <= (narrow[a] && narrow[c] ? kNarrow : worn[a] && worn[c] ? kWorn : kFinest)) {
						continue;
					}
					++cut;
					for (int i = 0; i < 3; ++i) {
						w[k][i] = 0.5f * (b.w[k][i] + b.w[(k + 1) % 3][i]);
					}
					const auto [it, fresh] = cuts.Add((static_cast<std::uint64_t>((std::min)(a, c)) << 32) | (std::max)(a, c), static_cast<std::uint32_t>(at.size()));
					if (fresh) {
						narrow.push_back(narrow[a] && narrow[c]);
						worn.push_back(worn[a] && worn[c]);
						at.push_back((at[a] + at[c]) * 0.5f);
						stands.push_back((stands[a] + stands[c]) * 0.5f);
						Anchor s;
						s.tri = static_cast<int>(b.of);
						std::copy(w[k], w[k] + 3, s.w);
						fine.spots.push_back(s);
					}
					mid[k] = *it;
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
			const bool done = cuts.used == 0;
			bits.swap(next);
			if (done) {
				break;
			}
		}
		// Numbered in the order the triangles use them: neighbours lie close together in memory too.
		{
			std::vector<std::uint32_t> to(fine.spots.size(), 0xFFFFFFFF);
			std::uint32_t              next_ = 0;
			for (auto& b : bits) {
				for (auto& p : b.p) {
					if (to[p] == 0xFFFFFFFF) {
						to[p] = next_++;
					}
					p = to[p];
				}
			}
			for (auto& t : to) {
				t = t == 0xFFFFFFFF ? next_++ : t;  // points no triangle uses
			}
			std::vector<Anchor> spots(fine.spots.size());
			std::vector<Vec3>   at_(at.size()), stands_(at.size());
			for (std::size_t i = 0; i < to.size(); ++i) {
				spots[to[i]] = fine.spots[i];
				at_[to[i]] = at[i];
				stands_[to[i]] = stands[i];
			}
			fine.spots.swap(spots);
			at.swap(at_);
			stands.swap(stands_);
			fine.corner.assign(to.begin(), to.begin() + static_cast<std::ptrdiff_t>(body.points.size()));
		}
		// Children were added in the order of their parents, so they are sorted already.
		const auto n = fine.spots.size();
		fine.area.assign(n, 0.0f);
		fine.trisAt.assign(body.tris.size() + 1, 0);
		Table<std::pair<float, int>> widths;  // and how many triangles share the side
		widths.Room(bits.size() * 2);
		fine.aroundAt.assign(n + 1, 0);
		for (const auto& b : bits) {
			fine.tris.push_back({ { b.p[0], b.p[1], b.p[2] } });
			++fine.trisAt[b.of + 1];
			const float twice = Length(Cross(at[b.p[1]] - at[b.p[0]], at[b.p[2]] - at[b.p[0]]));
			for (int k = 0; k < 3; ++k) {
				const auto  a = b.p[k], c = b.p[(k + 1) % 3], o = b.p[(k + 2) % 3];
				const float cot = std::clamp(Dot(at[a] - at[o], at[c] - at[o]) / (std::max)(1e-12f, twice), 0.05f, 3.0f);
				auto& width = *widths.Add((static_cast<std::uint64_t>((std::min)(a, c)) << 32) | (std::max)(a, c), {}).first;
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
			widths.Each([&](std::uint64_t side, const std::pair<float, int>& width) {
				if (width.second == 1) {
					for (const auto i : { static_cast<std::uint32_t>(side >> 32), static_cast<std::uint32_t>(side) }) {
						if (!seen[i]) {
							seen[i] = true;
							rim.push_back(i);
						}
					}
				}
			});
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
					widths.Add((static_cast<std::uint64_t>((std::min)(i, best)) << 32) | (std::max)(i, best), { 0.0025f, 2 });
					if (off < 0.001f && i < best) {
						fine.twins.push_back({ i, best });
					}
				}
			}
		}
		fine.sidesAt.assign(n + 1, 0);
		widths.Each([&](std::uint64_t side, const std::pair<float, int>&) {
			++fine.sidesAt[(side >> 32) + 1];
			++fine.sidesAt[(side & 0xFFFFFFFF) + 1];
		});
		for (std::size_t i = 0; i < n; ++i) {
			fine.sidesAt[i + 1] += fine.sidesAt[i];
		}
		fine.sides.resize(fine.sidesAt.back());
		put = fine.sidesAt;
		widths.Each([&](std::uint64_t side, const std::pair<float, int>& width) {
			const auto a = static_cast<std::uint32_t>(side >> 32), c = static_cast<std::uint32_t>(side);
			fine.sides[put[a]++] = { c, width.first };
			fine.sides[put[c]++] = { a, width.first };
		});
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
		pieces.clear();
		++turns;
		ranOff = 0;
		pairs.clear();
		look = 0;
		strung = 0;
		pressed = 0;
		++serial;
		dried = 0;
		shed = taken = 0;
		wait = waited = crowd = shake = 0;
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
		hue.assign(n, Hue{});
		known.assign(n, 0);
		mark.assign(n, 0);
		at.assign(n, {});
		out.assign(n, {});
		push.assign(n, 0.0f);
		runs.assign(n, 0.0f);
		gives.assign(n, 0.0f);
		cover.assign(n, 0.0f);
		cover2.assign(n, 0.0f);
		sheen.assign(n, 0.0f);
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
			if (body->fine.area[i] >= 1e-6f) {  // not the slivers: a hair of liquid stands tall on one
				most = (std::max)(most, deep[i]);
			}
		}
		return most;
	}

	void Film::Undress(const Bodies& bodies)
	{
		bool some_ = false;
		for (const auto i : wet) {
			if (deep[i] > 0 && bodies.Gone(body->fine.spots[i].tri)) {
				dried += deep[i] * body->fine.area[i];
				deep[i] = 0;
				some_ = true;
			}
		}
		if (some_) {  // not drawn again until it is worked out anew
			drawn.clear();
			pieces.clear();
			++serial;
			++turns;
		}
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
			Hue           hue;
		};
		std::vector<Was> was;
		for (const auto i : wet) {
			was.push_back({ i, deep[i] * from.fine.area[i], age[i], hue[i] });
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
				const auto&         q = to.tris[static_cast<std::size_t>(tri)].p;
				const std::uint32_t corner[3] = { to.fine.corner[q[0]], to.fine.corner[q[1]], to.fine.corner[q[2]] };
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
				pouring = was[i].hue;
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
			hue[i] = pouring;
		} else {
			age[i] += (old - age[i]) * more / (more + deep[i]);
			hue[i] = Hue::Mixed(hue[i], deep[i], pouring, more);
		}
		deep[i] += more;
	}

	float Film::Lay(int tri, const Vec3& a, const Vec3& b, float radius, float volume, float deepest, const Bodies& bodies)
	{
		if (volume <= 0 || tri < 0 || static_cast<std::size_t>(tri) >= body->tris.size()) {
			return 0;
		}
		const Vec3  along = b - a;
		const float ll = Dot(along, along);
		const auto  off = [&](const Vec3& p) {
			const float x = ll > 1e-12f ? std::clamp(Dot(p - a, along) / ll, 0.0f, 1.0f) : 0.0f;
			return Length(p - a - along * x);
		};
		// The nearest spot of that triangle, and from there outwards over the skin.
		const auto&   fine = body->fine;
		std::uint32_t first = fine.tris[fine.trisAt[static_cast<std::size_t>(tri)]].p[0];
		float         best = 1e9f;
		for (auto t = fine.trisAt[static_cast<std::size_t>(tri)]; t < fine.trisAt[static_cast<std::size_t>(tri) + 1]; ++t) {
			for (const auto i : fine.tris[t].p) {
				Place(i, bodies);
				if (const float d = off(at[i]); d < best) {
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
		for (std::size_t k = 0; k < some.size() && some.size() < 1500; ++k) {
			for (auto s = fine.sidesAt[some[k]]; s < fine.sidesAt[some[k] + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (mark[j] == turn) {
					continue;
				}
				mark[j] = turn;
				Place(j, bodies);
				if (off(at[j]) < radius) {
					some.push_back(j);
				}
			}
		}
		// Thickest in the middle, and never deeper than the skin can hold anywhere: a scrap of skin that
		// hangs together with nothing would otherwise take a whole drop.
		float all = 0;
		share.clear();
		for (const auto i : some) {
			const float x = off(at[i]) / radius, w = 1 - x * x;
			const bool  room = deep[i] < deepest && (deep[i] > 0 || crowd < kFull);
			share.push_back(room ? fine.area[i] * (std::max)(0.01f, w * w) : 0.0f);
			all += share.back();
		}
		if (all <= 0) {
			return 0;
		}
		float laid = 0;
		for (std::size_t k = 0; k < some.size(); ++k) {
			if (share[k] > 0) {
				const float v = (std::min)(volume * share[k] / all, (deepest - deep[some[k]]) * fine.area[some[k]]);
				Pour(some[k], v, 0);
				laid += v;
			}
		}
		return laid;
	}

	float Film::Under(int tri) const
	{
		if (tri < 0 || static_cast<std::size_t>(tri) >= body->tris.size()) {
			return 0;
		}
		const auto& p = body->tris[static_cast<std::size_t>(tri)].p;
		const auto& c = body->fine.corner;
		return (deep[c[p[0]]] + deep[c[p[1]]] + deep[c[p[2]]]) / 3;
	}

	void Film::TakeIn(std::vector<Thread>& liquid, bool crowded, const Fluid& f, const Bodies& bodies, float dt)
	{
		const float full = Heaviest(f), puddle = kPuddle * (1 + 2 * f.beading + f.hold / 30);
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
					// It is helped to run off (see Bodies). One that still has not got away in five seconds
					// lies where there is no slope, and runs back in.
					t.leaving = (under > 0.3f * full && t.age < 5.0f) || t.age < 0.5f;
				} else if (under > 0.15f * full) {
					rate = 5 * (std::min)(1.0f, under / full);  // it runs into a puddle and is part of it
				}
				if (all > puddle && t.touch[1].grown >= 1) {
					rate = (std::max)(rate, 3 * (all - puddle) / all);
				}
				if (crowded && t.warm > 2 && !t.leaving) {
					rate = (std::max)(rate, 3.0f);
				}
			} else if (n > 2 && t.age > 0.5f && static_cast<std::size_t>(t.Touching()) == n + 1) {
				// A strand that has come to lie on the skin sinks into a layer, the quicker the runnier.
				float quick = 0;
				for (const auto& c : t.touch) {
					quick = (std::max)(quick, Length(c.slide));
				}
				rate = quick < 0.03f ? std::clamp(8 / f.skin, 0.3f, 2.0f) : 0.0f;
			}
			// One far longer than its liquid's strings would be, most of it lying on him: on skin that is
			// a run, and a run belongs to the layer. It goes in quickly, sliding or not.
			if (!t.bead && n > 2 && t.age > 0.5f && t.TotalLength() > 1.5f * f.reach && static_cast<std::size_t>(t.Touching()) * 10 >= (n + 1) * 7) {
				rate = (std::max)(rate, 3.0f);
			}
			if (rate <= 0) {
				continue;
			}
			float share = 1 - std::exp(-rate * dt);
			if (all * (1 - share) < 4e-8f) {
				share = 1;
			}
			// A drop spreads until the layer is about as thick as the skin can hold. Along a strand the
			// layer is as wide as the finer skin can still show with a smooth edge.
			const float wide = t.bead ? (std::max)(1.3f * t.PointRadius(1), std::sqrt(all / (3.14f * 0.5f * full))) : 0;
			float       left = 0;
			pouring = t.hue;
			for (std::size_t s = 0; s < n; ++s) {
				const float some = t.volume[s] * share;
				if (t.bead) {
					t.volume[s] -= Lay(t.touch[1].shape, t.pos[1], t.pos[1], wide, some, 3 * full, bodies);
				} else if (t.touch[s].shape >= 0) {  // only where it lies on him
					t.volume[s] -= Lay(t.touch[s].shape, t.pos[s], t.pos[s + 1], (std::max)(1.8f * t.Radius(s), 0.007f), some, 3 * full, bodies);
				}
				t.volume[s] = (std::max)(t.volume[s], 1e-13f);  // rounding must not take it below nothing
				left += t.volume[s];
			}
			if (left < 0.02f * all) {
				dried += left;     // what rounding leaves over
				t.volume.clear();  // all of it
				++taken;
			}
		}
		std::erase_if(liquid, [](const Thread& t) { return t.volume.empty(); });
	}

	// Two liquids that lie side by side do not stay apart: each gives the other a little of itself, by
	// how much of each there is and how strongly each colours (Hue::Mixed). A few times a second is enough.
	void Film::Blend(float a_dt)
	{
		mixWait += a_dt;
		if (mixTime <= 0 || mixWait < 0.2f) {
			return;
		}
		const float share = std::clamp(mixWait / mixTime, 0.0f, 0.5f);
		mixWait = 0;
		if (!body) {
			return;
		}
		const auto& fine = body->fine;
		for (const auto i : wet) {
			if (deep[i] <= 0) {
				continue;
			}
			for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (j <= i || deep[j] <= 0 || hue[i] == hue[j]) {
					continue;  // (each pair once)
				}
				const float va = deep[i] * fine.area[i], vb = deep[j] * fine.area[j], goes = share * (std::min)(va, vb);
				const Hue   a = hue[i], b = hue[j];
				hue[i] = Hue::Mixed(a, va - goes, b, goes);
				hue[j] = Hue::Mixed(b, vb - goes, a, goes);
			}
		}
	}

	void Film::Flow(const Fluid& f, const Vec3& gAll, float dt)
	{
		Blend(dt);
		const auto& fine = body->fine;
		const Vec3  g = gAll;
		const auto  G = [&](std::uint32_t a_spot) { return turned ? turned->Pull(fine.spots[a_spot].tri, gAll) : gAll; };
		const float full = Heaviest(f);
		const float edge = (0.22f + 0.6f * f.beading) * full;  // a dry spot is only covered by more than this
		const float stays = Stays(f);                          // and this much stays behind
		const float ease = 2 * dt / (3 * f.skin) * (1 - 0.6f * f.coating);
		const float still = f.hold / (1 + (std::max)(0.0f, shake - 0.5f));  // moving about sets it off
		// (Twice as quick as in earnest: beside drops that run, a thin layer would seem to stand still.)
		// Pressure: the weight of the layer on the skin, less if it hangs under it, and surface tension.
		// That is higher where skin or liquid bulge and lower in a crease, so creases fill up.
		constexpr std::size_t each = 512;
		const auto            split = [&](const std::vector<std::uint32_t>& what, const auto& work) {
			Jobs::Run(static_cast<int>((what.size() + each - 1) / each), [&](int b) {
				const auto first = static_cast<std::size_t>(b) * each;
				work(static_cast<std::size_t>(b), first, (std::min)(what.size(), first + each));
			});
		};
		split(near_, [&](std::size_t, std::size_t from, std::size_t to) {
			for (std::size_t k = from; k < to; ++k) {
				const auto i = near_[k];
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
				push[i] = -f.density * Dot(G(i), out[i]) * deep[i] + f.surfaceTension * std::clamp((curl - bump) * a, -400.0f, 400.0f);
				gives[i] = 0;
			}
		});
		if (moves.size() * each < wet.size()) {
			moves.resize((wet.size() + each - 1) / each);
		}
		const auto wetBefore = wet.size();  // Pour adds to it
		split(wet, [&](std::size_t b, std::size_t first, std::size_t last) {
			auto& mine = moves[b];
			mine.clear();
			for (std::size_t k = first; k < last; ++k) {
				const auto i = wet[k];
				const float has = deep[i] - stays;
				const bool  draws = f.beading > 0 && deep[i] < 1.2f * edge;  // thin places are drawn into thick ones
				if (has <= 0 && !draws) {
					continue;
				}
				const float dry = Dryness(f, age[i]), warm = 1 + 4 * f.warming * (1 - std::exp(-age[i] / 20));
				// Clots: patches a few millimetres across that hardly let go of what runs into them, so
				// it stands up there in lumps while the rest runs on.
				const bool  clot = f.lumpy > 0 && ((i >> 3) * 2654435761u >> 24) < 80;
				const float own = ease * warm / (1 + 30 * dry * dry) * (clot ? 1 - 0.94f * f.lumpy : 1.0f);
				runs[i] = (std::max)(0.0f, runs[i] - dt);
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					const auto& side = fine.sides[s];
					const auto  j = side.to;
					const Vec3  way = at[j] - at[i];
					const float l = (std::max)(3e-4f, Length(way));
					const float drive = (f.density * Dot(G(i), way) + push[i] - push[j]) / l;
					float some = 0;
					if (drive > 0 && deep[j] < 4 * full && (deep[j] >= kNothing || (deep[i] >= edge && crowd < kFull)) && has > 0 &&
						(still <= 0 || drive * deep[i] > still * (runs[i] > 0 ? 0.2f : 1.0f))) {
						// Flow grows with the third power of the thickness: thick places run, a thin rest hardly moves.
						some = drive * has * has * has * own * side.width;
						if (still > 0) {
							runs[i] = 1.5f;
						}
					}
					if (deep[i] > 3 * full && deep[j] < deep[i]) {  // it does not pile up on one spot, whatever the shape there
						some = (std::max)(some, 0.15f * (deep[i] - (std::max)(3 * full, deep[j])) * fine.area[i]);
					}
					// Two thick patches that touch run into one, the more the better it holds together: a
					// thin spot with thick ones on three sides or more lies in a notch between them, and fills.
					if (f.together > 0 && deep[i] > edge && deep[j] < 0.6f * deep[i] && has > 0) {
						int thick_ = 0;
						for (auto s2 = fine.sidesAt[j]; s2 < fine.sidesAt[j + 1]; ++s2) {
							thick_ += deep[fine.sides[s2].to] > edge;
						}
						if (thick_ >= 3) {
							some = (std::max)(some, 0.6f * f.together * dt * (deep[i] - deep[j]) * fine.area[i]);
						}
					}
					if (draws && deep[j] > deep[i]) {
						some = (std::max)(some, 1.5f * f.beading * dt * (deep[j] - deep[i]) * fine.area[i]);
					}
					if (some > 0) {
						mine.push_back({ i, j, some });
						gives[i] += some;
					}
				}
			}
			for (auto& m : mine) {  // no spot gives more than it has
				const float most = 0.4f * (f.beading > 0 ? deep[m.from] : (std::max)(0.0f, deep[m.from] - stays)) * fine.area[m.from];
				m.volume *= gives[m.from] > most ? most / gives[m.from] : 1.0f;
			}
		});
		for (std::size_t b = 0; b * each < wetBefore; ++b) {
			for (const auto& m : moves[b]) {
				const float old = age[m.from];
				deep[m.from] -= m.volume / fine.area[m.from];
				pouring = hue[m.from];
				Pour(m.to, m.volume, old);
				if (still > 0) {
					runs[m.to] = (std::max)(runs[m.to], 1.0f);  // it takes what lies in front of it along
				}
			}
		}
		// Where two meshes meet, the two spots in one place stand as deep as each other.
		for (const auto& pair : fine.twins) {
			const auto a = pair[0], b = pair[1];
			if (known[a] != step || known[b] != step || (deep[a] < kNothing && deep[b] < kNothing)) {
				continue;
			}
			const auto  hi = deep[a] > deep[b] ? a : b, lo = hi == a ? b : a;
			const float level = (deep[a] * fine.area[a] + deep[b] * fine.area[b]) / (fine.area[a] + fine.area[b]);
			const float volume = (deep[hi] - level) * fine.area[hi];
			if (volume > 0 && deep[hi] - deep[lo] > 0.02f * deep[hi]) {
				const float old = age[hi];
				deep[hi] = level;
				pouring = hue[hi];
				Pour(lo, volume, old);
			}
		}
		// Its own weight beats any stickiness once it lies thick: what is above twice what the skin
		// holds runs on to the spot below, a share each step, and nothing stands higher than three times
		// that. With nowhere lower to go it runs off him.
		const float top = 2 * full, most_ = 3 * full, pull = (std::max)(1e-3f, Length(g));
		for (std::size_t k = 0, n = wet.size(); k < n; ++k) {
			const auto i = wet[k];
			if (deep[i] <= top) {
				continue;
			}
			if (Dot(out[i], G(i)) > 0.3f * pull) {  // what hangs under him drips instead, but no thicker than this
				if (deep[i] > most_) {
					ranOff += (deep[i] - most_) * fine.area[i];
					deep[i] = most_;
				}
				continue;
			}
			std::uint32_t down = 0xFFFFFFFF, thin = 0xFFFFFFFF;
			float         steepest = 0.05f * pull, thinnest = top;
			for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (known[j] != step || (deep[j] < kNothing && crowd >= kFull)) {
					continue;
				}
				const Vec3  way = at[j] - at[i];
				const float slope = Dot(G(i), way) / (std::max)(3e-4f, Length(way));
				if (slope > steepest) {
					steepest = slope;
					down = j;
				}
				if (deep[j] < thinnest) {
					thinnest = deep[j];
					thin = j;
				}
			}
			const auto to = down != 0xFFFFFFFF ? down : thin;
			if (to != 0xFFFFFFFF) {
				const float goes = (deep[i] > most_ ? deep[i] - most_ : 0.0f) + 0.35f * ((std::min)(deep[i], most_) - top);
				deep[i] -= goes;
				pouring = hue[i];
				Pour(to, goes * fine.area[i], age[i]);
			} else if (deep[i] > most_) {
				ranOff += (deep[i] - most_) * fine.area[i];
				deep[i] = most_;
			}
		}
	}

	float Film::Gather(std::uint32_t where, float reach, float low, float part, float most, float least)
	{
		const auto& fine = body->fine;
		++turn;
		some.assign(1, where);
		mark[where] = turn;
		float volume = (std::max)(0.0f, deep[where] - low) * fine.area[where];
		gathered = hue[where];
		for (std::size_t k = 0; k < some.size(); ++k) {
			for (auto s = fine.sidesAt[some[k]]; s < fine.sidesAt[some[k] + 1]; ++s) {
				const auto j = fine.sides[s].to;
				if (mark[j] != turn && known[j] == step && Length(at[j] - at[where]) < reach) {
					mark[j] = turn;
					some.push_back(j);
					volume += (std::max)(0.0f, deep[j] - low) * fine.area[j];
				}
			}
		}
		if (volume <= least) {
			return 0;
		}
		part = (std::min)(part, most / volume);
		float got = 0;
		for (const auto j : some) {
			if (deep[j] > low) {
				const float less = part * (deep[j] - low);
				deep[j] -= less;
				got += less * fine.area[j];
			}
		}
		return got;
	}

	void Film::Feed(std::vector<Thread>& liquid, const Fluid& f, const Bodies& bodies, const Vec3& g, float dt)
	{
		const auto& fine = body->fine;
		const float full = Heaviest(f), low = (std::max)(0.3f * full, 1.1f * Stays(f)), pull = (std::max)(1e-3f, Length(g));
		for (auto& t : liquid) {
			if (!t.Rooted(0) && !t.Rooted(1)) {
				continue;
			}
			float fed = 0;
			for (const int e : { 0, 1 }) {
				if (!t.Rooted(e) || static_cast<std::size_t>(t.root[e].tri) >= body->tris.size()) {
					continue;
				}
				// The spot nearest to where it hangs, and the thickest one around that.
				Vec3 here, way;
				bodies.Where(t.root[e], here, way);
				std::uint32_t nearest = 0xFFFFFFFF;
				float         off = 1e9f;
				const auto    tri = static_cast<std::size_t>(t.root[e].tri);
				for (auto k = fine.trisAt[tri]; k < fine.trisAt[tri + 1]; ++k) {
					for (const auto p : fine.tris[k].p) {
						if (known[p] != step) {
							known[p] = step;
							bodies.Where(fine.spots[p], at[p], out[p]);
						}
						if (const float d = Length(at[p] - here); d < off) {
							off = d;
							nearest = p;
						}
					}
				}
				if (nearest == 0xFFFFFFFF) {
					continue;
				}
				const bool  bridge = t.held[0] && t.held[1];
				// The longer it has grown, the less still comes: it thins out before it lets go.
				const float room = std::clamp(1.25f - 1.5f * (bridge ? Length(t.pos.back() - t.pos[0]) : t.TotalLength()) / (std::max)(0.01f, f.reach), 0.0f, 1.0f);
				// Between two skins it stays a thread: an end takes no more once it is as thick as the rest.
				const std::size_t last_ = e ? t.Segments() - 1 : 0;
				const bool        fat = bridge && t.Radius(last_) > (std::max)(5e-4f, 1.15f * std::sqrt(t.TotalVolume() / (3.14159f * (std::max)(1e-4f, t.TotalLength()))));
				// (Gather leaves the spots it looked at in "some". Not called, that list was still the one of an
				// earlier call: of another body, after the people had changed, with numbers past the end of
				// this one's. That crashed 0.9.52 in a scene.)
				some.clear();
				const float got = room > 0 && !fat ? Gather(nearest, 0.012f, low, 1 - std::exp(-dt * room * (bridge ? 0.5f : 1.5f)), 1.5e-6f * dt * room) : 0.0f;
				if (got > 0) {
					t.hue = Hue::Mixed(t.hue, t.TotalVolume(), gathered, got);
				}
				t.volume[e ? t.Segments() - 1 : 0] += got;
				fed += got;
				// It goes where most of the liquid goes, slowly.
				Vec3  middle;
				float all = 0;
				for (const auto j : some) {
					const float w = (std::max)(0.0f, deep[j] - low) * fine.area[j] * (1 + (std::max)(0.0f, Dot(out[j], bodies.Pull(fine.spots[j].tri, g)) / pull));
					middle += at[j] * w;
					all += w;
				}
				if (all > 0 && got > 0) {
					const Vec3 to = here + (middle * (1 / all) - here) * (1 - std::exp(-dt * 2));
					auto       best = nearest;
					for (const auto j : some) {
						best = Length(at[j] - to) < Length(at[best] - to) ? j : best;
					}
					bodies.On(fine.spots[best].tri, to, t.root[e]);
				}
				// Nothing more comes, and it is only a stump: it goes back into the layer.
				if (!bridge && fed < 2e-9f * dt && t.age > 0.2f) {
					const std::size_t n = t.Segments();
					const bool        lies = static_cast<std::size_t>(t.Touching()) + 1 >= n;
					if (t.TotalLength() < 0.04f || n < 2) {  // a stump goes back in, it does not stand there as a rod
						float      share = 1 - std::exp(-dt * 3);
						const float has = t.TotalVolume();
						share = has * (1 - share) < 1e-8f ? 1.0f : share;
						pouring = t.hue;
						const float in = Lay(t.root[e].tri, here, here, 0.006f, has * share, 3 * full, bodies);
						for (float& v : t.volume) {
							v = (std::max)(v * (1 - in / has), 1e-13f);
						}
						if (t.TotalVolume() < 0.02f * has || t.TotalVolume() < 1e-10f) {
							dried += t.TotalVolume();  // what rounding leaves over
							t.volume.clear();
							break;
						}
					} else if (lies && t.age > 1) {
						t.held[e] = false;  // it has come to lie on him: like any other from now on
						t.root[e].tri = -1;
					}
				}
			}
		}
		std::erase_if(liquid, [](const Thread& t) { return t.volume.empty(); });
	}

	// Skin pressed on a thick patch squashes it: what does not fit in the gap goes on to the other skin
	// and out to the sides. A share of the thick spots is looked at each time, in turn.
	void Film::Press(std::vector<Thread>& liquid, const Fluid& f, const Bodies& bodies)
	{
		const auto& fine = body->fine;
		// A loose drop caught between two skins does not stand there on edge: it goes into the layer.
		int looked_ = 0;
		for (auto& t : liquid) {
			if (!t.bead || t.Segments() != 2 || t.touch[1].shape < 0 || static_cast<std::size_t>(t.touch[1].shape) >= body->tris.size() || looked_++ >= 20) {
				continue;
			}
			Vec3   on, out_;
			Anchor there;
			bodies.Where({ t.touch[1].shape, { 0.34f, 0.33f, 0.33f } }, on, out_);
			if (!bodies.Facing(t.pos[1], out_, 2 * t.BallRadius() + 0.002f, there, t.touch[1].shape)) {
				continue;
			}
			const float has = t.TotalVolume();
			pouring = t.hue;
			const float in = Lay(t.touch[1].shape, t.pos[1], t.pos[1], 2.5f * t.BallRadius(), has, 3 * Heaviest(f), bodies);
			if (in >= 0.98f * has) {
				dried += has - in;
				t.volume.clear();
				++pressed;
			} else if (in > 0) {
				for (float& v : t.volume) {
					v = (std::max)(v * (1 - in / has), 1e-13f);
				}
			}
		}
		std::erase_if(liquid, [](const Thread& t) { return t.volume.empty(); });
		static thread_local std::vector<std::uint32_t> thick;
		thick.clear();
		for (const auto i : wet) {
			if (deep[i] > 2.5e-4f && known[i] == step) {
				thick.push_back(i);
			}
		}
		for (int n = 0; n < 48 && !thick.empty(); ++n) {
			const auto i = thick[(pressedAt += 7919) % thick.size()];
			Anchor     there;
			if (deep[i] <= 2.5e-4f || !bodies.Facing(at[i], out[i], deep[i] + 0.002f, there, static_cast<int>(fine.spots[i].tri))) {
				continue;
			}
			Vec3 on, way;
			bodies.Where(there, on, way);
			const float gap = (std::max)(0.0f, Dot(on - at[i], out[i]));
			const float fits = (std::max)(1.5e-4f, 0.5f * gap);  // enough stays to pull strings when the skins part
			if (deep[i] <= fits) {
				continue;
			}
			const float volume = (deep[i] - fits) * fine.area[i], old = age[i];
			deep[i] = fits;
			++pressed;
			pouring = hue[i];
			// Over a patch of the other skin, not on to one spot of it: that stood up as a spike.
			const float over = static_cast<std::size_t>(there.tri) < body->tris.size() ? Lay(there.tri, on, on, 0.006f, 0.4f * volume, 3 * Heaviest(f), bodies) : 0.0f;
			const auto sides = fine.sidesAt[i + 1] - fine.sidesAt[i];
			if (sides == 0) {
				Pour(i, volume - over, old);
				continue;
			}
			for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
				Pour(fine.sides[s].to, (volume - over) / static_cast<float>(sides), old);
			}
		}
	}

	void Film::Bridge(std::vector<Thread>& liquid, std::size_t most, const Fluid& f, const Bodies& bodies, float dt)
	{
		if (f.sticky <= 0) {
			pairs.clear();
			return;
		}
		constexpr float touching = 0.006f, parted = 0.010f, seen_ = 8e-5f;
		const float     apart = 0.007f + 0.02f * (1 - f.sticky);  // between one string and the next
		std::erase_if(pairs, [&](Pair& p) {
			for (const auto i : { p.a, p.b }) {
				if (known[i] != step) {
					known[i] = step;
					bodies.Where(body->fine.spots[i], at[i], out[i]);
				}
			}
			const float gap = Length(at[p.a] - at[p.b]);
			p.age = gap < touching ? 0 : p.age + dt;
			if (gap < parted) {
				return p.age > 1 || (deep[p.a] < seen_ && deep[p.b] < seen_);
			}
			if (gap > 0.12f || p.age > 0.6f || liquid.size() >= most) {
				return true;
			}
			const float each = (0.1f + 0.3f * f.sticky) * 1e-6f;
			const float low = 0.3f * seen_;
			const float volume = Gather(p.a, 0.007f, low, 0.5f, each, 1.2e-8f) + Gather(p.b, 0.007f, low, 0.5f, each, 1.2e-8f);
			if (volume <= 0) {
				return true;
			}
			Thread t = MakeThread(at[p.a], at[p.b], volume, 4);
			t.hue = Hue::Mixed(hue[p.a], 1, hue[p.b], 1);
			t.held[0] = t.held[1] = true;
			t.root[0] = body->fine.spots[p.a];
			t.root[1] = body->fine.spots[p.b];
			t.spray = true;
			t.thick = 0.7f + 0.6f * static_cast<float>(strung % 7) / 6;  // no two break together
			liquid.push_back(std::move(t));
			++strung;
			return true;
		});
		look -= dt;
		if (look > 0) {
			return;
		}
		look = 0.08f;
		// Wet spots sorted into small boxes, so each only looks at those close by.
		static thread_local std::vector<std::pair<std::uint64_t, std::uint32_t>> boxed;
		const auto box = [&](const Vec3& p, int x, int y, int z) {
			const auto c = [&](float v, int d) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(v / touching)) + d + (1 << 20)) & 0x1FFFFF; };
			return c(p.x, x) << 42 | c(p.y, y) << 21 | c(p.z, z);
		};
		boxed.clear();
		for (const auto i : wet) {
			if (deep[i] > seen_ && known[i] == step) {
				boxed.emplace_back(box(at[i], 0, 0, 0), i);
			}
		}
		std::sort(boxed.begin(), boxed.end());
		const std::size_t skip = 1 + boxed.size() / 3000;
		for (std::size_t k = static_cast<std::size_t>(turn) % skip; k < boxed.size() && pairs.size() < 160; k += skip) {
			const auto i = boxed[k].second;
			bool       room = true;
			for (const auto& p : pairs) {
				room = room && Length(at[p.a] - at[i]) > apart && Length(at[p.b] - at[i]) > apart;
			}
			if (!room) {
				continue;
			}
			float         best = touching;
			std::uint32_t with = i;
			for (int c = 0; c < 27; ++c) {
				const auto key = box(at[i], c % 3 - 1, c / 3 % 3 - 1, c / 9 - 1);
				for (auto it = std::lower_bound(boxed.begin(), boxed.end(), std::pair{ key, 0u }); it != boxed.end() && it->first == key; ++it) {
					const auto  j = it->second;
					const Vec3  d = at[j] - at[i];
					const float l = Length(d);
					// Two skins that face each other, not the two sides of an ear.
					if (l < best && Dot(out[i], out[j]) < -0.3f && Dot(d, out[i]) > -0.001f && Dot(d, out[j]) < 0.001f) {
						best = l;
						with = j;
					}
				}
			}
			if (with != i) {
				pairs.push_back({ i, with });
			}
		}
		// Dry skin that touches wet skin counts as well. Only a few are looked at each time.
		for (int n = 0; n < 48 && !boxed.empty() && pairs.size() < 160; ++n) {
			const auto i = boxed[(looked += 7919) % boxed.size()].second;
			bool       room = true;
			for (const auto& p : pairs) {
				room = room && Length(at[p.a] - at[i]) > apart && Length(at[p.b] - at[i]) > apart;
			}
			Anchor there;
			if (!room || !bodies.Facing(at[i], out[i], touching, there, static_cast<int>(body->fine.spots[i].tri))) {
				continue;
			}
			const auto&   fine = body->fine;
			const auto    tri = static_cast<std::size_t>(there.tri);
			std::uint32_t with = i;
			float         best = 2 * touching;
			for (auto t = fine.trisAt[tri]; t < fine.trisAt[tri + 1]; ++t) {
				for (const auto j : fine.tris[t].p) {
					Place(j, bodies);
					if (const float l = Length(at[j] - at[i]); l < best) {
						best = l;
						with = j;
					}
				}
			}
			if (with != i) {
				pairs.push_back({ i, with });
			}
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
		static thread_local std::vector<Vec3> roots;
		roots.clear();
		for (const auto& t : liquid) {
			for (const int e : { 0, 1 }) {
				if (t.Rooted(e)) {
					roots.push_back(e ? t.pos.back() : t.pos[0]);
				}
			}
		}
		float         worst = 1;
		std::uint32_t where = 0xFFFFFFFF;
		for (const auto i : wet) {
			const float hangs = Dot(out[i], bodies.Pull(fine.spots[i].tri, g)) / pull;  // 1: under him, -1: on top
			if (known[i] != step) {
				continue;
			}
			bool fed = false;
			for (const auto& r : roots) {
				fed = fed || Length(r - at[i]) < 0.016f;  // that already runs down a string
			}
			if (fed) {
				continue;
			}
			const float over = deep[i] / (full * (hangs > 0 ? 1 - 0.35f * hangs : 1 - 1.5f * hangs) * (1 + f.hold / (f.density * pull * full) * (runs[i] > 0 ? 0.3f : 1.0f)) * (1 + 0.8f * f.coating));
			if (over > worst) {
				worst = over;
				where = i;
			}
		}
		if (where == 0xFFFFFFFF) {
			return;
		}
		// The liquid around it gathers into one drop, or into the start of a string. A thin layer stays.
		const bool  string = Dot(out[where], bodies.Pull(fine.spots[where].tri, g)) > 0.35f * pull && roots.size() < 40 && std::fmod(0.618034f * static_cast<float>(shed % 1000) + 0.5f, 1.0f) < f.hanging;
		const float volume = Gather(where, 0.011f, (std::max)(0.45f * full, 1.1f * Stays(f)), 1.0f, string ? 0.6e-6f : 1.2e-6f, 6e-8f);
		if (volume <= 0) {
			return;
		}
		const Vec3 goes = bodies.Moved(fine.spots[where].tri) * (1 / (std::max)(1e-4f, frame));
		wait = 0.05f;
		++shed;
		if (string) {
			const Vec3 from = at[where] + out[where] * 0.0003f;
			Thread     t = MakeThread(from, from + g * (0.005f / pull) + out[where] * 0.002f, volume, 2, goes, goes);
			t.hue = gathered;
			t.held[1] = false;
			t.root[0] = fine.spots[where];
			t.spray = true;
			for (auto& c : t.touch) {
				c.wait = 60;  // or it lies down on the skin beside it
			}
			liquid.push_back(std::move(t));
			++strung;
			return;
		}
		Thread      drop = MakeDrop(at[where], goes, volume);
		drop.hue = gathered;
		const float r = drop.BallRadius();
		for (auto& p : drop.pos) {
			p += out[where] * (0.6f * r);
		}
		drop.spray = true;  // it does not splash
		drop.leaving = true;
		liquid.push_back(std::move(drop));
	}

	void Film::Update(std::vector<Thread>& liquid, std::size_t most, bool crowded, const Fluid& f, const Bodies& bodies, const Vec3& g, float dt)
	{
		if (!bodies.Skin()) {
			return;
		}
		Use(*bodies.Skin());
		turned = &bodies;
		// It creeps, and what is drawn is kept in terms of the skin under it. So a big one takes its
		// steps every second or third frame, and nobody can tell.
		waited += dt;
		if (--rest > 0) {
			return;
		}
		frame = dt;
		shake += (bodies.Quickest() / (std::max)(1e-3f, dt) - shake) * 0.3f;
		dt = waited;
		waited = 0;
		rest = 1 + (std::min)(3, static_cast<int>(wet.size() / 4000));
		++step;
		if (f.puddle > 0) {
			TakeIn(liquid, crowded, f, bodies, dt);
		}
		if (soak.volume > 0) {  // liquid that comes out of him straight on to the skin there
			// What the skin there can't take yet waits for it to run on: it comes out as fast as it is
			// carried away, and none of it is dropped out of sight.
			pouring = soak.hue;
			soak.volume -= Lay(soak.tri, soak.at, soak.at, 0.012f, soak.volume, 0.006f, bodies);
			soak.volume = (std::max)(0.0f, soak.volume);
		}
		if (wet.empty()) {
			++step;
			Feed(liquid, f, bodies, g, dt);
			if (wet.empty()) {
				return Prepare(f, bodies);
			}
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
		settled = Thickest();  // before anything new lands on it
		Feed(liquid, f, bodies, g, dt);
		Bridge(liquid, most, f, bodies, dt);
		Press(liquid, f, bodies);
		Drip(liquid, most, f, bodies, g, dt);

		// Nearly more than can be drawn: what has been there longest dries first.
		float old = 1e9f;
		if (crowd > 0.85f) {
			static thread_local std::vector<float> ages;
			ages.clear();
			for (const auto i : wet) {
				ages.push_back(age[i]);
			}
			const auto at_ = ages.begin() + static_cast<std::ptrdiff_t>(static_cast<float>(ages.size()) * std::clamp(0.9f - 0.6f * (crowd - 0.85f), 0.5f, 0.9f));
			std::nth_element(ages.begin(), at_, ages.end());
			old = *at_;
		}
		const float rest_ = f.drying > 0 ? 6e-5f + 6e-5f * f.drying : 0.0f;  // the mark it leaves: thin, but thick enough to see
		for (const auto i : wet) {
			age[i] += dt;
			float gone = age[i] > old ? deep[i] * (std::min)(1.0f, 2 * dt) + 2e-5f * dt : 0.0f;
			// Dry, but for a mark that takes as long again to go.
			const float past = age[i] - f.stay;
			if (past > f.stay) {
				gone = (std::max)(gone, deep[i] * (std::min)(1.0f, dt / (std::max)(dt, kDry - past + f.stay)));
			} else if (past > 0) {
				gone = (std::max)(gone, (deep[i] - rest_) * (std::min)(1.0f, dt / (std::max)(dt, kDry - past)));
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
		Prepare(f, bodies);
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

	// One piece of the mesh holds kSpots spots and kTriangles triangles. More than that goes on to the
	// next piece; a spot on the border between two is in both.
	std::size_t Film::Split()
	{
		std::size_t n = 0;
		const auto  next = [&]() -> Piece& {
			if (n == built.size()) {
				built.emplace_back();
				if (!spare.empty()) {  // room that was made before
					built.back() = std::move(spare.back());
					spare.pop_back();
				}
			}
			built[n].spots.clear();
			built[n].corners.clear();
			return built[n++];
		};
		if (sorted.size() <= kSpots && made.size() <= kTriangles * 3) {  // all in the first, as they are
			if (!made.empty()) {
				auto& p = next();
				p.spots.resize(sorted.size());
				for (std::size_t i = 0; i < p.spots.size(); ++i) {
					p.spots[i] = static_cast<std::uint32_t>(i);
				}
				p.corners.resize(made.size());
				for (std::size_t i = 0; i < made.size(); ++i) {
					p.corners[i] = static_cast<std::uint16_t>(made[i]);
				}
			}
		} else {
			inPiece.assign(sorted.size(), 0);
			own.resize(sorted.size());
			Piece* p = nullptr;
			for (std::size_t k = 0; k + 2 < made.size(); k += 3) {
				if (!p || p->corners.size() + 3 > kTriangles * 3 || p->spots.size() + 3 > kSpots) {
					p = &next();
				}
				for (std::size_t c = k; c < k + 3; ++c) {
					const auto g = made[c];
					if (inPiece[g] != n) {
						inPiece[g] = static_cast<std::uint32_t>(n);
						own[g] = static_cast<std::uint16_t>(p->spots.size());
						p->spots.push_back(g);
					}
					p->corners.push_back(own[g]);
				}
			}
		}
		Keep(n);
		return n;
	}

	void Film::Show()
	{
		if (shown.turns != turns) {
			drawn.swap(shown.drawn);
			pieces.swap(shown.pieces);
			shown.turns = turns;
		}
		shown.use = use;
		shown.stretched = stretched;
	}

	void Film::Keep(std::size_t n)
	{
		while (built.size() > n) {
			spare.push_back(std::move(built.back()));
			built.pop_back();
		}
	}

	void Film::Prepare(const Fluid& f, const Bodies& bodies)
	{
		const auto had = drawn.size();
		drawn.clear();
		made.clear();
		Keep(0);
		crowd = 0;
		if (body && !wet.empty() && bodies.Skin() == body) {
			++turn;
			list.clear();
			const auto& fine = body->fine;
			const auto  add = [&](std::uint32_t j) {
				if (mark[j] != turn) {
					mark[j] = turn;
					list.push_back(j);
				}
			};
			for (const auto i : wet) {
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
			listed.resize(mark.size());
			for (const auto i : list) {
				listed[i] = turn;
			}
			const auto now = turn;
			// In order of their numbers: quicker to go through, and the same each time.
			bits.assign((mark.size() + 63) / 64, 0);
			for (const auto i : list) {
				bits[i >> 6] |= 1ull << (i & 63);
			}
			list.clear();
			for (std::size_t w = 0; w < bits.size(); ++w) {
				for (auto b = bits[w]; b; b &= b - 1) {
					list.push_back(static_cast<std::uint32_t>(w * 64 + static_cast<std::size_t>(std::countr_zero(b))));
				}
			}
			const auto spread = [&](const auto& what, const auto& work) {
				constexpr int each = 256;
				Jobs::Run((static_cast<int>(what.size()) + each - 1) / each, [&](int b) {
					for (auto k = static_cast<std::size_t>(b) * each; k < (std::min)(what.size(), static_cast<std::size_t>(b + 1) * each); ++k) {
						work(k, what[k]);
					}
				});
			};
			// Evened out for the eye: it is worked out in spots, but its edge should not follow them.
			const float most = 1.8f * (std::max)(Heaviest(f), 0.0015f);
			const auto  even = [&](const std::vector<float>& a, std::vector<float>& b, std::uint32_t i) {
				float sum = 0, all = 0;
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					if (const auto j = fine.sides[s].to; mark[j] == turn) {
						sum += (std::min)(a[j], most);
					}
					++all;
				}
				const float own = (std::min)(a[i], most);
				b[i] = all > 0 ? 0.2f * own + 0.8f * sum / all : own;
			};
			spread(list, [&](std::size_t, std::uint32_t i) { even(deep, gives, i); });
			spread(list, [&](std::size_t, std::uint32_t i) { even(gives, push, i); });
			// Its outline is not taken from the thickness, which jumps from one spot of skin to the next
			// and so draws a saw-tooth. It is taken from how covered each spot is, blurred three times:
			// that rounds off over several spots. Thin liquid counts for a third, as a sheen around it.
			spread(list, [&](std::size_t, std::uint32_t i) {
				cover[i] = std::clamp((deep[i] - 1.5e-4f) / 2.5e-4f, 0.0f, 1.0f);
				sheen[i] = std::clamp(deep[i] / 1e-4f, 0.0f, 1.0f);
			});
			const auto blur = [&](const std::vector<float>& a, std::vector<float>& b, std::uint32_t i) {
				float sum = 0, all = 0;
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					if (const auto j = fine.sides[s].to; mark[j] == turn) {
						sum += a[j];
					}
					++all;
				}
				b[i] = all > 0 ? 0.34f * a[i] + 0.66f * sum / all : a[i];
			};
			spread(list, [&](std::size_t, std::uint32_t i) { blur(cover, cover2, i); });
			spread(list, [&](std::size_t, std::uint32_t i) { blur(cover2, cover, i); });
			spread(list, [&](std::size_t, std::uint32_t i) { blur(cover, cover2, i); });
			spread(list, [&](std::size_t, std::uint32_t i) { blur(sheen, cover, i); });
			spread(list, [&](std::size_t, std::uint32_t i) { cover2[i] = (std::max)(cover2[i], 0.3f * cover[i]); });

			// What can be seen of it. Should there be more than can be drawn, the thinnest goes first.
			constexpr std::size_t each_ = 1024;
			number.resize(mark.size());
			float                 least = kSeen;
			const auto            room = static_cast<std::size_t>(std::clamp(use, 1, (std::max)(1, (std::min)(have, kPieces))));
			const std::size_t     fit = Film::kSpots * room * 85 / 100;  // the rest is for the row outside
			depths.clear();
			for (const auto i : list) {
				if (push[i] > kSeen) {
					depths.push_back(push[i]);
				}
			}
			crowd = static_cast<float>(depths.size()) / static_cast<float>(fit);
			if (depths.size() > fit) {
				const auto at_ = depths.begin() + static_cast<std::ptrdiff_t>(depths.size() - fit);
				std::nth_element(depths.begin(), at_, depths.end());
				least = *at_;
			}
			for (int go = 0; go < 12; ++go, least = 1.5f * least + 2e-5f) {
				made.clear();
				sorted.clear();
				++turn;
				const auto parts = (list.size() + each_ - 1) / each_;
				if (seen.size() < parts) {
					seen.resize(parts);
				}
				Jobs::Run(static_cast<int>(parts), [&](int b) {
					auto& mine = seen[static_cast<std::size_t>(b)];
					mine.clear();
					const auto depth = [&](std::uint32_t q) { return listed[q] == now ? push[q] : 0.0f; };
					for (auto k = static_cast<std::size_t>(b) * each_; k < (std::min)(list.size(), static_cast<std::size_t>(b + 1) * each_); ++k) {
						const auto i = list[k];
						for (auto a = fine.aroundAt[i]; a < fine.aroundAt[i + 1]; ++a) {
							const auto& p = fine.tris[fine.around[a]].p;
							if (i == (std::min)({ p[0], p[1], p[2] }) && (depth(p[0]) > least || depth(p[1]) > least || depth(p[2]) > least)) {
								mine.push_back(fine.around[a]);  // once: by its lowest corner
							}
						}
					}
				});
				for (std::size_t b = 0; b < parts; ++b) {
					for (const auto t : seen[b]) {
						for (const auto q : fine.tris[t].p) {
							if (mark[q] != turn) {
								mark[q] = turn;
								number[q] = static_cast<std::uint32_t>(sorted.size());
								sorted.push_back(q);
							}
							made.push_back(number[q]);
						}
					}
				}
				const auto  takes = Split();
				const float all = static_cast<float>(room);
				crowd = (std::max)({ crowd, static_cast<float>(sorted.size()) / (kSpots * all), static_cast<float>(made.size()) / (3.0f * kTriangles * all), takes > room ? static_cast<float>(takes) / all : 0.0f });
				if (takes <= room) {
					break;
				}
			}
			if (built.size() > room) {
				sorted.clear();
				made.clear();
				Keep(0);
			}
			const float less = least > kSeen ? least - kSeen : 0;  // thinned evenly, or the cut would show
			const auto  depth = [&](std::uint32_t i) { return listed[i] == now ? (std::max)(0.0f, push[i] - less) : 0.0f; };
			drawn.resize(sorted.size());
			spread(sorted, [&](std::size_t, std::uint32_t i) {
				gives[i] = depth(i);
				if (known[i] != step) {
					bodies.Where(fine.spots[i], at[i], out[i]);
				}
			});
			spread(sorted, [&](std::size_t k, std::uint32_t i) {
				// It leans the way its surface slopes: the plane that fits the thickness beside it best.
				const Vec3 x_ = Cross(out[i], std::abs(out[i].z) < 0.8f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 });
				const Vec3 e = x_ * (1 / (std::max)(1e-6f, Length(x_))), q = Cross(out[i], e);
				// As dry as the freshest liquid that touches it: beside wet liquid an edge stays wet.
				float      aa = 0, ab = 0, bb = 0, ah = 0, bh = 0, old = deep[i] > 0 ? age[i] : 1e9f;
				for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
					const auto j = fine.sides[s].to;
					if (deep[j] > kSeen) {
						old = (std::min)(old, age[j]);
					}
					if (mark[j] != turn) {
						continue;
					}
					const Vec3  way = at[j] - at[i];
					const float a = Dot(way, e), b = Dot(way, q), more = gives[j] - gives[i];
					const float w = 1 / (1e-8f + a * a + b * b);
					aa += w * a * a;
					ab += w * a * b;
					bb += w * b * b;
					ah += w * a * more;
					bh += w * b * more;
				}
				const float det = aa * bb - ab * ab;
				Vec3        n = out[i];
				if (det > 1e-3f) {
					// Steeper towards the edge, where liquid is round.
					const float round = 1.6f + 2.2f * (1 - (std::min)(1.0f, gives[i] / 6e-4f));
					n = n - (e * (ah * bb - bh * ab) + q * (bh * aa - ah * ab)) * (round / det);
				}
				n = n * (1 / (std::max)(1e-6f, Length(n)));
				const Pose p = bodies.Settled(fine.spots[i].tri);
				auto&      d = drawn[k];
				d.tri = fine.spots[i].tri;
				d.at = p.ToLocal(at[i] + out[i] * (0.00025f + 1.4f * gives[i]));
				d.out = p.ToLocal(p.a + n);
				d.deep = listed[i] == now ? 0.001f * cover2[i] : 0.0f;  // as BuildSpot takes it: 1 mm is all of the texture
				d.dry = old < 1e8f ? DryLook(f, old) : 1.0f;
				d.hue = hue[i];
				if (deep[i] <= 0) {  // a spot of the rim: the colour of the liquid beside it, or the layer would fade to another colour at its edge
					for (auto s = fine.sidesAt[i]; s < fine.sidesAt[i + 1]; ++s) {
						if (deep[fine.sides[s].to] > 0) {
							d.hue = hue[fine.sides[s].to];
							break;
						}
					}
				}
			});
		}
		// No triangle of it is drawn with a corner far from the other two. Its spots lie a few
		// millimetres apart; one stretched further has its corners on parts of him that have moved apart.
		stretched = 0;
		for (auto& piece : built) {
			constexpr float most_ = 0.02f;
			auto&           c = piece.corners;
			std::size_t     keep = 0;
			for (std::size_t k = 0; k + 2 < c.size(); k += 3) {
				const Vec3 &p = at[sorted[piece.spots[c[k]]]], &q = at[sorted[piece.spots[c[k + 1]]]], &r = at[sorted[piece.spots[c[k + 2]]]];
				if (Length(p - q) > most_ || Length(q - r) > most_ || Length(r - p) > most_) {
					continue;
				}
				c[keep] = c[k];
				c[keep + 1] = c[k + 1];
				c[keep + 2] = c[k + 2];
				keep += 3;
			}
			stretched += static_cast<int>((c.size() - keep) / 3);
			c.resize(keep);
		}
		for (auto& p : built) {  // a quick sum of its corners, to tell when they have changed
			std::uint64_t h = 1469598103934665603ull ^ p.corners.size();
			std::size_t   k = 0;
			for (; k + 4 <= p.corners.size(); k += 4) {
				std::uint64_t four;
				std::memcpy(&four, p.corners.data() + k, 8);
				h = (h ^ four) * 1099511628211ull;
				h ^= h >> 29;
			}
			for (; k < p.corners.size(); ++k) {
				h = (h ^ p.corners[k]) * 1099511628211ull;
			}
			p.mark = h;
		}
		if (built != pieces || had != drawn.size()) {
			++serial;
		}
		pieces.swap(built);  // always: Show may have taken the last ones away
		++turns;
	}
}
