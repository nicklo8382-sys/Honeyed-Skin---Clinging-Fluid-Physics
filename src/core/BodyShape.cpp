#include "core/BodyShape.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace hs
{
	namespace
	{
		constexpr std::uint32_t kPatch = 16, kGroup = 192;  // points at most

		float Part(const Vec3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }

		std::int64_t Cell(const Vec3& p, float a_size)
		{
			const auto c = [&](float v) { return static_cast<std::int64_t>(std::floor(v / a_size)) & 0x1FFFFF; };
			return (c(p.x) << 42) | (c(p.y) << 21) | c(p.z);
		}

		// Sorts a run of points so that halves lie apart, again and again, until each part is small.
		void Split(std::vector<std::uint32_t>& a_order, const std::vector<Vec3>& a_at, std::uint32_t a_first, std::uint32_t a_last, std::uint32_t a_most, std::vector<Body::Patch>& a_out)
		{
			if (a_last - a_first <= a_most) {
				a_out.push_back({ a_first, a_last, 0 });
				return;
			}
			Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
			for (auto i = a_first; i < a_last; ++i) {
				const Vec3& p = a_at[a_order[i]];
				lo = { (std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z) };
				hi = { (std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z) };
			}
			const Vec3 size = hi - lo;
			const int  axis = size.x > size.y && size.x > size.z ? 0 : size.y > size.z ? 1 : 2;
			const auto middle = a_first + (a_last - a_first) / 2;
			std::nth_element(a_order.begin() + a_first, a_order.begin() + middle, a_order.begin() + a_last,
				[&](std::uint32_t a, std::uint32_t b) { return Part(a_at[a], axis) < Part(a_at[b], axis); });
			Split(a_order, a_at, a_first, middle, a_most, a_out);
			Split(a_order, a_at, middle, a_last, a_most, a_out);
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

	int HoldFace(const Body& body, std::vector<BonePose>& bones)
	{
		constexpr float stretch = 0.12f;  // m
		int             put = 0;
		for (std::size_t i = 0; i < bones.size() && i < body.heldBy.size(); ++i) {
			const int h = body.heldBy[i];
			if (h < 0) {
				continue;
			}
			const auto &head = bones[static_cast<std::size_t>(h)], &headRest = body.bones[static_cast<std::size_t>(h)].rest, &rest = body.bones[i].rest;
			const Vec3  at = head.Out(headRest.In(rest.at));
			if (Length(bones[i].at - at) <= stretch * head.scale / headRest.scale) {
				continue;
			}
			bones[i].at = at;
			bones[i].scale = head.scale * rest.scale / headRest.scale;
			for (int j = 0; j < 3; ++j) {
				const Vec3 way = head.turn * headRest.turn.Back({ rest.turn.m[0][j], rest.turn.m[1][j], rest.turn.m[2][j] });
				bones[i].turn.m[0][j] = way.x;
				bones[i].turn.m[1][j] = way.y;
				bones[i].turn.m[2][j] = way.z;
			}
			++put;
		}
		return put;
	}

	Vec3 ClosestOn(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, float (&w)[3])
	{
		const Vec3  ab = b - a, ac = c - a, ap = p - a;
		const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
		const auto  give = [&](float x, float y, float z) {
			w[0] = x;
			w[1] = y;
			w[2] = z;
			return a * x + b * y + c * z;
		};
		if (d1 <= 0 && d2 <= 0) {
			return give(1, 0, 0);
		}
		const Vec3  bp = p - b;
		const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
		if (d3 >= 0 && d4 <= d3) {
			return give(0, 1, 0);
		}
		const float vc = d1 * d4 - d3 * d2;
		if (vc <= 0 && d1 >= 0 && d3 <= 0) {
			const float t = d1 / (std::max)(1e-20f, d1 - d3);
			return give(1 - t, t, 0);
		}
		const Vec3  cp = p - c;
		const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
		if (d6 >= 0 && d5 <= d6) {
			return give(0, 0, 1);
		}
		const float vb = d5 * d2 - d1 * d6;
		if (vb <= 0 && d2 >= 0 && d6 <= 0) {
			const float t = d2 / (std::max)(1e-20f, d2 - d6);
			return give(1 - t, 0, t);
		}
		const float va = d3 * d6 - d5 * d4;
		if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
			const float t = (d4 - d3) / (std::max)(1e-20f, (d4 - d3) + (d5 - d6));
			return give(0, 1 - t, t);
		}
		const float all = 1 / (va + vb + vc);
		return give(1 - (vb + vc) * all, vb * all, vc * all);
	}

	Body MakeBody(const BodySource& src)
	{
		// How long each part takes: placing the meshes, joining seams, leaving out what is covered and
		// sorting into patches, the finer skin.
		auto       began = std::chrono::steady_clock::now();
		float      took[4] = {};
		const auto mark = [&](int a_part) {
			const auto now = std::chrono::steady_clock::now();
			took[a_part] += std::chrono::duration<float, std::milli>(now - began).count();
			began = now;
		};
		Body out;
		out.bones = src.bones;
		out.links = src.links;
		// Meshes are not all modelled in the same place: some start at the head, some at the feet. Bones
		// they share with the ones before tell how far off they are, and then place their other bones.
		std::vector<bool> placed(out.bones.size(), false);
		for (const auto& mesh : src.meshes) {
			std::unordered_map<std::uint32_t, float> used;  // links, and how much hangs on each
			for (std::size_t i = 0; i < mesh.points.size(); ++i) {
				for (std::size_t k = 0; k < 4; ++k) {
					if (mesh.weight[i][k] > 0) {
						used[mesh.link[i][k]] += mesh.weight[i][k];
					}
				}
			}
			const BodySource::Link* by = nullptr;
			float                   most = 0;
			for (const auto& [l, w] : used) {
				if (placed[src.links[l].bone] && w > most) {
					by = &src.links[l];
					most = w;
				}
			}
			for (const auto& [l, w] : used) {
				const auto b = src.links[l].bone;
				if (placed[b]) {
					continue;
				}
				placed[b] = true;
				// Where this mesh has the bone, then where the common pose has that.
				const auto& to = src.links[l].toBone;
				const auto  way = [&](const Vec3& v) { return by ? out.bones[by->bone].rest.turn * (by->toBone.turn * to.turn.Back(v)) : to.turn.Back(v); };
				const Vec3  in = to.In({ 0, 0, 0 });
				auto&       rest_ = out.bones[b].rest;
				const Vec3  x = way({ 1, 0, 0 }), y = way({ 0, 1, 0 }), z = way({ 0, 0, 1 });
				rest_.at = by ? out.bones[by->bone].rest.Out(by->toBone.Out(in)) : in;
				rest_.scale = (by ? out.bones[by->bone].rest.scale * by->toBone.scale : 1.0f) / to.scale;
				rest_.turn = { { { x.x, y.x, z.x }, { x.y, y.y, z.y }, { x.z, y.z, z.z } } };
			}
		}
		out.heldBy.assign(out.bones.size(), -1);
		{
			const auto lower = [](std::string n) {
				for (char& c : n) {
					c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
				}
				return n;
			};
			// One head for each person in it: the last bone of that name within reach of the one before
			// is the same head again.
			std::vector<int> heads;
			for (std::size_t i = 0; i < out.bones.size(); ++i) {
				const auto n = lower(out.bones[i].name);
				if (n == "head" || n.find("[head]") != std::string::npos) {
					auto same = std::find_if(heads.begin(), heads.end(), [&](int h) { return Length(out.bones[static_cast<std::size_t>(h)].rest.at - out.bones[i].rest.at) < 1.0f; });
					if (same != heads.end()) {
						*same = static_cast<int>(i);
					} else {
						heads.push_back(static_cast<int>(i));
					}
				}
			}
			for (const int head : heads) {
				for (std::size_t i = 0; i < out.bones.size(); ++i) {
					const auto n = lower(out.bones[i].name);
					const auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
					const bool body_ = has("[neck]") || has("spine") || has("[spn") || has("clavicle") || has("arm") || has("breast");
					if (static_cast<int>(i) != head && !body_ && Length(out.bones[i].rest.at - out.bones[static_cast<std::size_t>(head)].rest.at) < 0.2f) {
						out.heldBy[i] = head;
					}
				}
			}
		}

		mark(0);
		// Points that share a place are one: texture seams split the skin on paper only.
		std::vector<Body::Point> points;
		std::vector<Vec3>        rest, world;  // in the mesh, and standing as modelled
		std::vector<Body::Tri>   tris;
		for (std::uint32_t m = 0; m < src.meshes.size(); ++m) {
			const auto&                                             mesh = src.meshes[m];
			std::vector<std::uint32_t>                              to(mesh.points.size(), 0xFFFFFFFF);
			std::unordered_map<std::int64_t, std::vector<std::uint32_t>> same;
			for (std::uint32_t i = 0; i < mesh.points.size(); ++i) {
				const auto& w = mesh.weight[i];
				const float sum = w[0] + w[1] + w[2] + w[3];
				if (!(sum > 0.01f)) {
					continue;
				}
				constexpr float size = 0.0005f;
				for (int k = 0; k < 8 && to[i] == 0xFFFFFFFF; ++k) {
					const Vec3 by{ k & 1 ? 5e-5f : -5e-5f, k & 2 ? 5e-5f : -5e-5f, k & 4 ? 5e-5f : -5e-5f };
					if (const auto it = same.find(Cell(mesh.points[i] + by, size)); it != same.end()) {
						for (const auto o : it->second) {
							if (Length(rest[o] - mesh.points[i]) < 3e-5f) {
								to[i] = o;
								break;
							}
						}
					}
				}
				if (to[i] != 0xFFFFFFFF) {
					continue;
				}
				to[i] = static_cast<std::uint32_t>(points.size());
				same[Cell(mesh.points[i], size)].push_back(to[i]);
				Body::Point p;
				p.link = mesh.link[i];
				Vec3 at;
				for (std::size_t k = 0; k < 4; ++k) {
					p.weight[k] = w[k] / sum;
					if (p.weight[k] > 0) {
						const auto& l = src.links[p.link[k]];
						at += out.bones[l.bone].rest.Out(l.toBone.Out(mesh.points[i])) * p.weight[k];
					}
				}
				p.mesh = m;
				p.worn = src.meshes[m].worn;
				p.inner = src.meshes[m].inner;
				p.index = i;
				points.push_back(p);
				rest.push_back(mesh.points[i]);
				world.push_back(at);
			}
			for (std::size_t i = 0; i + 2 < mesh.tris.size(); i += 3) {
				Body::Tri t;
				bool      good = true;
				for (std::size_t k = 0; k < 3; ++k) {
					const auto v = mesh.tris[i + k];
					good = good && v < to.size() && to[v] != 0xFFFFFFFF;
					t.p[k] = good ? to[v] : 0;
				}
				if (!good || t.p[0] == t.p[1] || t.p[1] == t.p[2] || t.p[0] == t.p[2] ||
					Length(Cross(world[t.p[1]] - world[t.p[0]], world[t.p[2]] - world[t.p[0]])) < 1e-9f) {
					continue;
				}
				tris.push_back(t);
			}
		}

		mark(1);
		// Skin under another layer is left out: whatever is straight above it faces the same way.
		{
			constexpr float                                              size = 0.012f, high = 0.025f;
			std::unordered_map<std::int64_t, std::vector<std::uint32_t>> grid;
			std::vector<Vec3>                                            out_(tris.size());
			for (std::uint32_t i = 0; i < tris.size(); ++i) {
				const Vec3 &a = world[tris[i].p[0]], &b = world[tris[i].p[1]], &c = world[tris[i].p[2]];
				const Vec3  n = Cross(b - a, c - a);
				out_[i] = n * (1 / Length(n));
				const auto lo = [&](float x, float y, float z) { return static_cast<int>(std::floor((std::min)({ x, y, z }) / size)); };
				const auto hi = [&](float x, float y, float z) { return static_cast<int>(std::floor((std::max)({ x, y, z }) / size)); };
				for (int x = lo(a.x, b.x, c.x); x <= hi(a.x, b.x, c.x); ++x) {
					for (int y = lo(a.y, b.y, c.y); y <= hi(a.y, b.y, c.y); ++y) {
						for (int z = lo(a.z, b.z, c.z); z <= hi(a.z, b.z, c.z); ++z) {
							grid[Cell(Vec3{ static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f } * size, size)].push_back(i);
						}
					}
				}
			}
			std::vector<Body::Tri> kept;
			for (std::uint32_t i = 0; i < tris.size(); ++i) {
				const Vec3 from = (world[tris[i].p[0]] + world[tris[i].p[1]] + world[tris[i].p[2]]) * (1 / 3.0f), way = out_[i];
				float      first = high;
				bool       under = false;
				std::int64_t last = -1;
				for (float s = 0; s <= high; s += size / 3) {
					const auto cell = Cell(from + way * s, size);
					if (cell == last) {
						continue;
					}
					last = cell;
					const auto it = grid.find(cell);
					if (it == grid.end()) {
						continue;
					}
					for (const auto o : it->second) {
						const float facing = Dot(way, out_[o]);
						if (o == i || std::abs(facing) < 0.05f) {
							continue;
						}
						const Vec3 &a = world[tris[o].p[0]], &b = world[tris[o].p[1]], &c = world[tris[o].p[2]];
						const float t = Dot(a - from, out_[o]) / facing;
						if (t < 0.0004f || t >= first) {
							continue;
						}
						const Vec3 p = from + way * t;
						if (Dot(Cross(b - a, p - a), out_[o]) >= 0 && Dot(Cross(c - b, p - b), out_[o]) >= 0 && Dot(Cross(a - c, p - c), out_[o]) >= 0) {
							first = t;
							under = facing > 0.3f;
						}
					}
				}
				if (under) {
					++out.hidden;
				} else {
					kept.push_back(tris[i]);
				}
			}
			tris = std::move(kept);
		}

		std::vector<bool> used(points.size(), false);
		for (const auto& t : tris) {
			used[t.p[0]] = used[t.p[1]] = used[t.p[2]] = true;
		}
		std::vector<std::uint32_t> order;
		for (std::uint32_t i = 0; i < points.size(); ++i) {
			if (used[i]) {
				order.push_back(i);
			}
		}
		if (order.empty()) {
			return out;
		}
		std::vector<Body::Patch> groups;
		Split(order, world, 0, static_cast<std::uint32_t>(order.size()), kGroup, groups);
		for (const auto& g : groups) {
			Body::Group group;
			group.first = g.first;
			group.last = g.last;
			group.firstPatch = static_cast<std::uint32_t>(out.patches.size());
			Split(order, world, g.first, g.last, kPatch, out.patches);
			group.lastPatch = static_cast<std::uint32_t>(out.patches.size());
			out.groups.push_back(std::move(group));
		}
		std::vector<std::uint32_t> place(points.size(), 0), groupOf(order.size(), 0);
		for (std::uint32_t i = 0; i < order.size(); ++i) {
			place[order[i]] = i;
			out.points.push_back(points[order[i]]);
			out.rest.push_back(rest[order[i]]);
		}
		for (std::uint32_t g = 0; g < out.groups.size(); ++g) {
			std::fill(groupOf.begin() + out.groups[g].first, groupOf.begin() + out.groups[g].last, g);
		}

		std::unordered_map<std::uint64_t, int> sides;
		std::vector<Vec3>                      normals(out.points.size());
		for (auto& t : tris) {
			for (auto& p : t.p) {
				p = place[p];
			}
			t.group = groupOf[t.p[0]];
			// The bone that moves it most gives the part of the body.
			float         best = 0;
			std::uint32_t bone = 0;
			for (const auto p : t.p) {
				for (std::size_t k = 0; k < 4; ++k) {
					if (out.points[p].weight[k] > best) {
						best = out.points[p].weight[k];
						bone = out.links[out.points[p].link[k]].bone;
					}
				}
			}
			t.region = RegionOf(out.bones[bone].name);
			const Vec3 n = Cross(out.rest[t.p[1]] - out.rest[t.p[0]], out.rest[t.p[2]] - out.rest[t.p[0]]);
			const Vec3 unit = n * (1 / (std::max)(1e-20f, Length(n)));
			for (int k = 0; k < 3; ++k) {
				const auto  a = t.p[k], b = t.p[(k + 1) % 3], c = t.p[(k + 2) % 3];
				const Vec3  x = out.rest[b] - out.rest[a], y = out.rest[c] - out.rest[a];
				const float l = Length(x), angle = std::acos(std::clamp(Dot(x, y) / (std::max)(1e-20f, l * Length(y)), -1.0f, 1.0f));
				normals[a] += unit * angle;
				++sides[(static_cast<std::uint64_t>((std::min)(a, b)) << 32) | (std::max)(a, b)];
			}
		}
		for (const auto& [side, count] : sides) {
			if (count == 1) {
				out.points[side >> 32].edge = out.points[side & 0xFFFFFFFF].edge = true;
			}
		}
		for (std::size_t i = 0; i < out.points.size(); ++i) {
			out.points[i].normal = normals[i] * (1 / (std::max)(1e-20f, Length(normals[i])));
		}
		out.tris = std::move(tris);

		out.aroundAt.assign(out.points.size() + 1, 0);
		for (const auto& t : out.tris) {
			for (const auto p : t.p) {
				++out.aroundAt[p + 1];
			}
		}
		std::partial_sum(out.aroundAt.begin(), out.aroundAt.end(), out.aroundAt.begin());
		out.around.resize(out.aroundAt.back());
		auto next = out.aroundAt;
		for (std::uint32_t i = 0; i < out.tris.size(); ++i) {
			for (const auto p : out.tris[i].p) {
				out.around[next[p]++] = i;
			}
		}

		for (auto& patch : out.patches) {
			for (auto i = patch.first; i < patch.last; ++i) {
				for (auto a = out.aroundAt[i]; a < out.aroundAt[i + 1]; ++a) {
					for (const auto p : out.tris[out.around[a]].p) {
						patch.span = (std::max)(patch.span, Length(out.rest[p] - out.rest[i]));
					}
				}
			}
		}
		for (std::uint32_t g = 0; g < out.groups.size(); ++g) {
			auto& group = out.groups[g];
			struct Box
			{
				Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
			};
			std::unordered_map<std::uint32_t, Box> boxes;
			for (auto i = group.first; i < group.last; ++i) {
				for (std::size_t k = 0; k < 4; ++k) {
					if (out.points[i].weight[k] > 0.02f) {
						auto&       b = boxes[out.points[i].link[k]];
						const Vec3& p = out.rest[i];
						b.lo = { (std::min)(b.lo.x, p.x), (std::min)(b.lo.y, p.y), (std::min)(b.lo.z, p.z) };
						b.hi = { (std::max)(b.hi.x, p.x), (std::max)(b.hi.y, p.y), (std::max)(b.hi.z, p.z) };
					}
				}
				for (auto a = out.aroundAt[i]; a < out.aroundAt[i + 1]; ++a) {
					for (const auto p : out.tris[out.around[a]].p) {
						if (p < group.first || p >= group.last) {
							group.beyond.push_back({ p, groupOf[p] });
						}
					}
				}
			}
			for (const auto& [link, b] : boxes) {
				group.balls.push_back({ link, (b.lo + b.hi) * 0.5f, 0.5f * Length(b.hi - b.lo) });
			}
			std::sort(group.beyond.begin(), group.beyond.end());
			group.beyond.erase(std::unique(group.beyond.begin(), group.beyond.end()), group.beyond.end());
		}
		for (std::uint32_t i = 0; i < out.tris.size(); ++i) {
			const auto&   t = out.tris[i];
			std::uint64_t key = src.meshes[out.points[t.p[0]].mesh].id * 0x9E3779B97F4A7C15ull;
			for (const auto q : t.p) {
				key = (key ^ out.points[q].index) * 0x100000001B3ull;
				key ^= key >> 29;
			}
			out.keys.push_back(key);
			out.byKey.push_back({ key, i });
		}
		std::sort(out.byKey.begin(), out.byKey.end());
		{
			std::vector<Vec3> stands;
			for (const auto i : order) {
				stands.push_back(world[i]);
			}
			mark(2);
			out.fine = MakeFine(out, stands);
			mark(3);
		}
		std::copy(took, took + 4, out.took);
		return out;
	}

	void Join(Body& to, const Body& add, std::uint32_t meshes)
	{
		const auto B = static_cast<std::uint32_t>(to.bones.size()), L = static_cast<std::uint32_t>(to.links.size()), P = static_cast<std::uint32_t>(to.points.size());
		const auto T = static_cast<std::uint32_t>(to.tris.size()), A = static_cast<std::uint32_t>(to.around.size()), Pa = static_cast<std::uint32_t>(to.patches.size());
		const auto G = static_cast<std::uint32_t>(to.groups.size());
		to.bones.insert(to.bones.end(), add.bones.begin(), add.bones.end());
		for (const int h : add.heldBy) {
			to.heldBy.push_back(h < 0 ? h : h + static_cast<int>(B));
		}
		for (auto link : add.links) {
			link.bone += B;
			to.links.push_back(link);
		}
		for (auto point : add.points) {
			for (std::size_t k = 0; k < 4; ++k) {
				point.link[k] = static_cast<std::uint16_t>(point.link[k] + L);
			}
			point.mesh += meshes;
			to.points.push_back(point);
		}
		to.rest.insert(to.rest.end(), add.rest.begin(), add.rest.end());
		for (auto tri : add.tris) {
			for (auto& p : tri.p) {
				p += P;
			}
			tri.group += G;
			to.tris.push_back(tri);
		}
		for (const auto t : add.around) {
			to.around.push_back(t + T);
		}
		if (to.aroundAt.empty()) {
			to.aroundAt.push_back(0);
		}
		for (std::size_t i = 1; i < add.aroundAt.size(); ++i) {
			to.aroundAt.push_back(add.aroundAt[i] + A);
		}
		for (auto patch : add.patches) {
			patch.first += P;
			patch.last += P;
			to.patches.push_back(patch);
		}
		for (auto group : add.groups) {
			group.firstPatch += Pa;
			group.lastPatch += Pa;
			group.first += P;
			group.last += P;
			for (auto& b : group.beyond) {
				b[0] += P;
				b[1] += G;
			}
			for (auto& ball : group.balls) {
				ball.link += L;
			}
			to.groups.push_back(std::move(group));
		}
		to.hidden += add.hidden;
		for (int k = 0; k < 4; ++k) {
			to.took[k] += add.took[k];
		}
		to.keys.insert(to.keys.end(), add.keys.begin(), add.keys.end());
		for (const auto& [key, tri] : add.byKey) {
			to.byKey.push_back({ key, tri + T });
		}
		std::sort(to.byKey.begin(), to.byKey.end());

		auto&       f = to.fine;
		const auto& g = add.fine;
		const auto  S = static_cast<std::uint32_t>(f.spots.size()), FT = static_cast<std::uint32_t>(f.tris.size()), Si = static_cast<std::uint32_t>(f.sides.size());
		const auto  Ar = static_cast<std::uint32_t>(f.around.size());
		for (auto spot : g.spots) {
			spot.tri += static_cast<int>(T);
			f.spots.push_back(spot);
		}
		for (const auto c : g.corner) {
			f.corner.push_back(c + S);
		}
		f.area.insert(f.area.end(), g.area.begin(), g.area.end());
		for (auto tri : g.tris) {
			for (auto& p : tri.p) {
				p += S;
			}
			f.tris.push_back(tri);
		}
		const auto prefix = [](std::vector<std::uint32_t>& a_to, const std::vector<std::uint32_t>& a_add, std::uint32_t a_by) {
			if (a_to.empty()) {
				a_to.push_back(0);
			}
			for (std::size_t i = 1; i < a_add.size(); ++i) {
				a_to.push_back(a_add[i] + a_by);
			}
		};
		prefix(f.trisAt, g.trisAt, FT);
		for (auto side : g.sides) {
			side.to += S;
			f.sides.push_back(side);
		}
		prefix(f.sidesAt, g.sidesAt, Si);
		for (const auto t : g.around) {
			f.around.push_back(t + FT);
		}
		prefix(f.aroundAt, g.aroundAt, Ar);
		for (auto twin : g.twins) {
			twin[0] += S;
			twin[1] += S;
			f.twins.push_back(twin);
		}
	}

	int Body::Find(std::uint64_t key) const
	{
		const auto at = std::lower_bound(byKey.begin(), byKey.end(), std::pair<std::uint64_t, std::uint32_t>{ key, 0 });
		return at != byKey.end() && at->first == key ? static_cast<int>(at->second) : -1;
	}
}
