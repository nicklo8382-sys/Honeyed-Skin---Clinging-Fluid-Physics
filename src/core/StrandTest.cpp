#include "core/StrandTest.h"

#include "core/BodyShape.h"
#include "core/Jobs.h"

#include <algorithm>
#include <utility>

namespace hs
{
	namespace
	{
		constexpr float       kPi = 3.14159265f;
		constexpr float       kStep = 1.0f / 120.0f;
		constexpr int         kPasses = 2;
		constexpr float       kShortest = 0.004f;
		constexpr float       kRestartAfter = 3.0f;
		constexpr float       kGiveUp = 45.0f;
		constexpr float       kJump = 0.6f;  // a point moving this far in one update was moved, not animated
		constexpr float       kSpurt = 0.18f;     // s
		constexpr float       kBetween = 0.75f;   // s from one spurt to the next
		constexpr std::size_t kLongestFeed = 44;  // segments in a strand still leaving a jet
		constexpr float       kQuickest = 6.0f;   // m/s: movement beyond this carries liquid along instead of throwing it
		constexpr Vec3        kGravity{ 0, 0, -9.81f };

		Vec3 Unit(const Vec3& a, const Vec3& other)
		{
			const float l = Length(a);
			return l > 1e-6f ? a * (1 / l) : other;
		}

		Vec3 SecondEnd(const TestSettings& set, const Vec3& a, const Vec3& b, const Vec3& forward, float time)
		{
			if (set.kind != TestKind::kPull) {
				return b;
			}
			const float x = std::clamp(time / (std::max)(0.2f, set.pullSeconds), 0.0f, 1.0f);
			const float gap = (std::max)(0.05f, Length(b - a));
			const float s = (std::max)(0.03f / gap, x);
			return a + (b - a) * s + forward * (0.2f * gap * 4 * s * (1 - s));  // swings out in front of the body
		}
	}

	bool UsesBody(TestKind k) { return k >= TestKind::kDrop && k < TestKind::kTotal; }

	float RunLength(const TestSettings& set)
	{
		switch (set.kind) {
		case TestKind::kDrop:
			return 6;
		case TestKind::kFive:
			return 15;
		case TestKind::kRain:
			return 20;
		case TestKind::kFace:
		case TestKind::kShaft:
			return (std::max)(1.0f, std::floor(set.releases + 0.5f)) * (set.spurts * kBetween + set.releaseGap) - set.releaseGap + 9;
		case TestKind::kStress:
		case TestKind::kBurst:
			return 12;
		case TestKind::kBottom:
		case TestKind::kMouth:
		case TestKind::kInBottom:
		case TestKind::kInMouth:
			return 45;
		case TestKind::kStream:
		case TestKind::kStreamVagina:
		case TestKind::kStreamAnus:
		case TestKind::kStreamNipples:
		case TestKind::kPour:
			return 60;
		default:
			return kGiveUp;
		}
	}

	float StrandTest::Random()
	{
		seed ^= seed << 13;
		seed ^= seed >> 17;
		seed ^= seed << 5;
		return static_cast<float>(seed & 0xFFFFFF) / 16777216.0f;
	}

	void StrandTest::Add(Thread t)
	{
		if (pieces.size() >= kMaxPieces) {
			// Full: the smallest one that is not fixed to anything makes room.
			auto  worst = pieces.end();
			float least = 1e9f;
			for (auto it = pieces.begin(); it != pieces.end(); ++it) {
				if (!it->held[0] && !it->held[1] && !it->feeding && it->TotalVolume() < least) {
					least = it->TotalVolume();
					worst = it;
				}
			}
			if (worst == pieces.end() || least > t.TotalVolume()) {
				removed += t.TotalVolume();
				return;
			}
			removed += least;
			*worst = std::move(t);
			return;
		}
		pieces.push_back(std::move(t));
	}

	void StrandTest::Shown(const Thread& t, const TestPlace& now, std::vector<Vec3>& points_, std::vector<Vec3>& press) const
	{
		points_ = t.pos;
		press.clear();
		const std::size_t                      n = t.pos.size();
		static thread_local std::vector<Vec3>  shift;
		static thread_local std::vector<char>  fixed;
		shift.assign(n, Vec3{});
		fixed.assign(n, 0);
		bool any = false;
		if (t.Touching() > 0) {
			press.assign(n, Vec3{});
			for (std::size_t i = 0; i < n; ++i) {
				const auto& c = t.touch[i];
				if (c.shape < 0) {
					continue;
				}
				const Pose was = bodies.Settled(c.shape), is = bodies.Placed(c.shape);
				shift[i] = is.ToWorld(was.ToLocal(t.pos[i])) - t.pos[i];
				press[i] = (is.ToWorld(was.ToLocal(was.a + c.normal)) - is.a) * c.grown;
				fixed[i] = 1;
				any = true;
			}
		}
		const auto end = [&](std::size_t i, const Vec3& by) {
			shift[i] = by;
			fixed[i] = 1;
			any = true;
		};
		for (const int e : { 0, 1 }) {
			if (t.Rooted(e)) {
				const Vec3 p = e ? t.pos.back() : t.pos[0];
				end(e ? n - 1 : 0, bodies.Placed(t.root[e].tri).ToWorld(bodies.Settled(t.root[e].tri).ToLocal(p)) - p);
			}
		}
		if (t.held[0] && t.held[1]) {
			press.clear();  // between two skins it stays a string, even where it brushes one
		}
		if (t.held[0] && !t.Rooted(0) && t.pinned <= 0) {
			end(0, FromShaft(run.kind) ? now.tip - placeBefore.tip : run.kind == TestKind::kBlob ? now.above - placeBefore.above : now.right - placeBefore.right);
		}
		if (t.held[1] && !t.Rooted(1)) {
			end(n - 1, run.kind == TestKind::kHold ? now.left - placeBefore.left : now.right - placeBefore.right);
		}
		if (!any) {
			return;
		}
		// What hangs in between goes along, less the further it is from anything that moved.
		constexpr float reach = 0.08f;  // m
		for (std::size_t i = 0; i < n; ++i) {
			if (fixed[i]) {
				points_[i] += shift[i];
				continue;
			}
			Vec3  by;
			float all = 1e-6f, most = 0;
			for (const int way : { -1, 1 }) {
				float along = 0;
				for (auto k = static_cast<std::ptrdiff_t>(i) + way; k >= 0 && k < static_cast<std::ptrdiff_t>(n); k += way) {
					along += t.len[static_cast<std::size_t>(way > 0 ? k - 1 : k)];
					if (fixed[static_cast<std::size_t>(k)]) {
						const float w = std::exp(-along / reach);
						by += shift[static_cast<std::size_t>(k)] * (w * w);
						all += w * w;
						most = (std::max)(most, w);
						break;
					}
				}
			}
			points_[i] += by * (most / all);
		}
	}

	void StrandTest::NewBody(const Body& from, const Body& to)
	{
		// Nothing may go missing here: what has no place on the new body counts as dried.
		const float streaks = trails.Volume() + trails.dried, layer = film.Volume() + film.dried;
		trails.Move(from, to);
		film.Move(from, to);
		run.swapStreaks = (std::max)(run.swapStreaks, std::abs(trails.Volume() + trails.dried - streaks));
		run.swapLayer = (std::max)(run.swapLayer, std::abs(film.Volume() + film.dried - layer));
		bodies.Clear();
		off.clear();
		for (auto& t : pieces) {
			for (const int e : { 0, 1 }) {
				if (t.Rooted(e)) {
					auto& tri = t.root[e].tri;
					tri = static_cast<std::size_t>(tri) < from.keys.size() ? to.Find(from.keys[static_cast<std::size_t>(tri)]) : -1;
					t.held[e] = tri >= 0;
				}
			}
			for (auto& c : t.touch) {
				const int tri = c.shape >= 0 && static_cast<std::size_t>(c.shape) < from.keys.size() ? to.Find(from.keys[static_cast<std::size_t>(c.shape)]) : -1;
				c.clear = 0;
				if (tri >= 0) {
					c.shape = tri;
				} else if (c.shape >= 0) {
					c = {};
				}
			}
		}
	}

	void StrandTest::Begin(const TestSettings& set, const TestPlace& place, const Vec3& a, const Vec3& b, const Vec3& va, const Vec3& vb)
	{
		// Set off again on top of what is there: nothing is cleared away, and what still hung on a jet of
		// the run before is let go.
		const bool onTop = known && UsesBody(set.kind) && ((more && set.kind == run.kind) || (set.quiet && set.keepAll && UsesBody(run.kind)));
		more = false;
		told = false;
		if (onTop) {
			for (auto& t : pieces) {
				if (t.source >= 0 || t.feeding) {
					t.source = -1;
					t.feeding = false;
					t.held[0] = t.Rooted(0);
				}
			}
		} else {
			pieces.clear();
			trails.Clear();
			film.Clear();
			ground.Clear();
			upper.Clear();
			runs.Clear();
			ForgetFar();
			poured = drained = removed = 0;
			run = {};
		}
		const std::size_t had = pieces.size();
		jets.clear();
		time = 0;
		nextDrop = 0.2f;
		dropped = 0;
		seed = onTop ? seed * 1664525u + 1013904223u : 88172645u;  // the same every run, so two runs can be compared: but not the same burst twice on top of itself
		seed = seed ? seed : 88172645u;
		run.kind = set.kind;
		ends[0] = ends[1] = a;
		if (set.kind == TestKind::kBlob) {
			// About as long as it is wide, like a drop that is just starting to hang.
			const float width = 2 * std::cbrt(set.blob * 1e-6f * 3 / (4 * kPi));
			ends[1] = a + Vec3{ 0, 0, -width };
			const auto n = static_cast<std::size_t>(std::clamp(width / kShortest, 6.0f, 12.0f));
			pieces.push_back(MakeThread(a, ends[1], set.blob * 1e-6f, n, va, va));
			pieces.back().hue = giver;
			pieces[0].held[1] = false;
		} else if (set.kind == TestKind::kPull || set.kind == TestKind::kHold) {
			ends[1] = SecondEnd(set, a, b, place.forward, 0);
			const auto n = static_cast<std::size_t>(std::clamp(Length(ends[1] - a) / kShortest, 8.0f, 24.0f));
			pieces.push_back(MakeThread(a, ends[1], set.amount * 1e-6f, n, va, set.kind == TestKind::kPull ? va : vb));
			pieces.back().hue = giver;
		} else if (set.kind == TestKind::kFace || FromShaft(set.kind)) {
			jets.resize(set.kind == TestKind::kStreamNipples && place.hasTip2 ? 2 : 1);
			for (auto& j : jets) {
				j.delay = j.next = 0.5f;
			}
			if (set.varied > 0) {
				run.roll = set.roll >= 0.5f ? static_cast<int>(set.roll + 0.5f) : 1 + rolled++ % 999;
				seed ^= static_cast<std::uint32_t>(run.roll) * 2654435761u;
				seed = seed ? seed : 1u;
			}
		} else if (Seeps(set.kind)) {
			jets.resize(static_cast<std::size_t>(std::clamp(place.seeps, 0, 5)));
			for (std::size_t i = 0; i < jets.size(); ++i) {
				jets[i].pos = jets[i].posBefore = seepOn[i] = place.seepAt[i];
			}
			seepLeft = set.seep * 1e-6f;
			seepSkin = 0;
		} else if (set.kind == TestKind::kStress) {
			jets.resize(static_cast<std::size_t>(std::clamp(set.jets, 1.0f, 100.0f)));
			for (std::size_t i = 0; i < jets.size(); ++i) {
				// All around him, from knee to head height, each at a spot of its own on the body.
				const float turn = 2 * kPi * static_cast<float>(i) * 0.618034f;
				const float up = -0.4f + 1.2f * Random();
				jets[i].offset = Vec3{ std::cos(turn), std::sin(turn), 0 } * (0.6f + 0.2f * Random()) + Vec3{ 0, 0, up };
				jets[i].aim = { 0.1f * (Random() - 0.5f), 0.1f * (Random() - 0.5f), -0.3f + 0.9f * Random() };
				jets[i].delay = jets[i].next = 0.3f + 0.7f * Random();
			}
		} else if (set.kind == TestKind::kPour) {
			// One spout, in the air in front of him, straight down.
			jets.resize(1);
			jets[0].offset = place.forward * set.burstAway + Vec3{ 0, 0, place.floor + set.burstUp - place.middle.z };
			jets[0].aim = jets[0].offset + Vec3{ 0, 0, -1 };
			jets[0].delay = jets[0].next = 0.5f;
		} else if (set.kind == TestKind::kBurst) {
			// All from one point a pace in front of him at hip height, each its own way: evenly over all
			// directions, the lower ones too, so some go at the floor and some over tables and at walls.
			jets.resize(static_cast<std::size_t>(std::clamp(set.jets, 1.0f, 100.0f)));
			const Vec3 from = place.forward * set.burstAway + Vec3{ 0, 0, place.floor + set.burstUp - place.middle.z };
			for (std::size_t i = 0; i < jets.size(); ++i) {
				const float turn = 2 * kPi * static_cast<float>(i) * 0.618034f;
				const float up = 1 - 2 * (static_cast<float>(i) + 0.5f) / static_cast<float>(jets.size());
				const float flat_ = std::sqrt((std::max)(0.0f, 1 - up * up));
				const Vec3  way{ std::cos(turn) * flat_, std::sin(turn) * flat_, up };
				jets[i].offset = from + way * 0.03f;
				jets[i].aim = from + way * 1.03f;
				jets[i].delay = jets[i].next = 0.5f;
			}
		}
		if (set.quiet) {
			jets.clear();  // nothing comes until it is asked for
		}
		for (std::size_t k = had; k < pieces.size(); ++k) {
			poured += pieces[k].TotalVolume();  // what this start itself put there
		}
	}

	void StrandTest::Pour(const TestSettings& set, const TestPlace& place, float dt)
	{
		const bool five = set.kind == TestKind::kFive;
		if (set.kind != TestKind::kDrop && !five && set.kind != TestKind::kRain) {
			return;
		}
		const float volume = set.dropSize * 1e-6f;
		// The last seconds of a run only show what stays.
		const float stop = set.kind == TestKind::kRain ? RunLength(set) - 6 : RunLength(set) - 5;
		const float gap = five ? 4 / (std::max)(0.2f, set.dropRate) : set.kind == TestKind::kRain ? 1 / (std::max)(0.2f, set.dropRate) : 1e9f;
		for (; nextDrop <= time + dt && nextDrop < stop; nextDrop += gap) {
			const auto fall = [&](const Vec3& p, const Vec3& v = {}) {
				// Lumpy liquid: now and then a clot, bigger and much stiffer than the rest.
				const bool clot = set.fluid.lumpy > 0 && Random() < 0.3f;
				Thread     t = MakeDrop(p, v, volume * (clot ? 1 + 0.8f * set.fluid.lumpy : 1.0f));
				t.thick = clot ? 1 + 4 * set.fluid.lumpy : 1.0f;
				t.hue = giver;
				poured += t.TotalVolume();
				Add(std::move(t));
			};
			if (five) {
				for (const auto& p : place.row) {
					fall(p);
				}
			} else if (set.kind == TestKind::kDrop) {
				// Thrown along with the hand, or a moving one is missed.
				const float l = Length(handSpeed);
				const float size = std::cbrt(volume * 0.239f);
				float       to = bodies.March(handStart, place.handWay, 0.3f);
				to = to < 0 ? 0.08f : to;
				fall(handStart + place.handWay * (to - size - set.handGap), place.handWay * 0.6f + handSpeed * (std::min)(1.0f, 10 / (std::max)(1e-6f, l)));
			} else {
				const float turn = 2 * kPi * Random(), far_ = 0.5f * set.rainWidth * std::sqrt(Random());
				Vec3        p{ place.middle.x + std::cos(turn) * far_, place.middle.y + std::sin(turn) * far_, place.above.z };
				fall(p);
			}
			++dropped;
		}
	}

