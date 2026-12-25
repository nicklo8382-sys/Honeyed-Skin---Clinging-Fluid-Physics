#pragma once

#include <cstdint>
#include <vector>

// Builds the test mesh as raw vertices. No Skyrim code here, so it can be tested offline.
// The layout must match tools/make_test_mesh.py.
namespace hs
{
	inline constexpr std::uint32_t kStrands = 64;  // one visible tube, 63 thin ones hidden inside it
	inline constexpr std::uint32_t kRings = 33;
	inline constexpr std::uint32_t kSides = 8;
	inline constexpr std::uint32_t kRingVerts = kSides + 1;  // the last repeats the first, for the texture seam
	inline constexpr std::uint32_t kVerts = kStrands * kRings * kRingVerts;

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

	// a_time in seconds. a_bead adds a moving bead, so the two write modes look different.
	void BuildTube(std::vector<Vertex>& a_out, float a_time, bool a_bead);
}
