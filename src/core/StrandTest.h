#pragma once

#include "core/Strand.h"

#include <vector>

// The strand test bench: the same few tests, run over and over, with numbers to compare.
// No Skyrim code here. Units: metres and seconds, relative to an origin the caller picks.
namespace hs
{
	enum class TestKind
	{
		kPull,  // one end is pulled away from the other
		kHold,  // held between both points from the start
		kBlob,  // a blob hanging from a point above: it has to stretch, drip and break up
		kTotal
	};

	struct TestSettings
	{
		Fluid    fluid;
		TestKind kind = TestKind::kPull;
		float    amount = 6.0f;       // millilitres
		float    blob = 20.0f;        // millilitres, for the blob
		float    pullSeconds = 4.0f;  // how long the second end takes to reach its place
	};

	// Where things are this frame.
	struct TestPlace
	{
		Vec3  right, left, above;
		Vec3  forward;     // away from the body
		float floor = 0;   // height at which liquid is taken away
	};

	struct TestResult
	{
		TestKind kind = TestKind::kPull;
		float    snapTime = -1;    // -1: it never snapped
		float    snapLength = 0;   // distance between the ends at that moment
		float    seconds = 0;
		int      snaps = 0;
		int      mostPieces = 0;
		float    biggestDrop = 0;  // share of all liquid in the biggest piece that came loose
		float    lost = 0;         // share of liquid that went missing: must stay 0
	};

	struct StrandTest
	{
		std::vector<Thread> pieces;
		float               time = 0;
		TestResult          run;     // the run going on now
		TestResult          last;    // the one before
		Vec3                ends[2];  // where the ends are now

		enum Event
		{
			kNothing,
			kFirstSnap,
			kRunEnded  // see last
		};
		Event Update(const TestSettings& a_set, const TestPlace& a_place, float a_dt);
		void  Restart()
		{
			pieces.clear();
			start = 0;
		}

	private:
		Vec3  points[2];  // where the points were last time, to know how fast they move
		bool  known = false;
		float start = 0;    // liquid at the start of the run
		float drained = 0;  // liquid that reached the floor

		void Begin(const TestSettings& a_set, const Vec3& a_a, const Vec3& a_b, const Vec3& a_va, const Vec3& a_vb, const Vec3& a_forward);
	};
}
