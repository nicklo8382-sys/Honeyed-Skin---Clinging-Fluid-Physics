#include "pch.h"

#include "game/ChildCheck.h"

namespace hs::ChildCheck
{
	namespace
	{
		std::string Lower(const char* a_text)
		{
			std::string s = a_text ? a_text : "";
			for (char& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		// Some mods for grown characters have the word in their own name. Those names are taken out
		// before a path is looked at.
		bool SaysChild(std::string a_text)
		{
			for (const char* name : { "children of the hist", "children of the ash", "children of the first", "children of the dawn", "children of dawn", "children of the sky", "children of the night", "childrenofthe" }) {
				for (auto at = a_text.find(name); at != std::string::npos; at = a_text.find(name)) {
					a_text.erase(at, std::strlen(name));
				}
			}
			return a_text.find("child") != std::string::npos;
		}

		bool ChildRace(RE::TESRace* a_race, const char* a_whose, std::string& a_why)
		{
			if (!a_race) {
				return false;
			}
			if (a_race->IsChildRace()) {
				a_why = std::format("{} race is marked as a child race", a_whose);
				return true;
			}
			const auto id = Lower(a_race->GetFormEditorID());
			if (id.find("child") != std::string::npos) {
				a_why = std::format("{} race is called {}", a_whose, id);
				return true;
			}
			return false;
		}
	}

	bool IsChild(RE::Actor* a_actor, std::string& a_why)
	{
		a_why.clear();
		if (!a_actor) {
			return false;
		}
		if (a_actor->IsChild()) {
			a_why = "the game says so";
			return true;
		}
		if (ChildRace(a_actor->GetRace(), "the", a_why)) {
			return true;
		}
		auto* base = a_actor->GetActorBase();
		if (!base) {
			return false;
		}
		if (ChildRace(base->GetRace(), "the base", a_why)) {
			return true;
		}
		// A face borrowed from another character counts as that character's.
		if (auto* root = base->GetRootFaceNPC(); root && root != base && ChildRace(root->GetRace(), "the face's", a_why)) {
			return true;
		}
		if (auto* face = base->GetCurrentHeadPartByType(RE::BGSHeadPart::HeadPartType::kFace)) {
			const auto path = Lower(face->GetModel());
			if (SaysChild(path)) {
				a_why = std::format("the head mesh is {}", path);
				return true;
			}
		}
		return false;
	}
}
