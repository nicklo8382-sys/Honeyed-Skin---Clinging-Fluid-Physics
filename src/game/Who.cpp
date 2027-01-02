#include "pch.h"

#include "game/Who.h"

#include "game/ChildCheck.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace hs::Who
{
	namespace
	{
		constexpr auto kFile = "Data/SKSE/Plugins/HoneyedSkin/Who.ini";
		constexpr auto kChart = "Data/SKSE/Plugins/HoneyedSkin/Chart.ini";
		std::vector<Rule> g_rules;
		void              ReadRulesLocked();
		int               RuleFor(const float a_skin[3], const std::string& a_race, std::vector<int>* a_fits);
		Seen              g_seen;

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
		int Rank(const Entry& a_e) { return a_e.key.rfind("else:", 0) == 0 ? 0 : a_e.key.rfind("followers:", 0) == 0 ? 1 : a_e.key.rfind("person:", 0) == 0 ? 2 : 3; }
		void Sort()
		{
			std::stable_sort(g_all.begin(), g_all.end(), [](const Entry& a_a, const Entry& a_b) {
				return Rank(a_a) != Rank(a_b) ? Rank(a_a) < Rank(a_b) : Rank(a_a) <= 1 ? a_a.key > a_b.key : a_a.name < a_b.name;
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
				   "; Amount: times as much as the liquid itself says. Nipple...: cm outward, upward and forward.\n"
				   "; ColourOwn = 1: its own colour (ColourR/G/B, 0 to 255). Force: times as hard as the liquid's shots. Lumpy: 0 to 1, below 0 = as the liquid says.\n"
				   "; The order: someone's own entry, then \"Followers\" (if On = 1 and she or he follows the player), then the race's, then everyone else's.\n";
			for (const auto& e : g_all) {
				out << "\n[" << e.key << "]\nName = " << e.name << "\nLiquid = " << e.liquid << "\nAmount = " << e.amount << "\nNippleSide = " << e.nippleSide
					<< "\nNippleUp = " << e.nippleUp << "\nNippleForward = " << e.nippleForward << "\nColourOwn = " << e.colourOwn << "\nColourR = " << e.colour[0]
					<< "\nColourG = " << e.colour[1] << "\nColourB = " << e.colour[2] << "\nForce = " << e.force << "\nLumpy = " << e.lumpy << "\n";
				if (e.key.rfind("followers:", 0) == 0) {
					out << "On = " << e.on << "\n";
				}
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
				const std::string follow = woman ? "followers:F" : "followers:M";
				if (!Find(follow)) {
					Entry e;
					e.key = follow;
					e.name = woman ? "Followers - women" : "Followers - men";
					e.on = false;  // until it is asked for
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
			} else if (key == "ColourOwn") {
				e.colourOwn = number != 0;
			} else if (key == "ColourR" || key == "ColourG" || key == "ColourB") {
				e.colour[key == "ColourR" ? 0 : key == "ColourG" ? 1 : 2] = std::clamp(number, 0.0f, 255.0f);
			} else if (key == "Force") {
				e.force = std::clamp(number, 0.1f, 5.0f);
			} else if (key == "Lumpy") {
				e.lumpy = std::clamp(number, -1.0f, 1.0f);
			} else if (key == "On") {
				e.on = number != 0;
			}
		}
		std::error_code failed;
		g_read = std::filesystem::last_write_time(kFile, failed);
		Needed();
		ReadRulesLocked();
		SKSE::log::info("who: {} entries read, {} rules in the skin colour chart", g_all.size(), g_rules.size());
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
		if (a_actor && a_actor->IsPlayerTeammate() && !a_actor->IsPlayerRef()) {
			if (const auto* e = Find(Woman(a_actor) ? "followers:F" : "followers:M"); e && e->on) {
				return *e;
			}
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

	RE::ActorHandle LookedAt()
	{
		const std::scoped_lock lock(g_lock);
		return g_looked;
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
		// Whoever is selected in the console, else the player, as the skin colour chart sees her or him.
		{
			RE::Actor* who = a_player;
			if (const auto picked = RE::Console::GetSelectedRef()) {
				std::string why;
				if (auto* actor = picked->As<RE::Actor>(); actor && !ChildCheck::IsChild(actor, why)) {
					who = actor;
				}
			}
			Seen        seen;
			const char* name = who->GetDisplayFullName();
			seen.name = name && *name ? name : "someone";
			seen.has = SkinOf(who, seen.skin, seen.race, seen.raceName);
			const std::scoped_lock lock(g_lock);
			if (seen.has) {
				seen.rule = RuleFor(seen.skin, seen.race, &seen.fits);
			}
			g_seen = seen;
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

	namespace
	{
		void Hsv(const float a_rgb[3], float& a_h, float& a_s, float& a_v)
		{
			const float hi = (std::max)({ a_rgb[0], a_rgb[1], a_rgb[2] }), lo = (std::min)({ a_rgb[0], a_rgb[1], a_rgb[2] }), d = hi - lo;
			a_v = hi;
			a_s = hi > 1e-5f ? d / hi : 0.0f;
			a_h = 0;
			if (d > 1e-5f) {
				a_h = hi == a_rgb[0] ? 60 * std::fmod((a_rgb[1] - a_rgb[2]) / d + 6.0f, 6.0f) : hi == a_rgb[1] ? 60 * ((a_rgb[2] - a_rgb[0]) / d + 2) : 60 * ((a_rgb[0] - a_rgb[1]) / d + 4);
			}
		}

		void WriteRulesLocked()
		{
			std::error_code failed;
			std::filesystem::create_directories(std::filesystem::path(kChart).parent_path(), failed);
			std::ofstream out(kChart, std::ios::trunc);
			out << "; Honeyed Skin: the skin colour chart. Someone whose skin colour lies within so many degrees (round the\n"
				   "; colour wheel) of a rule's gives liquid of that rule's colour. Colours are 0 to 1.\n"
				   "; A rule: on; race (<plugin>|<id in it, hex>, or nothing for every race); its name; skin r,g,b; degrees; liquid r,g,b\n[Chart]\n";
			for (std::size_t i = 0; i < g_rules.size(); ++i) {
				const auto& r = g_rules[i];
				out << "Rule" << i << " = " << r.on << ";" << r.race << ";" << r.raceName << ";" << r.skin[0] << "," << r.skin[1] << "," << r.skin[2] << ";" << r.within << ";" << r.liquid[0] << ","
					<< r.liquid[1] << "," << r.liquid[2] << "\n";
			}
		}

		// The standard set: the colours Nick chose for argonian scales in Anatomica's own chart, so that both
		// mods go together (the numbers only: nothing else of that mod is here).
		std::vector<Rule> Standard()
		{
			static const float kSet[9][6] = {
				{ 0.62f, 0.24f, 0.18f, 0.25f, 0.32f, 0.62f }, { 0.66f, 0.42f, 0.20f, 0.30f, 0.40f, 0.62f }, { 0.62f, 0.58f, 0.25f, 0.45f, 0.25f, 0.55f },
				{ 0.33f, 0.50f, 0.25f, 0.72f, 0.35f, 0.48f }, { 0.22f, 0.48f, 0.45f, 0.70f, 0.28f, 0.30f }, { 0.25f, 0.38f, 0.58f, 0.62f, 0.20f, 0.22f },
				{ 0.45f, 0.28f, 0.52f, 0.70f, 0.60f, 0.25f }, { 0.46f, 0.34f, 0.22f, 0.22f, 0.45f, 0.48f }, { 0.45f, 0.45f, 0.45f, 0.72f, 0.40f, 0.48f }
			};
			std::vector<Rule> all;
			for (const auto& [race, name] : { std::pair{ "Skyrim.esm|13740", "Argonian" }, std::pair{ "Skyrim.esm|8883A", "Argonian vampire" } }) {
				for (const auto& c : kSet) {
					Rule r;
					r.race = race;
					r.raceName = name;
					for (int k = 0; k < 3; ++k) {
						r.skin[k] = c[k];
						r.liquid[k] = c[3 + k];
					}
					all.push_back(r);
				}
			}
			return all;
		}

		void ReadRulesLocked()
		{
			g_rules.clear();
			std::ifstream in(kChart);
			if (!in) {
				g_rules = Standard();
				WriteRulesLocked();
				return;
			}
			std::string line;
			while (std::getline(in, line)) {
				const auto eq = line.find('=');
				if (line.rfind("Rule", 0) != 0 || eq == std::string::npos) {
					continue;
				}
				std::vector<std::string> parts;
				std::stringstream        rest(line.substr(eq + 1));
				for (std::string part; std::getline(rest, part, ';');) {
					const auto a = part.find_first_not_of(" \t\r"), b = part.find_last_not_of(" \t\r");
					parts.push_back(a == std::string::npos ? std::string() : part.substr(a, b - a + 1));
				}
				if (parts.size() < 6 || g_rules.size() >= 64) {
					continue;
				}
				Rule r;
				r.on = std::strtof(parts[0].c_str(), nullptr) != 0;
				r.race = parts[1];
				r.raceName = parts[2];
				r.within = std::clamp(std::strtof(parts[4].c_str(), nullptr), 1.0f, 180.0f);
				std::sscanf(parts[3].c_str(), "%f,%f,%f", &r.skin[0], &r.skin[1], &r.skin[2]);
				std::sscanf(parts[5].c_str(), "%f,%f,%f", &r.liquid[0], &r.liquid[1], &r.liquid[2]);
				for (int k = 0; k < 3; ++k) {
					r.skin[k] = std::clamp(r.skin[k], 0.0f, 1.0f);
					r.liquid[k] = std::clamp(r.liquid[k], 0.0f, 1.0f);
				}
				g_rules.push_back(r);
			}
		}
	}

	std::vector<Rule> Rules()
	{
		const std::scoped_lock lock(g_lock);
		return g_rules;
	}

	void SetRules(const std::vector<Rule>& a_rules)
	{
		const std::scoped_lock lock(g_lock);
		g_rules = a_rules;
		if (g_rules.size() > 64) {
			g_rules.resize(64);
		}
		WriteRulesLocked();
	}

	void UsualRules()
	{
		const std::scoped_lock lock(g_lock);
		g_rules = Standard();
		WriteRulesLocked();
	}

	bool SkinOf(RE::Actor* a_actor, float a_skin[3], std::string& a_race, std::string& a_raceName)
	{
		const auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
		const auto* race = a_actor ? a_actor->GetRace() : nullptr;
		if (!base || !race) {
			return false;
		}
		a_race = Place(race);
		const char* full = race->GetFullName();
		a_raceName = full && *full ? std::string(full) : std::string(race->formEditorID.c_str());
		const auto& c = base->bodyTintColor;
		if (c.red == 0 && c.green == 0 && c.blue == 0) {
			return false;  // none set
		}
		a_skin[0] = c.red / 255.0f;
		a_skin[1] = c.green / 255.0f;
		a_skin[2] = c.blue / 255.0f;
		return true;
	}

	namespace
	{
		// The rule for skin of this colour on someone of this race (g_lock held). -1: none fits.
		int RuleFor(const float a_skin[3], const std::string& a_race, std::vector<int>* a_fits)
		{
			float h, s, v;
			Hsv(a_skin, h, s, v);
			int   best = -1;
			float bestOff = 1e9f;
			for (std::size_t i = 0; i < g_rules.size(); ++i) {
				const auto& r = g_rules[i];
				if (!r.on || (!r.race.empty() && r.race != a_race)) {
					continue;
				}
				float rh, rs, rv;
				Hsv(r.skin, rh, rs, rv);
				float round = std::abs(h - rh);
				round = round > 180 ? 360 - round : round;
				// A grey rule is for skin with next to no colour of about that brightness; any other goes by the colour wheel.
				const bool  grey = rs < 0.12f;
				const bool  fits = grey ? (s < 0.18f && std::abs(v - rv) < 0.3f) : (s >= 0.08f && round <= r.within);
				const float off = (grey ? 0.0f : round / 60.0f) + std::abs(s - rs) + 0.5f * std::abs(v - rv) + (r.race.empty() ? 0.25f : 0.0f);  // (a rule for her or his own race before one for all)
				if (fits && a_fits) {
					a_fits->push_back(static_cast<int>(i));
				}
				if (fits && off < bestOff) {
					bestOff = off;
					best = static_cast<int>(i);
				}
			}
			return best;
		}
	}

	bool ChartColour(RE::Actor* a_actor, float a_colour[3])
	{
		float       skin[3];
		std::string race, name;
		if (!SkinOf(a_actor, skin, race, name)) {
			return false;
		}
		const std::scoped_lock lock(g_lock);
		const int              rule = RuleFor(skin, race, nullptr);
		if (rule < 0) {
			return false;
		}
		for (int k = 0; k < 3; ++k) {
			a_colour[k] = 255.0f * g_rules[static_cast<std::size_t>(rule)].liquid[k];
		}
		return true;
	}

	Seen ChartSeen()
	{
		const std::scoped_lock lock(g_lock);
		return g_seen;
	}
}
