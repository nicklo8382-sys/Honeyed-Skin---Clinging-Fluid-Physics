#pragma once

#include "core/Contact.h"

#include <string>
#include <vector>

// A body to touch, made from whatever body is really there: every bone gets a rounded shape that
// follows the skin attached to it. No Skyrim code here. Units: metres.
namespace hs
{
	struct Mat3
	{
		float m[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

		Vec3 operator*(const Vec3& v) const { return { m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z, m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z }; }
		Vec3 Back(const Vec3& v) const { return { m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z, m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z, m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z }; }
	};

	struct BonePose  // where a bone is
	{
		Mat3  turn;
		Vec3  at;
		float scale = 1;

		Vec3 Out(const Vec3& a_local) const { return turn * (a_local * scale) + at; }
		Vec3 In(const Vec3& a_world) const { return turn.Back(a_world - at) * (1 / scale); }
	};

	Region RegionOf(const std::string& a_bone);

	struct BoneShape
	{
		std::string name;
		Region      region = Region::kTorso;
		Vec3        centre, axis, side, other;  // in the bone's own space
		float       from = 0, to = 0;           // ends along the axis
		float       reach = 0;                  // of a ball around the centre that holds all of it
		int                rows = 0, turns = 0;     // as fine as the skin points allow: a face needs more than a thigh
		std::vector<float> radius;                  // rows x turns
		BonePose    pose;                       // in the pose the body was modelled in

		void  Cell(const Vec3& a_local, int& a_row, int& a_turn) const;
		// Distance from a point in the bone's space to the surface: below 0 is inside.
		float Distance(const Vec3& a_local, Vec3* a_normal = nullptr) const;
	};

	// Builds a shape from the skin points of one bone (in the bone's space). False if there are too few.
	bool FitBone(BoneShape& a_out, const std::vector<Vec3>& a_points);

	// Skin points of one bone and where that bone is in the pose the body was modelled in.
	struct BoneSkin
	{
		std::string       name;
		BonePose          rest;
		std::vector<Vec3> points;  // in the bone's space
	};

	// Fits every bone, then trims shapes that bulge out over their neighbours' real skin.
	std::vector<BoneShape> FitBody(const std::vector<BoneSkin>& a_skin);

	struct SkinHit
	{
		int   bone = -1;
		float distance = 1e9f;
		Vec3  normal;    // away from the skin
	};

	struct BoneSet
	{
		std::vector<BoneShape> bones;
		std::vector<Vec3>      centres;  // where each shape is now

		void    Settle();  // call once the poses are set
		// The nearest skin to a point, if it is nearer than a_within.
		SkinHit Nearest(const Vec3& a_point, float a_within) const;	};
}