	// Whether something lying on the ground is ready to run into a puddle.
	float StrandTest::Floor(const Vec3& at) const
	{
		if (!useHeights) {
			return ground.At(at.x, at.y);
		}
		const float on = scene->Under(at.x, at.y, at.z + 0.02f);
		// Nothing among the shapes (ground that could not be read): what the game's rays have found there.
		return on > 0.5f * Scene::kNone ? on : (std::min)(ground.At(at.x, at.y), at.z + 0.02f);
	}

	float StrandTest::Depth(const Vec3& at) const
	{
		if (!usePuddles) {
			return ground.Deep(at.x, at.y);
		}
		const float on = Solid(at.x, at.y, at.z + 0.05f);
		return (std::abs(ground.Own(at.x, at.y) - on) < 0.03f ? ground.Deep(at.x, at.y) : 0.0f) + (std::abs(upper.Own(at.x, at.y) - on) < 0.03f ? upper.Deep(at.x, at.y) : 0.0f);
	}

	// Which level a surface belongs to: the upper one when there is something else to lie on under it
	// within two metres (what is less than 12 cm under it is the same thing: a rug on a floor).
	Ground& StrandTest::Ruled(float x, float y, float surface)
	{
		// (Five places, as for a cell's height: asked at one place alone, a gap in the floor under a table
		// made that bit of the table top belong to the lower level.)
		for (int k = 0; k < 5; ++k) {
			const float o = 0.02f;
			if (Solid(x + (k == 1 ? o : k == 2 ? -o : 0.0f), y + (k == 3 ? o : k == 4 ? -o : 0.0f), surface - 0.12f, 2.0f) > 0.5f * Scene::kNone) {
				return upper;
			}
		}
		return ground;
	}

	// What a puddle can lie on there: the highest face at or under a height that is not part of something
	// loose (liquid on a mug, a loaf or a book is drops on it, and the puddle goes under and round it).
	float StrandTest::Solid(float x, float y, float from, float down, float least) const { return scene->Under(x, y, from, nullptr, down, nullptr, !useFaces, nullptr, least); }  // (with the drops on things switched off, puddles lie on loose and soft things as well)

	bool StrandTest::Level(float x, float y, float on) const
	{
		int beside = 0;
		for (int k = 0; k < 4; ++k) {
			const float o = Ground::kCell;
			beside += std::abs(Solid(x + (k == 0 ? o : k == 1 ? -o : 0.0f), y + (k == 2 ? o : k == 3 ? -o : 0.0f), on + 0.05f, 0.3f) - on) <= 0.04f;
		}
		return beside >= 3;  // three of the four cells beside it: a rail one cell wide, or the corner of something, is too little
	}

	// What a cell lies on, asked from a height. The middle of the cell over a gap that is narrower than
	// the cell (between two planks of a table) is part of the surface around it: a centimetre and a
	// half each way.
	float StrandTest::Lies(float x, float y, float from) const
	{
		// The highest of the middle and four places beside it: a groove between planks, or a seam, that is
		// narrower than the cell does not make a hole or a step in the puddle.
		// The highest of the middle and four places beside it: a seam narrower than the cell does not make
		// a hole or a step in the puddle. Twice: what liquid can lie on, and anything that faces up at all.
		float h = Scene::kNone, skin = Scene::kNone;
		for (int k = 0; k < 5; ++k) {
			const float o = 0.015f;
			const float px = x + (k == 1 ? o : k == 2 ? -o : 0.0f), py = y + (k == 3 ? o : k == 4 ? -o : 0.0f);
			h = (std::max)(h, Solid(px, py, from));
			skin = (std::max)(skin, Solid(px, py, from, 0.3f, 0.12f));
		}
		// Where the top of the thing is the slanted side of a groove between planks, a bevelled plank end
		// or a dent, what can be lain on is found only further down: a beam under the planks, the floor.
		// The cell is part of the top all the same. (Such cells had a beam 6 to 9 cm under the top for a
		// height, and the cells next to them after them: liquid stood inside the table, and the puddle
		// had angular holes. Found with the room written by Probe = 2.)
		if (skin > h + 0.03f) {
			// Only where what can be lain on is right beside it at that height: the slant of one stone in a
			// wall is not the top of anything. (0.9.13 took it for one: bits of puddle up on the walls.)
			bool top = false;
			for (int k = 0; k < 4 && !top; ++k) {
				const float o = Ground::kCell;
				top = std::abs(Solid(x + (k == 0 ? o : k == 1 ? -o : 0.0f), y + (k == 2 ? o : k == 3 ? -o : 0.0f), skin + 0.05f, 0.3f) - skin) < 0.04f;
			}
			if (top) {
				h = skin;
			}
		}
		// One cell with nothing in it between two that have the surface (a gap between planks, a knot
		// hole): bridged, at the lower of the two.
		if (h < from - 0.12f) {
			for (int k = 0; k < 2; ++k) {
				const float o = Ground::kCell;
				const float one = Solid(x + (k == 0 ? o : 0.0f), y + (k == 1 ? o : 0.0f), from, 0.3f), other = Solid(x - (k == 0 ? o : 0.0f), y - (k == 1 ? o : 0.0f), from, 0.3f);
				if (one > from - 0.12f && other > from - 0.12f) {
					h = (std::max)(h, (std::min)(one, other));
				}
			}
		}
		return h;
	}

	// Looks one cell up in the shapes: the highest thing to lie on at or under a_from, and whether
	// something stands between it and the next cell each way.
	void StrandTest::Know(Ground& g, float x, float y, float from)
	{
		const float c = Ground::kCell;
		const float mx = (static_cast<float>(Ground::Number(x)) + 0.5f) * c, my = (static_cast<float>(Ground::Number(y)) + 0.5f) * c;
		if (scene && scene->Beyond({ mx, my, from }, 0.5f)) {
			return;  // further off than the shapes were read: "nothing there" would not be true. It stays unknown
		}
		float       h = Lies(mx, my, from);
		// The upper level holds what stands on a floor: a table top, a shelf. Where the floor itself is on that
		// level (a room upstairs: there is something under its boards), a cell under a table was learned as
		// floor when liquid lay beside the table, and the table's own puddle then had no cell there: a gap
		// with straight sides, and what ran into it went to the floor. So a cell of the upper level is the top
		// of what stands over that spot, if something does (a quarter of a metre to 1.2 m up); liquid that
		// does come down under it goes to the lower level, as before.
		if (&g == &upper && h > 0.5f * Scene::kNone) {
			const float over = Lies(mx, my, h + 1.2f);
			if (over > h + 0.25f) {
				h = over;
			}
		}
		g.Set(mx, my, h);
		++shapes.learned;
		if (h <= 0.5f * Scene::kNone) {
			return;
		}
		std::uint8_t sides = 0;
		for (int side = 0; side < 2; ++side) {
			const float nx = mx + (side == 0 ? c : 0.0f), ny = my + (side == 1 ? c : 0.0f);
			const float h2 = Solid(nx, ny, h + 0.07f);
			if (h2 <= 0.5f * Scene::kNone || h2 < h - 0.07f) {
				continue;  // a drop: an edge, not a wall
			}
			Scene::Hit hit;
			if (scene->Through({ mx, my, h + 0.03f }, { nx, ny, h2 + 0.03f }, hit, false)) {
				sides |= static_cast<std::uint8_t>(1 << side);
			}
		}
		g.SetWall(mx, my, sides);
	}

	// Whether a string or drop has gone over the edge of the world: its lower end a metre under his feet
	// and nothing under that for eight metres. It would fall, or hang and stretch, for as long as it was
	// kept: lines down into the void.
	bool StrandTest::Void(const Thread& t, float floor) const
	{
		const Vec3& low = t.pos[0].z < t.pos.back().z ? t.pos[0] : t.pos.back();
		return low.z < floor - 1.0f && std::isfinite(low.x + low.y + low.z) && scene && scene->Under(low.x, low.y, low.z + 0.05f) <= 0.5f * Scene::kNone;
	}

	bool StrandTest::Rests(const Vec3& at, float radius) const
	{
		const float on = Solid(at.x, at.y, at.z + 0.02f, 0.3f);
		return on > 0.5f * Scene::kNone && at.z < on + 1.5f * radius + 0.004f;
	}

	void StrandTest::Adding(const TestSettings& set, const Hue& hue)
	{
		runs.adding = hue;
		const Fluid& f = Of(set, hue);
		for (int k = 0; k < 3; ++k) {
			runs.addingStain[k] = f.stainOwn >= 0.5f ? static_cast<std::uint8_t>(std::clamp(f.stain[k], 0.0f, 255.0f)) : static_cast<std::uint8_t>(0.78f * static_cast<float>(hue.dry[k]));
		}
	}

	// Another liquid than before: the one before is kept among the others, and its strings and drops are
	// told which of them they are from now on.
	// Which of the liquids in use this one is, for what comes from someone else: it is taken in if it is new.
	int StrandTest::KindOf(std::uint32_t a_liquid, const Fluid& a_fluid, float a_most)
	{
		if (a_liquid == liquidNow) {
			return 0;
		}
		for (std::size_t k = 0; k < others.size(); ++k) {
			if (others[k].id == a_liquid) {
				others[k].fluid = a_fluid;
				return static_cast<int>(k + 1);
			}
		}
		const std::size_t most = static_cast<std::size_t>(std::clamp(a_most, 2.0f, 16.0f)) - 1;
		if (others.size() < most) {
			others.push_back({ a_liquid, a_fluid });
			return static_cast<int>(others.size());
		}
		std::vector<int> used(others.size() + 1, 0);
		for (const auto& t : pieces) {
			++used[(std::min)(static_cast<std::size_t>(t.hue.kind), others.size())];
		}
		for (const auto& [t, since] : asleep) {
			++used[(std::min)(static_cast<std::size_t>(t.hue.kind), others.size())];
		}
		for (const auto& j : jets) {
			if (j.giver >= 0) {
				++used[(std::min)(static_cast<std::size_t>(j.hue.kind), others.size())];
			}
		}
		std::size_t nearest = 0;
		int         apart = 1 << 30;
		const Hue   own = HueOf(a_fluid);
		for (std::size_t k = 0; k < others.size(); ++k) {
			if (used[k + 1] == 0) {
				others[k] = { a_liquid, a_fluid };  // nothing behaves as that one any more
				return static_cast<int>(k + 1);
			}
			if (const int d = Hue::Apart(own, HueOf(others[k].fluid)); d < apart) {
				apart = d;
				nearest = k;
			}
		}
		++outThere.over;
		return static_cast<int>(nearest + 1);  // no room: it behaves as the nearest in colour, and keeps its own colour
	}

	std::size_t StrandTest::Shooting() const
	{
		return static_cast<std::size_t>(std::count_if(jets.begin(), jets.end(), [](const Jet& j) { return j.giver >= 0; }));
	}

	bool StrandTest::Shoot(int a_giver, const Fluid& a_fluid, std::uint32_t a_liquid, float a_amount, float a_force)
	{
		if (!known || !FromShaft(run.kind) || a_giver < 0) {
			return false;
		}
		std::size_t at = jets.size();
		for (std::size_t i = 0; i < jets.size(); ++i) {
			const auto& j = jets[i];
			// That one's own from before, or one that has been over for a while
			if (j.giver >= 0 && (j.giver == a_giver || (!j.on && j.spurt >= 0 && time - j.started > 4.0f))) {
				at = i;
				break;
			}
		}
		if (at == jets.size()) {
			if (jets.size() >= 40) {
				return false;
			}
			jets.emplace_back();
		} else {
			for (auto& t : pieces) {
				if (t.source == static_cast<int>(at)) {  // what still hung on it is let go
					t.source = -1;
					t.feeding = false;
					t.held[0] = t.Rooted(0);
				}
			}
		}
		Jet j;
		j.giver = a_giver;
		j.amount = std::clamp(a_amount, 0.05f, 20.0f);
		j.force = std::clamp(a_force, 0.1f, 5.0f);
		j.next = time + 0.1f;
		j.hue = HueOf(a_fluid, KindOf(a_liquid, a_fluid, liquidsMost));
		jets[at] = j;
		return true;
	}

	bool StrandTest::Leak(int a_giver, const Fluid& a_fluid, std::uint32_t a_liquid, float a_ml, float a_speed, float a_over)
	{
		if (a_ml <= 0 || !Shoot(a_giver, a_fluid, a_liquid, 1.0f)) {
			return false;
		}
		for (auto& j : jets) {
			if (j.giver == a_giver) {
				// Slow, it swells at the place and each bit takes about half a second: so not more of them than fit.
				j.ownSpurts = std::clamp(static_cast<int>(a_over / (a_speed < 0.7f ? 0.7f : 0.25f) + 0.5f), 1, 40);
				j.ownEach = a_ml * 1e-6f / static_cast<float>(j.ownSpurts);
				j.ownSpeed = (std::max)(0.0f, a_speed);
				j.ownGap = (std::max)(0.05f, a_over / static_cast<float>(j.ownSpurts));
				j.next = time;
			}
		}
		return true;
	}

	bool StrandTest::Bridge(int a_from, int a_to, const Fluid& a_fluid, std::uint32_t a_liquid, float a_ml)
	{
		const auto at = [&](int a_id, Vec3& a_pos) {
			for (const auto& g : placeBefore.givers) {
				if (g.id == a_id) {
					a_pos = g.tip;
					return true;
				}
			}
			return false;
		};
		Vec3 a, b;
		if (a_ml <= 0 || !at(a_from, a) || !at(a_to, b) || !Shoot(a_from, a_fluid, a_liquid, 1.0f)) {
			return false;
		}
		for (std::size_t i = 0; i < jets.size(); ++i) {
			auto& j = jets[i];
			if (j.giver != a_from) {
				continue;
			}
			j.spurt = 1 << 20;  // nothing more comes from it by itself
			j.pos = j.posBefore = a;
			const float long_ = Length(b - a);
			if (long_ > 0.25f) {
				return false;  // they are apart already
			}
			Thread t = MakeThread(a, b + Unit(a - b, { 0, 0, 1 }) * 0.002f, a_ml * 1e-6f, static_cast<std::size_t>(std::clamp(long_ / 0.008f, 3.0f, 12.0f)));
			t.hue = j.hue;
			t.held[0] = true;   // on the tip, and goes with it
			t.held[1] = false;  // at the lips: it clings there as anything that touches skin does
			t.source = static_cast<int>(i);
			t.feeding = false;
			poured += t.TotalVolume();
			Add(std::move(t));
			return true;
		}
		return false;
	}

