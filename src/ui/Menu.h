#pragma once

#include "core/StrandTest.h"

// In-game settings. Uses SKSE Menu Framework if the player has it; the ini works without it.
namespace hs::Menu
{
	struct Settings
	{
		bool         enable = true;
		bool         show = true;
		std::string  liquid = "Medium";  // the file it came from
		TestSettings test;
		float        distance = 0.4f;    // metres in front of the hands
		float        height = 0.4f;      // metres above the head, for the blob
		float        speed = 1.0f;       // slow motion below 1
		float        shine = 7.0f;       // strength of highlights
		float        sharpness = 70.0f;  // size of highlights: higher is smaller and wetter
		float        reflection = 1.0f;
		float        groundSize = 30.0f;  // metres across: the square of ground around him that puddles can lie on
		float        sweep = 1.0f;     // 1: liquid in the air is stopped by what lies along its way, as an arrow is. 0: only by the ground under it
		float        probe = 0.0f;     // 1: what the game draws around him is listed in the log and outlined, to see whether it can be read
		float        repeatKey = 0.0f;  // the key that starts the test again: its Windows key number. 0: none
		float        pathRays = 1.0f;  // 1: the ground is looked for as what an actor could walk on. 0: as before 0.9.3, through whatever is not the world
		// What stands around him is read from the shapes the game draws, and each part that uses it:
		float        shapes = 1.0f;         // 1: read
		float        shapesStrands = 1.0f;  // liquid in the air is stopped by them
		float        shapesPuddles = 1.0f;  // puddles lie on them
		float        shapesFaces = 1.0f;    // liquid against a face runs down it
		float        shapesLoose = 1.0f;    // loose things count, by kind:
		float        streamUses = 0.0f;   // "Stream from the vagina": 0 = by sex (a woman's vagina, a man's shaft), 1 = the vagina, 2 = the shaft
		float        nippleSide = 0.0f, nippleUp = 0.0f, nippleForward = 0.0f;  // (forward: cm in front of the skin found, or of where the bones put it if none is)
		float        nippleAngleOut = 8.0f, nippleAngleUp = 0.0f;  // degrees the streams leave outward, and upward  // cm the nipples are from where they are looked for: outward, and upward
		float        looseBooks = 1.0f, looseFood = 1.0f, looseClutter = 1.0f, looseArms = 1.0f;
		float        shapesSoft = 1.0f;     // beds, bedrolls, pillows, sacks take liquid up as stains
		float        shapesPlants = 1.0f;   // trees, bushes, plants
		float        shapesReach = 10.0f;   // m around him
		float        puddleReflection = 0.15f;  // puddles face the sky, so the same strength shows all of it
		bool         showStrings = true, showLayer = true, showDrops = true;  // to tell which of them draws something. Not kept
		bool         firstHands = false;  // first person: strings on his hands and fingers are drawn as well (those on his forearms always are)
		float        firstFollow = 0.35f; // s: how slowly his arms follow his chest for the liquid in first person
		float        firstMost = 80.0f;   // drops and strings drawn on those arms at once
		float        firstLift = 0.0f;    // mm: how far off the skin the liquid on those arms is drawn (they are another mesh than his body's)
		bool         firstArms = true;    // first person: the layer and the streaks on his forearms and hands show on the arms the game draws then
		bool         inFirst = true, inThird = true;  // the liquid is worked out and drawn in first person / in third person
		bool         firstPerson = true;  // the liquid stays drawn when the game hides his body for first person
		bool         peopleKeep = true;  // someone with liquid on them stays in it when they walk away
		bool         dropFar = true;     // a safety net: all liquid is dropped when he has gone 28 m from where it began
		float        peopleMost = 3.0f;  // how many people besides him, at most
		float        peopleReach = 3.0f; // m: how near they must be
		bool         partner = false;    // test: the person nearest to him is part of the body the liquid lands on
		bool         whoInTest = false;  // the test bench uses the liquid chosen for him on the "Which liquid for whom" page
		// Other mods this one works with. Each only does anything when that mod is there.
		bool         scenes = true;           // OStim: liquid comes from scenes
		bool         creatures = true;        // More Nasty Critters: creatures in scenes count
		bool         cleanAfterScene = false; // the liquid of a scene is cleaned away when it ends (off: it stays until it dries)
		float        sceneJerk = 0.0f;        // m/s2: in a scene a string on skin comes apart into drops when jerked harder than this. 0: never
		float        sceneFling = 0.5f;       // in a scene: times the liquid's own "thrown off by a hard swing"
		// On climax (scenes). Switches are 0 or 1.
		struct Hole
		{
			float holds;    // ml it holds: what is given over that spurts out at once
			float spurt;    // m/s that spurts out with
			float delay;    // s after he has pulled out before the rest starts to run out
			float time;     // s in which most of it has run out then
			float plug;     // 0..1: how much of that rate escapes round a shaft that is still in
			float extra;    // times as much again comes out as leaves the inside: messier, and it lasts as long
			float swallow;  // 0..1: the share that never comes out (the mouth)
			float gush = 0.3f;  // 0..1: the share of a load that spurts out at once round him, however much room there is
		};
		float inside = 1.0f;       // a load given inside someone is carried inside and runs out of that opening
		Hole  mouth{ 15.0f, 1.2f, 1.0f, 20.0f, 0.25f, 0.0f, 0.3f };
		Hole  bottom{ 40.0f, 1.0f, 2.0f, 45.0f, 0.10f, 0.0f, 0.0f };
		float climaxLess = 0.35f;     // 0..1: so much less each time someone comes again soon
		float climaxRecover = 5.0f;   // minutes until it is all back
		float dribbleOn[3]{ 1.0f, 0.0f, 0.0f };        // before the climax: up to three steps, each with its own
		float dribbleAt[3]{ 60.0f, 80.0f, 95.0f };     // excitement (0..100) from which it counts
		float dribbleMl[3]{ 1.5f, 3.0f, 6.0f };        // and ml a minute
		float partString = 1.0f;      // a string between lips and shaft when they part after a load in the mouth
		float partStringMl = 0.4f;
		float keepAtStart = 1.0f;     // what is there when a scene starts is kept
		float drool = 1.0f;           // drool from the corner of a mouth, in scenes
		float droolAll = 1.0f;        // in any scene when excited enough (off: only with a shaft in the mouth)
		float droolMouth = 4.0f;      // ml a minute with a shaft in the mouth
		float droolAt = 70.0f;        // excitement from which it starts otherwise
		float droolRate = 1.0f;       // ml a minute then, at full excitement
		std::string droolLiquid = "Thin";   // the liquid drool behaves as (a file in Liquids)
		float droolColour[3]{ 226.0f, 233.0f, 238.0f };
		float droolOpacity = 0.2f;    // how solid it looks (see the liquids' own "Opacity")
		float cleanKey = 0.0f;        // a key that cleans everything away (its Windows key number; 0: none)
		float comeKey = 0.0f;         // a key that makes the player come now
		float testColourOn = 1.0f;    // what the test bench throws has a colour of its own, whatever liquid it is
		float testColour[3]{ 236.0f, 230.0f, 214.0f };
		float testOff = 1.0f;         // the test bench is off: liquid only comes from scenes
		float chart = 1.0f;           // the skin colour chart decides the colour (off: the liquid's own)
	};

