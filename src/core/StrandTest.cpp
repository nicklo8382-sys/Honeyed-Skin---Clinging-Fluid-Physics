#include "core/StrandTest.h"

#include <algorithm>

namespace hs
{
	namespace
	{
		constexpr float       kStep = 1.0f / 120.0f;
		constexpr int         kPasses = 4;
		constexpr float       kShortest = 0.004f;
		constexpr std::size_t kMaxPieces = 20;
		constexpr float       kRestartAfter = 3.0f;
		constexpr float       kGiveUp = 45.0f;
		constexpr float       kJump = 0.6f;  // an end moving this far in one update was moved, not animated
		constexpr float       kFloor = 2.0f;

		Vec3 SecondEnd(const TestSettings& set, const Vec3& a, const Vec3& b, const Vec3& forward, float time)
		{
			if (!set.pull) {
				return b;
			}
			const float x = std::clamp(time / (std::max)(0.2f, set.pullSeconds), 0.0f, 1.0f);
			const float gap = (std::max)(0.05f, Length(b - a));
			const float s = (std::max)(0.03f / gap, x);
			return a + (b - a) * s + forward * (0.35f * gap * 4 * s * (1 - s));  // swings out in front of the body
		}
	}

	bool StrandTest::Update(const TestSettings& set, const Vec3& a, const Vec3& b, const Vec3& forward, float dt)
	{
		dt = std::clamp(dt, 0.0f, 0.05f);
		if (dt <= 0) {
			return false;
		}
		const bool jumped = !pieces.empty() && Length(a - ends[0]) > kJump;
		if (pieces.empty() || jumped || time > kGiveUp || (snapTime >= 0 && time - snapTime > kRestartAfter)) {
			pieces.clear();
			time = 0;
			snapTime = -1;
			ends[0] = a;
			ends[1] = SecondEnd(set, a, b, forward, 0);
			const auto n = static_cast<std::size_t>(std::clamp(Length(ends[1] - a) / kShortest, 8.0f, 24.0f));
			pieces.push_back(MakeThread(a, ends[1], set.amount * 1e-6f, n));
		}

		const Vec3 from[2] = { ends[0], ends[1] };
		const Vec3 to[2] = { a, SecondEnd(set, a, b, forward, time + dt) };
		const int  steps = (std::max)(1, static_cast<int>(std::ceil(dt / kStep - 0.01f)));
		const float h = dt / steps;
		bool       snapped = false;
		std::vector<Thread> fresh;
		for (int i = 1; i <= steps; ++i) {
			const float f = static_cast<float>(i) / steps;
			const Vec3  now[2] = { from[0] + (to[0] - from[0]) * f, from[1] + (to[1] - from[1]) * f };
			for (auto& t : pieces) {
				Step(t, set.fluid, now, { 0, 0, -9.81f }, h, kPasses);
				Remesh(t, kShortest);
				if (pieces.size() + fresh.size() < kMaxPieces && Snap(t, set.fluid, fresh) && snapTime < 0) {
					snapTime = time + dt * f;
					snapLength = Length(now[1] - now[0]);
					snapped = true;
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

		std::erase_if(pieces, [&](const Thread& t) {
			return !std::isfinite(t.pos[0].x) || (!t.held[0] && !t.held[1] && t.pos[0].z < a.z - kFloor);
		});
		if (pieces.empty()) {
			time = kGiveUp + 1;
		}
		return snapped;
	}
}