	void StrandTest::Liquids(const TestSettings& set)
	{
		liquidsMost = set.liquidsMost;
		giver = HueOf(set.fluid, 0);
		if (set.liquidId == liquidNow) {
			liquidWas = set.fluid;
			return;
		}
		const auto renumber = [&](std::uint8_t from, std::uint8_t to, bool both) {
			const auto one = [&](Hue& h) {
				if (h.kind == from) {
					h.kind = to;
				} else if (both && h.kind == to) {
					h.kind = from;
				}
			};
			for (auto& t : pieces) {
				one(t.hue);
			}
			for (auto& [t, since] : asleep) {
				one(t.hue);
			}
			for (auto& j : jets) {
				if (j.giver >= 0) {
					one(j.hue);
				}
			}
		};
		const std::size_t most = static_cast<std::size_t>(std::clamp(set.liquidsMost, 2.0f, 16.0f)) - 1;
		std::size_t       at = others.size();
		for (std::size_t k = 0; k < others.size(); ++k) {
			if (others[k].id == set.liquidId) {
				at = k;  // it has been here before: the two change places
			}
		}
		const auto live = [](const Thread& t) { return t.hue.kind == 0; };
		const bool inUse = std::any_of(jets.begin(), jets.end(), [](const Jet& j) { return j.giver >= 0 && j.hue.kind == 0; }) || std::any_of(pieces.begin(), pieces.end(), live) || std::any_of(asleep.begin(), asleep.end(), [&](const auto& a_pair) { return live(a_pair.first); });
		if (at < others.size()) {
			others[at] = { liquidNow, liquidWas };
			renumber(0, static_cast<std::uint8_t>(at + 1), true);
		} else if (!inUse) {
			// nothing behaves as the one before any more: it need not be kept
		} else if (others.size() < most) {
			others.push_back({ liquidNow, liquidWas });
			renumber(0, static_cast<std::uint8_t>(others.size()), false);
		} else {
			// No room: the place of one that nothing behaves as any more, or else the one nearest in colour.
			std::vector<int> used(others.size() + 1, 0);
			for (const auto& t : pieces) {
				++used[(std::min)(static_cast<std::size_t>(t.hue.kind), others.size())];
			}
			for (const auto& [t, since] : asleep) {
				++used[(std::min)(static_cast<std::size_t>(t.hue.kind), others.size())];
			}
			std::size_t free_ = others.size(), nearest = 0;
			int         apart = 1 << 30;
			const Hue   was = HueOf(liquidWas);
			for (std::size_t k = 0; k < others.size(); ++k) {
				if (used[k + 1] == 0 && free_ == others.size()) {
					free_ = k;
				}
				if (const int d = Hue::Apart(was, HueOf(others[k].fluid)); d < apart) {
					apart = d;
					nearest = k;
				}
			}
			if (free_ < others.size()) {
				others[free_] = { liquidNow, liquidWas };
				renumber(0, static_cast<std::uint8_t>(free_ + 1), false);
			} else {
				renumber(0, static_cast<std::uint8_t>(nearest + 1), false);
				++outThere.over;
			}
		}
		liquidNow = set.liquidId;
		liquidWas = set.fluid;
	}

	void StrandTest::Put(const Vec3& a_at, float volume, int who)
	{
		ground.landing = upper.landing = putHue;
		Vec3 at = a_at;
		if (!(volume > 0) || !std::isfinite(at.x + at.y + at.z)) {
			return;
		}
		if (!usePuddles) {
			ground.Land(at.x, at.y, volume);
			return;
		}
		// What it came down on, as a cell would have it: one place asked straight down goes through every
		// gap and groove to a beam under the planks, and the cells around were then learned from down there.
		float on = Lies(at.x, at.y, at.z + 0.05f);
		// It came down through a gap narrower than a cell (between two planks) and stopped on what is under
		// the top: a cross beam 6 to 9 cm down. The top is right over it: it lies on that. (On the beam it
		// stood inside the table, and the cells around it were learned from down there.)
		if (on > 0.5f * Scene::kNone) {
			const float over = Lies(at.x, at.y, on + 0.17f);
			if (over > on + 0.02f && over < on + 0.13f) {
				on = over;
			}
		}
		// The top of one stone that sticks out of a wall, a knob, the head of a post: too little for a
		// puddle. It goes on down to the first thing with room for one.
		// Not level right here, but level a cell away at the same height (beside the foot of a candle stand,
		// a nail head, the leg of something that stands on the table): it lies there. Sent on down, it went
		// through the table top to the floor and left a hole in the puddle.
		if (on > 0.5f * Scene::kNone && !Level(at.x, at.y, on)) {
			for (int k = 0; k < 8; ++k) {
				const int   dx = k < 4 ? (k == 0 ? 1 : k == 1 ? -1 : 0) : (k & 1 ? 1 : -1), dy = k < 4 ? (k == 2 ? 1 : k == 3 ? -1 : 0) : (k & 2 ? 1 : -1);
				const float x = at.x + static_cast<float>(dx) * Ground::kCell, y = at.y + static_cast<float>(dy) * Ground::kCell;
				const float there = Lies(x, y, on + 0.05f);
				if (std::abs(there - on) <= 0.04f && Level(x, y, there)) {
					at.x = x;
					at.y = y;
					on = there;
					break;
				}
			}
		}
		// Still not level: the head of a post, a knob, one stone that sticks out. A bead of it stays there,
		// as on a mug, and dries; what is more than a bead goes on down.
		if (useFaces && on > 0.5f * Scene::kNone && !Level(at.x, at.y, on)) {
			volume -= runs.Sit({ at.x, at.y, on }, volume);
			if (!(volume > 0)) {
				return;
			}
		}
		for (int k = 0; k < 4 && on > 0.5f * Scene::kNone && !Level(at.x, at.y, on); ++k) {
			on = Lies(at.x, at.y, on - 0.25f);  // not what is right under it inside the same thing (the beams under a table top)
		}
		if (on <= 0.5f * Scene::kNone) {
			++shapes.none;
			if (shapes.nones.size() >= 12) {
				shapes.nones.erase(shapes.nones.begin());
			}
			const float any = scene->Under(at.x, at.y, at.z + 0.05f);
			shapes.nones.push_back({ at - placeBefore.middle, who, any > 0.5f * Scene::kNone ? at.z - any : -1.0f });
			ground.Land(at.x, at.y, volume);  // nothing among the shapes: it waits for one of the game's rays to find what is there
			return;
		}
		Ground*    g = &Ruled(at.x, at.y, on);
		Ground*    other = g == &ground ? &upper : &ground;
		const auto fits = [&](const Ground& a) { return !a.Knows(at.x, at.y) || std::abs(a.Own(at.x, at.y) - on) < 0.03f; };
		if (!fits(*g) && g->Own(at.x, at.y) > 0.5f * Scene::kNone && g->Own(at.x, at.y) < on) {
			// Right at an edge: the cell's own middle is past it, on what lies lower. It runs off on to that.
			// (It was given to the other level at the height of the top: bits of a second puddle all round
			// the rim of a table.)
			g->Land(at.x, at.y, volume);
			return;
		}
		if (!fits(*g) && fits(*other)) {
			g = other;
		}
		if (!fits(*g)) {
			const float lay = g->Lift(at.x, at.y);  // both have something else there: the newest counts, and what lay there comes with it
			ground.landing = upper.landing = Hue::Mixed(putHue, volume, g->lifted, lay);
			volume += lay;
			g->Forget(at.x, at.y);
		}
		for (int k = 0; k < 25; ++k) {
			const float x = at.x + static_cast<float>(k % 5 - 2) * Ground::kCell, y = at.y + static_cast<float>(k / 5 - 2) * Ground::kCell;
			if (!g->Knows(x, y)) {
				Know(*g, x, y, on + (k == 12 ? 0.02f : 0.07f));
			}
		}
		g->Land(at.x, at.y, volume);
	}

	// Keeps what is known two cells ahead of every puddle, and finds where a surface ends between two
	// cells (the rim of a table), as the game's rays did.
	void StrandTest::Survey(Ground& g, int which)
	{
		const std::size_t wet = g.Wet();
		int               learn = 1500;
		for (std::size_t i = 0; i < (std::min<std::size_t>)(wet, 3000) && learn > 0; ++i) {
			float x = 0, y = 0;
			g.WetPlace(surveyTurn[which]++, x, y);
			if (scene && scene->Beyond({ x, y, 0.0f }, 1.0f)) {
				continue;  // out where nothing is known: it stands as it is (see Ground::liveWithin)
			}
			float own = g.Own(x, y);
			if (own <= 0.5f * Ground::kUnknown) {
				// Wet, and nobody knows what it lies on: looked up from a little above him.
				Know(g, x, y, placeBefore.middle.z + 1.0f);
				own = g.Own(x, y);
			}
			if (own <= 0.5f * Scene::kNone) {
				continue;
			}
			if (recheck[which] > 0) {
				--recheck[which];
				// (Asked from another height the highest of the five places can be another one on rough ground:
				// it is still there if any of them is within two centimetres of what the cell has.)
				bool there = false;
				for (int k = 0; k < 5 && !there; ++k) {
					const float o = 0.015f;
					there = std::abs(Solid(x + (k == 1 ? o : k == 2 ? -o : 0.0f), y + (k == 3 ? o : k == 4 ? -o : 0.0f), own + 0.02f) - own) <= 0.02f;
				}
				if (!there) {
					// What it lay on is gone, or stands elsewhere: it comes down on what is under it now.
					// (Only the dry cells around are forgotten: a wet one nobody knows the height of was never
					// asked about again.)
					const float volume = g.Lift(x, y);
					putHue = g.lifted;
					for (int k = 0; k < 25; ++k) {
						const float qx = x + static_cast<float>(k % 5 - 2) * Ground::kCell, qy = y + static_cast<float>(k / 5 - 2) * Ground::kCell;
						if (k == 12 || g.Deep(qx, qy) <= 0) {
							g.Forget(qx, qy);
						}
					}
					++shapes.letGo;
					Put({ x, y, own + 0.02f }, volume, 5);
					continue;
				}
			}
			// Asked from the highest of this cell and the ones next to it, so that one low cell (liquid in a
			// gap between two planks) does not make its neighbours low after it.
			float ref = own;
			for (int k = 0; k < 4; ++k) {
				const float beside = g.Own(x + (k == 0 ? Ground::kCell : k == 1 ? -Ground::kCell : 0.0f), y + (k == 2 ? Ground::kCell : k == 3 ? -Ground::kCell : 0.0f));
				if (beside > own && beside < own + 0.15f) {
					ref = (std::max)(ref, beside);
				}
			}
			for (int k = 0; k < 25; ++k) {
				const float qx = x + static_cast<float>(k % 5 - 2) * Ground::kCell, qy = y + static_cast<float>(k / 5 - 2) * Ground::kCell;
				if (!g.Knows(qx, qy)) {
					Know(g, qx, qy, ref + 0.07f);
					--learn;
				}
			}
		}
		auto& wants = g.wants;
		for (int n = 0; n < 300 && !wants.empty(); ++n) {
			const auto w = wants.back();
			wants.pop_back();
			const Vec3  step{ w.side == 0 ? Ground::kCell : 0.0f, w.side == 1 ? Ground::kCell : 0.0f, 0.0f };
			const float a = g.Own(w.x, w.y), b = g.Own(w.x + step.x, w.y + step.y);
			const float high = (std::max)(a, b), low = (std::min)(a, b);
			float       from = 0, to = 1;
			if (high - low > 0.1f && low > 0.5f * Scene::kNone) {
				for (int k = 0; k < 4; ++k) {
					const float t = 0.5f * (from + to);
					const float found = Solid(w.x + step.x * t, w.y + step.y * t, high + 0.05f);
					const bool  up = found > 0.5f * Scene::kNone && std::abs(found - high) < std::abs(found - low);
					(up == (a > b) ? from : to) = t;
				}
			}
			g.SetRim(w.x, w.y, w.side, 0.5f * (from + to));
		}
	}

	// A puddle of the upper level that has run on to what belongs to the lower one goes over to it, so
	// that the two are one puddle there.
	void StrandTest::HandOver()
	{
		const std::size_t wet = upper.Wet();
		for (std::size_t i = 0; i < (std::min<std::size_t>)(wet, 300); ++i) {
			float x = 0, y = 0;
			upper.WetPlace(handTurn++, x, y);
			const float own = upper.Own(x, y);
			if (own <= 0.5f * Scene::kNone || upper.Deep(x, y) <= 0 || &Ruled(x, y, own) != &ground) {
				continue;
			}
			if (!ground.Knows(x, y)) {
				Know(ground, x, y, own + 0.02f);
			}
			if (std::abs(ground.Own(x, y) - own) < 0.03f) {
				const float comes = upper.Lift(x, y);
				ground.landing = upper.lifted;
				ground.Land(x, y, comes);
				++shapes.handed;
			}
		}
	}

	bool StrandTest::Sinks(const Thread& t, const Fluid& f, bool a_crowded) const
	{
		if (t.Segments() <= 2) {
			return t.lain > 0.12f;  // a drop
		}
		if (a_crowded) {
			return t.lain > 0.3f;  // no room to draw many more
		}
		// Part of it still hangs in the air, off the edge of a table say: that part strings and drips as
		// this liquid does, and the whole is not taken for a puddle until it has, or for four times as long.
		if (t.lain < 4 * f.settle) {
			for (const auto& p : t.pos) {
				if (p.z > Floor(p) + 0.03f) {
					return false;
				}
			}
		}
		const Vec3& low = t.pos[0].z < t.pos.back().z ? t.pos[0] : t.pos.back();
		if (Depth(low) > 0.0005f) {
			return t.lain > 0.15f + 0.002f * f.viscosity;  // on to a puddle: it melts into it, thin liquid at once
		}
		const bool  enough = t.TotalVolume() >= f.gathers * 1e-6f || Depth(low) > 0;
		return t.lain > (enough ? 1.0f : 4.0f) * f.settle;
	}