	void          Install();         // reads the ini and adds the page
	void          ReadIni();
	void          ReadIniIfChanged();  // on every save load, so the ini can be edited while playing
	Settings      Get();             // a copy, from any thread
	bool          RestartWanted();   // once per press of the button
	bool          KeyPressed();      // once per press of the key chosen for the test: again on top with "Keep going", or from the start
	bool          RereadWanted();    // read his body again, once per press
	bool          CleanWanted();     // all liquid is to go, once per press
	int           ComeWanted();      // 1: the player is to come now; 2: whoever he last looked at. Once per press
	void          SetSceneStatus(std::string a_lines);  // what is going on in scenes, for the Testing page
	bool          PageOpen();        // the page was drawn in the last quarter of a second
	void          SetStatus(std::string a_line);
	// From the game's thread: the liquid chosen for whoever the liquid comes from ("" = the one of the
	// Liquids page). Get() then gives that liquid's own settings.
	// a_always: also with "The test uses the liquid chosen for him" unticked (a scene).
	void          SetGiverLiquid(const std::string& a_name, bool a_always);
	void          SetFound(bool a_ostim, bool a_creatures);
	// A liquid's own settings by its name ("" = the one of the Liquids page), and the number that stands
	// for it. False: it has no file (a_out is then the page's liquid).
	bool          LiquidByName(const std::string& a_name, Fluid& a_out, std::uint32_t& a_id);  // which of the other mods are installed
}
