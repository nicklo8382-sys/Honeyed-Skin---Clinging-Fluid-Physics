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
		static constexpr std::size_t kMost = 500;  // drops at once (stains have their own number: mostStains)
		std::size_t                  mostStains = 400;  // stains in cloth at once. One more: the oldest goes
		static constexpr int         kTail = 8;

		struct Run
		{
			Vec3                    at, normal;
			float                   volume = 0;  // m3
			float                   still = 0;   // s it has not moved
			float                   wait = 0;    // s it stays where it is before it goes on: drops on a wall go in stops and starts
			float                   hop = 0;     // m it has gone since it last stopped
			float                   age = 0;     // s, of one that has come to rest
			float                   size = 1;    // some are wider for what is in them, some narrower
			float                   life = 0;    // s since liquid last came to it
			float                   hang = 0;    // s it still hangs at the lower edge of a face before it falls
			bool                    rests = false;  // too little left to run on: a bead that stays and dries
			bool                    loose = false;  // it is on something that can be picked up
			bool                    soft = false;   // it has soaked into something soft: a stain that stays where it is, wide and thin
			float                   old = 0;        // s since it was made, whatever has come to it since: none stays for ever
			float                   ghost = 0;      // s its streak still shows after it has gone on (into a puddle, off an edge): it fades, it does not vanish
			float                   shown = 0;      // what was in it when it went
			float                   ringFor = -1;   // the volume its outline on the cloth was made for
			float                   lastHalf = 0;   // half across of the last piece of streak it left
			std::array<Vec3, kTail> tail, tailNormal;  // where it has been: the newest first
			std::array<Vec3, kTail> inner, innerNormal;  // of a stain: places on the cloth half way out to its outline (its outline is kept in tail)
			int                     count = 0;
			Hue                     hue;             // its colour
			std::uint8_t            stain[3] = { 150, 140, 120 };  // and the colour it leaves in cloth
		};
		// What has left the faces: on to something it can lie on, or off an edge into the air.
		struct Off
		{
			Vec3  at, way;
			float volume = 0;
			bool  falls = false;
			Hue   hue;
		};
		// What a run leaves behind on the face: a thin wet streak that dries to a mark and then fades.
		struct Mark
		{
			Vec3  a, b, normal;
			float half = 0, age = 0;  // half across at b
			float half0 = 0;          // and at a: the same as the piece before has at its b, so that they are one streak. 0: it starts or stops here
			bool  loose = false;      // on something that can be picked up: gone when that is
			Hue   hue;
		};
		static constexpr std::size_t kMarks = 1400;
		std::vector<Mark> marks;
		std::size_t       markTurn = 0;  // which marks on loose things are looked at next
		float             stay = 30;  // s until a streak is a dried mark; as long again until it is gone
		float             oldest = 0;  // s: the safety net. A drop or a stain older than this is cleared, whatever kind it is. 0: never
		Hue              adding;  // the colour of what Add and Rest bring next
		std::uint8_t     addingStain[3] = { 150, 140, 120 };  // and what it leaves in cloth
		std::vector<Run> runs;
		std::vector<Off> off;
		int              joined = 0, landed = 0, fell = 0;  // so far, for the log

		// Liquid that has stopped against a face. False: there is no face there, or no room for more.
		bool  Add(const Scene& a_scene, const Vec3& a_at, float a_volume);
		// A bead on top of something too small for a puddle: the head of a post, a knob, one stone. It stays
		// and dries there. Gives back how much of the liquid it took.
		float Sit(const Vec3& a_at, float a_volume);
		void  Update(const Scene& a_scene, const Fluid& a_f, float a_dt);
		// Lets go of everything: what stands around has changed under it.
		void  Release();
		void  Clear();
		float Volume() const;
		void  Draw(std::vector<Ground::Spot>& a_spots, std::vector<std::uint16_t>& a_corners, std::size_t a_most, float a_lift) const;
	};
}
