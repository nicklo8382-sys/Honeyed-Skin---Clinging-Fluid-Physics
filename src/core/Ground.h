// What liquid lands on when it falls off him: the ground, a bed, a table. A square of cells around him,
// each with a height (found by the game with rays, or one height everywhere), and the puddles on them.
// No Skyrim code here.
#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <vector>

namespace hs
{
	class Ground
	{
	public:
		int                    wide = 400;       // cells along a side: 16 m. See Wide
		static constexpr float kCell = 0.04f;    // m
		static constexpr float kUnknown = -1e9f;  // a height nobody has looked for yet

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
		float dryAfter = 0;  // s a puddle stays wet. 0: as long as the liquid does on skin
		float landed = 0, missed = 0;  // m3 that came down on it, and that came down outside it or left with a cell

		// Moves the square to be around this place, and the puddles with it. What leaves it is gone.
		void Centre(const Vec3& a_middle, float a_flat);
		// Heights from a square of the same size that may lie a little differently. Only while nothing
		// else uses this.
		void Take(int a_firstX, int a_firstY, const std::vector<float>& a_high, const std::vector<std::uint8_t>& a_wall);

		float At(float a_x, float a_y) const;
		float Deep(float a_x, float a_y) const;  // m of liquid lying there
		// For whoever finds the heights: is this place's known, and setting it. And its own store of them.
		bool                      Knows(float a_x, float a_y) const;
		void                      Set(float a_x, float a_y, float a_height);
		const std::vector<float>& Heights() const { return high; }
		// Something stands between this cell and the next: bit 0 towards +x, bit 1 towards +y. A wall, a
		// table leg, a candle. Liquid does not run through, and a puddle ends there.
		void                             SetWall(float a_x, float a_y, std::uint8_t a_sides);
		const std::vector<std::uint8_t>& Walls() const { return wall; }
		// The cells with liquid on them, as places.
		std::size_t WetPlace(std::size_t a_nth, float& a_x, float& a_y) const;
		void  Land(float a_x, float a_y, float a_volume);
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
		};
		void Prepare(const Fluid& a_f);
		struct Shown
		{
			std::vector<Spot>          spots;
			std::vector<std::uint16_t> corners;
			std::uint64_t              mark = 0;
		} shown;      // what is drawn: nothing here touches it but Show
		void Show();  // only while nothing else uses this

		// From the last Prepare, for the log: squares left out because their corners are too far apart in
		// height, corners whose height is borrowed from the cell beside, and how low and high it lies.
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
		float                      holds = 0.002f;  // m: how deep the liquid in use stands by itself
		std::uint64_t              mark = 0;
		bool                       fresh = false;  // prepared since Show

		float Height(std::size_t a_cell) const { return high.empty() || high[a_cell] <= 0.5f * kUnknown ? flat : high[a_cell]; }
		// Nothing within reach below: a gap, a drop. What comes down there is gone.
		bool  Pit(std::size_t a_cell) const { return Height(a_cell) < flat - 1.5f; }
		void  Size();
		void  ClearDrawn();
		bool  Shut(std::size_t a_from, std::size_t a_to) const;  // between two cells side by side
		bool  Small(std::size_t a_cell, float a_below) const;  // what stands there is small enough to run under
		std::size_t Cell(int a_x, int a_y) const { return static_cast<std::size_t>(a_y) * static_cast<std::size_t>(wide) + static_cast<std::size_t>(a_x); }
	};
}
