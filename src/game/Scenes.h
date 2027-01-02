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
	void  Pretend(const RE::ActorHandle& a_who);  // as if she or he had just come (for testing)
}
