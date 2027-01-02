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

		// The step each scene is at, and what each place in it does.
		struct Step
		{
			std::string name;
			Role        at[6];
		};
		std::unordered_map<int, Step> g_steps;

		class Does : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			Does(int a_thread, std::string a_step, int a_place, int a_what) :
				thread(a_thread), step(std::move(a_step)), place(a_place), what(a_what) {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				// (The number of the action in the scene's list, or -1.)
				if (!a_result.IsInt() || a_result.GetSInt() < 0) {
					return;
				}
				const std::scoped_lock lock(g_lock);
				const auto             it = g_steps.find(thread);
				if (it == g_steps.end() || it->second.name != step || place < 0 || place >= 6) {
					return;  // the scene has moved on meanwhile
				}
				auto& r = it->second.at[place];
				(what == 0 ? r.gives : what == 1 ? r.takesAnal : what == 2 ? r.takesFront : what == 3 ? r.mouth : r.sucked) = true;
			}
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			int         thread;
			std::string step;
			int         place, what;
		};

		// The scene is at this step now: ask what each place in it does.
		void AskStep(int a_thread, const std::string& a_step)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!vm || a_step.empty()) {
				return;
			}
			{
				const std::scoped_lock lock(g_lock);
				auto&                  step = g_steps[a_thread];
				if (step.name == a_step) {
					return;
				}
				step = {};
				step.name = a_step;
			}
			static const struct
			{
				const char* function;
				const char* kinds;
			} kAsk[5] = { { "FindAnyActionForActorCSV", "analsex,vaginalsex" }, { "FindAnyActionForTargetCSV", "analsex" }, { "FindAnyActionForTargetCSV", "vaginalsex" },
				{ "FindAnyActionForActorCSV", "blowjob,deepthroating" }, { "FindAnyActionForTargetCSV", "blowjob,deepthroating" } };
			for (int place = 0; place < 6; ++place) {
				for (int what = 0; what < 5; ++what) {
					auto* args = RE::MakeFunctionArguments(RE::BSFixedString(a_step), static_cast<std::int32_t>(place), RE::BSFixedString(kAsk[what].kinds));
					RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> back(new Does(a_thread, a_step, place, what));
					vm->DispatchStaticCall("OMetadata", kAsk[what].function, args, back);
				}
			}
		}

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
					if (a_event->strArg.c_str() && *a_event->strArg.c_str()) {
						AskStep(thread, a_event->strArg.c_str());
					}
				} else if (name == "ostim_thread_end") {
					const std::scoped_lock lock(g_lock);
					g_threads.erase(thread);
					g_steps.erase(thread);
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
						SKSE::log::info("scenes: {} ({:08X}) has come, in scene {}, step \"{}\"", actor->GetDisplayFullName(), actor->GetFormID(), thread, a_event->strArg.c_str() ? a_event->strArg.c_str() : "");
					}
					if (actor && a_event->strArg.c_str() && *a_event->strArg.c_str()) {
						AskStep(thread, a_event->strArg.c_str());  // (if the change of step was missed)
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

	Role RoleOf(RE::FormID a_actor)
	{
		const std::scoped_lock lock(g_lock);
		for (const auto& [thread, who] : g_threads) {
			for (std::size_t place = 0; place < who.size() && place < 6; ++place) {
				const auto actor = who[place].get();
				if (!actor || actor->GetFormID() != a_actor) {
					continue;
				}
				Role r;
				if (const auto it = g_steps.find(thread); it != g_steps.end()) {
					r = it->second.at[place];
					r.step = it->second.name;
				}
				r.found = true;
				return r;
			}
		}
		return {};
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
