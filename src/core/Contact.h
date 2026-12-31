// Liquid against bodies: the skin as it is in this frame, and the rules for sticking to it.
// No Skyrim code here. Units: metres and seconds.
#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <vector>

namespace hs
{
	enum class Region : std::uint8_t
	{
		kTorso,
		kHead,
		kArm,
		kHand,
		kFinger,
		kLeg,
		kFoot,
		kShaft
	};

	// Where a triangle of skin is at one moment.
	struct Pose
	{
		Vec3 a;        // its middle
		Vec3 axes[3];  // along one side, across, and out of the skin

		Vec3 ToLocal(const Vec3& p) const
		{
			const Vec3 d = p - a;
			return { Dot(d, axes[0]), Dot(d, axes[1]), Dot(d, axes[2]) };
		}
		Vec3 ToWorld(const Vec3& l) const { return a + axes[0] * l.x + axes[1] * l.y + axes[2] * l.z; }
	};

	struct Body;      // BodyShape.h
	struct BonePose;

	// A body and its bones, as the game has them in this frame.
	struct Figure
	{
		const Body*           body = nullptr;
		std::vector<BonePose> before, now;  // one for each bone of the body
		std::vector<Vec3>     rest;         // where each point is in its mesh: faces move theirs
		std::vector<char>     gone;         // for each mesh: he does not wear it any more
		// Skin that is shown somewhere else than where the body holds it (his arms in first person): which
		// way is down there, as nine numbers (rows of a turn) for each such part, and the part of each
		// triangle (-1: none). Empty: nowhere.
		std::vector<float>        lean;
		std::vector<std::int16_t> leanOf;

		Figure();
		~Figure();
	};

	struct ContactStats
	{
		int   splashes = 0;
		int   letGo = 0;
		float hardest = 0;  // m/s
		int   jumps = 0;    // times skin under liquid moved faster than skin can
	};

	// The skin near the liquid for one frame, cut into equal steps.
	class Bodies
	{
	public:
		// Bends the skin around the liquid, and around a_spot if there is one. a_dt: how long the frame lasts.
		void Begin(const Figure& a_figure, const std::vector<Thread>& a_liquid, const Vec3* a_spot, float a_dt);
		void Clear();  // no body
		void Cut(int a_steps) { steps = a_steps; }

		// How far the quickest part of the body moves in this frame.
		float Quickest() const { return quickest; }
		// When the body moved further than liquid can follow in this frame (a hitch, slow motion, a
		// dodge), liquid that sits on it rides along for the part that is too much.
		void Ride(Thread& a_t, float a_part) const;
		void Skip(float a_part) { start = a_part; }  // leaves that part of the movement out

		// Before the steps of one strand: finds the skin around it. Carry and Collide use it, on the same thread.
		void Look(const Thread& a_t, float a_dt) const;

		// Before a step: where the points that sit on skin will be carried and creep to.
		// Lets go of those that weigh too much or are flung off.
		void Carry(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, int a_step, float a_h, ContactStats& a_stats) const;

		// After a step: stops points that ran into skin. a_from: where they were before it.
		// Drops knocked loose by a hard hit are added to a_out.
		void Collide(Thread& a_t, const Fluid& a_f, const std::vector<Vec3>& a_from, int a_step, float a_h, const Vec3& a_gravity, std::vector<Thread>& a_out, ContactStats& a_stats) const;

		// Follows a line to the skin at the start of the frame. Returns how far away it is, or -1.
		float March(const Vec3& a_from, const Vec3& a_way, float a_most) const;

		int BentPoints() const { return bentPoints; }
		// Which way things are pulled on a triangle of skin: a_g, unless that skin is shown turned another way.
		Vec3 Pull(int a_tri, const Vec3& a_g) const;
		// The same for a strand: by the skin it lies on or hangs from, if any.
		Vec3 PullOn(const Thread& a_t, const Vec3& a_g) const;

		bool        Gone(int a_tri) const;  // on something he has just taken off
		const Body* Skin() const { return figure_ ? body : nullptr; }  // the one in use
		Vec3        Moved(int a_tri) const;  // how far a triangle went in this frame
		std::size_t Triangles() const;
		// The spot of the skin under a point, as it is at the end of the frame. After Look. False if there is none.
		bool Stick(const Vec3& a_p, Anchor& a_out, float a_within = 0.03f) const;
		// Other skin that faces a spot of skin and all but touches it, wet or dry. a_out: the way out of that spot.
		// a_from: the triangle that asks, so that the other side of its own thin sheet is not taken for it.
		bool Facing(const Vec3& a_p, const Vec3& a_out, float a_within, Anchor& a_found, int a_from = -1) const;
		// The same on a triangle that is known already.
		void On(int a_tri, const Vec3& a_p, Anchor& a_out) const;
		// Where a spot is at the end of the frame, and which way is out of the skin there.
		void Where(const Anchor& a_a, Vec3& a_at, Vec3& a_out) const;