	// It runs out of an opening by itself: steadily, the faster the more open he is, and in a push each
	// time he clenches, the first the strongest. Until what was inside is gone. From each place it comes
	// out on the skin: found by following the way out back to him from a little in front.
	void StrandTest::Seep(const TestSettings& set, const TestPlace& place, float dt)
	{
		const auto places = static_cast<std::size_t>(std::clamp(place.seeps, 0, 5));
		if (jets.size() != places || places == 0) {
			return;
		}
		Vec3        out = Unit(place.seepOut, { 0, 0, -1 });
		// His bottom: the bones the game side goes by are well above the opening and under the skin. The
		// opening itself is where the rim is, if it was read as part of him, or else the edge of the
		// hole it leaves in his skin.
		Vec3 opening = place.seepAt[0], within = opening;
		bool known = false;
		if (!AtBottom(set.kind) && figure.body && seepBody != figure.body) {
			FindOpening(place.seepAt[0]);  // for his tongue
		}
		if (AtBottom(set.kind) && figure.body) {
			if (seepBody != figure.body) {
				FindOpening(place.seepAt[0]);
			}
			const auto middle = [&](const std::vector<int>& a_tris, Vec3& a_at, Vec3& a_out) {
				a_at = a_out = {};
				for (const int t : a_tris) {
					const Pose p = bodies.Placed(t);
					a_at += p.a;
					a_out += p.axes[2];
				}
				a_at = a_at * (1.0f / static_cast<float>((std::max)(std::size_t{ 1 }, a_tris.size())));
				return !a_tris.empty();
			};
			Vec3 faces, unused;
			if (middle(seepRim, opening, faces)) {
				known = true;
				if (middle(seepPassage, within, unused)) {
					out = Unit(opening - within, out);
				} else {
					out = Unit(faces, out);
				}
			}
		}
		const bool  inside = false;  // nothing starts as pieces inside him any more, see below
		const float all = set.seep * 1e-6f, open = std::clamp(set.seepOpen, 0.0f, 1.0f);
		float       rate = all * (0.015f + 0.10f * open * open);  // m3 a second
		bool        ring = false;
		// Behind his lips it is an amount on its way out as well: his lips are shut, and liquid started
		// behind them went out through his chin. It reaches the lips after the time 1.5 cm takes.
		if (set.kind == TestKind::kInMouth && time < 0.015f / (0.004f + 0.05f * open * 20.0f / (20.0f + set.fluid.viscosity))) {
			rate = 0;
		}
		if (AtBottom(set.kind)) {
			// What starts inside him is an amount on its way down the passage, not pieces of liquid in it:
			// the passage lies shut, and liquid pushed about between its walls wriggled and caught. It
			// reaches the rim after the time 3 cm takes, sooner when he is open and the liquid thin.
			if (set.kind == TestKind::kInBottom && time < 0.03f / (0.004f + 0.05f * open * 20.0f / (20.0f + set.fluid.viscosity))) {
				rate = 0;
			}
			// How he is turned: fastest with the opening downwards, slow on his back.
			rate *= std::clamp(0.35f + 0.9f * -out.z, 0.25f, 1.3f);
			// Moving shakes it loose: a step, a thrust. From how hard the opening is thrown about.
			const Vec3 speed = time > dt ? (opening - seepWas) * (1.0f / (std::max)(1e-4f, dt)) : Vec3{};
			const float thrown = time > 2 * dt ? Length(speed - seepSpeed) / (std::max)(1e-4f, dt) : 0.0f;
			seepWas = opening;
			seepSpeed = speed;
			seepShake = (std::max)(seepShake * std::exp(-dt * 3.0f), (std::min)(2.0f, thrown / 15.0f));
			rate *= 1 + seepShake;
			run.shaken = (std::max)(run.shaken, seepShake);
		}
		const int   pushes = static_cast<int>(set.seepPulses + 0.5f);
		const float since = time - 2.0f, every = 4.0f, lasts = 0.5f;
		if (const int k = static_cast<int>(std::floor(since / every)); since >= 0 && k < pushes && since - static_cast<float>(k) * every < lasts) {
			const float weaker = std::clamp(1 - set.fade, 0.2f, 1.0f);
			float       sum = 0;
			for (int i = 0; i < pushes; ++i) {
				sum += std::pow(weaker, static_cast<float>(i));
			}
			rate += 0.5f * all * std::pow(weaker, static_cast<float>(k)) / sum / lasts;
		}
		// The last of it at his bottom only keeps the skin round the rim wet for a minute more.
		if (AtBottom(set.kind) && seepLeft < 0.03f * all) {
			ring = true;
			rate = (std::min)(rate, 0.0005f * all);
		}
		if (rate <= 0) {
			seepFrom = time;  // nothing has come out yet
		}
		float some = (std::min)(seepLeft, rate * dt);
		seepLeft -= some;
		// Part of it wets the skin around the opening and runs on from there; the rest hangs from it.
		// At his mouth all of it goes on to the skin: his chin stands out further than his lip, and a
		// string hung from the lip went straight down through it. It runs over the lip and chin and
		// drips from there.
		const float onSkin = ring || !AtBottom(set.kind) ? 1.0f : 0.5f;
		seepSkin += onSkin * some;
		some *= 1 - onSkin;
		for (std::size_t i = 0; i < places; ++i) {
			auto& j = jets[i];
			j.posBefore = j.pos;
			j.dirBefore = j.dir;
			j.dir = out;
			Vec3 at = place.seepAt[i];
			if (i >= 3 && !seepTongue.empty() && !AtBottom(set.kind)) {
				// The two that start later are on his tongue, a third and two thirds of the way along it.
				at = bodies.Placed(seepTongue[seepTongue.size() * (i == 3 ? 1 : 2) / 3]).a;
			} else if (inside) {
				at = at - out * 0.015f;  // a centimetre and a half behind his lips
			} else if (known) {
				at = opening;  // the rim: liquid starts just outside it
			} else if (const float hit = bodies.March(at + out * 0.05f, out * -1.0f, 0.09f); hit >= 0) {
				at = at + out * (0.05f - hit);  // on his skin: from 5 cm in front of the place, back towards it
			}
			seepOn[i] = at;
			j.pos = at + out * (inside ? 0.0f : known ? 0.004f : 0.003f);
			if (time <= dt) {
				j.posBefore = j.pos;
			}
			const float share = places == 1 ? 1.0f : places > 3 ? (i == 0 ? 0.4f : i < 3 ? 0.2f : 0.1f) : i == 0 ? 0.5f : 0.25f;  // the middle gives most
			j.on = some > 0;
			j.oozes = true;
			j.flow = share * some / (std::max)(1e-6f, dt);
			if (!j.on) {
				for (auto& t : pieces) {  // nothing more comes: what hangs there lets go of the opening
					if (t.source == static_cast<int>(i)) {
						t.held[0] = false;
						t.source = -1;
					}
				}
			}
		}
	}

	// The triangles around the opening of his bottom, from where the game side guesses it is.
	void StrandTest::FindOpening(const Vec3& a_guess)
	{
		seepBody = figure.body;
		seepRim.clear();
		seepPassage.clear();
		seepTongue.clear();
		seepFound = 0;
		const Body& b = *figure.body;
		const auto  some = [](std::vector<int>& a_tris) {  // a few are enough for a middle
			if (a_tris.size() > 96) {
				std::vector<int> fewer;
				for (std::size_t i = 0; i < 96; ++i) {
					fewer.push_back(a_tris[i * a_tris.size() / 96]);
				}
				a_tris.swap(fewer);
			}
		};
		for (std::size_t t = 0; t < b.tris.size(); ++t) {
			const auto& p = b.tris[t].p;
			const int   part = (std::max)({ b.points[p[0]].inner, b.points[p[1]].inner, b.points[p[2]].inner });
			if (part == 4) {
				seepTongue.push_back(static_cast<int>(t));
			} else if (part == 1) {
				seepRim.push_back(static_cast<int>(t));
			} else if (part == 2) {
				seepPassage.push_back(static_cast<int>(t));
			}
		}
		if (!seepRim.empty()) {
			seepFound = seepPassage.empty() ? 2 : 3;
			some(seepRim);
			some(seepPassage);
			return;
		}
		seepPassage.clear();
		// No rim: the open edge of his skin nearest to the guess, and what lies within 3 cm of that.
		std::vector<std::pair<int, Vec3>> edges;
		float                             best = 0.14f;
		Vec3                              nearest;
		for (std::size_t t = 0; t < b.tris.size(); ++t) {
			const auto& p = b.tris[t].p;
			if (!b.points[p[0]].edge && !b.points[p[1]].edge && !b.points[p[2]].edge) {
				continue;
			}
			const Vec3 at = bodies.Placed(static_cast<int>(t)).a;
			if (const float far_ = Length(at - a_guess); far_ < 0.14f) {
				edges.emplace_back(static_cast<int>(t), at);
				if (far_ < best) {
					best = far_;
					nearest = at;
				}
			}
		}
		for (const auto& [t, at] : edges) {
			if (Length(at - nearest) < 0.03f) {
				seepRim.push_back(t);
			}
		}
		seepFound = seepRim.empty() ? 0 : 1;
		some(seepRim);
	}

	std::vector<int> StrandTest::OpeningNear(const Vec3& a_guess, bool a_mouth)
	{
		std::vector<int> rim;
		if (!figure.body) {
			return rim;
		}
		const Body& b = *figure.body;
		const auto  part = [&](std::size_t t) {
			const auto& p = b.tris[t].p;
			return (std::max)({ b.points[p[0]].inner, b.points[p[1]].inner, b.points[p[2]].inner });
		};
		const auto edge = [&](std::size_t t) {
			const auto& p = b.tris[t].p;
			return b.points[p[0]].edge || b.points[p[1]].edge || b.points[p[2]].edge;
		};
		if (a_mouth) {
			// The lips: the open edge of the skin itself (not of what lies inside the mouth) round there.
			for (std::size_t t = 0; t < b.tris.size(); ++t) {
				if (edge(t) && part(t) == 0 && Length(bodies.Placed(static_cast<int>(t)).a - a_guess) < 0.055f) {
					rim.push_back(static_cast<int>(t));
				}
			}
		}
		// A bottom: a rim of its own (a mesh for it) within reach; else the open edge of the skin nearest
		// to the guess, and all of that edge round the opening (only the part of it nearest to the guess,
		// the place came out above the opening: the guess comes from bones that lie above it).
		for (int pass = 0; pass < 2 && rim.empty() && !a_mouth; ++pass) {
			std::vector<std::pair<int, Vec3>> some;
			float                             best = 0.14f;
			Vec3                              nearest;
			for (std::size_t t = 0; t < b.tris.size(); ++t) {
				if (!(pass == 0 ? part(t) == 1 : edge(t))) {
					continue;
				}
				const Vec3 at = bodies.Placed(static_cast<int>(t)).a;
				if (const float off = Length(at - a_guess); off < 0.14f) {
					some.emplace_back(static_cast<int>(t), at);
					if (off < best) {
						best = off;
						nearest = at;
					}
				}
			}
			for (const auto& [t, at] : some) {
				if (Length(at - nearest) < 0.07f) {
					rim.push_back(t);
				}
			}
		}
		if (rim.size() > 96) {  // a few are enough
			std::vector<int> fewer;
			for (std::size_t i = 0; i < 96; ++i) {
				fewer.push_back(rim[i * rim.size() / 96]);
			}
			rim.swap(fewer);
		}
		return rim;
	}

