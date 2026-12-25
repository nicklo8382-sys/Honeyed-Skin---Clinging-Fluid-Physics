#pragma once

// Stage 1: draw our own moving shape and measure where it is safe to write it.
namespace hs::DrawTest
{
	void Install();     // once, when game data is loaded
	void OnSaveLoad();  // forget the old 3D
}
