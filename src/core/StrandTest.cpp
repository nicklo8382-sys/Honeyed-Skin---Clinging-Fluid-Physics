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
			return 12;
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
		if (t.held[0]) {
			end(0, run.kind == TestKind::kShaft ? now.tip - placeBefore.tip : run.kind == TestKind::kBlob ? now.above - placeBefore.above : now.right - placeBefore.right);
		}
		if (t.held[1]) {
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
		trails.Move(from, to);
		film.Move(from, to);
		bodies.Clear();
		for (auto& t : pieces) {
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
		pieces.clear();
		trails.Clear();
		film.Clear();
		jets.clear();
		time = 0;
		poured = drained = removed = 0;
		nextDrop = 0.2f;
		dropped = 0;
		seed = 88172645u;  // the same every run, so two runs can be compared
		run = {};
		run.kind = set.kind;
		ends[0] = ends[1] = a;
		if (set.kind == TestKind::kBlob) {
			// About as long as it is wide, like a drop that is just starting to hang.
			const float width = 2 * std::cbrt(set.blob * 1e-6f * 3 / (4 * kPi));
			ends[1] = a + Vec3{ 0, 0, -width };
			const auto n = static_cast<std::size_t>(std::clamp(width / kShortest, 6.0f, 12.0f));
			pieces.push_back(MakeThread(a, ends[1], set.blob * 1e-6f, n, va, va));
			pieces[0].held[1] = false;
		} else if (set.kind == TestKind::kPull || set.kind == TestKind::kHold) {
			ends[1] = SecondEnd(set, a, b, place.forward, 0);
			const auto n = static_cast<std::size_t>(std::clamp(Length(ends[1] - a) / kShortest, 8.0f, 24.0f));
			pieces.push_back(MakeThread(a, ends[1], set.amount * 1e-6f, n, va, set.kind == TestKind::kPull ? va : vb));
		} else if (set.kind == TestKind::kFace || set.kind == TestKind::kShaft) {
			jets.resize(1);
			jets[0].delay = jets[0].next = 0.5f;
			if (set.varied > 0) {
				run.roll = set.roll >= 0.5f ? static_cast<int>(set.roll + 0.5f) : 1 + rolled++ % 999;
				seed ^= static_cast<std::uint32_t>(run.roll) * 2654435761u;
				seed = seed ? seed : 1u;
			}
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
		}
		for (const auto& t : pieces) {
			poured += t.TotalVolume();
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
				Thread t = MakeDrop(p, v, volume);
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

	void StrandTest::AimJets(const TestSettings& set, const TestPlace& place, float dt)
	{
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
			} else if (set.kind == TestKind::kShaft) {
				j.pos = place.tip;
				j.dir = place.tipDirection;
			} else {
				j.pos = place.middle + j.offset;
				j.dir = Unit(place.middle + j.aim - j.pos, { 0, 0, -1 });
			}
			if (time == 0) {
				j.posBefore = j.pos;
				j.dirBefore = j.dir;
			}

			if (j.on || j.spurt >= 0) {
				const Vec3 a = Unit(Cross(j.dir, std::abs(j.dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 }), { 1, 0, 0 });
				j.dir = Unit(j.dir + a * j.aside[0] + Cross(j.dir, a) * j.aside[1], j.dir);
			}

			const bool one = set.kind == TestKind::kStress;
			const int  spurts = one ? 1 : (std::max)(1, static_cast<int>(set.spurts + 0.5f));
			const int  releases = one ? 1 : (std::max)(1, static_cast<int>(set.releases + 0.5f));
			const auto by = [&](float a_most) { return one ? 1.0f : 1 + set.varied * a_most * (2 * Random() - 1); };
			if (j.on && time - j.started >= j.lasts) {
				j.on = false;
				for (auto& t : pieces) {
					if (t.source == static_cast<int>(i) && t.feeding) {
						t.feeding = false;
						// The end of a spurt stays on the tip and dribbles. A jet from thin air just ends.
						t.held[0] = set.kind == TestKind::kShaft;
					}
				}
			}
			const bool last = (j.spurt + 1) % spurts == 0 && j.spurt >= 0;  // of its release
			const bool drip = last && !j.dripped && set.dribble > 0 && set.kind == TestKind::kShaft && j.rest <= 0;
			if (j.on || time + dt <= j.next || (j.spurt + 1 >= spurts * releases && !drip && j.rest <= 0) || (set.kind == TestKind::kShaft && !place.hasTip)) {
				continue;
			}
			for (auto& t : pieces) {
				if (t.source == static_cast<int>(i)) {
					t.held[0] = false;  // pushed off by the next one
					t.source = -1;
				}
			}
			const auto strength = [&](int a_spurt) {
				return std::exp(-1.0f * set.fade * static_cast<float>(a_spurt % spurts)) * std::pow(1 - 0.8f * set.tiring, static_cast<float>(a_spurt / spurts));
			};
			float amount;
			j.drips = false;
			if (j.rest > 0) {  // it broke off: the other part follows at once
				amount = std::exchange(j.rest, 0.0f);
				j.lasts = 0.4f * kSpurt;
				j.next = j.started + kBetween * by(0.5f);
			} else if (drip) {
				j.drips = j.dripped = true;
				amount = 0.35f * set.dribble * set.jetAmount * 1e-6f * strength(j.spurt - (spurts - 1)) * by(0.6f);
				j.speed = 0.12f;
				j.lasts = 1.2f;
				j.next = time + set.releaseGap * by(0.4f);
			} else {
				++j.spurt;
				j.dripped = false;
				const float weaker = one ? 1.0f : strength(j.spurt);
				j.speed = set.strength * std::sqrt(weaker) * by(0.35f);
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
					j.next = time + ((j.spurt + 1) % spurts ? kBetween * by(0.5f) : set.dribble > 0 && set.kind == TestKind::kShaft ? 0.5f : set.releaseGap * by(0.4f));
				}
			}
			j.on = true;
			j.started = time;
			j.flow = amount / j.lasts;
			const float first = j.flow * 0.004f;
			Thread      t = MakeThread(j.pos, j.pos + j.dir * 0.004f, first, 1, j.dir * j.speed, j.dir * j.speed);
			t.held[0] = t.held[1] = false;
			t.source = static_cast<int>(i);
			t.feeding = true;
			t.thick = by(0.5f);
			poured += first;
			Add(std::move(t));
		}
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
			if (a.volume.empty() || a.held[0] || a.held[1] || a.feeding || a.Segments() > 6 || a.age < 0.1f) {
				continue;
			}
			const float va = a.TotalVolume();
			for (std::size_t k = 0; k < pieces.size(); ++k) {
				auto& b = pieces[k];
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
				b.volume[seg] += va;
				a.volume.clear();
				++run.merged;
				break;
			}
		}
		std::erase_if(pieces, [](const Thread& t) { return t.volume.empty(); });
	}

	StrandTest::Event StrandTest::Update(const TestSettings& set, const TestPlace& place, float dt)
	{
		if (dt <= 0) {
			return kNothing;
		}
		placeBefore = place;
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
		const bool finished = known && !again && time > 0 && !jumped && set.kind == run.kind &&
		                      (time > RunLength(set) || (!body && poured > 0 && (pieces.empty() || (run.snapTime >= 0 && time - run.snapTime > kRestartAfter))));
		if (finished) {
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
			}
			last = run;
			event = kRunEnded;
		}
		if (!known || again || jumped || finished || set.kind != run.kind) {
			Begin(set, place, a, b, va, vb);
		}
		known = true;
		again = false;

		const Vec3  from[2] = { ends[0], ends[1] };
		const Vec3  to[2] = { a, SecondEnd(set, a, b, place.forward, time + dt) };
		const int   steps = (std::max)(1, static_cast<int>(std::ceil(dt / kStep - 0.01f)));
		const float h = dt / static_cast<float>(steps);
		if (body) {
			bodies.Begin(figure, pieces, set.kind == TestKind::kDrop ? &handStart : nullptr, dt);
		} else {
			bodies.Clear();
		}
		AimJets(set, place, dt);
		Pour(set, place, dt);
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
			int                 snaps = 0;
		};
		static std::vector<Result> results;
		results.assign(pieces.size(), {});

		Jobs::Run(static_cast<int>(pieces.size()), [&](int a_index) {
			auto&                                 t = pieces[static_cast<std::size_t>(a_index)];
			auto&                                 r = results[static_cast<std::size_t>(a_index)];
			static thread_local std::vector<Vec3> before;
			const Jet*                            jet = t.source >= 0 && t.source < static_cast<int>(jets.size()) ? &jets[static_cast<std::size_t>(t.source)] : nullptr;
			bodies.Look(t, dt);
			t.warm += t.Touching() > 0 ? dt : 0;
			const Fluid fluid = Warmed(set.fluid, t.warm, t.thick);
			for (int i = 0; i < steps; ++i) {
				const float f = static_cast<float>(i + 1) / static_cast<float>(steps);
				Vec3        now[2] = { from[0] + (to[0] - from[0]) * f, from[1] + (to[1] - from[1]) * f };
				if (jet) {
					now[0] = jet->posBefore + (jet->pos - jet->posBefore) * f;
				}
				if (!t.feeding) {
					Remesh(t, kShortest);  // first, so a new point is checked against the body in the same step
				}
				bodies.Carry(t, fluid, kGravity, i, h, r.contact);
				before = t.pos;
				Step(t, fluid, now, kGravity, h, kPasses);
				if (body) {
					bodies.Collide(t, fluid, before, i, h, kGravity, r.fresh, r.contact);
				}
				if (jet && t.feeding && t.Segments() < kLongestFeed) {
					// Slows down over the spurt, so it stretches as it flies.
					const float u = std::clamp((time - jet->started + dt * f) / jet->lasts, 0.0f, 1.0f);
					const Vec3  carried = (jet->pos - jet->posBefore) * (1 / dt);
					const float wobble = 0.04f * std::sin(40 * u + static_cast<float>(jet->spurt));
					const Vec3  dir = Unit(jet->dir + Vec3{ jet->dir.y, -jet->dir.x, 0.5f } * wobble, jet->dir);
					t.AddFirst(now[0], carried + dir * (jet->speed * (jet->drips ? 1.0f : 1 - 0.9f * u * u)), jet->flow * h);
					r.poured += jet->flow * h;
				}
				Drain(t, fluid, kGravity, h);
				r.drained += CutBelow(t, place.floor);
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
			run.snaps += r.snaps;
			run.splashes += r.contact.splashes;
			run.letGo += r.contact.letGo;
			run.hardest = (std::max)(run.hardest, r.contact.hardest);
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

		if (set.kind == TestKind::kShaft && !jets.empty()) {
			for (const auto& t : pieces) {
				for (const auto& p : t.pos) {
					const Vec3 d = p - jets[0].pos;
					run.reach = (std::max)(run.reach, std::sqrt(d.x * d.x + d.y * d.y));
				}
			}
		}
		if (body) {
			Combine();
			for (auto& t : pieces) {
				trails.Follow(t, Warmed(set.fluid, t.warm, t.thick), bodies, dt);
			}
			trails.Age(set.fluid, dt);
			film.Update(pieces, kMaxPieces - 16, pieces.size() > kMaxPieces * 8 / 10, set.fluid, bodies, kGravity, dt);
			film.Wet(trails.wetUntil, trails.wetBy, trails.clock);
			run.thickest = (std::max)(run.thickest, film.Thickest() * 1000);
			trails.Prepare(bodies);
		}
		run.mostPieces = (std::max)(run.mostPieces, static_cast<int>(pieces.size()));
		float left = trails.Volume() + trails.dried + film.Volume() + film.dried;
		for (const auto& t : pieces) {
			left += t.TotalVolume();
		}
		if (poured > 0) {
			run.lost = (std::max)(run.lost, std::abs(poured - drained - removed - left) / poured);
		}
		std::erase_if(pieces, [&](const Thread& t) {
			const bool gone = !std::isfinite(t.pos[0].x + t.pos.back().z) ||
			                  (!t.held[0] && !t.held[1] && !t.feeding && t.Touching() == 0 && (std::max)(t.pos[0].z, t.pos.back().z) < place.floor);
			drained += gone ? t.TotalVolume() : 0;
			return gone;
		});
		return event;
	}
}
