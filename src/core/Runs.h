// Liquid on the faces of things: a wall, a pillar, the side of a rock or a chest. It runs down the
// face as fast as this liquid slides, with a streak behind it, joins the puddle at the foot and
// drips off where the face ends over nothing. No Skyrim code here.
#pragma once

#include "core/Ground.h"
#include "core/Scene.h"

#include <array>
#include <vector>

namespace hs
{
	class Runs
	{
	public:
		static constexpr std::size_t kMost = 500;  // at once
		static constexpr int         kTail = 8;

		struct Run
		{
			Vec3                    at, normal;
			float                   volume = 0;  // m3
			float                   still = 0;   // s it has not moved
			std::array<Vec3, kTail> tail, tailNormal;  // where it has been: the newest first
			int                     count = 0;
		};
		// What has left the faces: on to something it can lie on, or off an edge into the air.
		struct Off
		{
			Vec3  at, way;
			float volume = 0;
			bool  falls = false;
		};
		std::vector<Run> runs;
		std::vector<Off> off;
		int              joined = 0, landed = 0, fell = 0;  // so far, for the log

		// Liquid that has stopped against a face. False: there is no face there, or no room for more.
		bool  Add(const Scene& a_scene, const Vec3& a_at, float a_volume);
		void  Update(const Scene& a_scene, const Fluid& a_f, float a_dt);
		// Lets go of everything: what stands around has changed under it.
		void  Release();
		void  Clear();
		float Volume() const;
		void  Draw(std::vector<Ground::Spot>& a_spots, std::vector<std::uint16_t>& a_corners, std::size_t a_most, float a_lift) const;
	};
}
