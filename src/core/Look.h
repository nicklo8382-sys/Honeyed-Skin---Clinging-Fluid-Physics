// The pictures the liquid is drawn with, worked out from a liquid's colours. tools/make_test_mesh.py
// writes the same ones to disk for the colours every liquid starts with.
// No Skyrim code here.
#pragma once

#include "core/Strand.h"

#include <cstdint>
#include <vector>

namespace hs::Look
{
	constexpr int kHigh = 16, kLayerWide = 512, kStringWide = 64;

	// Rows of blue, green, red and how solid, a byte each. Across: how much liquid. Down: fresh to dry.
	void Layer(const Fluid& a_f, std::vector<std::uint8_t>& a_out);   // kLayerWide x kHigh: the layer on skin
	void String(const Fluid& a_f, std::vector<std::uint8_t>& a_out);  // kStringWide x kHigh: strands and drops
	void Streak(const Fluid& a_f, std::vector<std::uint8_t>& a_out);  // kStringWide x kHigh: what a drop leaves behind

	// The same number for the same colours.
	std::uint32_t Key(const Fluid& a_f);
}
