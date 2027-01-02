#pragma once

// OStim scenes, as far as this mod needs them: which are running, who is in them, and who has just
// come. OStim tells everyone by mod events, and is asked who is in a scene through its own script
// functions: nothing of OStim's is included here, and all of this does nothing without it.
namespace hs::Scenes
{
	void Install();  // once, when the game's data is loaded
	// The game's thread:
	bool                         Running();                 // a scene is going on
	std::vector<RE::ActorHandle> Actors();                  // everyone in the scenes that are going on
	bool                         TakeClimax(RE::ActorHandle& a_who);  // someone has come since the last call (once for each)
	bool                         TakeEnded();               // a scene has ended since the last call
	// How excited someone in a scene is, 0 to 100 (OStim's own number: the climax comes at 100). Asked of
	// OStim now and then; below 0: not known (yet).
	void  AskExcitement(RE::Actor* a_actor);
	float Excitement(RE::FormID a_actor);
	void  Pretend(const RE::ActorHandle& a_who);
	// What someone does in the step of the scene that is going on, as OStim's own list of the scene's
	// actions says (asked of its script functions when the step changes).
	struct Role
	{
		bool        found = false;   // she or he is in a scene
		bool        gives = false;       // her or his shaft is in someone (anal or vaginal)
		bool        takesAnal = false;
		bool        takesFront = false;  // "vaginal": with a man in that place it is his bottom
		bool        mouth = false;       // her or his mouth is on a shaft
		bool        sucked = false;      // her or his shaft is in a mouth
		std::string step;                // the step's name
	};
	Role RoleOf(RE::FormID a_actor);  // as if she or he had just come (for testing)
}
