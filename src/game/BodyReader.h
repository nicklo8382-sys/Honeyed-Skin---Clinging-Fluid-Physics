#pragma once

#include "core/BodyShape.h"

// Reads the skin of a loaded actor and turns it into a body liquid can touch.
namespace hs::BodyReader
{
	// Someone whose skin is read. Several can make up one body, so liquid can lie on and between them.
	struct Who
	{
		RE::NiAVObject* root = nullptr;
		std::uint32_t   id = 0;  // 0 for the player, otherwise the actor's own number
	};

	// One body that is ready to use. The nodes match its bones, one for one.
	struct Ready
	{
		struct Face  // a mesh whose points move by themselves: expressions, speech
		{
			RE::NiPointer<RE::BSGeometry> geom;
			std::uint32_t                 mesh = 0;
			std::uint32_t                 count = 0;                      // points in the mesh
			std::vector<std::array<std::uint32_t, 2>> points;             // in the body, and in the mesh
			Vec3                          shift;                          // see Read: each person's skin is kept apart
		};
		struct Mesh  // where the skin came from, to notice when the game swaps it for a new copy
		{
			RE::NiPointer<RE::BSGeometry>             geom;
			std::string                               name;
			std::uint32_t                             count = 0;
			std::uint32_t                             who = 0;  // whose it is, see Who
			std::int64_t                              lostMs = 0;  // when it was last seen to be missing, 0 = it is there
			std::vector<std::array<std::uint32_t, 2>> bones;  // the ones it was first to use: in the body, and in the mesh
		};
		Body                                       body;
		std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
		std::vector<Mesh>                          meshes;
		std::vector<Face>                          faces;
		std::uint32_t                              serial = 0;
		std::vector<char>                          gone;    // for each mesh: missing for longer than a swap takes
		std::vector<std::array<std::uint32_t, 3>>  people;  // each person in it: who (0 the player), their first triangle, one past their last
	};

	// Puts the faces' points where they are now. a_rest: one for each point of the body.
	void FollowFaces(const Ready& a_ready, std::vector<Vec3>& a_rest);

	// Main thread, between frames. Reads again when what he wears or is has changed.
	// a_ours: geometry of our own, to leave out.
	void Check(const std::vector<Who>& a_who, const RE::BSGeometry* a_ours);

	// Once a frame, same thread. When the game has made his face or body anew, finds the new bones, which
	// carry on where the old ones were. a_new: the bones that changed.
	void Follow(Ready& a_ready, const std::vector<Who>& a_who, const RE::BSGeometry* a_ours, std::vector<std::uint32_t>& a_new);

	void Forget();  // read again at the next check

	// Main thread, after Check. Makes and keeps the skin of people who are not in the body yet (a_ahead,
	// the nearest first), one at a time and only while nothing else is being read, so that they are
	// there at once when they come near enough.
	void Warm(const std::vector<Who>& a_ahead, const RE::BSGeometry* a_ours);

	// Whether what is inside him is read as well: the rim and passage of his bottom, the lining of his
	// mouth. For the tests that start there. A change reads him again.
	void Inner(bool a_on);

	// The latest body, or null while there is none yet.
	std::shared_ptr<Ready> Latest();
}
