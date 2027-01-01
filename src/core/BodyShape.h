#pragma once

#include "core/Contact.h"
#include "core/Film.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// A body to touch: the real skin, triangle by triangle, bent by the bones just as the game bends it.
// Only the parts with liquid close by are worked out. No Skyrim code here. Units: metres.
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

	// What the body is made from. Points are in the mesh's own space.
	struct BodySource
	{
		struct Bone
		{
			std::string name;
			BonePose    rest;  // in the pose the body was modelled in
		};
		struct Link  // one bone as one mesh sees it
		{
			std::uint32_t bone = 0;
			BonePose      toBone;  // from the mesh's space to the bone's
		};
		struct Mesh
		{
			std::vector<Vec3>                         points;
			std::vector<std::array<std::uint16_t, 4>> link;    // into links
			std::vector<std::array<float, 4>>         weight;  // all 0: a point that is not used
			std::vector<std::uint32_t>                tris;
			std::uint64_t                             id = 0;  // the same for the same mesh when he is read again
			bool                                      worn = false;  // clothing or armour, not skin: its layer need not be as fine
			std::uint8_t                              inner = 0;     // 1 the rim of his bottom, 2 the passage behind it, 3 the lining of his mouth
		};
		std::vector<Bone> bones;
		std::vector<Link> links;
		std::vector<Mesh> meshes;
	};

	struct Body
	{
		struct Point
		{
			Vec3                         normal;  // in the mesh's space, away from the skin
			std::array<std::uint16_t, 4> link{};
			std::array<float, 4>         weight{};
			std::uint32_t                mesh = 0, index = 0;  // where it came from
			bool                         edge = false;         // at an open edge of the skin
			bool                         worn = false;         // of clothing or armour
			std::uint8_t                 inner = 0;            // see BodySource::Mesh
		};
		struct Tri
		{
			std::uint32_t p[3]{};
			std::uint32_t group = 0;
			Region        region = Region::kTorso;
		};
		struct Patch  // a few points that lie together: searched as one
		{
			std::uint32_t first = 0, last = 0;
			float         span = 0;  // the longest side of the triangles at its points
		};
		struct Group  // a few fingers' breadth of skin: bent as one
		{
			std::uint32_t                             firstPatch = 0, lastPatch = 0;
			std::uint32_t                             first = 0, last = 0;  // points
			std::vector<std::array<std::uint32_t, 2>> beyond;  // points of other groups that its triangles use, and those groups
			struct Ball
			{
				std::uint32_t link = 0;
				Vec3          c;  // in the mesh's space
				float         r = 0;
			};
			std::vector<Ball> balls;  // one for each bone that moves it
		};
		std::vector<BodySource::Bone> bones;
		std::vector<int>              heldBy;  // for the small bones of a face: the head's own. Others: -1
		std::vector<BodySource::Link> links;
		std::vector<Point>            points;
		std::vector<Vec3>             rest;  // where each point is in its mesh
		std::vector<Tri>              tris;
		std::vector<std::uint32_t>    around, aroundAt;  // the triangles at each point
		std::vector<Patch>            patches;
		std::vector<Group>            groups;
		std::size_t                   hidden = 0;   // triangles left out: under another layer
		float                         took[4] = {};  // ms: placing the meshes, joining seams, what is covered and patches, the finer skin
		std::vector<std::uint64_t>    keys;    // each triangle's own number, the same in every body made with that mesh
		std::vector<std::pair<std::uint64_t, std::uint32_t>> byKey;  // sorted

		FineSkin fine;  // for the layer of liquid on it

		int Find(std::uint64_t a_key) const;  // -1: not in this body
	};

	// Joins seams, leaves out skin that lies under another layer and sorts the rest into patches.
	Body MakeBody(const BodySource& a_source);

	// Adds another body to one: the two keep their own bones, skin and finer skin, numbered on from the
	// first's. So each person can be made once and kept, and several put together in no time, where
	// making all of them as one takes seconds. a_meshes: how many meshes the first was made from (the
	// points of the second count on from there).
	void Join(Body& a_to, const Body& a_add, std::uint32_t a_meshes);

	// The small bones of a face are often replaced, and an old one stays behind where he was. Any that
	// is further from its place on the head than a face can stretch is put back there.
	// Returns how many were.
	int HoldFace(const Body& a_body, std::vector<BonePose>& a_bones);

	// The closest spot of a triangle to a point; a_w: how much of each corner.
	Vec3 ClosestOn(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, float (&a_w)[3]);
}