	void StrandTest::AimJets(const TestSettings& set, const TestPlace& place, float dt)
	{
		if (Seeps(set.kind)) {
			Seep(set, place, dt);
			return;
		}
		for (std::size_t i = 0; i < jets.size(); ++i) {
			auto& j = jets[i];
			j.posBefore = j.pos;
			j.dirBefore = j.dir;
			if (set.kind == TestKind::kFace) {
				const float up = set.jetAngle * kPi / 180;
				const Vec3  way = place.forward * std::cos(up) + Vec3{ 0, 0, 1 } * std::sin(up);
				j.pos = place.face + way * set.jetDistance;
				// Aimed a little high, for the drop on the way.
				const float t = set.jetDistance / (std::max)(0.5f, 0.7f * set.strength);
				j.dir = Unit(place.face + Vec3{ 0, 0, 0.5f * 9.81f * t * t } - j.pos, way * -1.0f);
			} else if (FromShaft(set.kind)) {
				// From the skin, wherever the bones put that. It breathes and swells, so ease towards it.
				// (The nipples are looked for on the chest from further off: where they are is measured from the
				// shoulders and the spine, and a chest is as deep as it is.)
				// (The nipples and the vagina are looked for from well outside him, over a longer way: where they
				// are is measured from bones that lie deep in the chest and the pelvis. Looked for from a
				// start inside him, the way back led on through him to the skin of his back: 0.9.19.)
				const bool  second = i == 1 && place.hasTip2 && j.giver < 0;
				Vec3        tip = second ? place.tip2 : place.tip;
				const float reach = place.tipReach > 0 ? place.tipReach : 0.08f;
				Vec3        look = second ? place.tipDirection2 : place.tipDirection;
				if (j.giver >= 0) {  // someone else's shaft
					const auto whose = std::find_if(place.givers.begin(), place.givers.end(), [&](const TestPlace::Giver& g) { return g.id == j.giver; });
					if (whose == place.givers.end()) {
						j.on = false;  // that one is gone: no more comes
						j.rest = 0;
						j.spurt = 1 << 20;
						// And what hung on it lets go: it stayed where the place had last been, with its
						// other end on someone who walked away.
						for (auto& t : pieces) {
							if (t.source == static_cast<int>(i) && t.held[0]) {
								t.held[0] = false;
								t.feeding = false;
								t.source = -1;
							}
						}
						continue;
					}
					tip = whose->tip;
					look = whose->direction;
					j.loose = whose->opening != 0 || whose->fixed || whose->reach > 0;
					if (whose->opening && figure.body) {
						if (j.rimOf != figure.body) {
							j.rim = OpeningNear(tip, whose->opening == 2);
							j.rimOf = figure.body;
						}
						if (!j.rim.empty()) {
							Vec3 rim{};
							for (const int t : j.rim) {
								rim += bodies.Placed(t).a;
							}
							rim = rim * (1.0f / static_cast<float>(j.rim.size()));
							if (whose->faced) {
								look = whose->front;
							}
							if (whose->around >= 0) {
								// The place on the lips' edge that lies that far round from the middle of the upper lip:
								// so far to one side, and on the upper or the lower lip. (By how far to the side and
								// which lip, not by the angle from the middle: a shut mouth is a line, not a ring.)
								const Vec3  up = Unit(whose->up, { 0, 0, 1 }), side = Unit(Cross(up, look), { 1, 0, 0 });
								const float turn = 2 * kPi * whose->around;
								const bool  lower = std::cos(turn) < 0;
								float       wide = 0.005f;
								for (const int t : j.rim) {
									wide = (std::max)(wide, std::abs(Dot(bodies.Placed(t).a - rim, side)));
								}
								const float want = std::sin(turn) * wide;
								float       best = 1e9f;
								Vec3        at = rim;
								for (const int t : j.rim) {
									const Vec3  p = bodies.Placed(t).a, d = p - rim;
									// (Nearest to that far to the side; of those, the lowest or the highest.)
									const float off = (std::max)(0.0f, std::abs(Dot(d, side) - want) - 0.15f * wide) * 10 + (lower ? Dot(d, up) : -Dot(d, up));
									if (off < best) {
										best = off;
										at = p;
									}
								}
								rim = at;
							}
							j.dir = whose->aimed ? whose->aim : look;
							j.out = 0;
							j.pos = rim + look * 0.004f;
							goto placed;
						}
					}
					// (An opening found in the skin goes before a place that bones give: 0.9.59 had it the other way
					// round, so a head with bones for its lips never had its lips looked for.)
					if (whose->fixed) {
						j.dir = whose->aimed ? whose->aim : look;
						j.out = 0;
						j.pos = tip;
						goto placed;
					}
					if (whose->reach > 0) {  // a place of its own kind (a mouth, an opening): its own way of being looked for
						j.dir = look;
						if (const float d = bodies.March(tip + look * 0.03f, look * -1.0f, whose->reach); d >= 0) {
							const float to = std::clamp(0.03f - d + 0.001f, 0.03f - whose->reach, 0.03f);
							j.out = j.out == 0 ? to : j.out + (to - j.out) * (1 - std::exp(-dt * 12));
						} else if (j.out == 0) {
							j.out = -whose->back;
						}
						j.pos = tip + look * j.out;
						if (whose->aimed) {
							j.dir = whose->aim;
						}
						goto placed;
					}
				}
				j.dir = look;
				if (set.kind == TestKind::kStreamAnus && figure.body) {
					// From the opening itself, as "Runs out of his bottom" finds it: the middle of the rim.
					if (seepBody != figure.body) {
						FindOpening(place.seepAt[0]);
					}
					Vec3 rim{};
					for (const int t : seepRim) {
						rim += bodies.Placed(t).a;
					}
					if (!seepRim.empty()) {
						rim = rim * (1.0f / static_cast<float>(seepRim.size()));
						const float k = std::clamp(set.streamAngle, 0.0f, 1.0f);
						j.dir = Unit(Vec3{ 0, 0, -1 } * (1 - k) + look * k, look);
						j.pos = rim + j.dir * 0.004f;
						j.out = 0;
						goto placed;
					}
				}
				if (set.kind == TestKind::kStreamVagina && place.tipReach > 0) {
					const float k = std::clamp(set.streamAngle, 0.0f, 1.0f);
					const Vec3  aim = place.hasAim ? place.tipAim : look;
					j.dir = Unit(Vec3{ 0, 0, -1 } * (1 - k) + aim * k, aim);
				}
				if (set.kind == TestKind::kStreamNipples && place.hasAim) {
					j.dir = second ? place.tipAim2 : place.tipAim;
				}
				if (const float d = bodies.March(tip + look * 0.03f, look * -1.0f, reach); d >= 0) {
					const float to = std::clamp(0.03f - d + 0.001f, 0.03f - reach, 0.03f);
					j.out = time == 0 || j.out == 0 ? to : j.out + (to - j.out) * (1 - std::exp(-dt * 12));
				} else if (j.out == 0 && place.tipBack > 0) {
					j.out = -place.tipBack;  // no skin found: where the bones put it, not out in the air where the looking started
				}
				j.pos = tip + look * (j.out + place.tipForward);
			placed:
				if (std::exchange(j.fresh, false)) {
					// (Placed for the first time: it has not come from anywhere. What it gave in that first
					// moment was drawn out from where nothing is to where it is: a line across the room for
					// one frame, 0.9.52 to 0.9.58.)
					j.posBefore = j.pos;
					j.dirBefore = j.dir;
				}
			} else {
				if (set.kind == TestKind::kBurst || set.kind == TestKind::kPour) {
					// Where the sliders put it, in front of him as he stands now: worked out once at the
					// start of a run, it stayed where he had been and turned up only when a setting changed.
					const Vec3 from = place.forward * set.burstAway + Vec3{ 0, 0, place.floor + set.burstUp - place.middle.z };
					const Vec3 way = j.aim - j.offset;  // each jet's own way, set at the start
					j.pos = place.middle + from + way * 0.03f;
					j.dir = Unit(way, { 0, 0, -1 });
				} else {
					j.pos = place.middle + j.offset;
					j.dir = Unit(place.middle + j.aim - j.pos, { 0, 0, -1 });
				}
			}
			if (time == 0) {
				j.posBefore = j.pos;
				j.dirBefore = j.dir;
			}

			if (j.on || j.spurt >= 0) {
				const Vec3 a = Unit(Cross(j.dir, std::abs(j.dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 }), { 1, 0, 0 });
				j.dir = Unit(j.dir + a * j.aside[0] + Cross(j.dir, a) * j.aside[1], j.dir);
			}

			const bool stream = Steady(set.kind);
			const bool one = set.kind == TestKind::kStress || set.kind == TestKind::kBurst || stream;
			const int  spurts = one ? 1 : (std::max)(1, static_cast<int>(set.spurts + 0.5f));
			const int  releases = one ? 1 : (std::max)(1, static_cast<int>(set.releases + 0.5f));
			const auto by = [&](float a_most) { return one ? 1.0f : 1 + set.varied * a_most * (2 * Random() - 1); };
			if (j.on && time - j.started >= j.lasts) {
				j.on = false;
				for (auto& t : pieces) {
					if (t.source == static_cast<int>(i) && t.feeding) {
						t.feeding = false;
						// The end of a spurt stays on the tip and dribbles. A jet from thin air just ends.
						// (Nor does what spurts out of a mouth or a bottom stay on it: it left a thread stretched after it.)
						t.held[0] = set.kind == TestKind::kShaft && !(j.ownSpurts > 0 && j.speed >= 0.7f) && !j.loose;
					}
					// A slow stream swells at the tip. Fed for ever it would only grow: once it is as heavy as
					// a drop of this liquid gets, it falls and the next one starts.
					if ((stream || j.ownSpurts > 0) && t.source == static_cast<int>(i) && t.held[0] && t.TotalVolume() > (0.05f + 0.15f * set.fluid.together) * 1e-6f) {
						// As one round drop: the short string it grew as had beads along it and looked like bubbles.
						Vec3 at, going;
						for (std::size_t k = 0; k < t.pos.size(); ++k) {
							at += t.pos[k];
							going += t.vel[k];
						}
						const float each = 1.0f / static_cast<float>(t.pos.size());
						const Hue own = t.hue;
						t = MakeDrop(at * each, going * each, t.TotalVolume());
						t.hue = own;
					}
				}
			}
			const bool own = j.ownSpurts > 0;  // a leak: its own count, amount and speed
			const bool last = !own && (j.spurt + 1) % spurts == 0 && j.spurt >= 0;  // of its release
			const int  drips = !own && set.dribble > 0 && set.kind == TestKind::kShaft ? 2 + static_cast<int>(6 * set.dribble + 0.5f) : 0;
			const bool drip = last && j.drips < drips && j.rest <= 0;
			if (j.on || time + dt <= j.next || (!stream && j.spurt + 1 >= (own ? j.ownSpurts : spurts * releases) && !drip && j.rest <= 0) || (FromShaft(set.kind) && !place.hasTip && j.giver < 0)) {
				continue;
			}
			const auto strength = [&](int a_spurt) {
				return std::exp(-1.0f * set.fade * static_cast<float>(a_spurt % spurts)) * std::pow(1 - 0.8f * set.tiring, static_cast<float>(a_spurt / spurts));
			};
			float amount;
			if (j.rest > 0) {  // it broke off: the other part follows at once
				amount = std::exchange(j.rest, 0.0f);
				j.lasts = 0.4f * kSpurt;
				j.next = j.started + kBetween * by(0.5f);
			} else if (drip) {
				// The last of it swells into a drop and falls, again and again: each one smaller and later.
				const float later = std::pow(1.3f, static_cast<float>(j.drips));
				amount = (std::min)(0.9e-6f, (0.05f + 0.12f * set.dribble) * set.jetAmount * 1e-6f) * strength(j.spurt - (spurts - 1)) * std::pow(0.8f, static_cast<float>(j.drips)) * by(0.4f);
				j.speed = 0;
				j.lasts = 0.5f * later;
				j.next = time + j.lasts + 0.5f * later * by(0.4f);
				if (++j.drips >= drips) {
					j.next = (std::max)(j.next, time + set.releaseGap * by(0.4f));
				}
			} else if (own) {
				++j.spurt;
				j.speed = j.ownSpeed * by(0.25f);
				j.lasts = kSpurt * by(0.4f);
				amount = j.ownEach * by(0.3f);
				for (float& a : j.aside) {
					a = 0.15f * set.varied * (Random() + Random() - 1);
				}
				j.next = time + (std::max)(j.lasts + 0.02f, j.ownGap * by(0.3f));
			} else {
				++j.spurt;
				j.drips = 0;
				const float weaker = one ? 1.0f : strength(j.spurt);
				j.speed = set.strength * (j.giver >= 0 ? j.force : 1.0f) * std::sqrt(weaker) * by(0.35f);
				j.lasts = kSpurt * by(0.4f);
				amount = set.jetAmount * 1e-6f * weaker * by(0.6f);
				for (float& a : j.aside) {
					a = one ? 0.0f : 0.22f * set.varied * (Random() + Random() - 1);
				}
				if (!one && Random() < 0.6f * set.varied) {
					j.rest = 0.35f * amount;
					amount -= j.rest;
					j.lasts *= 0.6f;
					j.next = time + j.lasts + 0.06f;
				} else {
					j.next = time + ((j.spurt + 1) % spurts ? kBetween * by(0.5f) : drips ? 0.6f : set.releaseGap * by(0.4f));
				}
			}
			if (stream && !own) {
				// A steady stream is one short spurt after another with nothing between and nothing that
				// swells or fades: so much a second at one speed.
				j.speed = set.kind == TestKind::kPour ? (std::max)(0.3f, set.streamSpeed) : set.streamSpeed;  // a pour with no speed would pile up at the spout
				j.lasts = 0.25f;
				amount = set.streamRate * 1e-6f * j.lasts;
				j.next = time + j.lasts;
				j.rest = 0;
			}
			amount *= j.giver >= 0 ? j.amount : 1.0f;
			for (float& a : j.surge) {
				a = one ? 0.5f : Random();
			}
			// Too weak to fly, it swells at the tip and hangs from there. A thin string crumpled up on the
			// spot is what liquid with nothing behind it never does.
			j.oozes = FromShaft(set.kind) && j.speed < 0.7f + 0.6f * set.fluid.together;
			if (j.oozes) {
				j.lasts = (std::max)(j.lasts, 0.45f);
				j.next = (std::max)(j.next, time + j.lasts + 0.1f);
				if (stream && !own) {  // no pause, and as much as that longer time asks for
					j.next = time + j.lasts;
					amount = set.streamRate * 1e-6f * j.lasts;
				}
			}
			j.on = true;
			j.started = time;
			j.flow = amount / j.lasts;
			if (j.oozes) {
				continue;  // see Update
			}
			for (auto& t : pieces) {
				if (t.source == static_cast<int>(i)) {
					t.held[0] = false;  // pushed off by the next one
					t.source = -1;
				}
			}
			const float first = j.flow * 0.004f;
			Thread      t = MakeThread(j.pos, j.pos + j.dir * 0.004f, first, 1, j.dir * j.speed, j.dir * j.speed);
			t.hue = j.giver >= 0 ? j.hue : giver;
			t.held[0] = t.held[1] = false;
			t.source = static_cast<int>(i);
			t.feeding = true;
			if (stream) {
				// As wide as asked for, to look at: so many times what this much liquid at this speed is.
				const float real = std::sqrt(set.streamRate * 1e-6f / (3.1416f * (std::max)(0.05f, j.speed)));
				t.wide = std::clamp(0.0005f * set.streamWidth / (std::max)(1e-5f, real), 1.0f, 12.0f);
			}
			t.thick = by(0.5f);
			poured += first;
			Add(std::move(t));
		}
	}

	void StrandTest::Undress()
	{
		if (off == figure.gone) {
			return;
		}
		off = figure.gone;
		for (auto& t : pieces) {
			for (const int e : { 0, 1 }) {
				if (t.Rooted(e) && bodies.Gone(t.root[e].tri)) {
					t.held[e] = false;
					t.root[e].tri = -1;
				}
			}
			for (auto& c : t.touch) {
				if (bodies.Gone(c.shape)) {
					c = {};
				}
			}
		}
		for (std::size_t i = trails.lines.size(); i-- > 0;) {
			const auto& l = trails.lines[i];
			if (std::any_of(l.marks.begin(), l.marks.end(), [&](const auto& m) { return bodies.Gone(m.at[0].tri); })) {
				trails.Drop(i);
			}
		}
		film.Undress(bodies);
	}

	void StrandTest::Ooze(float dt)
	{
		for (std::size_t i = 0; i < jets.size(); ++i) {
			const auto& j = jets[i];
			if (!j.on || !j.oozes) {
				continue;
			}
			const float some = j.flow * dt;
			Thread*     to = nullptr;
			for (auto& t : pieces) {
				if (t.source == static_cast<int>(i) && t.held[0] && t.Segments() >= 2) {
					to = &t;
				}
			}
			if (to) {
				// In at the top, over the first bit of it: from there it slides down by itself.
				const std::size_t n = (std::min)(to->Segments(), std::size_t{ 2 });
				for (std::size_t s = 0; s < n; ++s) {
					to->volume[s] += some / static_cast<float>(n);
				}
			} else {
				const Vec3 carried = (j.pos - j.posBefore) * (1 / dt);
				Thread     t = MakeThread(j.pos, j.pos + Unit(j.dir * 0.4f + Vec3{ 0, 0, -1 }, { 0, 0, -1 }) * 0.004f, some, 2, carried, carried);
				t.hue = j.giver >= 0 ? j.hue : giver;
				t.held[1] = false;
				t.source = static_cast<int>(i);
				Add(std::move(t));
			}
			poured += some;
		}
	}

	// Strings that touch become one. The bigger takes the smaller in from its ends, as a zip closes, and
	// what lies close beside it is drawn to it.
	void StrandTest::Zip(const Fluid& f, float dt)
	{
		if (f.together <= 0) {
			return;
		}
		struct Box
		{
			Vec3 lo, hi;
		};
		static std::vector<Box> boxes;
		boxes.resize(pieces.size());
		const float reach = 0.002f + 0.009f * f.together;
		for (std::size_t i = 0; i < pieces.size(); ++i) {
			auto& b = boxes[i];
			b.lo = b.hi = pieces[i].pos[0];
			for (const auto& p : pieces[i].pos) {
				b.lo = { (std::min)(b.lo.x, p.x), (std::min)(b.lo.y, p.y), (std::min)(b.lo.z, p.z) };
				b.hi = { (std::max)(b.hi.x, p.x), (std::max)(b.hi.y, p.y), (std::max)(b.hi.z, p.z) };
			}
		}
		for (std::size_t i = 0; i < pieces.size(); ++i) {
			auto& a = pieces[i];
			if (a.volume.empty() || a.bead || a.feeding || a.Segments() < 2 || a.age < 0.05f || a.lain > 0) {  // what lies on the ground stays as it fell
				continue;
			}
			const float va = a.TotalVolume();
			bool        near_ = false;
			for (std::size_t k = 0; k < pieces.size() && !a.volume.empty(); ++k) {
				auto& b = pieces[k];
				if (k != i && boxes[i].hi.z < boxes[k].lo.z + 0.002f && !a.volume.empty() && !b.volume.empty() && boxes[i].lo.x <= boxes[k].hi.x + reach && boxes[k].lo.x <= boxes[i].hi.x + reach &&
					boxes[i].lo.y <= boxes[k].hi.y + reach && boxes[k].lo.y <= boxes[i].hi.y + reach && boxes[k].lo.z - boxes[i].hi.z <= reach && (b.held[0] || b.held[1] || b.Touching() > 0)) {
					++run.upward;  // it hangs below one that sits on skin: it is never drawn up into it. (Two parts of one falling stream still join.)
					continue;
				}
				if (k == i || b.lain > 0 || b.volume.empty() || b.bead || b.Segments() < 3 || boxes[i].lo.x > boxes[k].hi.x + reach || boxes[k].lo.x > boxes[i].hi.x + reach ||
					boxes[i].lo.y > boxes[k].hi.y + reach || boxes[k].lo.y > boxes[i].hi.y + reach || boxes[i].lo.z > boxes[k].hi.z + reach || boxes[k].lo.z > boxes[i].hi.z + reach) {
					continue;
				}
				const float vb = b.TotalVolume();
				if (vb < va || (vb == va && k > i)) {
					continue;
				}
				const auto closest = [&](const Vec3& p, std::size_t& seg, float& x) {
					float best = 1e9f;
					for (std::size_t s = 0; s < b.Segments(); ++s) {
						const Vec3  e = b.pos[s + 1] - b.pos[s];
						const float y = std::clamp(Dot(p - b.pos[s], e) / (std::max)(1e-9f, Dot(e, e)), 0.0f, 1.0f);
						const float d = Length(p - b.pos[s] - e * y);
						if (d < best) {
							best = d;
							seg = s;
							x = y;
						}
					}
					return best;
				};
				std::size_t seg = 0;
				float       x = 0;
				for (std::size_t p = 0; p < a.pos.size(); ++p) {
					if (a.touch[p].shape >= 0 || (p == 0 && a.held[0]) || (p + 1 == a.pos.size() && a.held[1])) {
						continue;
					}
					const float d = closest(a.pos[p], seg, x);
					if (d > reach || d < 1e-5f) {
						continue;
					}
					const Vec3 to = b.pos[seg] + (b.pos[seg + 1] - b.pos[seg]) * x - a.pos[p];
					const Vec3 v = b.vel[seg] + (b.vel[seg + 1] - b.vel[seg]) * x;
					a.vel[p] += to * (25 * f.together * dt / d);
					a.vel[p] += (v - a.vel[p]) * (1 - std::exp(-dt * 8 * f.together));  // and goes along with it
				}
				for (const bool last : { false, true }) {
					while (!a.volume.empty() && !a.held[last ? 1 : 0]) {
						const std::size_t end = last ? a.pos.size() - 1 : 0, s = last ? a.Segments() - 1 : 0;
						if (closest(a.pos[end], seg, x) > 1.1f * (a.Radius(s) + b.Radius(seg)) + 0.0008f) {
							break;
						}
						near_ = true;
						if (a.zipped < a.len[s]) {
							break;
						}
						a.zipped -= a.len[s];
						const float share = a.volume[s] / (a.volume[s] + b.volume[seg]);
						for (const std::size_t p : { seg, seg + 1 }) {
							if (b.touch[p].shape < 0 && !(p == 0 && b.held[0]) && !(p + 1 == b.pos.size() && b.held[1])) {
								b.vel[p] += (a.vel[end] - b.vel[p]) * (0.5f * share);
							}
						}
						b.hue = Hue::Mixed(b.hue, b.TotalVolume(), a.hue, a.volume[s]);
						b.volume[seg] += a.volume[s];
						b.warm = b.warm + (a.warm - b.warm) * share;
						if (a.Segments() == 1) {
							a.volume.clear();
							++run.merged;
						} else if (last) {
							a.DropLast();
						} else {
							a.DropFirst();
						}
					}
				}
			}
			a.zipped = near_ ? (std::min)(a.zipped + dt * (0.08f + 0.5f * f.together), 0.02f) : 0.0f;
		}
		std::erase_if(pieces, [](const Thread& t) { return t.volume.empty(); });
	}

