#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <span>
#include <vector>

// Turns strands into raw vertices. No Skyrim code here, so it can be tested offline.
// The layout must match tools/make_test_mesh.py.
namespace hs
{
	// Long tubes for strands, short ones for drops and small pieces.
	struct TubeKind
	{
		std::uint32_t tubes, rings, sides, cap;  // cap: rings spent on each rounded end

		constexpr std::uint32_t RingVerts() const { return sides + 1; }  // the last repeats the first, for the texture seam
		constexpr std::uint32_t TubeVerts() const { return rings * RingVerts(); }
		constexpr std::uint32_t Verts() const { return tubes * TubeVerts(); }
		constexpr std::uint32_t Triangles() const { return tubes * (rings - 1) * sides * 2; }
	};
	inline constexpr TubeKind      kLong{ 24, 65, 10, 6 };
	inline constexpr TubeKind      kShort{ 132, 17, 8, 4 };
	inline constexpr std::uint32_t kVerts = kLong.Verts() + kShort.Verts();  // long ones first
	static_assert(kVerts < 65536 && kLong.Triangles() + kShort.Triangles() < 65536);  // the game's limits

	// Streaks on the skin: flat ribbons, a shape of their own because the first one is full.
	struct StreakKind
	{
		static constexpr std::uint32_t streaks = 240, rings = 34, across = 5;
		static constexpr std::uint32_t kEach = rings * across;
		static constexpr std::uint32_t kVerts = streaks * kEach;
		static constexpr std::uint32_t kTriangles = streaks * (rings - 1) * (across - 1) * 2;
	};
	static_assert(StreakKind::kVerts < 65536 && StreakKind::kTriangles < 65536);

	struct Vertex  // the game's static mesh layout with a colour for each point, 32 bytes
	{
		float         pos[3];
		float         bitangentX;
		std::uint16_t uv[2];
		std::uint8_t  normal[3];
		std::uint8_t  bitangentY;
		std::uint8_t  tangent[3];
		std::uint8_t  bitangentZ;
		std::uint8_t  colour[4] = { 255, 255, 255, 255 };  // red, green, blue; the pictures are those of a white liquid, and this is its colour
	};
	static_assert(sizeof(Vertex) == 32);

	// Fills one tube from a strand's points and the radius at each. Both ends are rounded.
	// a_solid: for each point how solid it looks (0..1), a_dry how dry. The texture runs from clear to
	// solid across and from fresh to dry down, as for the streaks.
	// a_press: for each point, the direction away from the skin times how far it has flattened (0..1).
	void BuildTube(const TubeKind& a_kind, Vertex* a_out, std::span<const Vec3> a_points, std::span<const float> a_radii, std::span<const Vec3> a_press = {}, std::span<const float> a_solid = {}, float a_dry = 0, const Hue& a_hue = {});
	inline constexpr float kSolid = 0.0015f;  // m: a strand this thick from its middle can not be seen through

	// A tube nobody can see.
	void HideTube(const TubeKind& a_kind, Vertex* a_out);

	// One place along a streak: points on the skin from one side to the other, the way out of it, how
	// high the liquid stands there and how solid it looks (0..1).
	struct Rib
	{
		Vec3  at[StreakKind::across], out;
		float high = 0, solid = 0, dry = 0;
		Hue   hue;  // its colour

		const Vec3& Middle() const { return at[StreakKind::across / 2]; }
	};
	// Fills one streak. Its texture runs from clear to solid, so the texture coordinate is the opacity.
	void BuildStreak(Vertex* a_out, std::span<const Rib> a_ribs);

	// One spot of a layer on skin: where, which way is out, and how deep it is there
	// (m) and how dry it looks (0..1). The texture turns depth into a crisp edge.
	// a_hue: its colour. A stain in cloth (a_dry from 2) has the colour a_hue dries to.
	void BuildSpot(Vertex& a_out, const Vec3& a_at, const Vec3& a_normal, float a_deep, float a_dry, const Hue& a_hue = {});
	inline constexpr float kDeepest = 0.001f;  // m: the right edge of that texture

	// The radius at each point of a strand, from the segments either side.
	void PointRadii(const Thread& a_t, std::vector<float>& a_out);
}
