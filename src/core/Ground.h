// What liquid lands on when it falls off him: the ground, a bed, a table. A square of cells around him,
// each with a height (found by the game with rays, or one height everywhere), and the puddles on them.
// No Skyrim code here.
#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace hs
{
	class Ground
	{
	public:
		int                    wide = 400;       // cells along a side: 16 m. See Wide
		static constexpr float kCell = 0.04f;    // m
		static constexpr float kUnknown = -1e9f;  // a height nobody has looked for yet
		static constexpr float kNone = -4e8f;     // looked for, and nothing there to land on: a drop, a gap. What comes down there is gone

		// Which cell a place is in, counted from the world's own zero.
		static int Number(float a_along) { return static_cast<int>(std::floor(a_along / kCell)); }
		// The first cell of a square with this place in its middle. It moves in steps, not all the time.
		void Square(float a_x, float a_y, int& a_firstX, int& a_firstY) const;
		// How big the square is, in metres across (6 to 30). The puddles are lost when it changes.
		void Wide(float a_metres);

		int   firstX = 0, firstY = 0;
		float flat = 0;  // the height where no other is known
		int   known = 0;  // cells with a height of their own
		float dried = 0;  // m3 that has dried away
		float lift = 0.003f;  // m the puddles are drawn above what they lie on
		float dryAfter = 0;  // s a puddle stays wet. 0: as long as the liquid does on skin
		float landed = 0, missed = 0;  // m3 that came down on it, and that came down outside it or left with a cell

		// Moves the square to be around this place, and the puddles with it. What leaves it is put in
		// left: whoever owns this keeps it, and gives it back with Restore when the square is there again.
		void Centre(const Vec3& a_middle, float a_flat);
		// A wet cell that is not in the square: which cell of the world, what it lay on and how much.
		struct Kept
		{
			int   x = 0, y = 0;
			float high = 0, deep = 0, age = 0;
			Hue   hue;
		};
		std::vector<Kept> left;  // only while nothing else uses this
		bool              Holds(int a_x, int a_y, int a_margin) const;  // is that cell of the world in the square, this many cells from its edge
		// Puts one back. False: its cell is not in the square (or too near its edge) now.
		bool Restore(const Kept& a_kept);
		// Liquid only runs within this far of this place (0: everywhere). Further off nobody knows for
		// sure what it lies on any more: it stands as it is, and goes on drying.
		Vec3  liveAt;
		float liveWithin = 0;
		float oldest = 0;  // s: a cell that has been wet for longer is cleared, whatever else. 0: never
		// Heights from a square of the same size that may lie a little differently. Only while nothing
		// else uses this.
		void Take(int a_firstX, int a_firstY, const std::vector<float>& a_high, const std::vector<std::uint8_t>& a_wall);

		// The height liquid in the air comes down on there: sloped between the cells of one surface, and a
		// narrow gap in a surface (between two planks) counts as the surface.
		float At(float a_x, float a_y) const;
		// The same, for a point at this height. Over a place nobody has looked at yet it lands on what is
		// known right beside it at or under its own height: the table it came down on beside known table.
		float At(float a_x, float a_y, float a_z) const;
		float Own(float a_x, float a_y) const;  // the height of that cell as it was found
		float Deep(float a_x, float a_y) const;  // m of liquid lying there
		// For whoever finds the heights: is this place's known, and setting it. And its own store of them.
		bool                      Knows(float a_x, float a_y) const;
		void                      Set(float a_x, float a_y, float a_height);
		const std::vector<float>& Heights() const { return high; }
		// Something stands between this cell and the next: bit 0 towards +x, bit 1 towards +y. A wall, a
		// table leg, a candle. Liquid does not run through, and a puddle ends there.
		// Takes the liquid off one cell, and says how much it was (m3). And makes a cell one nobody has looked at.
		float Lift(float a_x, float a_y);
		void  Forget(float a_x, float a_y);
		void  Unlearn();  // every cell, and the puddles go
		void                             SetWall(float a_x, float a_y, std::uint8_t a_sides);
		const std::vector<std::uint8_t>& Walls() const { return wall; }
		// Where the higher of two cells side by side ends, between their middles: 0 at this one's, 1 at the
		// next one's (a_side 0: towards +x, 1: towards +y). Found by whoever finds the heights, for the edges
		// listed in wants. A puddle is drawn up to there.
		void SetRim(float a_x, float a_y, int a_side, float a_along);
		struct Want
		{
			float x = 0, y = 0;
			int   side = 0;
		};
		std::vector<Want> wants;  // only while nothing else uses this
		// Liquid that ran over an edge with a drop below it: it leaves as a strand that falls, from there,
		// that way. Whoever owns the strands takes these each frame. Only filled while spilling is set:
		// without it the liquid is put on what lies below at once.
		struct Spill
		{
			Vec3  at, way;
			float volume = 0;
			Hue   hue;
		};
		std::vector<Spill> spills;
		// What came down on a place nobody has looked at yet: it waits for the look (at most five seconds).
		// way.x is how long it has waited. Whoever finds the heights looks at these places first.
		std::vector<Spill> waiting;
		bool               spilling = false;
		// The cells with liquid on them, as places.
		std::size_t WetPlace(std::size_t a_nth, float& a_x, float& a_y) const;
		void  Land(float a_x, float a_y, float a_volume);
		float mixTime = 5;   // s: see TestSettings::mixTime
		float mixWait = 0;
		Hue   landing;  // the colour of what Land brings next
		Hue   lifted;   // the colour of what Lift last took
		void  Update(const Fluid& a_f, float a_dt);
		void  Clear();  // the puddles
		float Volume() const;
		std::size_t Wet() const { return wet.size(); }

		// For drawing: the corners of a mesh over the wet cells and those beside them.
		struct Spot
		{
			Vec3  at;
			Vec3  normal{ 0, 0, 1 };  // which way its top faces
			float deep = 0;  // m, as the layer on skin gives it: 0 at the rim
			float dry = 0;
			Hue   hue;
		};
		void Prepare(const Fluid& a_f);
		struct Shown
		{
			std::vector<Spot>          spots;
			std::vector<std::uint16_t> corners;
			std::uint64_t              mark = 0;
		} shown;      // what is drawn: nothing here touches it but Show
		void Show();  // only while nothing else uses this
		// More to draw with the puddles, after Prepare: another level's, or what runs down the faces of things.
		void Append(const std::vector<Spot>& a_spots, const std::vector<std::uint16_t>& a_corners);
		std::size_t most = 30000;  // corners it may make: one piece of the mesh draws 32,000
		// The cells that could not be drawn for that (the furthest from him), from the last Prepare. They dry
		// away within a second or two: a puddle that is there but only drawn near him showed as a circle
		// with a hard rim that went with him. So no more lies about than can be drawn.
		std::vector<std::uint32_t> undrawn;
		int                        faded = 0;  // cells that went that way, for the log
		Vec3        from;          // where he is: with more to draw than that, what is nearest is drawn

		// From the last Prepare, for the log: squares left out because their corners are too far apart in
		// height, corners whose height is borrowed from the cell beside, and how low and high it lies.
		bool  frozen = false;  // what is drawn is left as it is: something else is shown in its place
		int   cut = 0, lent = 0;
		float lowest = 0, highest = 0;

		std::vector<Spot>          spots;  // from Prepare, until Show takes them
		std::vector<std::uint16_t> corners;

	private:
		std::vector<float>         high, deep, age;
		std::vector<std::uint8_t>  wall;
		std::vector<std::uint32_t> wet, number;
		std::vector<float>         moved, cover, smooth;
		std::vector<std::uint32_t> near_, fine, fineUsed;
		std::vector<std::uint8_t>  thin;            // wet cells too narrow to lie on: what is on them is on its way off, and not drawn
		std::vector<std::uint8_t>  kind;            // of the square of the mesh that starts at each cell: see Prepare
		std::vector<std::uint8_t>  rim[2];          // see SetRim: 0..200, 254 asked for, 255 not known
		struct Pending
		{
			float volume = 0, wait = 0;
			Hue   hue;
		};
		std::vector<Hue>           hue;             // the colour of what lies on each cell
		std::unordered_map<std::uint32_t, Pending>       over;  // what has run over each edge and not left yet
		std::unordered_map<std::uint64_t, std::uint32_t> made;  // corners of the mesh where two levels meet
		float                      holds = 0.002f;  // m: how deep the liquid in use stands by itself
		std::uint64_t              mark = 0;
		bool                       fresh = false;  // prepared since Show

		float Height(std::size_t a_cell) const { return high.empty() || high[a_cell] <= 0.5f * kUnknown ? flat : high[a_cell]; }
		// Nothing within reach below: a gap, a drop. What comes down there is gone.
		// (Not "more than 1.5 m below his feet": on a hillside the ground further down is that, and all
		// that landed there was lost.)
		bool  Pit(std::size_t a_cell) const { return !high.empty() && high[a_cell] > 0.5f * kUnknown && high[a_cell] < 0.5f * kNone; }
		void  Size();
		void  ClearDrawn();
		bool  Shut(std::size_t a_from, std::size_t a_to) const;  // between two cells side by side
		bool  Small(std::size_t a_cell, float a_below) const;
		bool  Narrow(std::size_t a_cell) const;  // less than four cells of its level across: a rail, a step in a leaning face
		float Level(std::size_t a_cell) const;  // its height, or that of the surface it is a narrow gap in  // what stands there is small enough to run under
		std::size_t Cell(int a_x, int a_y) const { return static_cast<std::size_t>(a_y) * static_cast<std::size_t>(wide) + static_cast<std::size_t>(a_x); }
	};
}
