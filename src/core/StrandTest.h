#pragma once

#include "core/Strand.h"

#include <vector>

// Stage 1: one strand that is pulled apart between two moving points, over and over.
// No Skyrim code here. Units: metres and seconds, relative to an origin the caller picks.
namespace hs
{
	struct TestSettings
	{
		Fluid fluid;
		float amount = 3.0f;       // millilitres
		float pullSeconds = 4.0f;  // how long the second end takes to reach its place
		bool  pull = true;         // false: straight from one point to the other
	};

	struct StrandTest
	{
		std::vector<Thread> pieces;  // the first is the strand itself, until it snaps
		float               time = 0;
		float               snapTime = -1;
		float               snapLength = 0;  // distance between the ends when it snapped
		Vec3                ends[2];         // where the ends are now

		// Moves on by a_dt. a_a and a_b are the two points, a_forward is away from the body.
		// Returns true on the update in which the strand first snaps.
		bool Update(const TestSettings& a_set, const Vec3& a_a, const Vec3& a_b, const Vec3& a_forward, float a_dt);
		void Restart() { pieces.clear(); }
	};
}
