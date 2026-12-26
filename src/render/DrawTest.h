#pragma once

// Stage 1: run one strand on the player, draw it and measure what it costs.
namespace hs::DrawTest
{
	void Install();     // once, when game data is loaded
	void OnSaveLoad();  // forget the old 3D
}
