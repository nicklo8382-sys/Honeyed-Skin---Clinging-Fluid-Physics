// The rod steps in Strand.cpp are adapted from Stable Cosserat Rods, Copyright 2025 Jerry Hsu, MIT licence.
// See THIRD_PARTY.md. No Skyrim code here, so this can be tested offline. Units: metres, seconds, kilograms.
#pragma once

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
		float viscosity = 300.0f;      // Pa s
		float surfaceTension = 0.05f;  // N/m
		float breakRadius = 0.0004f;   // m: a segment thinner than this snaps
		float drag = 0.3f;             // 1/s
		float runny = 5.0f;            // Pa s: how thick the liquid is for running down ALONG the thread
	};

	// One unbranched thread: n + 1 points, n segments.
	struct Thread
	{
		std::vector<Vec3>  pos, vel;
		std::vector<Quat>  rot;     // one per segment, its X axis along the segment
		std::vector<float> len;     // rest length: reset to the real length every step
		std::vector<float> volume;  // never changes, except when a segment is split or two are merged
		bool               held[2] = { false, false };  // is the first / last point fixed to something
		float              age = 0;

		std::size_t Segments() const { return len.size(); }
		float       Radius(std::size_t s) const;  // from volume and length
		float       TotalLength() const;
		float       TotalVolume() const;
	};

	inline constexpr std::size_t kMaxSegments = 32;

	// A straight thread from a to b, a little thicker at the ends and slightly uneven, as real ones are.
	// a_va and a_vb: how fast its ends are already moving.
	Thread MakeThread(const Vec3& a, const Vec3& b, float a_volume, std::size_t a_segments, const Vec3& a_va = {}, const Vec3& a_vb = {});

	enum class Positions
	{
		kExact,       // solves the whole chain at once: ours
		kGaussSeidel  // point by point, as in the original
	};

	// One step of a_h seconds. Held ends move to a_ends by the end of it.
	void Step(Thread& a_t, const Fluid& a_f, const Vec3 (&a_ends)[2], const Vec3& a_gravity, float a_h, int a_passes = 4, Positions a_how = Positions::kExact);

	// Liquid running down along the thread. Thick places run fastest, so small lumps catch up with
	// each other, become beads and gather at the lowest point. Keeps the total exactly.
	void Drain(Thread& a_t, const Fluid& a_f, const Vec3& a_gravity, float a_h);

	// Splits long segments and merges short ones, keeping volume and momentum.
	void Remesh(Thread& a_t, float a_shortest);

	// Snaps segments under the break radius. New pieces are added to a_out; a_t keeps the first.
	// Returns the volume of the segments that were removed: it is given to their neighbours.
	int Snap(Thread& a_t, const Fluid& a_f, std::vector<Thread>& a_out);
}
