#pragma once

#include "core/BodyShape.h"

// Reads the skin of a loaded actor and turns it into a body liquid can touch.
namespace hs::BodyReader
{
	// One body that is ready to use. The nodes match its bones, one for one.
	struct Ready
	{
		struct Face  // a mesh whose points move by themselves: expressions, speech
		{
			RE::NiPointer<RE::BSGeometry> geom;
			std::uint32_t                 mesh = 0;
			std::uint32_t                 count = 0;                      // points in the mesh
			std::vector<std::array<std::uint32_t, 2>> points;             // in the body, and in the mesh
		};
		Body                                       body;
		std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
		std::vector<Face>                          faces;
		std::uint32_t                              serial = 0;
	};

	// Puts the faces' points where they are now. a_rest: one for each point of the body.
	void FollowFaces(const Ready& a_ready, std::vector<Vec3>& a_rest);

	// Main thread, between frames. Reads again when what he wears or is has changed.
	// a_ours: geometry of our own, to leave out.
	void Check(RE::NiAVObject* a_root, const RE::BSGeometry* a_ours);

	void Forget();  // read again at the next check

	// The latest body, or null while there is none yet.
	std::shared_ptr<const Ready> Latest();
}
