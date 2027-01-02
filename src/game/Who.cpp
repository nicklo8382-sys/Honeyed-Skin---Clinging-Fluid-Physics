#include "pch.h"

#include "game/Who.h"

#include "game/ChildCheck.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace hs::Who
{
	namespace
	{
		constexpr auto kFile = "Data/SKSE/Plugins/HoneyedSkin/Who.ini";

		std::mutex                      g_lock;
		std::vector<Entry>              g_all;
		std::filesystem::file_time_type g_read{};
		std::atomic<int>                g_want{ 0 };
		std::atomic<bool>               g_creatures{ false };
		std::string                     g_lookedName;
		RE::ActorHandle                 g_looked;

		Entry* Find(const std::string& a_key)
		{
			for (auto& e : g_all) {
				if (e.key == a_key) {
					return &e;
				}
			}
			return nullptr;
		}

		// Everyone else first, then single people, then the races by name.
		int Rank(const Entry& a_e) { return a_e.key.rfind("else:", 0) == 0 ? 0 : a_e.key.rfind("person:", 0) == 0 ? 1 : 2; }
		void Sort()
		{
			std::stable_sort(g_all.begin(), g_all.end(), [](const Entry& a_a, const Entry& a_b) {
				return Rank(a_a) != Rank(a_b) ? Rank(a_a) < Rank(a_b) : Rank(a_a) == 0 ? a_a.key > a_b.key : a_a.name < a_b.name;
			});
		}

		// As Nick set them by eye: on a man 1.8 cm out and 5.8 cm down from where his breast bones lie, on a
		// woman level and 1.0 cm in (3BA), on a woman of the COR races 0.2 cm in and 2.2 cm down.
		void Usual(Entry& a_e, bool a_woman, bool a_cor)
		{
			a_e.nippleSide = a_woman ? (a_cor ? -0.2f : -1.0f) : 1.8f;
			a_e.nippleUp = a_woman ? (a_cor ? -2.2f : 0.0f) : -5.8f;
		}

		void WriteLocked()
		{
			std::error_code failed;
			std::filesystem::create_directories(std::filesystem::path(kFile).parent_path(), failed);
			std::ofstream out(kFile, std::ios::trunc);
			out << "; Honeyed Skin: which liquid for whom. One block for each race and sex that has been met, one each\n"
				   "; for everyone else, and one for any single person given her or his own.\n"
				   "; Liquid: the name of a file in Liquids, without .ini (nothing: the one chosen on the Liquids page).\n"
				   "; Amount: times as much as the liquid itself says. Nipple...: cm outward, upward and forward.\n";
			for (const auto& e : g_all) {
				out << "\n[" << e.key << "]\nName = " << e.name << "\nLiquid = " << e.liquid << "\nAmount = " << e.amount << "\nNippleSide = " << e.nippleSide
					<< "\nNippleUp = " << e.nippleUp << "\nNippleForward = " << e.nippleForward << "\n";
			}
			out.close();
			g_read = std::filesystem::last_write_time(kFile, failed);
		}

		void Needed()
		{
			for (const bool woman : { false, true }) {
				const std::string key = woman ? "else:F" : "else:M";
				if (!Find(key)) {
					Entry e;
					e.key = key;
					e.name = woman ? "Everyone else - women" : "Everyone else - men";
					Usual(e, woman, false);
					g_all.push_back(e);
				}
			}
			Sort();
		}

		std::string Place(const RE::TESForm* a_form)
		{
			const auto* file = a_form ? a_form->GetFile(0) : nullptr;
			char        id[16];
			std::snprintf(id, sizeof(id), "%X", a_form ? a_form->GetLocalFormID() : 0u);
			return std::string(file ? file->GetFilename() : std::string_view("?")) + "|" + id;
		}

		bool Woman(RE::Actor* a_actor)
		{
			const auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
			return base && base->IsFemale();
		}

		std::string RaceKey(RE::Actor* a_actor)
		{
			const auto* race = a_actor ? a_actor->GetRace() : nullptr;
			return race ? "race:" + Place(race) + (Woman(a_actor) ? ":F" : ":M") : std::string();
		}

		std::string PersonKey(RE::Actor* a_actor)
		{
			const auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
			return base ? "person:" + Place(base) : std::string();
		}

		// True: it is new.
		bool Meet(RE::Actor* a_actor)
		{
			const auto key = RaceKey(a_actor);
			const bool creature = !a_actor->HasKeywordString("ActorTypeNPC");
			if (key.empty() || Find(key) || (creature && !g_creatures)) {
				return false;
			}
			const auto* race = a_actor->GetRace();
			Entry       e;
			e.key = key;
			const char* full = race->GetFullName();
			e.name = (full && *full ? std::string(full) : std::string(race->formEditorID.c_str())) + (creature ? (Woman(a_actor) ? " - female" : " - male") : Woman(a_actor) ? " - women" : " - men");
			const auto* file = race->GetFile(0);
			Usual(e, Woman(a_actor), file && file->GetFilename() == "COR_AllRace.esp");
			g_all.push_back(e);
			SKSE::log::info("who: met a new race, {} ({})", e.name, e.key);
			return true;
		}
	}

	void Read()
	{
		const std::scoped_lock lock(g_lock);
		g_all.clear();
		std::ifstream in(kFile);
		std::string   line;
		const auto    trim = [](std::string t) {
			const auto a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
			return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
		};
		while (std::getline(in, line)) {
			line = trim(line);
			if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
				g_all.emplace_back();
				g_all.back().key = line.substr(1, line.size() - 2);
				g_all.back().name = g_all.back().key;
				continue;
			}
			const auto eq = line.find('=');
			if (g_all.empty() || line.empty() || line[0] == ';' || eq == std::string::npos) {
				continue;
			}
			const auto  key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
			auto&       e = g_all.back();
			const float number = std::strtof(value.c_str(), nullptr);
			if (key == "Name") {
				e.name = value;
			} else if (key == "Liquid") {
				e.liquid = value;
			} else if (key == "Amount") {
				e.amount = std::clamp(number, 0.05f, 20.0f);
			} else if (key == "NippleSide") {
				e.nippleSide = std::clamp(number, -10.0f, 10.0f);
			} else if (key == "NippleUp") {
				e.nippleUp = std::clamp(number, -10.0f, 10.0f);
			} else if (key == "NippleForward") {
				e.nippleForward = std::clamp(number, -10.0f, 15.0f);
			}
		}
		std::error_code failed;
		g_read = std::filesystem::last_write_time(kFile, failed);
		Needed();
		SKSE::log::info("who: {} entries read", g_all.size());
	}

	std::vector<Entry> All()
	{
		const std::scoped_lock lock(g_lock);
		return g_all;
	}

	void Set(const Entry& a_entry)
	{
		const std::scoped_lock lock(g_lock);
		if (auto* e = Find(a_entry.key)) {
			*e = a_entry;
			WriteLocked();
		}
	}

	void Remove(const std::string& a_key)
	{
		const std::scoped_lock lock(g_lock);
		if (a_key.rfind("person:", 0) == 0) {
			std::erase_if(g_all, [&](const Entry& a_e) { return a_e.key == a_key; });
			WriteLocked();
		}
	}

	Entry For(RE::Actor* a_actor)
	{
		const std::scoped_lock lock(g_lock);
		if (const auto* e = Find(PersonKey(a_actor))) {
			return *e;
		}
		if (const auto* e = Find(RaceKey(a_actor))) {
			return *e;
		}
		if (const auto* e = Find(Woman(a_actor) ? "else:F" : "else:M")) {
			return *e;
		}
		Entry e;
		Usual(e, Woman(a_actor), false);
		return e;
	}

	void AddPerson(RE::Actor* a_actor)
	{
		std::string why;
		if (!a_actor || ChildCheck::IsChild(a_actor, why)) {
			return;
		}
		Entry                  e = For(a_actor);  // starts as what applied to her or him until now
		const std::scoped_lock lock(g_lock);
		const auto             key = PersonKey(a_actor);
		if (key.empty() || Find(key)) {
			return;
		}
		e.key = key;
		const char* name = a_actor->GetDisplayFullName();
		e.name = std::string(name && *name ? name : "Someone") + (a_actor->IsPlayerRef() ? " (the player)" : "");
		g_all.push_back(e);
		Sort();
		WriteLocked();
		SKSE::log::info("who: {} has an entry of her or his own now ({})", e.name, e.key);
	}

	void Creatures(bool a_too) { g_creatures = a_too; }

	void WantPerson(int a_which) { g_want = a_which; }

	std::string LastLookedAt()
	{
		const std::scoped_lock lock(g_lock);
		return g_lookedName;
	}

	void Look(RE::Actor* a_player)
	{
		if (!a_player) {
			return;
		}
		// Whoever is under the crosshair is remembered, for the button that gives that person an entry.
		if (auto* pick = RE::CrosshairPickData::GetSingleton()) {
			if (const auto target = pick->GetActiveTarget().get()) {
				if (auto* actor = target->As<RE::Actor>(); actor && actor != a_player) {
					std::string why;
					if (!ChildCheck::IsChild(actor, why)) {
						const char*            name = actor->GetDisplayFullName();
						const std::scoped_lock lock(g_lock);
						g_looked = actor->GetHandle();
						g_lookedName = name && *name ? name : "someone";
					}
				}
			}
		}
		if (const int want = g_want.exchange(0)) {
			AddPerson(want == 1 ? a_player : g_looked.get().get());
		}
		using Clock = std::chrono::steady_clock;
		static Clock::time_point looked{};
		if (Clock::now() - looked < std::chrono::seconds(2)) {
			return;
		}
		looked = Clock::now();
		std::error_code failed;
		if (const auto when = std::filesystem::last_write_time(kFile, failed); !failed && when != g_read) {
			Read();  // changed by hand while playing
		}
		const std::scoped_lock lock(g_lock);
		bool                   fresh = Meet(a_player);
		if (auto* lists = RE::ProcessLists::GetSingleton()) {
			for (const auto& handle : lists->highActorHandles) {
				const auto  actor = handle.get();
				std::string why;
				if (actor && actor->Is3DLoaded() && !ChildCheck::IsChild(actor.get(), why)) {
					fresh = Meet(actor.get()) || fresh;
				}
			}
		}
		if (fresh) {
			Sort();
			WriteLocked();
		}
	}
}
