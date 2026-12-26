#pragma once

#include "core/BodyShape.h"

// Reads the skin of a loaded actor and turns it into shapes liquid can touch.
namespace hs::BodyReader
{
	// One body that is ready to use. The shapes match the nodes, one for one.
	struct Ready
	{
		std::vector<BoneShape>                     forms;
		std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
		std::uint32_t                              serial = 0;
	};

	// Main thread, between frames. Reads again when what he wears or is has changed.
	// a_ours: geometry of our own, to leave out.
	void Check(RE::NiAVObject* a_root, const RE::BSGeometry* a_ours);

	void Forget();  // read again at the next check

	// The latest body, or null while there is none yet.
	std::shared_ptr<const Ready> Latest();
}
