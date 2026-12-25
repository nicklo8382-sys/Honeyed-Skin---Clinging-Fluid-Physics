#include "pch.h"

#include <thread>

// Stage 0: load, write a log, change nothing in the game.

namespace
{
	std::size_t ThreadTag()
	{
		return std::hash<std::thread::id>{}(std::this_thread::get_id());
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			SKSE::log::info("stage 0: main menu reached, game data loaded (thread {:x})", ThreadTag());
			break;
		case SKSE::MessagingInterface::kNewGame:
			SKSE::log::info("stage 0: new game started");
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			SKSE::log::info("stage 0: save loaded (thread {:x})", ThreadTag());
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SKSE::log::info("stage 0: Honeyed Skin 0.0.1, game {}", REL::Module::get().version().string("."sv));

	const auto* messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->RegisterListener(OnMessage)) {
		SKSE::log::error("stage 0: could not register for game messages");
		return false;
	}
	return true;
}