	void StrandTest::Combine()
	{
		struct Bound
		{
			Vec3  c;
			float r;
		};
		static std::vector<Bound> bounds;
		bounds.resize(pieces.size());
		for (std::size_t i = 0; i < pieces.size(); ++i) {
			const auto& t = pieces[i];
			Vec3        lo = t.pos[0], hi = t.pos[0];
			for (const auto& p : t.pos) {
				lo = { (std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z) };
				hi = { (std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z) };
			}
			float r = 0;
			for (std::size_t s = 0; s < t.Segments(); ++s) {
				r = (std::max)(r, t.Radius(s));
			}
			bounds[i] = { (lo + hi) * 0.5f, 0.5f * Length(hi - lo) + r };
		}
		for (std::size_t i = 0; i < pieces.size(); ++i) {
			auto& a = pieces[i];
			// Short pieces only: a long strand keeps its shape until the film can take it over.
			if (a.volume.empty() || a.held[0] || a.held[1] || a.feeding || a.Segments() > 6 || a.age < 0.1f || a.lain > 0) {
				continue;
			}
			const float va = a.TotalVolume();
			for (std::size_t k = 0; k < pieces.size(); ++k) {
				auto& b = pieces[k];
				if (b.lain > 0) {
					continue;  // nor does anything join what lies on the ground
				}
				// Nor is a piece drawn up into one above it that sits on skin: a drop under a pool on his chin
				// went back up into it.
				if (k != i && !b.volume.empty() &&
					((bounds[i].c.z + bounds[i].r < bounds[k].c.z && (b.held[0] || b.held[1] || b.Touching() > 0)) || (bounds[k].c.z + bounds[k].r < bounds[i].c.z && a.Touching() > 0))) {
					++run.upward;
					continue;
				}
				if (k == i || b.volume.empty() || b.age < 0.1f || Length(bounds[i].c - bounds[k].c) > bounds[i].r + bounds[k].r) {
					continue;
				}
				const float vb = b.TotalVolume();
				if (vb < va || (vb == va && k > i)) {
					continue;  // the bigger one takes in the smaller
				}
				// Skin does not carry a drop of any size. Two big ones run on side by side.
				constexpr float most = 8e-6f;  // m3
				if (va + vb > most && b.Touching() > 0) {
					continue;
				}
				float       best = 2;
				std::size_t seg = 0;
				for (std::size_t s = 0; s < b.Segments(); ++s) {
					const Vec3 e = b.pos[s + 1] - b.pos[s];
					for (std::size_t p = 0; p < a.pos.size(); ++p) {
						const float x = std::clamp(Dot(a.pos[p] - b.pos[s], e) / (std::max)(1e-9f, Dot(e, e)), 0.0f, 1.0f);
						const float d = Length(a.pos[p] - b.pos[s] - e * x) / (a.PointRadius(p) + b.Radius(s));
						if (d < best) {
							best = d;
							seg = s;
						}
					}
				}
				if (best >= (a.Touching() && b.Touching() ? 1.0f : 0.9f)) {
					continue;
				}
				Vec3 v;
				for (const auto& x : a.vel) {
					v += x * (1.0f / static_cast<float>(a.vel.size()));
				}
				const float share = va / (va + b.volume[seg]);
				for (const std::size_t p : { seg, seg + 1 }) {
					if (b.touch[p].shape < 0) {
						b.vel[p] += (v - b.vel[p]) * share;
					}
				}
				b.hue = Hue::Mixed(b.hue, b.TotalVolume(), a.hue, va);
				b.volume[seg] += va;
				a.volume.clear();
				++run.merged;
				break;
			}
		}
		std::erase_if(pieces, [](const Thread& t) { return t.volume.empty(); });
	}

