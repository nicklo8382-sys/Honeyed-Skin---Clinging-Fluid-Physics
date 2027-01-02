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
		bool  colourOwn = false;             // its own colour, whatever the liquid's and the skin colour chart say
		float colour[3]{ 235, 232, 220 };    // 0..255
		float force = 1.0f;                  // times as hard as the liquid's shots are
		float lumpy = -1.0f;                 // 0..1 (see the liquid's own "Lumpy"); below 0: as the liquid says
		bool  on = true;                     // "followers:" entries only: followers use it
	};

	// The skin colour chart: someone whose skin colour is within so many degrees (round the colour wheel)
	// of a rule's gives liquid of that rule's colour. Kept in Chart.ini.
	struct Rule
	{
		bool        on = true;
		std::string race;      // "<plugin>|<id in it, hex>", or empty: every race
		std::string raceName;  // as shown
		float       skin[3]{ 0.6f, 0.25f, 0.2f };  // 0..1
		float       within = 30.0f;                // degrees
		float       liquid[3]{ 0.25f, 0.32f, 0.62f };
	};
	std::vector<Rule> Rules();
	void              SetRules(const std::vector<Rule>& a_rules);  // written to the file
	void              UsualRules();                                // the ones that come with the mod
	// Her or his skin colour and race (the game's thread). False: no colour is set for her or him.
	bool SkinOf(RE::Actor* a_actor, float a_skin[3], std::string& a_race, std::string& a_raceName);
	// The colour the chart gives her or him (0..255). False: no rule fits.
	bool ChartColour(RE::Actor* a_actor, float a_colour[3]);
	// For the chart's page: whoever is selected in the console, else the player, as the chart sees her or him.
	struct Seen
	{
		std::string name, race, raceName;
		bool        has = false;      // a skin colour is set
		float       skin[3]{};
		int         rule = -1;        // the rule that applies, or -1
		std::vector<int> fits;        // every rule that fits
	};
	Seen ChartSeen();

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
	RE::ActorHandle LookedAt();
}
