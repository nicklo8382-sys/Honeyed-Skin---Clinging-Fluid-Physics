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
		static constexpr std::size_t kMost = 180;  // streaks, as many as can be drawn
		static constexpr std::size_t kMarks = 32;  // in each; a longer one goes on in the next

		struct Mark
		{
			Anchor middle, left, right;
			float  wide = 0;    // half its width when laid
			float  volume = 0;  // m3 lying here
			float  length = 0;  // to the mark before it
			float  born = 0;
		};
		struct Line
		{
			std::vector<Mark> marks;
			Mark              tip;          // under the drop that is laying it
			int               id = -1;
			float             last = 0;     // when something last ran here
			bool              open = true;  // a drop is still laying it
			bool              seen = false;
			bool              shared = false;  // its last mark lay on another streak
			bool              fresh = true;    // it starts here, not where another one was full
			bool              goesOn = false;  // in the next one
		};
		std::vector<Line>  lines;
		std::vector<float> wetUntil;  // for each triangle of the body
		std::vector<int>   wetBy;     // and the streak and mark lying there
		float              dried = 0;  // m3 that is gone
		float              clock = 0;

		void  Clear();
		// After the strands have moved, one drop at a time: takes from it what it leaves behind.
		void  Follow(Thread& a_t, const Fluid& a_f, const Bodies& a_bodies, float a_dt);
		// Once a frame, after all drops: dries, and gives up the oldest when there are too many.
		void  Age(const Fluid& a_f, float a_dt);
		float Volume() const;
		// Where a streak lies at the end of this frame, ready to draw. Safe from several threads at once.
		void  Ribs(const Line& a_line, const Bodies& a_bodies, std::vector<Rib>& a_out) const;

	private:
		int              nextLine = 0;
		std::vector<int> ids;  // of lines, in the same order: quick to search

		Line* Find(int a_id);
		int   Start(const Mark& a_at, bool a_fresh);
		void  Drop(std::size_t a_line);
	};
}
