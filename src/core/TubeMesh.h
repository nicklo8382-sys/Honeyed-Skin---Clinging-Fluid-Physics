#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <span>
#include <vector>

// Turns strands into raw vertices. No Skyrim code here, so it can be tested offline.
// The layout must match tools/make_test_mesh.py.
namespace hs
{
	inline constexpr std::uint32_t kTubes = 24;  // a strand, plus the pieces it breaks into
	inline constexpr std::uint32_t kRings = 65;
	inline constexpr std::uint32_t kSides = 10;
	inline constexpr std::uint32_t kRingVerts = kSides + 1;  // the last repeats the first, for the texture seam
	inline constexpr std::uint32_t kTubeVerts = kRings * kRingVerts;
	inline constexpr std::uint32_t kVerts = kTubes * kTubeVerts;

	struct Vertex  // the game's static mesh layout, 28 bytes
	{
		float         pos[3];
		float         bitangentX;
		std::uint16_t uv[2];
		std::uint8_t  normal[3];
		std::uint8_t  bitangentY;
		std::uint8_t  tangent[3];
		std::uint8_t  bitangentZ;
	};
	static_assert(sizeof(Vertex) == 28);

	// Fills one tube (kTubeVerts vertices) from a strand's points and the radius at each.
	// Both ends are rounded.
	void BuildTube(Vertex* a_out, std::span<const Vec3> a_points, std::span<const float> a_radii);

	// A tube nobody can see.
	void HideTube(Vertex* a_out);

	// The radius at each point of a strand, from the segments either side.
	void PointRadii(const Thread& a_t, std::vector<float>& a_out);
}
