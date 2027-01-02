// The rod steps in Strand.cpp are adapted from Stable Cosserat Rods, Copyright 2025 Jerry Hsu, MIT licence.
// See THIRD_PARTY.md. No Skyrim code here, so this can be tested offline. Units: metres, seconds, kilograms.
#pragma once

#include "core/Hue.h"
#include <cmath>
#include <cstdint>
#include <vector>

namespace hs
{
	struct Vec3
	{
		float x = 0, y = 0, z = 0;

		Vec3  operator+(const Vec3& o) const { return { x + o.x, y + o.y, z + o.z }; }
		Vec3  operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
		Vec3  operator*(float s) const { return { x * s, y * s, z * s }; }
		Vec3& operator+=(const Vec3& o) { return *this = *this + o; }
	};
	inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline Vec3  Cross(const Vec3& a, const Vec3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

	struct Quat
	{
		Vec3  v;
		float w = 1;
	};

	struct Fluid
	{
		float density = 1000.0f;       // kg/m3
		float viscosity = 134.0f;      // Pa s: resists stretching
		float surfaceTension = 0.1f;   // N/m
		float breakRadius = 0.00045f;   // m: a segment thinner than this snaps
		float drag = 0.3f;             // 1/s
		float runny = 9.0f;            // Pa s: resists running down ALONG the thread
		float thinning = 0.4f;         // 0..1: how much easier it flows when stretched fast
		float spring = 300.0f;           // Pa: pulls back after a small stretch
		float skin = 10.0f;            // Pa s: resists sliding over skin
		float grip = 60.0f;            // Pa: how hard it holds on to skin
		float splatter = 0.5f;         // 0..1: how much flies off on a hard hit
		float jerk = 20.0f;            // m/s2: a string lying on skin that is jerked harder than this comes apart into drops (0: never)
		float fling = 1.0f;            // 0..2: how easily a hard swing of a limb throws liquid off it (0: never)
		float splashSpeed = 4.0f;      // m/s: nothing flies off below this, for a drop of 0.2 ml. Bigger ones need less
		float splashFlight = 0.2f;     // m: nor before it has flown this far
		float coat = 0.00025f;         // m: the layer a running drop leaves behind
		float stay = 60.0f;            // s before that has dried
		float puddle = 1.0f;           // how thick a layer on skin gets before it runs off, 1 = as its grip allows. 0: no layers
		float beading = 0.0f;          // 0..1: it draws together into domes instead of spreading
		float coating = 0.0f;          // 0..1: how much of a layer stays wherever it has been
		float hold = 0.0f;             // Pa: it lies still until it is pulled harder than this, or shaken
		float drying = 0.6f;           // 0..1: how much it shows that it dries, and the mark that stays
		float together = 0.5f;         // 0..1: strings pull into one rope with a heavy end, or stay apart and break up
		float sticky = 0.4f;           // 0..1: how many strings form between skin that touched and parts
		float hanging = 0.5f;          // 0..1: how much of what runs off the underside of skin hangs on in strings
		float warming = 0.0f;          // 0..1: how much runnier it gets on warm skin
		float reach = 0.12f;           // m: a string is never longer than this. Past it, it lets go
		float tip = 0.5f;              // 0..1: how much of a string stays where it hung from when it lets go
		float lumpy = 0.0f;            // 0..1: clots in it, that lag behind and stand out
		float colour[3] = { 236.0f, 230.0f, 214.0f };  // red, green, blue, 0..255: fresh
		float dried[3] = { 234.0f, 232.0f, 226.0f };   // and when it has dried
		float changes = 1.0f;          // 0..1: how far it goes from the one to the other as it dries
		float wetting = 0.5f;          // 0..1: how readily it wets what it lies on. Low: it stands in small deep puddles. High: it spreads wide and thin
		float stainOwn = 0.0f;         // 1: what it leaves in cloth has the colour below. 0: its dried colour, duller
		float stain[3] = { 150.0f, 140.0f, 120.0f };  // red, green, blue, 0..255: a stain in a bed, a bedroll, a sack
		float settle = 6.0f;           // s: how long a string lies on the ground before it runs into a puddle
		float gathers = 0.3f;          // ml: less than this, alone on dry ground, lies there four times as long
		float driedOwn = 0.0f;         // 1: the dried colour is the one set (dried). 0: worked out from its colour: paler and greyer
		float opacity = 1.0f;          // 0.05..1: how solid it looks. 1: not see-through at all; low: clear, with only its shine to see
		float strength = 0.0f;         // 0.02..1: how strongly its colour counts where it mixes with another. 0: worked out from how coloured it is (white and grey weak, a full colour strong)
		float lasts = 0.0f;            // s: this liquid's own longest time before it is cleared away, whatever else happens. 0: as the safety net for all liquids says
	};

	// The same liquid after some time on the skin. a_thick: this piece against the rest, 1 = the same.
	Fluid Warmed(const Fluid& a_f, float a_seconds, float a_thick = 1);
	// 0 fresh .. 1 dry, as it shows.
	float Dryness(const Fluid& a_f, float a_age);
	// How much hangs from an edge before it falls as a drop: by what holds it (surface tension round the
	// neck it hangs by) against its weight, as in the drop-weight law (Tate; Harkins and Brown), and more
	// for a liquid that holds together. Thin and weak: small quick drops. Strong and stringy: fat ones.
	float DropVolume(const Fluid& a_f);
	// The same for its colour: any liquid that shows drying at all goes the whole way.
	float DryLook(const Fluid& a_f, float a_age);

	// A point that sits on a body.
	struct Touch
	{
		int   shape = -1;  // -1: in the air
		int   wait = 0;    // steps before it may stick again
		int   idle = 0;    // steps since a resting drop or point last felt for the skin around it
		float clear = 0;   // in the air: no skin can be closer than this, less how far it has gone since
		Vec3  local;       // in the space of the shape
		Vec3  slide;       // speed over the skin
		Vec3  carry;       // speed of the skin under it
		Vec3  normal;      // away from the skin
		float grown = 0;   // 0..1: how far it has flattened, for drawing
		float jolt = 0;    // m/s2: how hard the skin under it was jerked in the last step
		float flown = 0;   // m through the air since it last touched skin
	};

	// A spot on the skin that stays with it.
	struct Anchor
	{
		int   tri = 0;
		float w[3] = { 1, 0, 0 };  // how much of each corner
	};

	// One unbranched thread: n + 1 points, n segments.
	struct Thread
	{
		Hue                hue;     // its colour, and which liquid it behaves as
		std::vector<Vec3>  pos, vel;
		std::vector<Touch> touch;
		std::vector<Vec3>  move;    // where points on skin or held go in the next step
		std::vector<Quat>  rot;     // one per segment, its X axis along the segment
		std::vector<float> len;     // real length
		std::vector<float> rest;    // the length its springiness pulls back to
		std::vector<float> volume;  // never changes, except when liquid moves between segments
		std::vector<float> pull;    // N: tension in the last step
		std::vector<float> rate;    // 1/s: how fast it was stretching
		bool               held[2] = { false, false };  // is the first / last point fixed to something
		Anchor             root[2] = { { -1 }, { -1 } };  // a held end: the spot of skin it hangs from, -1 = something else
		int                source = -1;                 // the jet it comes from
		bool               feeding = false;             // is that jet still adding to it
		float              age = 0;
		bool               bead = false;  // a drop sitting on skin: three points that move as one
		bool               hangs = false;  // a drop too heavy for the skin it hangs from
		bool               spray = false;  // came from a splash, or has made one: it makes no more
		int                trail = -1;     // the streak it is laying
		float              warm = 0;       // s spent on skin
		float              lain = 0;       // s spent lying on the ground
		// Faces of the world its first, middle and last point are about to run into or lie against: found
		// by whoever can ask the game what lies along their way, as it would for an arrow. Each counts
		// for the points near where it was found, for as long as it is kept fresh.
		struct Wall
		{
			Vec3  at, normal;
			float left = 0;  // s it still counts
		};
		Wall               walls[3];
		float              faced = 0;      // s most of it has been stopped against the face of something
		bool               sunk = false;   // it turned out to be inside something: it becomes a puddle on top of that
		Vec3               pin;            // where its first point is held in the world: the rim it hangs from
		float              pinned = 0;     // s it still is. 0: not held to a place in the world
		float              thick = 1;      // thicker or thinner than the rest of its kind
		Vec3               trailLocal;     // where on its bit of skin a drop was a frame ago, for Trails
		int                trailShape = -1;
		float              wide = 1;       // drawn this many times as thick as it is: a stream that looks wide without holding more
		float              zipped = 0;     // m that another strand may still take from its end, see StrandTest::Zip
		bool               spent = false;  // broke off a string at the tip: it falls as it is, without drawing itself up
		float              blocked = 0;    // s that skin has been in the way between its two ends
		bool               leaving = false;  // it has just run off a layer of liquid and is not taken back in

		std::size_t Segments() const { return len.size(); }
		float       Radius(std::size_t s) const;  // from volume and length
		float       PointRadius(std::size_t i) const;
		float       PointVolume(std::size_t i) const;  // half of each segment beside it
		float       TotalLength() const;
		float       TotalVolume() const;
		int         Touching() const;
		bool        Spans() const;  // stuck to skin at both ends and in the air between, without being held
		bool        Rooted(int a_end) const { return held[a_end] && root[a_end].tri >= 0; }

		void InsertPoint(std::size_t a_seg);                     // splits a segment in the middle
		void DropFirst();                                        // removes the first point and segment
		void DropLast();
		void RoundOff();                                         // makes it a plain drop of two segments again
		void Straighten();                                       // turns every segment's direction to where its points are
		float BallRadius() const;                                // of a ball with all its liquid
		Vec3  Middle(float& a_extent) const;                     // centre of its liquid, and the furthest point from it
		void AddFirst(const Vec3& a_pos, const Vec3& a_vel, float a_volume);
	};

	inline constexpr std::size_t kMaxSegments = 32;

	// A straight thread from a to b, a little thicker at the ends and slightly uneven, as real ones are.
	// a_va and a_vb: how fast its ends are already moving.
	Thread MakeThread(const Vec3& a, const Vec3& b, float a_volume, std::size_t a_segments, const Vec3& a_va = {}, const Vec3& a_vb = {});

	// A loose drop.
	Thread MakeDrop(const Vec3& a_pos, const Vec3& a_vel, float a_volume);

	enum class Positions
	{
		kExact,       // solves the whole chain at once: ours
		kGaussSeidel  // point by point, as in the original
	};

	// One step of a_h seconds. Held ends move to a_ends by the end of it; points on skin follow move.
	void Step(Thread& a_t, const Fluid& a_f, const Vec3 (&a_ends)[2], const Vec3& a_gravity, float a_h, int a_passes = 2, Positions a_how = Positions::kExact);

	// Liquid running down along the thread. Thick places run fastest, so small lumps catch up with
	// each other, become beads and gather at the lowest point. Keeps the total exactly.
	void Drain(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, float a_h);

	// Loose ends in the air draw back towards the rest and swell, as surface tension makes them.
	void DrawIn(Thread& a_t, const Fluid& a_f, float a_h);

	// Splits long segments and merges short ones, keeping volume and momentum.
	void Remesh(Thread& a_t, float a_shortest);

	// Snaps segments under the break radius. New pieces are added to a_out; a_t keeps the first.
	// Returns the volume of the segments that were removed: it is given to their neighbours.
	int Snap(Thread& a_t, const Fluid& a_f, std::vector<Thread>& a_out);

	// Breaks it at one segment, as Snap does.
	int Cut(Thread& a_t, std::size_t a_segment, std::vector<Thread>& a_out);

	// A string that has grown longer than its liquid allows, or that has skin between its ends, lets
	// go: most of it falls, and a share draws back to where it hung from. a_blocked: m along it where
	// skin is in the way, below 0 for none. Returns 1 if it broke.
	int LetGo(Thread& a_t, const Fluid& a_f, float a_blocked, float a_h, std::vector<Thread>& a_out);

	// Cuts off loose ends that have sunk below a height. Returns the volume taken away.
	float CutBelow(Thread& a_t, float a_height);
}
