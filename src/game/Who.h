#pragma once

// Which liquid for whom: one entry for each race and sex that has been met, one each for everyone
// else, and one for any single person who is given her or his own. Kept in Who.ini beside the
// liquids, so that it can be read, changed and shared.
namespace hs::Who
{
	struct Entry
	{
		std::string key;     // "race:<plugin>|<id in it, hex>:M" or ":F"; "else:M", "else:F"; "person:<plugin>|<id>"
		std::string name;    // as shown
		std::string liquid;  // a file in Liquids, without ".ini". Empty: the one chosen on the Liquids page
		float       amount = 1.0f;  // times as much as the liquid itself says
		// cm the nipples are from where the breast bones put them: outward, upward, and forward of the skin found
		float nippleSide = 0, nippleUp = 0, nippleForward = 0;
	};

	void               Read();              // at start, and when the file has been changed by hand
	std::vector<Entry> All();               // a copy, from any thread, in the order they are shown
	void               Set(const Entry&);   // by key; written to the file
	void               Remove(const std::string& a_key);  // a person's own entry

	// The game's thread only:
	void  Look(RE::Actor* a_player);   // now and then: the races of those around him are added if new
	Entry For(RE::Actor* a_actor);     // her or his own entry, else the race's, else everyone else's
	void  AddPerson(RE::Actor* a_actor);
	// The menu asks, the game's thread does it (Look): 1 the player, 2 whoever he last looked at
	void        Creatures(bool a_too);  // creatures' races are listed as well (with that part switched on)
	void        WantPerson(int a_which);
	std::string LastLookedAt();        // her or his name, or empty
}
