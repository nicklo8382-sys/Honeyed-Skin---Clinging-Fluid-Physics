#include "pch.h"

#include "game/Scenes.h"

// (Windows has a macro of this name, and the build's headers bring it in.)
#ifdef GetObject
#	undef GetObject
#endif

#include <mutex>
#include <string_view>
#include <unordered_map>

namespace hs::Scenes
{
	namespace
	{
		std::mutex                                                 g_lock;
		std::unordered_map<int, std::vector<RE::ActorHandle>>      g_threads;  // those running, and who is in each
		std::vector<RE::ActorHandle>                               g_came;
		bool                                                       g_ended = false;

		// The answer to "who is in this scene", from OStim's own script function.
		class Who : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Who(int a_thread) :
				thread(a_thread) {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				std::vector<RE::ActorHandle> found;
				if (a_result.IsArray()) {
					if (const auto array = a_result.GetArray()) {
						for (auto& one : *array) {
							if (!one.IsObject()) {
								continue;
							}
							const auto object = one.GetObject();
							auto*      actor = object ? static_cast<RE::Actor*>(object->Resolve(static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE))) : nullptr;
							if (actor) {
								found.push_back(actor->GetHandle());
							}
						}
					}
				}
				const std::scoped_lock lock(g_lock);
				if (auto it = g_threads.find(thread); it != g_threads.end()) {
					it->second = std::move(found);
				}
				SKSE::log::info("scenes: scene {} has {} in it", thread, g_threads.count(thread) ? g_threads[thread].size() : 0);
			}
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			int thread;
		};

		std::unordered_map<RE::FormID, float> g_excited;

		class Excited : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Excited(RE::FormID a_who) :
				who(a_who) {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				if (a_result.IsFloat() || a_result.IsInt()) {
					const float            value = a_result.IsFloat() ? a_result.GetFloat() : static_cast<float>(a_result.GetSInt());
					const std::scoped_lock lock(g_lock);
					g_excited[who] = value;
				}
			}
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			RE::FormID who;
		};

		void Ask(int a_thread)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!vm) {
				return;
			}
			auto*                                                   args = RE::MakeFunctionArguments(static_cast<std::int32_t>(a_thread));
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> back(new Who(a_thread));
			vm->DispatchStaticCall("OThread", "GetActors", args, back);
		}

		class Sink : public RE::BSTEventSink<SKSE::ModCallbackEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const std::string_view name = a_event->eventName.c_str();
				const int              thread = static_cast<int>(a_event->numArg);
				if (name == "ostim_thread_start" || name == "ostim_thread_scenechanged") {
					{
						const std::scoped_lock lock(g_lock);
						g_threads.try_emplace(thread);
					}
					if (name == "ostim_thread_start") {
						SKSE::log::info("scenes: scene {} has begun", thread);
					}
					Ask(thread);  // (again when the scene changes: someone may have joined or left)
				} else if (name == "ostim_thread_end") {
					const std::scoped_lock lock(g_lock);
					g_threads.erase(thread);
					g_ended = true;
					if (g_threads.empty()) {
						g_excited.clear();
					}
					SKSE::log::info("scenes: scene {} has ended, {} still going on", thread, g_threads.size());
				} else if (name == "ostim_actor_orgasm") {
					auto* actor = a_event->sender ? a_event->sender->As<RE::Actor>() : nullptr;
					if (actor) {
						const std::scoped_lock lock(g_lock);
						g_came.push_back(actor->GetHandle());
						g_threads.try_emplace(thread);  // (if this was loaded into a scene that was going on already)
						SKSE::log::info("scenes: {} ({:08X}) has come, in scene {}", actor->GetDisplayFullName(), actor->GetFormID(), thread);
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Install()
	{
		static Sink sink;
		if (auto* source = SKSE::GetModCallbackEventSource()) {
			source->AddEventSink(&sink);
			SKSE::log::info("scenes: listening for OStim's events");
		}
	}

	bool Running()
	{
		const std::scoped_lock lock(g_lock);
		return !g_threads.empty();
	}

	std::vector<RE::ActorHandle> Actors()
	{
		const std::scoped_lock       lock(g_lock);
		std::vector<RE::ActorHandle> all;
		for (const auto& [thread, who] : g_threads) {
			all.insert(all.end(), who.begin(), who.end());
		}
		return all;
	}

	bool TakeClimax(RE::ActorHandle& a_who)
	{
		const std::scoped_lock lock(g_lock);
		if (g_came.empty()) {
			return false;
		}
		a_who = g_came.front();
		g_came.erase(g_came.begin());
		return true;
	}

	void AskExcitement(RE::Actor* a_actor)
	{
		auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm || !a_actor) {
			return;
		}
		auto*                                                    args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(a_actor));
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> back(new Excited(a_actor->GetFormID()));
		vm->DispatchStaticCall("OActor", "GetExcitement", args, back);
	}

	float Excitement(RE::FormID a_actor)
	{
		const std::scoped_lock lock(g_lock);
		const auto             it = g_excited.find(a_actor);
		return it == g_excited.end() ? -1.0f : it->second;
	}

	void Pretend(const RE::ActorHandle& a_who)
	{
		if (const auto actor = a_who.get()) {
			const std::scoped_lock lock(g_lock);
			g_came.push_back(a_who);
			SKSE::log::info("scenes: {} comes now, as asked for on the Testing page", actor->GetDisplayFullName());
		}
	}

	bool TakeEnded()
	{
		const std::scoped_lock lock(g_lock);
		return std::exchange(g_ended, false);
	}
}
