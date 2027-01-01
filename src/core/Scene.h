// What stands around him, as the game draws it: the triangles of the floor, walls, furniture and
// things, in metres, with a grid over them so that the ones near a place are found quickly. Liquid in
// the air is stopped by them and liquid that has come down lies on them. No Skyrim code here.
#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace hs
{
	class Scene
	{
	public:
		static constexpr float kNone = -4e8f;  // nothing there to come down on (the same as Ground::kNone)
		static constexpr float kCell = 0.16f;  // m, of the grid
		static constexpr float kFlat = 0.5f;   // a face that points up by this much or more is one liquid can lie on

		struct Tri
		{
			Vec3          a, b, c;
			Vec3          n;          // which way it faces
			std::uint32_t owner = 0;  // the thing it is part of. 0: nothing that can move
			bool          soft = false;   // part of something that takes liquid up: a bed, a bedroll, a pillow, a sack. Liquid makes a stain on it, no puddle
			bool          loose = false;  // part of something that can be picked up: a mug, a loaf, a book. Liquid does not lie on it as a puddle, it sits and runs on it as drops
		};
		struct Hit
		{
			Vec3          at, normal;  // normal: towards where the asker came from
			float         along = 1;   // 0..1 of the way
			std::uint32_t tri = 0xFFFFFFFF;
			bool          loose = false;  // loose or soft: no puddle lies on it
			bool          soft = false;
		};

		Vec3          middle;       // what was read is all there is within reach of here
		float         reach = 0;
		std::uint64_t moved = 0;    // goes up when something that was read is gone or stands elsewhere
		int           things = 0;   // how many it was read from, for the log

		void        Clear();
		void        Add(const Vec3& a_a, const Vec3& a_b, const Vec3& a_c, std::uint32_t a_owner, bool a_loose = false, bool a_soft = false);
		void        Build();  // after the last Add
		std::size_t Count() const { return tris.size(); }
		const std::vector<Tri>& Tris() const { return tris; }
		bool        Covers(const Vec3& a_at) const { return reach > 0 && Length(a_at - middle) < reach; }
		// Further off than what was read, less a_margin m: nothing is known about what is there. (Never,
		// when nobody has said how far it was read.)
		bool        Beyond(const Vec3& a_at, float a_margin = 0) const
		{
			const float dx = a_at.x - middle.x, dy = a_at.y - middle.y;
			return reach > 0 && dx * dx + dy * dy > (reach - a_margin) * (reach - a_margin);
		}

		// The highest face liquid can lie on at or under this height, straight down. kNone: none within a_down m.
		// a_withLoose false: loose things are not there (what a puddle lies on). a_isLoose: whether it is one.
		float Under(float a_x, float a_y, float a_z, Vec3* a_normal = nullptr, float a_down = 8.0f, std::uint32_t* a_owner = nullptr, bool a_withLoose = true, bool* a_isLoose = nullptr, float a_least = kFlat) const;  // a_least: how much a face must point up to count
		// The first face the way from one place to another goes through. a_floors: also the faces liquid
		// can lie on, met from above (without: only walls, sides and what is met from underneath).
		// a_backs: also faces met from behind (without: something that is inside a thing gets out of it).
		bool Through(const Vec3& a_from, const Vec3& a_to, Hit& a_hit, bool a_floors, bool a_backs = true) const;
		// The place on any face nearest to this one, within a_within m.
		bool Beside(const Vec3& a_at, float a_within, Hit& a_hit) const;

	private:
		std::vector<Tri>                                 tris;
		std::unordered_map<std::uint64_t, std::uint32_t> cells;  // -> first in starts
		std::vector<std::uint32_t>                       starts, items;

		static std::int32_t  Along(float a_v) { return static_cast<std::int32_t>(std::floor(a_v / kCell)); }
		static std::uint64_t Key(std::int32_t a_x, std::int32_t a_y, std::int32_t a_z)
		{
			return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_x) & 0x1FFFFF) << 42) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_y) & 0x1FFFFF) << 21) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_z) & 0x1FFFFF));
		}
		template <class F>
		void Each(std::int32_t a_x, std::int32_t a_y, std::int32_t a_z, F&& a_do) const
		{
			if (const auto it = cells.find(Key(a_x, a_y, a_z)); it != cells.end()) {
				for (std::uint32_t k = starts[it->second]; k < starts[it->second + 1]; ++k) {
					a_do(items[k]);
				}
			}
		}
	};
}
