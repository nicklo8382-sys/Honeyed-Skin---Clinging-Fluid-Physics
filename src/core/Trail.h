#pragma once

#include "core/Contact.h"
#include "core/TubeMesh.h"

#include <vector>

// What running drops leave behind: streaks that stay on the skin, and which skin is wet.
// The first part of the film. No Skyrim code here. Units: metres and seconds.
namespace hs
{
	struct Trails
	{
		// A streak laid across two parts of him that have since moved apart (hand to thigh, arm to side)
		// is torn there, so it is not drawn as a blade between them.
		void Tear(const Bodies& a_bodies, bool a_all);

		// Frames a drop was on skin with no streak, by what stopped it: 0 the liquid leaves none, 1 it hangs,
		// 2 no part of it counted as on skin, 3 it moves but does not slide, 4 it jumped over 2 cm, 5 no way across.
		int why[6] = {};
		static constexpr std::size_t kMost = StreakKind::streaks;  // streaks, as many as can be drawn
		static constexpr std::size_t kMarks = 32;  // in each; a longer one goes on in the next

		struct Mark
		{
			Anchor at[StreakKind::across];  // from one side to the other
			float  wide = 0;    // half its width when laid
			float  volume = 0;  // m3 lying here
			float  dry = 0;     // 0..1, as it shows
			float  length = 0;  // to the mark before it
			float  born = 0;

			const Anchor& Middle() const { return at[StreakKind::across / 2]; }
		};
		struct Held  // a rib, seen from the triangle under its middle
		{
			int tri = 0;
			Rib rib;
		};
		struct Line
		{
			Hue               hue;    // the colour of the drop that laid it
			std::vector<Held> ready;  // for drawing, see Prepare
			std::vector<Mark> marks;
			Mark              tip;          // under the drop that is laying it
			int               id = -1;
			int               before = -1;  // the full one it goes on from
			float             last = 0;     // when something last ran here
			bool              open = true;  // a drop is still laying it
			bool              seen = false;
			bool              shared = false;  // its last mark lay on another streak
			bool              fresh = true;    // it starts here, not where another one was full
			bool              goesOn = false;  // in the next one
		};
		Hue                starting;  // the colour of the streak that Start begins next
		std::vector<Line>  lines;
		std::vector<float> wetUntil;  // for each triangle of the body
		std::vector<int>   wetBy;     // and the streak and mark lying there
		float              dried = 0;  // m3 that is gone
		float              clock = 0;

		void  Clear();
		// He put something on or took it off: what lies on skin that is still there stays.
		void Drop(std::size_t a_line);  // it is no longer there
		void  Move(const Body& a_from, const Body& a_to);
		// After the strands have moved, one drop at a time: takes from it what it leaves behind.
		void  Follow(Thread& a_t, const Fluid& a_f, const Bodies& a_bodies, float a_dt);
		// Once a frame, after all drops: dries, and gives up the oldest when there are too many.
		void  Age(const Fluid& a_f, float a_dt);
		float Volume() const;
		// Where a streak lies at the end of this frame, ready to draw. Safe from several threads at once.
		void  Ribs(const Line& a_line, const Bodies& a_bodies, std::vector<Rib>& a_out) const;
		// The two halves of the same, for a body that has moved on in between: the first with the
		// physics, the second when it is drawn. See Bodies::Repose.
		void        Prepare(const Bodies& a_bodies);
		static void Shown(const Line& a_line, const Bodies& a_bodies, std::vector<Rib>& a_out);

	private:
		int              nextLine = 0;
		std::vector<int> ids;  // of lines, in the same order: quick to search

		void  Ribs(const Line& a_line, const Bodies& a_bodies, std::vector<Rib>& a_out, std::vector<int>* a_tris) const;
		Line* Find(int a_id);
		int   Start(const Mark& a_at, bool a_fresh);
	};
}