		// For drawing: the body has moved on since the liquid was worked out. Where a triangle was then,
		// and where it is in the figure given to Repose. Safe from several threads at once.
		void Repose(const Figure& a_figure);
		Pose Settled(int a_tri) const;
		Pose Placed(int a_tri) const;
		// The same while the liquid is still being worked out beside the game: these touch nothing that
		// work uses. Late first, with the bones as they are now; then LatePlaced, from one thread or many.
		static void Late(const Body& a_body, const std::vector<BonePose>& a_now);
		static bool LatePlaced(const Body& a_body, const std::vector<Vec3>& a_rest, int a_tri, Pose& a_out);

		// Which skin is wet: until when, for each triangle, on the clock given. Liquid runs more easily there.
		void Wet(const std::vector<float>* a_until, float a_now) { wetUntil = a_until, wetNow = a_now; }

	private:
		struct Ball  // around everything a part does during the frame
		{
			Vec3  c;
			float r = 0;
		};
		struct Spots  // points of the skin, laid out for speed
		{
			std::vector<float> x, y, z;
			void               Size(std::size_t n) { x.resize(n), y.resize(n), z.resize(n); }
		};
		struct Beside  // the patches of skin around one strand, laid out for speed
		{
			std::vector<int>   patch;
			std::vector<float> x, y, z, r, far_;  // far_: how far from the ball a spot on its triangles can matter

			bool empty() const { return patch.empty(); }
		};
		const Body*                body = nullptr;
		Spots                      was, is, out;  // at the start and the end of the frame, and which way is out
		std::vector<std::uint32_t> bent;          // for each group: the frame it was last bent in
		std::vector<std::uint32_t> live;          // the groups bent now
		std::vector<Ball>          around;        // one for each group
		std::vector<Ball>          patches;       // one for each patch
		std::uint32_t              frame = 0;
		int                        steps = 1;
		int                        bentPoints = 0;
		const Figure*              figure_ = nullptr;  // only during a frame
		const std::vector<float>*  wetUntil = nullptr;
		float                      wetNow = 0;
		float                      start = 0;
		float                      quickest = 0;

		float When(int a_when) const { return start + (1 - start) * static_cast<float>(a_when) / static_cast<float>(steps); }
		Vec3  Spot(std::uint32_t a_i, float a_f) const { return { was.x[a_i] + (is.x[a_i] - was.x[a_i]) * a_f, was.y[a_i] + (is.y[a_i] - was.y[a_i]) * a_f, was.z[a_i] + (is.z[a_i] - was.z[a_i]) * a_f }; }
		Vec3  Out(std::uint32_t a_i) const { return { out.x[a_i], out.y[a_i], out.z[a_i] }; }
		Pose  Frame(int a_tri, float a_f) const;
		static Pose Make(const Vec3& a_a, const Vec3& a_b, const Vec3& a_c);
		Pose  At(int a_tri, int a_when) const { return Frame(a_tri, When(a_when)); }
		bool  Known(int a_tri) const;
		bool  IsWet(int a_tri) const { return wetUntil && a_tri >= 0 && static_cast<std::size_t>(a_tri) < wetUntil->size() && (*wetUntil)[static_cast<std::size_t>(a_tri)] > wetNow; }
		// The nearest triangle of skin and the distance to it (negative inside), if within reach.
		// a_n: the way out from there. a_smooth: the same without the corners between triangles.
		int   Nearest(const Vec3& a_p, float a_f, const Beside& a_some, float& a_d, Vec3& a_n, Vec3* a_smooth = nullptr, float a_within = 0.03f) const;
		// Moves a point to a height above the skin along a_way. False if there is no skin close by.
		bool  Rest(Vec3& a_p, const Vec3& a_way, float a_height, int a_when, const Beside& a_some, int& a_shape) const;
		// A drop on skin moves as one. False if it is no drop, or hangs too heavy and has to stretch.
		bool  CarryBead(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, int a_step, float a_h, const Beside& a_some) const;
		// The patches of skin within a_room of any part of a strand.
		static Beside& Found();
		void  Add(Beside& a_out, std::uint32_t a_patch) const;
		void  Around(const Thread& a_t, float a_room, Beside& a_out) const;
	};
}