	// Liquid too far off for anything to be known about what it lies on. Until 0.9.46 it was lost there:
	// puddles when the square of ground moved on without them, strings when the shapes under them were
	// no longer read and they fell through the floor.
	void StrandTest::FarAway(const TestSettings& set, float dt)
	{
		farClock += dt;
		// The safety net: nothing stays longer than this, whatever else happens to it or fails to.
		const float most = set.fluid.lasts > 0 ? set.fluid.lasts : set.keepFor;
		ground.oldest = upper.oldest = runs.oldest = (std::max)(0.0f, most);
		const bool read = scene && scene->reach > 0 && useHeights;
		for (Ground* g : { &ground, &upper }) {
			g->liveAt = read ? scene->middle : Vec3{};
			g->liveWithin = read ? (std::max)(1.0f, scene->reach - 1.0f) : 0.0f;
		}
		for (int w = 0; w < 2; ++w) {
			Ground& g = w ? upper : ground;
			for (const auto& k : g.left) {
				parked[w].push_back({ k, farClock });
			}
			outThere.parked += static_cast<int>(g.left.size());
			g.left.clear();
		}
		if (poured != pouredSeen) {
			pouredSeen = poured;
			sinceFresh = 0;
		} else {
			sinceFresh += dt;
		}
		if (most > 0) {
			// A string or drop older than that is gone, wherever it is.
			std::erase_if(pieces, [&](const Thread& t) {
				if (t.age <= most || t.feeding) {
					return false;
				}
				removed += t.TotalVolume();
				++outThere.expired;
				return true;
			});
			// And when nothing new has come for that long, everything there is must be that old: all of it
			// goes, also what no other rule would ever have taken away.
			if (sinceFresh > most + 10.0f) {
				sinceFresh = 0;
				if (!pieces.empty() || !film.Empty() || !trails.lines.empty() || ground.Wet() + upper.Wet() > 0 || !runs.runs.empty() || !runs.marks.empty() || !parked[0].empty() || !parked[1].empty() || !asleep.empty()) {
					++outThere.wiped;
					pieces.clear();
					trails.Clear();
					film.Clear();
					ground.Clear();
					upper.Clear();
					runs.Clear();
					ForgetFar();
				}
			}
		}
		if ((farLook -= dt) > 0) {
			return;
		}
		farLook = 0.5f;
		for (int w = 0; w < 2; ++w) {
			Ground& g = w ? upper : ground;
			auto&   list = parked[w];
			for (std::size_t k = 0; k < list.size();) {
				Ground::Kept cell = list[k].cell;
				cell.age += farClock - list[k].since;  // it went on drying out there
				bool done = most > 0 && cell.age > most;
				outThere.expired += done;
				if (!done && g.Holds(cell.x, cell.y, 8) && g.Restore(cell)) {
					done = true;
					++outThere.back;
				}
				if (done) {
					list[k] = list.back();
					list.pop_back();
				} else {
					++k;
				}
			}
			// No more than this is kept: the oldest goes first.
			constexpr std::size_t kMost = 150000, kDownTo = 120000;
			if (list.size() > kMost) {
				std::nth_element(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(list.size() - kDownTo), list.end(), [](const Parked& a, const Parked& b) { return a.since < b.since; });
				outThere.over += static_cast<int>(list.size() - kDownTo);
				list.erase(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(list.size() - kDownTo));
			}
		}
		if (!(scene && scene->reach > 0 && useStrands)) {
			return;
		}
		const auto beyond = [&](const Thread& t, float margin) {
			return !t.pos.empty() && scene->Beyond(t.pos[0], margin) && scene->Beyond(t.pos[t.pos.size() / 2], margin) && scene->Beyond(t.pos.back(), margin);
		};
		for (std::size_t k = 0; k < asleep.size();) {
			auto&       t = asleep[k].first;
			const float slept = farClock - asleep[k].second;
			bool        done = most > 0 && t.age + slept > most;
			outThere.expired += done;
			if (!done && !beyond(t, 2.0f) && pieces.size() + 16 < kMaxPieces) {
				t.age += slept;
				pieces.push_back(std::move(t));
				done = true;
				++outThere.woke;
			}
			if (done) {
				asleep.erase(asleep.begin() + static_cast<std::ptrdiff_t>(k));  // in order: the oldest stay first
			} else {
				++k;
			}
		}
		// What lies or hangs out there, on nothing of him and fed by nothing, and has come to rest.
		for (std::size_t k = 0; k < pieces.size();) {
			auto&      t = pieces[k];
			const bool rests = !t.volume.empty() && !t.feeding && t.trail < 0 && t.Touching() == 0 && !t.Rooted(0) && !t.Rooted(1) && !t.held[1] && (!t.held[0] || t.pinned > 0) &&
			                   (t.lain > 0.3f || t.pinned > 0 || t.faced > 0.2f);
			if (rests && beyond(t, 1.0f)) {
				asleep.emplace_back(std::move(t), farClock);
				pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(k));
				++outThere.slept;
			} else {
				++k;
			}
		}
		if (constexpr std::size_t kMost = 300; asleep.size() > kMost) {
			outThere.over += static_cast<int>(asleep.size() - kMost);
			asleep.erase(asleep.begin(), asleep.begin() + static_cast<std::ptrdiff_t>(asleep.size() - kMost));
		}
	}

	StrandTest::Event StrandTest::Update(const TestSettings& set, const TestPlace& place, float dt)
	{
		if (dt <= 0) {
			return kNothing;
		}
		placeBefore = place;
		ground.Centre(place.middle, place.floor);
		{
			const bool have = scene && scene->Count() > 0;
			const bool puddles = have && set.realPuddles;
			if (puddles != usePuddles) {
				// The two ways know different heights for the same cell: it starts with none, and dry.
				ground.Unlearn();
				upper.Unlearn();
				ForgetFar();
			}
			usePuddles = puddles;
			useStrands = have && set.realStrands;
			useFaces = useStrands && set.realFaces;
			useHeights = usePuddles || useStrands;
			upper.most = 8000;
			ground.from = upper.from = place.middle;
			if (usePuddles) {
				upper.Centre(place.middle, place.floor);
			}
			if (have && scene->moved != sceneMoved) {
				sceneMoved = scene->moved;
				// Something was taken away or moved: is what each puddle lies on still there. (The runs find out
				// by themselves: one whose face is gone falls.)
				recheck[0] = ground.Wet() * 3 / 2 + 16;
				recheck[1] = upper.Wet() * 3 / 2 + 16;
			}
		}
		FarAway(set, dt);
		Liquids(set);
		film.use = std::clamp(static_cast<int>(set.layerPieces + 0.5f), 1, Film::kPieces);
		const float real = dt;  // after a hitch the hands have moved for this long, not for the clamped time
		dt = (std::min)(dt, 0.05f);
		const bool body = UsesBody(set.kind);
		const bool blob = set.kind == TestKind::kBlob;
		const Vec3 a = body ? place.middle : blob ? place.above : place.right;
		const Vec3 b = body ? place.middle : blob ? place.above : place.left;
		const bool jumped = known && (Length(a - points[0]) > kJump || Length(b - points[1]) > kJump);
		// A new strand moves along with him from the start, or it would snap at once when he runs.
		Vec3 va, vb;
		if (known && !jumped) {
			va = (a - points[0]) * (1 / real);
			vb = (b - points[1]) * (1 / real);
		}
		handSpeed = known && !jumped ? (place.hand - handBefore) * (1 / real) : Vec3{};
		handStart = place.hand - handSpeed * real;  // where it was when this frame began
		handBefore = place.hand;
		points[0] = a;
		points[1] = b;

		Event      event = kNothing;
		if (body) {  // which kind of strand grows long, for the log
			for (const auto& t : pieces) {
				if (t.bead || t.feeding || t.Segments() < 3) {
					continue;
				}
				const bool both = t.held[0] && t.held[1], one = t.held[0] != t.held[1];
				const int  kind = both ? 1 : one ? 0 : t.Touching() == 0 ? 3 : static_cast<std::size_t>(t.Touching()) * 10 >= t.pos.size() * 7 ? 4 : 2;
				run.longest[kind] = (std::max)(run.longest[kind], both ? Length(t.pos.back() - t.pos[0]) : t.TotalLength());
			}
		}
		const bool finished = known && !again && time > 0 && !jumped && set.kind == run.kind &&
		                      (time > RunLength(set) || (!body && poured > 0 && (pieces.empty() || (run.snapTime >= 0 && time - run.snapTime > kRestartAfter))));
		if (finished && !(set.keepGoing && told)) {
			told = true;
			run.seconds = time;
			run.poured = poured * 1e6f;

			if (poured > 0) {
				float skin = 0;
				for (const auto& t : pieces) {
					skin += t.Touching() ? t.TotalVolume() : 0;
				}
				run.streaks = (trails.Volume() + trails.dried) / poured;
				run.film = (film.Volume() + film.dried) / poured;
				run.onSkin = skin / poured + run.streaks + run.film;
				run.onFloor = drained / poured;
				run.removed = removed / poured;
				run.strung = film.strung;  // before it starts over and these are gone
				run.pressed = film.pressed;
			}
			last = run;
			event = kRunEnded;
		}
		// (On his body a jump does not start the test over: that cleared away everything there was, also what
		// lay on the ground behind him, whenever a frame took long while he ran. His skin has its own rule
		// for jumps.)
		if (!known || again || more || (jumped && !body) || (finished && !set.keepGoing) || set.kind != run.kind) {
			Begin(set, place, a, b, va, vb);
		}
		known = true;
		again = false;

		const Vec3  from[2] = { ends[0], ends[1] };
		const Vec3  to[2] = { a, SecondEnd(set, a, b, place.forward, time + dt) };
		const int   steps = (std::max)(1, static_cast<int>(std::ceil(dt / kStep - 0.01f)));
		const float h = dt / static_cast<float>(steps);
		if (body) {
			const Vec3* spot = set.kind == TestKind::kDrop ? &handStart : FromShaft(set.kind) && place.hasSpot ? &place.spot : FromShaft(set.kind) && place.hasTip ? &place.tip : Seeps(set.kind) && place.seeps > 0 ? &place.seepAt[0] : nullptr;
			bodies.Begin(figure, pieces, spot, dt);
		} else {
			bodies.Clear();
		}
		if (body) {
			Undress();
		}
		AimJets(set, place, dt);
		// A string that hangs on someone else's place (a shaft's tip, the lips) lets go when that place
		// jumps (a scene ends and they are put somewhere else), and is gone once it is pulled out to a
		// thread of more than half a metre: else it stayed between the two as a line across the room.
		for (auto& t : pieces) {
			if (!t.held[0] || t.feeding || t.source < 0 || t.source >= static_cast<int>(jets.size()) || t.pos.size() < 2) {
				continue;
			}
			const auto& j = jets[static_cast<std::size_t>(t.source)];
			if (j.giver < 0) {
				continue;
			}
			if (Length(t.pos.back() - t.pos.front()) > 0.5f) {
				t.volume.clear();  // (taken away below)
			} else if (Length(j.pos - j.posBefore) > 0.10f) {
				t.held[0] = false;
				t.source = -1;
			}
		}
		std::erase_if(pieces, [](const Thread& t) { return t.volume.empty(); });
		Pour(set, place, dt);
		Ooze(dt);
		if (body && !pieces.empty()) {
			// How much of his movement this step can really show: all of it, unless the frame took too
			// long, time runs slowly for the liquid, or he moves faster than anything should be thrown.
			const float keep = (std::min)({ 1.0f, dt * (std::max)(0.01f, slowMotion) / real, kQuickest * dt / (std::max)(1e-6f, bodies.Quickest()) });
			if (keep < 0.999f) {
				for (auto& t : pieces) {
					if (t.Touching()) {
						bodies.Ride(t, 1 - keep);
					} else if (t.held[0] && !t.feeding && t.source >= 0 && t.source < static_cast<int>(jets.size())) {
						const auto& j = jets[static_cast<std::size_t>(t.source)];
						for (auto& p : t.pos) {
							p += (j.pos - j.posBefore) * (1 - keep);
						}
					}
				}
				bodies.Skip(1 - keep);
				for (auto& j : jets) {
					j.posBefore += (j.pos - j.posBefore) * (1 - keep);
				}
			}
		}
		bodies.Cut(steps);
		bodies.Wet(&trails.wetUntil, trails.clock);

		struct Result
		{
			std::vector<Thread> fresh;
			ContactStats        contact;
			float               poured = 0, drained = 0, snapAt = -1, snapLength = 0, biggest = 0;
			Vec3                landed;  // where what it lost to the ground came down
			int                 snaps = 0, parted = 0, onWalls = 0;
			std::vector<std::pair<Vec3, float>> toFace;  // ends that lay against a face and go on as drops on it
			Hue                 hue;     // the colour of the strand it is of
		};
		static std::vector<Result> results;
		results.assign(pieces.size(), {});
		const bool crowded = pieces.size() > kMaxPieces * 7 / 10;  // what lies on the ground makes room sooner

		Jobs::Run(static_cast<int>(pieces.size()), [&](int a_index) {
			auto&                                 t = pieces[static_cast<std::size_t>(a_index)];
			auto&                                 r = results[static_cast<std::size_t>(a_index)];
			static thread_local std::vector<Vec3> before;
			const Jet*                            jet = t.source >= 0 && t.source < static_cast<int>(jets.size()) ? &jets[static_cast<std::size_t>(t.source)] : nullptr;
			bodies.Look(t, dt);
			Vec3 grew[2][2];  // where it hangs from: at the start and at the end
			for (const int e : { 0, 1 }) {
				if (t.Rooted(e)) {
					Vec3 out;
					grew[e][0] = e ? t.pos.back() : t.pos[0];
					bodies.Where(t.root[e], grew[e][1], out);
					grew[e][1] += out * 0.0003f;
					if (const Vec3 d = grew[e][1] - grew[e][0]; Length(d) > kQuickest * dt) {
						for (auto& p : t.pos) {
							p += d;  // a hitch, or he was moved
						}
						grew[e][0] = grew[e][1];
					}
				}
			}
			t.warm += t.Touching() > 0 ? dt : 0;
			const Fluid fluid = Warmed(Of(set, t.hue), t.warm, t.thick);
			r.hue = t.hue;
			// Between two skins: is there skin in the way? Looked at once a frame.
			float inTheWay = -1;
			if (body && ((t.held[0] && t.held[1]) || t.Spans()) && !t.bead) {
				const Vec3  d = t.pos.back() - t.pos[0];
				const float l = Length(d);
				if (l > 0.03f) {
					if (const float hit = bodies.March(t.pos[0] + d * (0.012f / l), d * (1 / l), l - 0.024f); hit >= 0) {
						inTheWay = hit + 0.012f;
					}
				}
				// Or it has come to lie against him somewhere along its length.
				float run = 0;
				for (std::size_t i = 1; i + 1 < t.pos.size() && inTheWay < 0; ++i) {
					run += t.len[i - 1];
					if (t.touch[i].shape >= 0 && run > 0.008f && run < t.TotalLength() - 0.008f) {
						inTheWay = run;
					}
				}
			}
			for (int i = 0; i < steps; ++i) {
				const float f = static_cast<float>(i + 1) / static_cast<float>(steps);
				Vec3        now[2] = { from[0] + (to[0] - from[0]) * f, from[1] + (to[1] - from[1]) * f };
				if (jet) {
					now[0] = jet->posBefore + (jet->pos - jet->posBefore) * f;
				}
				if (t.pinned > 0 && t.held[0]) {
					now[0] = t.pin;  // it hangs from the rim it ran over
				}
				for (const int e : { 0, 1 }) {
					if (t.Rooted(e)) {
						now[e] = grew[e][0] + (grew[e][1] - grew[e][0]) * f;
					}
				}
				if (!t.feeding) {
					Remesh(t, kShortest);  // first, so a new point is checked against the body in the same step
				}
				// On skin that is shown turned (his arms in first person) everything about a strand goes by
				// what is down there, or it would be pulled two ways and stay where it is.
				const Vec3 pull = body ? bodies.PullOn(t, kGravity) : kGravity;
				bodies.Carry(t, fluid, pull, i, h, r.contact);
				before = t.pos;
				Step(t, fluid, now, pull, h, kPasses);
				if (body) {
					bodies.Collide(t, fluid, before, i, h, pull, r.fresh, r.contact);
				}
				{
					// The ground: what comes down on it lies there, as it is.
					bool lies = false;
					int  stopped = 0, loose = 0;  // points stopped by a face in this step, of those that nothing holds
					for (std::size_t k = 0; k < t.pos.size(); ++k) {
						if (t.touch[k].shape >= 0 || (k == 0 && t.held[0]) || (k + 1 == t.pos.size() && t.held[1])) {
							continue;
						}
						// A face it has run into, or lies against: it stops at it, loses what it had of speed and
						// sticks there. From then on it only slides down the face, as fast as this liquid does.
						if (useStrands && k < before.size()) {
							// What stands around him, as it is drawn: the way this point went in this step, and
							// its own thickness further. A wall, the side of a table, the underside of a shelf.
							const float thick = 0.6f * t.PointRadius(k);
							const Vec3  went = t.pos[k] - before[k];
							const float l = Length(went);
							Scene::Hit  hit;
							if (l > 1e-7f && scene->Through(before[k], t.pos[k] + went * (thick / l), hit, false, false)) {
								t.pos[k] = hit.at + hit.normal * thick;
								const Vec3  down = Vec3{ 0, 0, -1 } + hit.normal * hit.normal.z;  // the way down, along the face
								const float steep = Length(down);
								const float most = 0.5f * 20.0f / (20.0f + fluid.viscosity);
								t.vel[k] = steep > 1e-4f ? down * ((1.0f / steep) * std::clamp(Dot(t.vel[k], down) / steep, 0.0f, most * steep)) : Vec3{};
								++r.onWalls;
								++stopped;
							}
						}
						for (const auto& w : t.walls) {
							if (useStrands || w.left <= 0) {
								continue;
							}
							const Vec3 d = t.pos[k] - w.at;
							if (Dot(d, d) > 0.15f * 0.15f) {
								continue;  // the face is only known about where it was found
							}
							const float off = Dot(d, w.normal) - 0.6f * t.PointRadius(k);
							if (off >= 0) {
								continue;
							}
							t.pos[k] = t.pos[k] - w.normal * off;
							const Vec3  down = Vec3{ 0, 0, -1 } - w.normal * -w.normal.z;  // the way down, along the face
							const float steep = Length(down);
							t.vel[k] = steep > 1e-4f ? down * (0.5f * 20.0f / (20.0f + fluid.viscosity)) : Vec3{};
							++r.onWalls;
						}
						++loose;
						float on = ground.At(t.pos[k].x, t.pos[k].y, t.pos[k].z);
						float shaped = Scene::kNone;
						bool  onLoose = false;  // it comes down on something that can be picked up
						if (useHeights) {
							const float from = (k < before.size() ? (std::max)(before[k].z, t.pos[k].z) : t.pos[k].z) + 0.02f;
							shaped = scene->Under(t.pos[k].x, t.pos[k].y, from, nullptr, 8.0f, nullptr, true, &onLoose);
							on = shaped > 0.5f * Scene::kNone ? shaped : (std::min)(on, from);  // nothing among the shapes: what the rays have found, if anything
						}
						on += 0.6f * t.PointRadius(k);
						if (!useHeights && t.pos[k].z < on && k < before.size() && before[k].z < on - 0.03f && ground.At(before[k].x, before[k].y) < on - 0.03f) {
							// It did not come down on this: it ran into the side of it, a wall or the edge of
							// a table. Lifted to the top it shot upwards. It loses its motion and sticks to
							// that face where it met it, and from there only creeps down.
							t.pos[k].x = before[k].x;
							t.pos[k].y = before[k].y;
							// Down it only as its own weight and the rest of the string pull it, and no faster than
							// this liquid slides: half a metre a second for the thinnest, a few centimetres for
							// the thickest. Never up. (Pushed down at a set speed it fought the string it is part
							// of, and now and then that threw it up the wall.)
							const float most = 0.5f * 20.0f / (20.0f + fluid.viscosity);
							t.pos[k].z = std::clamp(t.pos[k].z, before[k].z - most * h, before[k].z);
							t.vel[k] = { 0.0f, 0.0f, std::clamp(t.vel[k].z, -most, 0.0f) };
							++r.onWalls;
							continue;
						}
						if (!useHeights && t.pos[k].z < on - 0.05f && k < before.size() && before[k].z < on - 0.05f) {
							// Well under a surface, and it was before this step: it got inside something
							// while nobody knew that was there. Lifted to the top in one go it threw the rest
							// of the string into the air (0.9.4, beside a table). It is taken for a puddle on top.
							t.sunk = true;
							continue;
						}
						if (t.pos[k].z < on) {
							t.pos[k].z = on;
							t.vel[k] = { 0.6f * t.vel[k].x, 0.6f * t.vel[k].y, 0.0f };  // it can still spread a little as it lands
							if (t.lain > 0.05f && k < before.size()) {
								// Then it is stuck where it fell, like honey: it does not slide, roll or get
								// pulled along. It only flattens into a puddle, there.
								t.pos[k].x = before[k].x;
								t.pos[k].y = before[k].y;
								t.vel[k] = {};
								// On a slope it creeps downhill, slowly, by how thick it is.
								const float c = Ground::kCell;
								const auto  at = [&](float a_x, float a_y) { return useHeights ? (std::max)(on - 0.2f, scene->Under(a_x, a_y, t.pos[k].z + 0.05f, nullptr, 0.3f)) : ground.At(a_x, a_y); };
								const Vec3  down{ at(t.pos[k].x - c, t.pos[k].y) - at(t.pos[k].x + c, t.pos[k].y), at(t.pos[k].x, t.pos[k].y - c) - at(t.pos[k].x, t.pos[k].y + c), 0.0f };
								const float steep = Length(down) / (2 * c);
								if (steep > 0.15f && steep < 2.0f) {
									const Vec3 way = down * (1.0f / Length(down));
									const float creep = (std::min)(1.0f, steep) * 0.05f * 20.0f / (20.0f + fluid.viscosity);
									t.pos[k].x += way.x * creep * h;
									t.pos[k].y += way.y * creep * h;
								}
							}
							if (onLoose && useFaces) {
								++stopped;  // on a mug, a loaf, a book: it does not go into a puddle there, it becomes drops on it
							} else {
								lies = true;
							}
						}
					}
					t.lain += lies ? h : 0.0f;
					if (stopped > 0 && t.faced <= 0) {
						t.faced = 1e-4f;  // it has met a face: looked at once a frame from here on
					}
					if (useFaces && t.faced > 0 && i + 1 == steps) {
						// Does most of it lie against the face of something now
						int against = 0;
						for (std::size_t k = 0; k < t.pos.size(); ++k) {
							Scene::Hit hit;
							// (Not a point that lies on a floor or a table top: rough stone and hay have steep little
							// faces everywhere, and strings lying there were made into drops over and over: 0.9.11.)
							against += scene->Beside(t.pos[k], 0.6f * t.PointRadius(k) + 0.006f, hit) && (hit.loose || (std::abs(hit.normal.z) < Scene::kFlat && !Rests(t.pos[k], t.PointRadius(k))));
						}
						// Thick liquid takes to the face at the first touch; thin slides down it a while first.
						const float thick = fluid.viscosity / (fluid.viscosity + 20.0f);
						const float share = 1.0f / 3.0f - thick * (1.0f / 3.0f - 1.0f / 8.0f);
						t.faced = static_cast<float>(against) >= share * static_cast<float>(t.pos.size()) && against > 0 ? t.faced + dt * (1.0f + 4.0f * thick) : (std::max)(1e-4f, t.faced - dt);
					}
				}
				if (jet && t.feeding && t.Segments() < kLongestFeed) {
					// Slows down over the spurt, so it stretches as it flies.
					const float u = std::clamp((time - jet->started + dt * f) / jet->lasts, 0.0f, 1.0f);
					const Vec3  carried = (jet->pos - jet->posBefore) * (1 / dt);
					const float wobble = 0.04f * std::sin(40 * u + static_cast<float>(jet->spurt));
					const Vec3  dir = Unit(jet->dir + Vec3{ jet->dir.y, -jet->dir.x, 0.5f } * wobble, jet->dir);
					// It surges: first the most, then in waves. So the string is thick in some places and thin in others.
					const float wave = 1 + 0.75f * std::sin(6.2832f * ((1.5f + jet->surge[0]) * u + jet->surge[1]));
					// Clots come through in lumps, with thin stretches in between.
					const float lump = set.fluid.lumpy <= 0 ? 1.0f : std::fmod(std::abs(std::sin(12.9898f * std::floor(u * 16) + 78.233f * static_cast<float>(jet->spurt)) * 43758.5453f), 1.0f) > 0.72f ? 1 + 2.5f * set.fluid.lumpy : 1 - 0.45f * set.fluid.lumpy;
					const bool  steady = Steady(set.kind);
					const float some = jet->flow * h * (steady ? 1.0f : (1.5f - u) * wave * lump);
					t.AddFirst(now[0], carried + dir * (jet->speed * (steady ? 1.0f : 1 - 0.9f * u * u)), some);
					r.poured += some;
				}
				Drain(t, fluid, body ? bodies.PullOn(t, kGravity) : kGravity, h);
				if (!t.spent) {
					DrawIn(t, fluid, h);
				}
				{
					// Whatever it has come down on: the ground, or something that stands on it.
					const Vec3& low = t.pos[0].z < t.pos.back().z ? t.pos[0] : t.pos.back();
					r.landed = low;
					r.drained += CutBelow(t, Floor(low) - 0.05f);  // only what has got under it somehow
				}
				// What lies on the ground runs into a puddle after a while, a bit at a time from its ends: a
				// drop at once, a string once it has settled. A little of it alone on dry ground takes longer.
				// An end that lies against the face of something (a wall, a pillar, the side of a chest) goes
				// on as a drop that runs down it, a bit of the string at a time, as an end on the ground goes
				// into a puddle. A face cannot hold a string the way skin does.
				if (useFaces && i + 1 == steps && t.faced > 0 && !t.feeding) {
					for (const bool last : { true, false }) {
						const std::size_t n = t.Segments(), at = last ? n : 0, next = last ? n - 1 : 1;
						if (n <= 2 || (last ? t.held[1] : t.held[0]) || t.touch[at].shape >= 0) {
							continue;
						}
						Scene::Hit hit;
						if (scene->Beside(t.pos[at], 0.6f * t.PointRadius(at) + 0.006f, hit) && (hit.loose || (std::abs(hit.normal.z) < Scene::kFlat && !Rests(t.pos[at], t.PointRadius(at))))) {
							r.toFace.push_back({ (t.pos[at] + t.pos[next]) * 0.5f, last ? t.volume.back() : t.volume.front() });
							last ? t.DropLast() : t.DropFirst();
						}
					}
				}
				if (i + 1 == steps && t.lain > 0 && t.Segments() > 2 && Sinks(t, Of(set, t.hue), crowded)) {
					for (const bool last : { true, false }) {
						const std::size_t n = t.Segments(), at = last ? n : 0, next = last ? n - 1 : 1;
						if (n <= 2 || (last ? t.held[1] : t.held[0]) || t.touch[at].shape >= 0) {
							continue;
						}
						const float on = Floor(t.pos[at]), on2 = Floor(t.pos[next]);
						if (t.pos[at].z < on + 1.5f * t.PointRadius(at) && t.pos[next].z < on2 + 1.5f * t.PointRadius(next)) {
							r.landed = t.pos[at];
							r.drained += last ? t.volume.back() : t.volume.front();
							last ? t.DropLast() : t.DropFirst();
							break;
						}
					}
				}
				// A string lying loose on skin that is jerked (a stride, a turn, a blow) does not whip about: it
				// comes apart into drops, which ride with the skin. A long one a drop at a time from its end, a
				// short one all at once. Not one that is held, hangs or is still fed.
				if (body && fluid.jerk > 0 && !t.feeding && !t.bead && !t.hangs && !t.held[0] && !t.held[1] && t.Segments() > 2) {
					float worst = 0;
					for (const auto& k : t.touch) {
						if (k.shape >= 0) {
							worst = (std::max)(worst, k.jolt);
						}
					}
					if (worst > fluid.jerk) {
						if (t.Segments() >= 5) {
							// The drop comes off its far end, so that the rest goes on being worked this frame.
							// (What is cut off waits for the next one.)
							if (Cut(t, t.Segments() - 3, r.fresh)) {
								++r.parted;
							}
						} else {
							t.RoundOff();
						}
					}
				}
				// A safety net for what the other rules leave out. They part a string that hangs too far or spans
				// too far between two places it is stuck to with air between; they do not see two neighbouring
				// points stuck to two parts of him that move apart (his hand and his thigh as he runs: spikes
				// standing off his hand), nor a piece in the air that is drawn out by its own ends flying apart
				// (over a metre long in the log). And a thick string only snaps by itself when it has thinned to
				// the break radius, metres on. So: no stretch between two points is longer than 7 cm, and no
				// piece longer than a metre; it parts there, or at its thinnest place.
				if (body && !t.feeding && !t.bead && !t.held[0] && !t.held[1] && t.Segments() <= 2) {
					// A drop cannot part: drawn out between two places it is gathered up into one again.
					for (std::size_t k = 0; k < t.Segments(); ++k) {
						if (t.len[k] > 0.07f) {
							t.RoundOff();
							++r.parted;
							break;
						}
					}
				} else if (body && !t.feeding && !t.bead && t.Segments() >= 3) {
					std::size_t at = t.Segments();
					float       most = 0.07f, all = 0;
					for (std::size_t k = 0; k < t.Segments(); ++k) {
						all += t.len[k];
						if (t.len[k] > most) {
							most = t.len[k];
							at = k;
						}
					}
					if (at == t.Segments() && all > 1.0f) {
						at = t.Segments() / 2;
						for (std::size_t k = 1; k + 1 < t.Segments(); ++k) {
							if (t.Radius(k) < t.Radius(at)) {
								at = k;
							}
						}
					}
					if (at < t.Segments() && Cut(t, at, r.fresh)) {
						++r.snaps;
						++r.parted;
					}
				}
				if (!t.feeding && Snap(t, fluid, r.fresh)) {
					++r.snaps;
					for (const Thread* p : { static_cast<const Thread*>(&t), r.fresh.empty() ? nullptr : static_cast<const Thread*>(&r.fresh.back()) }) {
						if (p && !p->held[0] && !p->held[1]) {
							r.biggest = (std::max)(r.biggest, p->TotalVolume());
						}
					}
					if (r.snapAt < 0) {
						r.snapAt = time + dt * f;
						r.snapLength = Length((blob ? t.pos.back() : now[1]) - now[0]);
					}
				}
				if (body) {
					r.parted += LetGo(t, fluid, inTheWay, h, r.fresh);
				}
			}
		});
		for (std::size_t i = 0; i < results.size(); ++i) {
			for (auto& t : results[i].fresh) {  // before any is added: that may move them
				t.warm = pieces[i].warm;
				t.thick = pieces[i].thick;
			}
		}
		for (auto& r : results) {
			poured += r.poured;
			drained += r.drained;
			putHue = r.hue;
			Adding(set, r.hue);
			Put(r.landed, r.drained, 1);
			for (const auto& [at, volume] : r.toFace) {
				drained += volume;
				if (!runs.Add(*scene, at, volume)) {
					Put(at, volume, 6);
				}
			}
			run.snaps += r.snaps;
			run.parted += r.parted;
			run.splashes += r.contact.splashes;
			run.letGo += r.contact.letGo;
			run.hardest = (std::max)(run.hardest, r.contact.hardest);
			run.jumps += r.contact.jumps;
			run.onWalls += r.onWalls;
			run.biggestDrop = (std::max)(run.biggestDrop, r.biggest / (std::max)(1e-12f, poured));
			if (r.snapAt >= 0 && run.snapTime < 0) {
				run.snapTime = r.snapAt;
				run.snapLength = r.snapLength;
				event = event == kNothing ? kFirstSnap : event;
			}
			for (auto& t : r.fresh) {
				Add(std::move(t));
			}
		}
		ends[0] = to[0];
		ends[1] = to[1];
		time += dt;

		if (FromShaft(set.kind) && !jets.empty()) {
			for (const auto& t : pieces) {
				for (const auto& p : t.pos) {
					const Vec3 d = p - jets[0].pos;
					run.reach = (std::max)(run.reach, std::sqrt(d.x * d.x + d.y * d.y));
				}
			}
		}
		if (body) {
			Zip(set.fluid, dt);
			Combine();
			for (auto& t : pieces) {
				trails.Follow(t, Warmed(Of(set, t.hue), t.warm, t.thick), bodies, dt);
			}
			trails.Age(set.fluid, dt);
			std::copy(std::begin(trails.why), std::end(trails.why), std::begin(run.noTrail));
			if (seepSkin > 0 && Seeps(set.kind) && !jets.empty()) {
				// On to the skin at one of the places in turn.
				// The places after the third start a second later: by then the skin below is wet.
				const std::size_t open_ = jets.size() > 3 && time < seepFrom + 1.0f ? 3 : jets.size();
				const Vec3        opening = seepOn[seepTurn++ % open_];
				Thread     probe = MakeDrop(opening, {}, 1e-9f);
				Anchor     a;
				bodies.Look(probe, dt);
				if (bodies.Stick(opening, a, 0.012f)) {
					Vec3 out_;
					film.soak.tri = a.tri;
					bodies.Where(a, film.soak.at, out_);
					film.soak.hue = giver;
					film.soak.volume += seepSkin;  // not '=': a big layer is not worked out every frame, and what waits there must not be written over
					poured += seepSkin;
					seepSkin = 0;
				} else if (jets[0].on) {
					seepLeft += seepSkin;  // no skin there: it comes out with the rest
					seepSkin = 0;
				}
			}
			film.Update(pieces, kMaxPieces - 16, pieces.size() > kMaxPieces * 8 / 10, set.fluid, bodies, kGravity, dt);
			drained += std::exchange(film.ranOff, 0.0f);  // what lay too thick with nowhere lower to go
			for (auto& t : pieces) {  // a drop left lying about dries as well
				if (t.bead && t.warm > Of(set, t.hue).stay) {
					float all = 0;
					for (float& v : t.volume) {
						const float less = v * (1 - std::exp(-dt / 5));
						v -= less;
						all += less;
					}
					trails.dried += all;
					if (t.TotalVolume() < 1e-9f) {
						trails.dried += t.TotalVolume();
						t.volume.clear();
					}
				}
			}
			std::erase_if(pieces, [](const Thread& t) { return t.volume.empty(); });
			film.Wet(trails.wetUntil, trails.wetBy, trails.clock);
			run.thickest = (std::max)(run.thickest, film.settled * 1000);
			trails.Tear(bodies, ++tearTurn % 4 == 0);
			trails.Prepare(bodies);
		}
		run.mostPieces = (std::max)(run.mostPieces, static_cast<int>(pieces.size()));
		float left = trails.Volume() + trails.dried + film.Volume() + film.dried + film.soak.volume;
		for (const auto& t : pieces) {
			left += t.TotalVolume();
		}
		for (const auto& [t, since] : asleep) {
			left += t.TotalVolume();
		}
		if (poured > 0) {
			run.lost = (std::max)(run.lost, std::abs(poured - drained - removed - left) / poured);
		}
		std::vector<std::pair<Vec3, float>> loose;
		std::vector<Hue>                    looseHue;
		std::erase_if(pieces, [&](const Thread& t) {
			putHue = t.hue;
			Adding(set, t.hue);
			// Stopped against a face for a while: from here on it runs down that face.
			// Thick liquid takes to a face at once. Thin liquid slides down it a while first, as a string.
			const float slidesFor = 0.25f + 1.5f * (20.0f / (20.0f + set.fluid.viscosity)) * (20.0f / (20.0f + set.fluid.viscosity));
			const bool  onFace = useFaces && t.faced > slidesFor && !t.held[0] && !t.held[1] && !t.feeding && t.Touching() == 0 && std::isfinite(t.pos[0].x + t.pos.back().z);
			const bool gone = onFace || !std::isfinite(t.pos[0].x + t.pos.back().z) || (t.sunk && !t.held[0] && !t.held[1] && !t.feeding) || (!t.held[0] && !t.held[1] && !t.feeding && (std::max)(t.pos[0].z, t.pos.back().z) < place.floor - 8.0f) ||  // fell where there is nothing
			                  (!t.Rooted(0) && !t.Rooted(1) && (std::min)(t.pos[0].z, t.pos.back().z) < place.floor - 8.0f) ||  // one end hangs from the edge of the world, the other falls for ever
			                  (useHeights && !t.Rooted(0) && !t.Rooted(1) && t.Touching() == 0 && Void(t, place.floor)) ||  // (also one that is still being fed from the rim it hangs from: those were the lines that went down for ever)
			                   // over the edge of the world: nothing under it to come down on
			                  (!t.held[0] && !t.held[1] && !t.feeding && t.Touching() == 0 &&
								  ((!useHeights && (std::max)(t.pos[0].z, t.pos.back().z) < ground.At(t.pos[0].x, t.pos[0].y)) || (t.lain > 0 && t.Segments() <= 2 && Sinks(t, Of(set, t.hue), crowded))));
			if (onFace) {
				++shapes.toFaces;
				for (std::size_t k = 0; k + 1 < t.pos.size() && k < t.volume.size(); ++k) {
					const Vec3 at = (t.pos[k] + t.pos[k + 1]) * 0.5f;
					if (runs.Add(*scene, at, t.volume[k])) {
						continue;
					}
					if (Rests(at, 0.004f)) {
						Put(at, t.volume[k], 6);  // that part of it lay on the floor or a table top: into the puddle there
					} else {
						loose.push_back({ at, t.volume[k] });  // it hung free: it falls
						looseHue.push_back(t.hue);
					}
				}
			} else if (gone && std::isfinite(t.pos[0].x + t.pos[0].y)) {
				Put(t.pos[0], t.TotalVolume(), 2);
			}
			drained += gone ? t.TotalVolume() : 0;
			return gone;
		});
		for (std::size_t k = 0; k < loose.size(); ++k) {
			const auto& [at, volume] = loose[k];
			if (pieces.size() < kMaxPieces) {
				drained -= volume;
				Thread drop = MakeDrop(at, Vec3{ 0, 0, -0.1f }, volume);
				drop.hue = looseHue[k];
				Add(std::move(drop));
			} else {
				putHue = looseHue[k];
				Put(at, volume);
			}
		}
		for (auto& t : pieces) {
			if (t.pinned > 0 && (t.pinned -= dt) <= 0) {
				t.held[0] = false;
			}
			for (auto& w : t.walls) {
				w.left -= dt;
			}
		}
		ground.mixTime = upper.mixTime = film.mixTime = set.mixTime;
		ground.dryAfter = set.puddleStay;
		ground.lift = std::clamp(set.puddleLift, 0.001f, 0.03f);
		ground.spilling = true;
		ground.Update(set.fluid, dt);
		if (usePuddles) {
			upper.dryAfter = ground.dryAfter;
			upper.lift = ground.lift;
			upper.spilling = true;
			upper.Update(set.fluid, dt);
			ground.spills.insert(ground.spills.end(), upper.spills.begin(), upper.spills.end());
			upper.spills.clear();
			Survey(ground, 0);
			Survey(upper, 1);
			HandOver();
		}
		// What runs down the faces of things: on to what lies at the foot, or off an edge as a drop.
		if (scene && useFaces) {
			runs.mostStains = static_cast<std::size_t>(std::clamp(set.stainMost, 20.0f, 800.0f));
			runs.stay = 0.5f * std::clamp(set.dropStay, 4.0f, 600.0f);  // dry after half of it, gone after all of it
			runs.Update(*scene, set.fluid, dt);
		} else if (!runs.runs.empty()) {
			runs.Release();
		}
		for (const auto& o : runs.off) {
			if (o.falls && pieces.size() < kMaxPieces / 2) {
				drained -= o.volume;
				Thread drop = MakeDrop(o.at, o.way + Vec3{ 0, 0, -0.1f }, o.volume);
				drop.hue = o.hue;
				Add(std::move(drop));
			} else {
				putHue = o.hue;
				Put(o.at, o.volume, 3);
			}
		}
		runs.off.clear();
		// What ran over a rim leaves it as a short strand that falls, the more of it the thicker: it starts
		// clear of the edge, so it meets nothing on the way but him and the floor. With no room for more
		// strands it goes straight down on to what lies below.
		for (const auto& s : ground.spills) {
			if (pieces.size() >= kMaxPieces / 2 || !(s.volume > 0)) {
				putHue = s.hue;
				Put(s.at + s.way * 0.03f, s.volume, 4);
				continue;
			}
			const float long_ = std::clamp(2.5f * std::cbrt(s.volume), 0.012f, 0.05f);
			const Vec3  top = s.at + s.way * 0.004f + Vec3{ 0, 0, -0.004f };
			// Not every one the same: each holds on for a different while, and some of what comes over the
			// rim falls as a drop by itself and never hangs. Runny liquid about half of the time, the
			// thickest one time in ten.
			const float holds = std::clamp(0.25f + 0.006f * set.fluid.viscosity, 0.25f, 2.5f) * (0.6f + 0.8f * Random());
			if (Random() < std::clamp(0.55f - 0.0015f * set.fluid.viscosity, 0.1f, 0.55f)) {
				Thread drop = MakeDrop(s.at + s.way * 0.006f + Vec3{ 0, 0, -0.006f }, s.way * 0.05f + Vec3{ 0, 0, -0.1f }, s.volume);
				drop.hue = s.hue;
				drained -= s.volume;
				++run.offRims;
				Add(std::move(drop));
				continue;
			}
			// More over the same edge goes into the strand that hangs there already: it grows heavy, sags
			// and draws out into a string, and what snaps off falls while the rest is fed again.
			bool fed = false;
			for (auto& t : pieces) {
				if (t.pinned > 0 && t.held[0] && !t.volume.empty() && Length(t.pin - top) < 0.01f) {
					t.hue = Hue::Mixed(t.hue, t.TotalVolume(), s.hue, s.volume);
					t.volume.back() += s.volume;  // it runs down into the drop at its end
					t.pinned = holds;
					fed = true;
					break;
				}
			}
			if (fed) {
				drained -= s.volume;
				continue;
			}
			Thread      t = MakeThread(top, top + Vec3{ 0, 0, -long_ }, s.volume, static_cast<std::size_t>(std::clamp(long_ / kShortest, 2.0f, 6.0f)), {}, Vec3{ 0, 0, -0.25f });
			// It hangs from the rim first and thins as it sags, as from an overhang on him: thin liquid for
			// a moment, thick for a couple of seconds. Then it lets go, if it has not snapped before.
			t.hue = s.hue;
			t.held[0] = true;
			t.held[1] = false;
			t.pin = top;
			t.pinned = holds;
			drained -= s.volume;  // back from the ground
			++run.offRims;
			Add(std::move(t));
		}
		ground.spills.clear();
		// One piece of the mesh draws all of it: 32,000 corners. The upper level and the runs first, and
		// the lower level gets what they leave, nearest to him first. (With a fixed share each, a room
		// full of old puddles left none for new ones: 0.9.8.)
		std::vector<Ground::Spot>  runSpots;
		std::vector<std::uint16_t> runCorners;
		if (!runs.runs.empty()) {
			// Room for the drops and their streaks, and for the stains on top of that: up to 17 corners each
			std::size_t stains = 0;
			for (const auto& r : runs.runs) {
				stains += r.soft;
			}
			runs.Draw(runSpots, runCorners, 9000 + (std::min<std::size_t>)(17 * stains, 12000), ground.lift);
		}
		if (usePuddles) {
			upper.Prepare(set.fluid);
		}
		ground.most = usePuddles || !runSpots.empty() ? 31500 - runSpots.size() - (usePuddles ? upper.spots.size() : 0) : 30000;
		ground.Prepare(set.fluid);
		if (usePuddles) {
			ground.Append(upper.spots, upper.corners);
		}
		ground.Append(runSpots, runCorners);
		return event;
	}
}
