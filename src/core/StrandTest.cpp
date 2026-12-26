#include "core/StrandTest.h"

#include <algorithm>

namespace hs
{
	namespace
	{
		constexpr float       kStep = 1.0f / 120.0f;
		constexpr int         kPasses = 2;
		constexpr float       kShortest = 0.004f;
		constexpr std::size_t kMaxPieces = 20;
		constexpr float       kRestartAfter = 3.0f;
		constexpr float       kGiveUp = 45.0f;
		constexpr float       kJump = 0.6f;  // a point moving this far in one update was moved, not animated
		constexpr Vec3        kGravity{ 0, 0, -9.81f };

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

	void StrandTest::Begin(const TestSettings& set, const Vec3& a, const Vec3& b, const Vec3& va, const Vec3& vb, const Vec3& forward)
	{
		pieces.clear();
		time = 0;
		drained = 0;
		run = {};
		run.kind = set.kind;
		ends[0] = a;
		if (set.kind == TestKind::kBlob) {
			// About as long as it is wide, like a drop that is just starting to hang.
			const float width = 2 * std::cbrt(set.blob * 1e-6f * 3 / (4 * 3.14159265f));
			ends[1] = a + Vec3{ 0, 0, -width };
			const auto n = static_cast<std::size_t>(std::clamp(width / kShortest, 6.0f, 12.0f));
			pieces.push_back(MakeThread(a, ends[1], set.blob * 1e-6f, n, va, va));
			pieces[0].held[1] = false;
		} else {
			ends[1] = SecondEnd(set, a, b, forward, 0);
			const auto n = static_cast<std::size_t>(std::clamp(Length(ends[1] - a) / kShortest, 8.0f, 24.0f));
			pieces.push_back(MakeThread(a, ends[1], set.amount * 1e-6f, n, va, set.kind == TestKind::kPull ? va : vb));
		}
		start = pieces[0].TotalVolume();
	}

	StrandTest::Event StrandTest::Update(const TestSettings& set, const TestPlace& place, float dt)
	{
		dt = std::clamp(dt, 0.0f, 0.05f);
		if (dt <= 0) {
			return kNothing;
		}
		const bool blob = set.kind == TestKind::kBlob;
		const Vec3 a = blob ? place.above : place.right;
		const Vec3 b = blob ? place.above : place.left;
		const bool jumped = known && (Length(a - points[0]) > kJump || Length(b - points[1]) > kJump);
		// A new strand moves along with him from the start, or it would snap at once when he runs.
		Vec3 va, vb;
		if (known && !jumped) {
			va = (a - points[0]) * (1 / dt);
			vb = (b - points[1]) * (1 / dt);
		}
		points[0] = a;
		points[1] = b;
		known = true;

		Event      event = kNothing;
		const bool finished = start > 0 && !jumped && set.kind == run.kind &&
		                      (pieces.empty() || time > kGiveUp || (run.snapTime >= 0 && time - run.snapTime > kRestartAfter));
		if (finished) {
			run.seconds = time;
			last = run;
			event = kRunEnded;
		}
		if (pieces.empty() || jumped || finished || set.kind != run.kind) {
			Begin(set, a, b, va, vb, place.forward);
		}

		// The break size must suit the liquid there is, or the strand would be gone at once.
		Fluid fluid = set.fluid;
		if (run.snapTime < 0 && !pieces.empty()) {
			const float usual = std::sqrt(start / (3.14159265f * (std::max)(0.03f, Length(b - a))));
			fluid.breakRadius = (std::min)(fluid.breakRadius, 0.5f * usual);
		}

		const Vec3  from[2] = { ends[0], ends[1] };
		const Vec3  to[2] = { a, SecondEnd(set, a, b, place.forward, time + dt) };
		const int   steps = (std::max)(1, static_cast<int>(std::ceil(dt / kStep - 0.01f)));
		const float h = dt / steps;
		std::vector<Thread> fresh;
		for (int i = 1; i <= steps; ++i) {
			const float f = static_cast<float>(i) / steps;
			const Vec3  now[2] = { from[0] + (to[0] - from[0]) * f, from[1] + (to[1] - from[1]) * f };
			for (auto& t : pieces) {
				Step(t, fluid, now, kGravity, h, kPasses);
				Drain(t, fluid, kGravity, h);
				Remesh(t, kShortest);
				if (pieces.size() + fresh.size() < kMaxPieces && Snap(t, fluid, fresh)) {
					++run.snaps;
					for (const Thread* p : { static_cast<const Thread*>(&t), fresh.empty() ? nullptr : static_cast<const Thread*>(&fresh.back()) }) {
						if (p && !p->held[0] && !p->held[1]) {
							run.biggestDrop = (std::max)(run.biggestDrop, p->TotalVolume() / start);
						}
					}
					if (run.snapTime < 0) {
						run.snapTime = time + dt * f;
						run.snapLength = Length((blob ? t.pos.back() : now[1]) - now[0]);
						event = event == kNothing ? kFirstSnap : event;
					}
				}
			}
			for (auto& t : fresh) {
				pieces.push_back(std::move(t));
			}
			fresh.clear();
		}
		ends[0] = to[0];
		ends[1] = to[1];
		time += dt;
		run.mostPieces = (std::max)(run.mostPieces, static_cast<int>(pieces.size()));

		float left = 0;
		for (const auto& t : pieces) {
			left += t.TotalVolume();
		}
		run.lost = (std::max)(run.lost, std::abs(start - drained - left) / start);
		std::erase_if(pieces, [&](const Thread& t) {
			const bool gone = !std::isfinite(t.pos[0].x) || (!t.held[0] && !t.held[1] && (std::max)(t.pos[0].z, t.pos.back().z) < place.floor);
			drained += gone ? t.TotalVolume() : 0;
			return gone;
		});
		return event;
	}
}
