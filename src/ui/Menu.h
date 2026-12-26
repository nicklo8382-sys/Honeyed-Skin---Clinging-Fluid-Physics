#pragma once

#include "core/StrandTest.h"

// In-game settings. Uses SKSE Menu Framework if the player has it; the ini works without it.
namespace hs::Menu
{
	struct Settings
	{
		bool         enable = true;
		bool         show = true;
		TestSettings test;
	};

	void          Install();         // reads the ini and adds the page
	void          ReadIni();         // also on every save load, so the ini can be edited while playing
	Settings      Get();             // a copy, from any thread
	bool          RestartWanted();   // once per press of the button
	bool          PageOpen();        // the page was drawn in the last quarter of a second
	void          SetStatus(std::string a_line);
}
