// Liquid against bodies: shapes that follow the bones, and the rules for sticking to them.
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

	// Where a shape is at one moment: its bone.
	struct Pose
	{
		Vec3  a;        // the bone itself
		Vec3  axes[3];  // the bone's own directions, so liquid turns with it
		float scale = 1;
		Vec3  mid;      // the middle of the shape; filled in by Bodies::Set

		Vec3 ToLocal(const Vec3& p) const
		{
			const Vec3 d = (p - a) * (1 / scale);
			return { Dot(d, axes[0]), Dot(d, axes[1]), Dot(d, axes[2]) };
		}
		Vec3 ToWorld(const Vec3& l) const { return a + Turn(l) * scale; }
		Vec3 Turn(const Vec3& l) const { return axes[0] * l.x + axes[1] * l.y + axes[2] * l.z; }
	};

	struct BoneShape;  // BodyShape.h: the skin around one bone

	struct Shape
	{
		Pose             before, now;  // at the start and the end of the frame
		const BoneShape* form = nullptr;
		Region           region = Region::kTorso;
	};

	// A pose part of the way from one to another.
	Pose Blend(const Pose& a_from, const Pose& a_to, float a_part);

	struct ContactStats
	{
		int   splashes = 0;
		int   letGo = 0;
		float hardest = 0;  // m/s
	};

	// Distance from a point to a shape's surface (negative inside), and the direction out of it.
	float Distance(const Pose& a_pose, const BoneShape& a_form, const Vec3& a_p, Vec3& a_out);

	// All shapes for one frame, cut into a_steps equal steps.
	class Bodies
	{
	public:
		void Set(const std::vector<Shape>& a_shapes, int a_steps);

		// When a body moved further than liquid can follow in this frame (a hitch, slow motion, a
		// dodge), liquid that sits on it rides along for the part that is too much.
		static void Ride(Thread& a_t, const std::vector<Shape>& a_shapes, float a_part);

		// Before a step: where the points that sit on skin will be carried and creep to.
		// Lets go of those that weigh too much or are flung off.
		void Carry(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, int a_step, float a_h, ContactStats& a_stats) const;

		// After a step: stops points that ran into a shape. a_from: where they were before it.
		// Drops knocked loose by a hard hit are added to a_out.
		void Collide(Thread& a_t, const Fluid& a_f, const std::vector<Vec3>& a_from, int a_step, float a_h, const Vec3& a_gravity, std::vector<Thread>& a_out, ContactStats& a_stats) const;

	private:
		struct Ball  // around everything a shape does during the frame
		{
			Vec3  c;
			float r = 0;
		};
		std::vector<Shape> shapes;
		std::vector<Ball>  balls;
		std::vector<Pose>  poses;  // steps + 1 for each shape
		int                steps = 1;

		const Pose& At(int a_shape, int a_when) const { return poses[static_cast<std::size_t>(a_shape * (steps + 1) + a_when)]; }
		int         Nearest(const Vec3& a_p, int a_when, const std::vector<int>& a_some, float& a_d, Vec3& a_n, Vec3* a_smooth = nullptr, float a_blend = 0) const;
		// Moves a point to a height above the skin along a_way. False if there is no skin close by.
		bool        Rest(Vec3& a_p, const Vec3& a_way, float a_height, int a_when, const std::vector<int>& a_some, int& a_shape) const;
		// A drop on skin moves as one. False if it is no drop, or hangs too heavy and has to stretch.
		bool        CarryBead(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, int a_step, float a_h, const std::vector<int>& a_some) const;
		void        Around(const Thread& a_t, std::vector<int>& a_out) const;
	};
}
