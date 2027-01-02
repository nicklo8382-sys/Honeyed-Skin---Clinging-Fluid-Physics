// Part of DrawTest.cpp (inside its unnamed namespace): what comes of a climax in a scene, what is
// carried inside someone and runs out again, dribbling before the climax, and drool.
// All of it on the game's drawing thread, as the rest of Simulate.

// Someone else's bone. (Bone() keeps the player's by name alone: asked for someone else's it gave back
// his. Until 0.9.51 every shot in a scene therefore left from the same shaft.)
std::vector<std::tuple<RE::NiAVObject*, const char*, RE::NiPointer<RE::NiAVObject>>> g_otherBones;
Clock::time_point                                                                   g_otherBonesAt{};
RE::NiAVObject* Other(RE::NiAVObject* a_root, const char* a_name)
{
	if (Clock::now() - g_otherBonesAt > std::chrono::seconds(2) || g_otherBones.size() > 600) {
		g_otherBones.clear();  // (bodies are loaded anew now and then)
		g_otherBonesAt = Clock::now();
	}
	for (const auto& [root, name, node] : g_otherBones) {
		if (root == a_root && name == a_name) {
			return node.get();
		}
	}
	g_otherBones.emplace_back(a_root, a_name, RE::NiPointer<RE::NiAVObject>(a_root->GetObjectByName(a_name)));
	return std::get<2>(g_otherBones.back()).get();
}

// A bone whose name ends with this: other mods rename the bones of a face ("hdtSSEPhysics_AutoRename_Head_00000002
// Corner Lip Left"), and they hang under the head's own node, not in the skeleton by their plain name.
RE::NiAVObject* EndsWith(RE::NiAVObject* a_at, std::string_view a_end, int a_deep = 0)
{
	if (!a_at || a_deep > 40) {
		return nullptr;
	}
	const std::string_view name = a_at->name.c_str() ? a_at->name.c_str() : "";
	if (name.size() >= a_end.size() && name.substr(name.size() - a_end.size()) == a_end && (name.size() == a_end.size() || name[name.size() - a_end.size() - 1] == ' ')) {
		return a_at;
	}
	if (auto* node = a_at->AsNode()) {
		for (auto& child : node->GetChildren()) {
			if (auto* found = EndsWith(child.get(), a_end, a_deep + 1)) {
				return found;
			}
		}
	}
	return nullptr;
}
void EndsWithAll(RE::NiAVObject* a_at, std::string_view a_end, std::vector<RE::NiAVObject*>& a_found, int a_deep = 0)
{
	if (!a_at || a_deep > 40 || a_found.size() >= 12) {
		return;
	}
	const std::string_view name = a_at->name.c_str() ? a_at->name.c_str() : "";
	if (name.size() >= a_end.size() && name.substr(name.size() - a_end.size()) == a_end && (name.size() == a_end.size() || name[name.size() - a_end.size() - 1] == ' ')) {
		a_found.push_back(a_at);
	}
	if (auto* node = a_at->AsNode()) {
		for (auto& child : node->GetChildren()) {
			EndsWithAll(child.get(), a_end, a_found, a_deep + 1);
		}
	}
}
// Several pieces of a head can each have a bone of that name (the face, a beard), and not all of them
// move with the face: of those found, the one that lies furthest that way (a lower lip's: downward).
RE::NiAVObject* OtherEnding(RE::NiAVObject* a_root, const char* a_end, const RE::NiPoint3* a_way = nullptr)
{
	for (const auto& [root, name, node] : g_otherBones) {
		if (root == a_root && name == a_end) {
			return node.get();
		}
	}
	std::vector<RE::NiAVObject*> found;
	EndsWithAll(a_root, a_end, found);
	RE::NiAVObject* best = found.empty() ? nullptr : found.front();
	if (a_way) {
		for (auto* one : found) {
			if (one->world.translate.Dot(*a_way) > best->world.translate.Dot(*a_way)) {
				best = one;
			}
		}
	}
	g_otherBones.emplace_back(a_root, a_end, RE::NiPointer<RE::NiAVObject>(best));
	return best;
}

// What OStim says someone is doing in a scene right now: it puts everyone into a faction of its own for
// each thing they do (the numbers are the ones in its own list of actions). Looked up once.
struct Doing
{
	RE::TESFaction* analGives = nullptr;   // the one with the shaft
	RE::TESFaction* analTakes = nullptr;
	RE::TESFaction* mouthGives = nullptr;  // the one with the mouth
	RE::TESFaction* mouthTakes = nullptr;  // the one with the shaft
	bool            looked = false;
};
const Doing& Factions()
{
	static Doing d;
	if (!std::exchange(d.looked, true)) {
		if (auto* data = RE::TESDataHandler::GetSingleton()) {
			d.analGives = data->LookupForm<RE::TESFaction>(0xE4F, "OStim.esp");
			d.analTakes = data->LookupForm<RE::TESFaction>(0xE50, "OStim.esp");
			d.mouthGives = data->LookupForm<RE::TESFaction>(0xE52, "OStim.esp");
			d.mouthTakes = data->LookupForm<RE::TESFaction>(0xE53, "OStim.esp");
		}
		SKSE::log::info("scenes: OStim's own marks for who does what: {} of 4 found", (d.analGives != nullptr) + (d.analTakes != nullptr) + (d.mouthGives != nullptr) + (d.mouthTakes != nullptr));
	}
	return d;
}

// What of someone in a scene matters here, in the game's own units.
struct InScene
{
	RE::Actor*      actor = nullptr;
	RE::ActorHandle handle;
	bool            shaft = false, mouth = false, bottom = false;
	RE::NiPoint3    tip, base, way;            // of the shaft
	RE::NiPoint3    chain[8];                  // along it, from its base to its tip: it may be bent (a long one, guided into a mouth)
	int             links = 0;
	RE::NiPoint3    lips, looks, corner[2];    // between the lips, the way the face looks, the corners of the mouth
	RE::NiPoint3    upper;                     // the middle of the upper lip
	RE::NiPoint3    within;                    // a place inside the mouth, behind the lips
	RE::NiPoint3    up;                        // the way the top of the head points
	bool            lipBones = false;          // the lips' own bones were found: those places lie on the skin as they are
	RE::NiPoint3    hole, out;                 // about where the skin of the bottom's opening is, and the way out of it
	RE::NiPoint3    ring;                      // a place inside the bottom: the middle of the bones round the opening (under the skin)
	bool            ringFound = false;
	bool            analGives = false, analTakes = false, mouthGives = false, mouthTakes = false;  // as OStim says
	std::string     says;                      // that, in words, for the log and the Testing page
};

InScene ShapeOf(RE::Actor* a_actor)
{
	InScene s;
	s.actor = a_actor;
	s.handle = a_actor->GetHandle();
	auto* root = a_actor->Get3D(false);
	if (!root) {
		return s;
	}
	const auto& doing = Factions();
	s.analGives = doing.analGives && a_actor->IsInFaction(doing.analGives);
	s.analTakes = doing.analTakes && a_actor->IsInFaction(doing.analTakes);
	s.mouthGives = doing.mouthGives && a_actor->IsInFaction(doing.mouthGives);
	s.mouthTakes = doing.mouthTakes && a_actor->IsInFaction(doing.mouthTakes);
	const bool marks = s.analGives || s.analTakes || s.mouthGives || s.mouthTakes;
	// And what its list of the step's actions says (its marks were not there when they should have been, 0.9.56).
	// A step that is "vaginal" with a man in that place is his bottom.
	const auto role = Scenes::RoleOf(a_actor->GetFormID());
	const auto* base = a_actor->GetActorBase();
	const bool  woman = base && base->IsFemale();
	s.analGives = s.analGives || role.gives;
	s.analTakes = s.analTakes || role.takesAnal || (role.takesFront && !woman);
	s.mouthGives = s.mouthGives || role.mouth;
	s.mouthTakes = s.mouthTakes || role.sucked;
	s.says = std::format("{}{}{}{}{}{}", s.analGives ? "his shaft is in someone, " : "", s.analTakes ? "takes it in the bottom, " : "", s.mouthGives ? "mouth on a shaft, " : "", s.mouthTakes ? "shaft in a mouth, " : "",
		marks ? "(marks) " : "", role.found ? "step " + role.step : std::string("in no scene"));
	for (std::size_t i = 0; i + 1 < std::size(kTips); ++i) {
		auto* tip = Other(root, kTips[i]);
		auto* before = Other(root, kTips[i + 1]);
		if (!tip || !before) {
			continue;
		}
		const auto  d = tip->world.translate - before->world.translate;
		const float l = d.Length();
		if (l > 0.05f) {
			s.way = d / l;
			s.tip = tip->world.translate + s.way * 3.0f;
			auto* base = Other(root, kTips[std::size(kTips) - 1]);
			s.base = base ? base->world.translate : s.tip - s.way * 12.0f;
			s.shaft = true;
			// Every bone of it that is there, from the base outward, and the tip last.
			for (std::size_t k = std::size(kTips); k-- > i;) {
				if (auto* bone = Other(root, kTips[k]); bone && s.links < 7) {
					s.chain[s.links++] = bone->world.translate;
				}
			}
			s.chain[s.links++] = s.tip;
			break;
		}
	}
	const float size = root->world.scale;
	if (auto* head = Other(root, "NPC Head [Head]")) {
		const auto& r = head->world.rotate.entry;
		const RE::NiPoint3 looks{ r[0][1], r[1][1], r[2][1] }, up{ r[0][2], r[1][2], r[2][2] }, side{ r[0][0], r[1][0], r[2][0] };
		const float        big = head->world.scale;
		const RE::NiPoint3 downward = up * -1.0f;
		auto*              middle = OtherEnding(root, "Bottom Lip Center", &downward);
		auto*              top = OtherEnding(root, "Upper Lip Center", &up);
		auto*              left = OtherEnding(root, "Corner Lip Left");
		auto*              right = OtherEnding(root, "Corner Lip Right");
		// Without bones for the lips: where they are on a human head, measured from the bone of the head.
		const auto corner = head->world.translate + (looks * 8.65f - up * 1.34f) * big;
		s.lips = middle ? middle->world.translate : head->world.translate + (looks * 9.9f - up * 1.5f) * big;
		s.corner[0] = left ? left->world.translate : corner - side * (1.77f * big);
		s.corner[1] = right ? right->world.translate : corner + side * (1.77f * big);
		s.upper = top ? top->world.translate : s.lips + up * (1.4f * big);
		s.looks = looks;
		s.up = up;
		s.lipBones = middle && left && right;
		s.within = s.lips - looks * (3.0f * big);
		s.mouth = true;
	}
	if (auto* pelvis = Other(root, "NPC Pelvis [Pelv]")) {
		RE::NiPoint3 ring{};
		int          found = 0;
		for (const char* name : { "NPC LB Anus2", "NPC RB Anus2", "NPC LT Anus2", "NPC RT Anus2" }) {
			if (auto* node = Other(root, name)) {
				ring += node->world.translate;
				++found;
			}
		}
		const auto& turn = root->world.rotate.entry;
		const RE::NiPoint3 front{ turn[0][1], turn[1][1], turn[2][1] };
		// Those bones lie under the skin, some 5 cm in from the opening; without them, a guess from the pelvis.
		const auto inner = found ? ring / static_cast<float>(found) : pelvis->world.translate - front * (7.0f * size) - RE::NiPoint3{ 0, 0, 9.0f * size };
		auto       out = inner - pelvis->world.translate;
		s.out = out.Length() > 0.5f ? out / out.Length() : RE::NiPoint3{ 0, 0, -1 };
		s.hole = found ? inner + s.out * (3.8f * size) : inner;
		s.ring = inner;
		s.ringFound = found > 0;
		s.bottom = true;
	}
	return s;
}

// His shaft is in there: it passes close by a place inside (or its tip has come close to that place).
// Which way the opening faces does not come into it: worked out from bones, that was off often enough
// for a shaft that was in to count as out (0.9.52).
bool Passes(const InScene& a_g, const RE::NiPoint3& a_in, float a_beside, float a_tipNear, float* a_off = nullptr)
{
	if (!a_g.shaft || a_g.links < 2) {
		return false;
	}
	// Along the shaft as it is bent, not straight from its base to its tip: a long one guided into a
	// mouth passed 14 cm from it by the straight line (0.9.54).
	float off = 1e9f;
	bool  before = false;  // the nearest place is not its very tip
	for (int k = 0; k + 1 < a_g.links; ++k) {
		const auto  d = a_g.chain[k + 1] - a_g.chain[k];
		const float l2 = d.SqrLength();
		if (l2 < 1e-4f) {
			continue;
		}
		const float t = std::clamp((a_in - a_g.chain[k]).Dot(d) / l2, 0.0f, 1.0f);
		const float here = (a_in - (a_g.chain[k] + d * t)).Length();
		if (here < off) {
			off = here;
			before = k + 2 < a_g.links || t < 0.97f;
		}
	}
	if (a_off) {
		*a_off = off;
	}
	return (off < a_beside && before) || (a_g.tip - a_in).Length() < a_tipNear;
}

// In a mouth or a bottom: OStim says that is what the two are doing, or the bones show it. (By the bones
// alone, a shaft that was in counted as out: it passed 8 cm from where the bones round the opening lie.)
bool InMouth(const InScene& a_g, const InScene& a_r, float* a_off = nullptr)
{
	if (!a_r.mouth || a_g.actor == a_r.actor || !a_g.shaft) {
		return false;
	}
	float      off = 1e9f;
	const bool bones = Passes(a_g, a_r.within, 5.0f, 3.5f, &off);
	if (a_off) {
		*a_off = off;
	}
	// OStim says the two are at it. Some scenes have the two the wrong way round in their list (a horse
	// "with its mouth on" a man's shaft): so either way round, if his shaft is anywhere near that mouth.
	const bool pair = (a_g.mouthTakes && a_r.mouthGives) || (a_g.mouthGives && a_r.mouthTakes);
	return bones || (pair && !a_g.analGives && off < 18.0f);
}
bool InBottom(const InScene& a_g, const InScene& a_r, float* a_off = nullptr)
{
	if (!a_r.bottom || a_g.actor == a_r.actor || !a_g.shaft) {
		return false;
	}
	// (The bones round the opening lie a good way above it: a shaft that is in passes 7 to 9 cm from their middle.)
	const bool bones = Passes(a_g, a_r.ring, 7.5f, 4.0f, a_off);
	return bones || (a_g.analGives && a_r.analTakes);
}

// A number for each place liquid can come from: 0 a shaft's tip, 1 a mouth, 2 a bottom, 3 and 4 the
// corners of a mouth, 5 and 8 what spurts out of the two corners of a mouth, 9 what spurts out over
// the lower lip, 6 what spurts out of a bottom, 7 a shaft's tip for dribbling, 10 and 11 two more
// places along a lower lip, 12 the top of a bottom's opening, 13 what spurts out there.
std::vector<std::pair<RE::ActorHandle, int>> g_parts;
int PartId(const RE::ActorHandle& a_who, int a_kind)
{
	for (std::size_t i = 0; i < g_parts.size(); ++i) {
		if (g_parts[i].first == a_who && g_parts[i].second == a_kind) {
			return static_cast<int>(i) + 1;
		}
	}
	g_parts.emplace_back(a_who, a_kind);
	return static_cast<int>(g_parts.size());
}

struct Comer
{
	RE::ActorHandle   who;
	float             supply = 1.0f;  // 0..1: how much of a full load there is
	Clock::time_point came{}, asked{}, dribbled{}, drooled{};
	float             dribble = 0, drool = 0;  // ml that wait to come
};
std::vector<Comer> g_sceneFolk;
Comer& ComerOf(const RE::ActorHandle& a_who)
{
	for (auto& p : g_sceneFolk) {
		if (p.who == a_who) {
			return p;
		}
	}
	if (g_sceneFolk.size() > 64) {
		g_sceneFolk.erase(g_sceneFolk.begin());
	}
	g_sceneFolk.emplace_back();
	g_sceneFolk.back().who = a_who;
	return g_sceneFolk.back();
}

// Liquid carried inside someone.
struct Inside
{
	RE::ActorHandle   who;
	bool              mouth = false;
	float             ml = 0, carry = 0;  // inside; and on its way out
	Fluid             fluid;
	std::uint32_t     liquid = 0;
	bool              plugged = false;
	RE::ActorHandle   by;                 // whose shaft was last in there
	int               turn = 0;           // how many lots have come out
	float             along[3]{ 0.5f, 0.38f, 0.62f };  // where round the mouth the next three come out: 0 the middle of the upper lip, 0.5 of the lower
	Clock::time_point freed{}, sent{}, filled{};
};
std::vector<Inside> g_insides;

// The liquid someone gives: the one chosen for her or him, in her or his colour.
bool GiverFluid(RE::Actor* a_actor, const Who::Entry& a_entry, const Menu::Settings& a_set, Fluid& a_fluid, std::uint32_t& a_liquid)
{
	const bool has = Menu::LiquidByName(a_entry.liquid, a_fluid, a_liquid);
	a_fluid.jerk = a_set.sceneJerk;  // bodies in a scene move hard and in time: what would shake liquid off a walker must not here
	a_fluid.fling *= a_set.sceneFling;
	float colour[3];
	if (a_entry.colourOwn) {
		std::copy(std::begin(a_entry.colour), std::end(a_entry.colour), std::begin(a_fluid.colour));
	} else if (a_set.chart >= 0.5f && Who::ChartColour(a_actor, colour)) {
		std::copy(std::begin(colour), std::end(colour), std::begin(a_fluid.colour));
	}
	if (a_entry.lumpy >= 0) {
		a_fluid.lumpy = a_entry.lumpy;
		a_liquid = a_liquid * 31u + 7u + static_cast<std::uint32_t>(a_entry.lumpy * 100);  // (behaves as another liquid)
	}
	return has;
}

// ml in one climax, as the settings for shots say.
float LoadOf(const TestSettings& a_t)
{
	const int spurts = (std::max)(1, static_cast<int>(a_t.spurts + 0.5f)), releases = (std::max)(1, static_cast<int>(a_t.releases + 0.5f));
	float     sum = 0;
	for (int r = 0; r < releases; ++r) {
		for (int k = 0; k < spurts; ++k) {
			sum += std::exp(-a_t.fade * static_cast<float>(k)) * std::pow(1 - 0.8f * a_t.tiring, static_cast<float>(r));
		}
	}
	return a_t.jetAmount * sum;
}

Inside& InsideOf(const InScene& a_r, bool a_mouth)
{
	for (auto& h : g_insides) {
		if (h.who == a_r.handle && h.mouth == a_mouth) {
			return h;
		}
	}
	g_insides.emplace_back();
	g_insides.back().who = a_r.handle;
	g_insides.back().mouth = a_mouth;
	g_insides.back().freed = Clock::now();
	return g_insides.back();
}

// So much goes into someone. What is over what fits spurts out at once.
void Fill(const InScene& a_r, bool a_mouth, const InScene& a_from, float a_ml, const Fluid& a_fluid, std::uint32_t a_liquid, const Menu::Settings& a_set, bool a_whole)
{
	const auto& rules = a_mouth ? a_set.mouth : a_set.bottom;
	auto&       h = InsideOf(a_r, a_mouth);
	h.fluid = a_fluid;  // (the last one's liquid: what is in there goes out as that)
	h.liquid = a_liquid;
	h.by = a_from.handle;
	h.filled = Clock::now();
	const float in = a_ml * (a_whole ? 1.0f - std::clamp(rules.swallow, 0.0f, 1.0f) : 1.0f);
	const float gush = a_whole ? in * std::clamp(rules.gush, 0.0f, 1.0f) : 0.0f;  // what spurts out round him at once in any case
	h.ml += in - gush;
	const float over = (std::max)(0.0f, h.ml - rules.holds) + gush;
	if (over > 0.05f && a_whole) {
		h.ml = (std::min)(h.ml, rules.holds);
		// Out of a mouth: past the shaft at both corners. Out of a bottom: round the shaft.
		const float all = over * (1 + rules.extra);
		bool        went = g_test.Leak(PartId(a_r.handle, a_mouth ? 5 : 6), a_fluid, a_liquid, a_mouth ? 0.3f * all : 0.6f * all, rules.spurt, 1.5f);
		if (!a_mouth) {
			went = g_test.Leak(PartId(a_r.handle, 13), a_fluid, a_liquid, 0.4f * all, rules.spurt, 1.5f) || went;  // (above him as well as below)
		}
		if (a_mouth) {
			went = g_test.Leak(PartId(a_r.handle, 8), a_fluid, a_liquid, 0.3f * all, rules.spurt, 1.5f) || went;
			went = g_test.Leak(PartId(a_r.handle, 9), a_fluid, a_liquid, 0.4f * all, 0.6f * rules.spurt, 1.5f) || went;
		}
		SKSE::log::info("scenes: {:.1f} ml spurts out of {}'s {} at once (what is too much for it, and the share that always does){}", over, a_r.actor->GetDisplayFullName(), a_mouth ? "mouth" : "bottom", went ? "" : " (could not be set off)");
	}
}

void SceneFrame(const Menu::Settings& a_set, Now& a_now)
{
	static Clock::time_point before{};
	const auto               t = Clock::now();
	const float              dt = before.time_since_epoch().count() ? std::clamp(std::chrono::duration<float>(t - before).count(), 0.0f, 0.1f) : 0.0f;
	before = t;
	std::erase_if(g_givers, [&](const Giver& a_g) { return t > a_g.until; });
	if (!g_sceneMode) {
		g_insides.clear();
		Menu::SetSceneStatus({});
		return;
	}
	// Everyone who matters now: those in the scenes, those who have just come, those with something inside.
	std::vector<RE::ActorHandle> who = Scenes::Actors();
	for (const auto& g : g_givers) {
		who.push_back(g.who);
	}
	for (const auto& h : g_insides) {
		who.push_back(h.who);
		who.push_back(h.by);
	}
	std::vector<InScene> all;
	for (const auto& handle : who) {
		const auto  actor = handle.get();
		std::string why;
		if (!actor || !actor->Is3DLoaded() || ChildCheck::IsChild(actor.get(), why) || (!actor->HasKeywordString("ActorTypeNPC") && !(g_foundCreatures && a_set.creatures)) ||
			std::any_of(all.begin(), all.end(), [&](const InScene& a_s) { return a_s.actor == actor.get(); })) {
			continue;
		}
		all.push_back(ShapeOf(actor.get()));
	}
	const auto shapeOf = [&](const RE::ActorHandle& a_h) -> const InScene* {
		for (const auto& s : all) {
			if (s.handle == a_h) {
				return &s;
			}
		}
		return nullptr;
	};
	const bool inside = a_set.inside >= 0.5f;
	// Where his shaft is: in whose mouth or bottom, if any.
	const auto into = [&](const InScene& a_g, bool& a_mouth) -> const InScene* {
		for (const auto& r : all) {
			if (InMouth(a_g, r)) {
				a_mouth = true;
				return &r;
			}
			if (InBottom(a_g, r)) {
				a_mouth = false;
				return &r;
			}
		}
		return nullptr;
	};
	const auto place = [&](const RE::ActorHandle& a_h, int a_kind, const RE::NiPoint3& a_at, const RE::NiPoint3& a_way, float a_reach, float a_back, bool a_fixed = false, int a_opening = 0, float a_around = -1.0f, const RE::NiPoint3& a_up = RE::NiPoint3{ 0, 0, 1 }) {
		TestPlace::Giver g;
		g.id = PartId(a_h, a_kind);
		g.tip = FromWorld(a_at);
		g.direction = { a_way.x, a_way.y, a_way.z };
		g.reach = a_reach;
		g.back = a_back;
		g.fixed = a_fixed;
		g.opening = a_opening;
		g.around = a_around;
		g.up = { a_up.x, a_up.y, a_up.z };
		a_now.place.givers.push_back(g);
		return g.id;
	};
	for (const auto& s : all) {
		if (s.shaft) {
			place(s.handle, 0, s.tip, s.way, 0, 0);
			place(s.handle, 7, s.tip, s.way, 0, 0);
		}
	}
	const bool running = Scenes::Running();

	// Those who have come and whose load is not on its way yet.
	for (auto& g : g_givers) {
		if (g.shot) {
			continue;
		}
		const auto* s = shapeOf(g.who);
		if (!s) {
			continue;  // not there (yet): asked again until the 20 s are over
		}
		if (!s->shaft) {
			g.shot = true;
			SKSE::log::info("scenes: {} has no shaft bones, so nothing comes (only shafts give liquid so far)", s->actor->GetDisplayFullName());
			continue;
		}
		bool        mouth = false;
		const auto* r = inside ? into(*s, mouth) : nullptr;
		if (r) {
			const float ml = LoadOf(a_set.test) * g.amount;
			Fill(*r, mouth, *s, ml, g.fluid, g.liquid, a_set, true);
			g.shot = true;
			SKSE::log::info("scenes: {}'s load goes into {}'s {}: {:.1f} ml, {:.1f} ml in there now | {} | {}", s->actor->GetDisplayFullName(), r->actor->GetDisplayFullName(), mouth ? "mouth" : "bottom", ml,
				InsideOf(*r, mouth).ml, s->says, r->says);
		} else if (g_test.Shoot(PartId(g.who, 0), g.fluid, g.liquid, g.amount, g.force)) {
			// (Not yet, in the frames in which the scene has only just begun for the liquid: asked again until it is set off.)
			g.shot = true;
			// How near it was to being in someone, to tell why when that looks wrong.
			std::string near_ = " | " + s->says;
			for (const auto& r : all) {
				if (r.actor != s->actor) {
					near_ += std::format(" | {}: {}", r.actor->GetDisplayFullName(), r.says);
				}
				float off = 0;
				if (r.actor != s->actor && r.mouth) {
					InMouth(*s, r, &off);
					near_ += std::format(" | {}'s mouth: the shaft passes {:.0f} cm from it, the tip is {:.0f} cm from it", r.actor->GetDisplayFullName(), off * 1.43f, (s->tip - r.within).Length() * 1.43f);
				}
				if (r.actor != s->actor && r.bottom) {
					InBottom(*s, r, &off);
					near_ += std::format(", bottom{}: {:.0f} cm and {:.0f} cm", r.ringFound ? "" : " (no bones round it: a guess)", off * 1.43f, (s->tip - r.ring).Length() * 1.43f);
				}
			}
			SKSE::log::info("scenes: {}'s shot is set off from the tip of the shaft (in nobody), {} going at once{}", s->actor->GetDisplayFullName(), g_test.Shooting(), near_);
		}
	}

	// What is inside someone: it waits while he is in, runs out when he is not.
	for (auto& h : g_insides) {
		const auto* r = shapeOf(h.who);
		if (!r || !(h.mouth ? r->mouth : r->bottom)) {
			continue;
		}
		const auto& rules = h.mouth ? a_set.mouth : a_set.bottom;
		const bool  was = h.plugged;
		h.plugged = false;
		for (const auto& g : all) {
			if (h.mouth ? InMouth(g, *r) : InBottom(g, *r)) {
				h.plugged = true;
				h.by = g.handle;
			}
		}
		// Where it comes out, looked for on the skin from just in front of it. (From further out, with him
		// still there, the skin found was his: it came out on his far side, 0.9.52.)
		const auto unit = [](RE::NiPoint3 a_v) {
			const float l = a_v.Length();
			return l > 1e-4f ? a_v / l : RE::NiPoint3{ 0, 0, -1 };
		};
		const RE::NiPoint3 down{ 0, 0, -1 };
		int                id = 0;
		if (h.mouth) {
			// Liquid leaves a mouth over whichever lip is the lower one as the head is held now: the lower lip
			// of someone upright, the upper lip of someone whose head hangs back. The lips are looked for in
			// the skin (its open edge round the mouth); where a head has no such edge, their bones say where
			// they are. What runs out comes from three places at a time, new ones for every lot. What spurts
			// out: from both corners and over that lip.
			const RE::NiPoint3 sky{ 0, 0, 1 };
			auto               rise = sky - r->looks * sky.Dot(r->looks);  // upward, as far as that lies across the face
			rise = rise.Length() > 0.4f ? rise / rise.Length() : r->up;    // (face up or face down: as the head is)
			const bool hangs = r->upper.z < r->lips.z;                     // the upper lip is the lower one now
			const auto over = hangs ? r->upper : r->lips;
			const auto across = unit(r->corner[1] - r->corner[0]);
			const auto skin = r->looks * (0.004f * kMetre);
			const auto lip = [&](int a_kind, float a_round, const RE::NiPoint3& a_else, const RE::NiPoint3& a_way) {
				TestPlace::Giver g;
				g.id = PartId(h.who, a_kind);
				g.tip = FromWorld(a_else + (r->lipBones ? skin : r->looks * (0.02f * kMetre)));
				g.direction = { r->looks.x, r->looks.y, r->looks.z };
				g.reach = 0.05f;
				g.back = 0.02f;
				g.fixed = r->lipBones;
				g.opening = 2;
				g.around = a_round;
				g.up = { rise.x, rise.y, rise.z };
				g.aimed = true;
				g.aim = { a_way.x, a_way.y, a_way.z };
				a_now.place.givers.push_back(g);
				return g.id;
			};
			static const int kLip[3] = { 1, 10, 11 };
			for (int k = 0; k < 3; ++k) {
				const float u = std::clamp(h.along[k], 0.0f, 1.0f);  // (round the mouth: 0.25 and 0.75 its corners, 0.5 the middle of the lower edge)
				const float w = std::abs(u - 0.5f) * 4.0f;           // 0 there .. 1 at a corner
				const auto  other = over + (r->corner[u > 0.5f ? 1 : 0] - over) * (0.9f * (std::min)(1.0f, w));
				const int   got = lip(kLip[k], u, other, unit(r->looks * 0.6f + down * 0.6f));
				if (k == 0) {
					id = got;
				}
			}
			for (int k = 0; k < 2; ++k) {
				// (The same place as drool comes from: just below the corner.)
				lip(k ? 8 : 5, k ? 0.72f : 0.28f, r->corner[k] - r->up * (0.008f * kMetre), unit(across * (k ? 0.6f : -0.6f) + r->looks * 0.3f + down * 0.5f));
			}
			lip(9, 0.5f, over, unit(r->looks * 0.5f + down * 0.7f));
		} else {
			// The opening itself is looked for in the skin near there, as "Runs out of his bottom" finds the
			// player's own. It comes out under him and over him: at the lowest and the highest of its edge.
			const RE::NiPoint3 sky{ 0, 0, 1 };
			auto               rise = sky - r->out * sky.Dot(r->out);
			rise = rise.Length() > 0.3f ? rise / rise.Length() : RE::NiPoint3{ r->looks.x, r->looks.y, r->looks.z };
			const auto rimAt = [&](int a_kind, float a_round) {
				TestPlace::Giver g;
				g.id = PartId(h.who, a_kind);
				g.tip = FromWorld(r->hole + r->out * (0.01f * kMetre));
				const auto way = unit(r->out + down * 0.6f);
				g.direction = { r->out.x, r->out.y, r->out.z };
				g.reach = 0.04f;
				g.back = 0.01f;
				g.opening = 1;
				g.around = a_round;
				g.up = { rise.x, rise.y, rise.z };
				g.aimed = true;
				g.aim = { way.x, way.y, way.z };
				a_now.place.givers.push_back(g);
				return g.id;
			};
			id = rimAt(2, 0.5f);
			rimAt(12, 0.0f);
			rimAt(6, 0.5f);
			rimAt(13, 0.0f);
		}
		if (was && !h.plugged) {
			h.freed = t;
			// They part: a string from the lips to the tip that has just left them.
			if (h.mouth && a_set.partString >= 0.5f && (h.ml > 0.3f || t - h.filled < std::chrono::seconds(30))) {
				const bool made = g_test.Bridge(PartId(h.by, 0), id, h.fluid, h.liquid, a_set.partStringMl);
				SKSE::log::info("scenes: a string between {}'s lips and the shaft that has left them{}", r->actor->GetDisplayFullName(), made ? "" : " could not be made (too far apart already, or too much going on)");
			}
		}
		const float rate = h.ml / (std::max)(0.5f, rules.time / 3.0f);  // ml a second: most of it is out in "time"
		const float waited = std::chrono::duration<float>(t - h.freed).count();
		const float out = (std::min)(h.ml, dt * (h.plugged ? rate * rules.plug : waited >= rules.delay ? rate : 0.0f));
		h.ml -= out;
		h.carry += out * (1 + rules.extra);
		if (h.carry >= 0.05f && t - h.sent >= std::chrono::milliseconds(1000)) {
			// Pressed out past him, or the more the faster: it does not only bead there.
			const float fast = h.plugged ? 0.35f : std::clamp(0.05f + 0.08f * h.carry, 0.05f, 0.5f);
			bool        went = false;
			if (h.mouth) {
				for (const int kind : { 1, 10, 11 }) {
					went = g_test.Leak(PartId(h.who, kind), h.fluid, h.liquid, h.carry / 3.0f, fast, 0.8f) || went;
				}
			} else {
				went = g_test.Leak(id, h.fluid, h.liquid, 0.65f * h.carry, fast, 0.8f);
				went = g_test.Leak(PartId(h.who, 12), h.fluid, h.liquid, 0.35f * h.carry, fast, 0.8f) || went;
			}
			if (went) {
				h.carry = 0;
				h.sent = t;
				++h.turn;
				// The next lot from three new places: one on each half of the lower lip, one anywhere round the mouth.
				static std::uint32_t seed = 12345u;
				const auto           roll = [&] {
					seed = seed * 1664525u + 1013904223u;
					return static_cast<float>(seed >> 8) / 16777216.0f;
				};
				h.along[0] = 0.28f + 0.22f * roll();
				h.along[1] = 0.50f + 0.22f * roll();
				h.along[2] = roll();
			}
		}
	}
	std::erase_if(g_insides, [&](const Inside& a_h) { return (a_h.ml < 0.02f && a_h.carry < 0.05f) || t - a_h.filled > std::chrono::minutes(20); });

	// Before the climax it dribbles; and drool.
	Fluid         droolFluid;
	std::uint32_t droolLiquid = 0;
	// Drool behaves as the liquid chosen for it, and looks as its own page says.
	const bool    hasDrool = a_set.drool >= 0.5f && Menu::LiquidByName(a_set.droolLiquid, droolFluid, droolLiquid);
	std::copy(std::begin(a_set.droolColour), std::end(a_set.droolColour), std::begin(droolFluid.colour));
	droolFluid.opacity = std::clamp(a_set.droolOpacity, 0.05f, 1.0f);
	droolFluid.strength = 0.05f;  // (it thins another liquid's colour, and gives it next to none of its own)
	droolLiquid = droolLiquid * 31u + 977u;  // (not the same liquid as the one it behaves as)
	for (const auto& s : all) {
		auto& p = ComerOf(s.handle);
		if (running && t - p.asked > std::chrono::milliseconds(1000)) {
			p.asked = t;
			Scenes::AskExcitement(s.actor);
		}
		float excited = running ? Scenes::Excitement(s.actor->GetFormID()) : -1.0f;
		if (running && !s.actor->HasKeywordString("ActorTypeNPC")) {
			// OStim keeps no such number for a creature: it goes by the most excited one there.
			for (const auto& other : all) {
				excited = (std::max)(excited, Scenes::Excitement(other.actor->GetFormID()));
			}
		}
		const bool  coming = std::any_of(g_givers.begin(), g_givers.end(), [&](const Giver& a_g) { return a_g.who == s.handle; });
		if (s.shaft && excited >= 0 && !coming) {
			float most = 0;  // the highest step reached, whatever order they are in
			float from = -1;
			for (int k = 0; k < 3; ++k) {
				if (a_set.dribbleOn[k] >= 0.5f && excited >= a_set.dribbleAt[k] && a_set.dribbleAt[k] > from) {
					from = a_set.dribbleAt[k];
					most = a_set.dribbleMl[k];
				}
			}
			p.dribble = (std::min)(2.0f, p.dribble + most / 60.0f * dt);
			if (p.dribble >= 0.15f && t - p.dribbled > std::chrono::milliseconds(1500)) {
				Fluid         fluid;
				std::uint32_t liquid = 0;
				GiverFluid(s.actor, Who::For(s.actor), a_set, fluid, liquid);
				bool        mouth = false;
				const auto* r = inside ? into(s, mouth) : nullptr;
				if (r) {
					Fill(*r, mouth, s, p.dribble, fluid, liquid, a_set, false);
					p.dribble = 0;
				} else if (g_test.Leak(PartId(s.handle, 7), fluid, liquid, p.dribble, 0.03f, 0.8f)) {
					p.dribble = 0;
				}
				p.dribbled = t;
			}
		}
		if (s.mouth && hasDrool && s.actor->HasKeywordString("ActorTypeNPC")) {
			const bool full = std::any_of(all.begin(), all.end(), [&](const InScene& a_g) { return InMouth(a_g, s); });
			float      rate = full ? a_set.droolMouth : 0.0f;
			if (!full && a_set.droolAll >= 0.5f && excited >= a_set.droolAt) {
				rate = a_set.droolRate * std::clamp((excited - a_set.droolAt) / (std::max)(1.0f, 100.0f - a_set.droolAt), 0.1f, 1.0f);
			}
			p.drool = (std::min)(1.0f, p.drool + rate / 60.0f * dt);
			if (p.drool >= 0.12f && t - p.drooled > std::chrono::milliseconds(1500)) {
				const int   corner = static_cast<int>(s.actor->GetFormID() & 1);  // one corner, always the same one
				const int   id = place(s.handle, 3 + corner, s.corner[corner] - s.up * (0.008f * kMetre) + s.looks * ((s.lipBones ? 0.004f : 0.01f) * kMetre), s.looks, 0.04f, 0.01f, s.lipBones, 2, corner ? 0.72f : 0.28f, s.up);
				Fluid       fluid = droolFluid;
				fluid.jerk = a_set.sceneJerk;
				if (g_test.Leak(id, fluid, droolLiquid, p.drool, 0.02f, 0.8f)) {
					p.drool = 0;
				}
				p.drooled = t;
			} else if (t - p.drooled < std::chrono::seconds(4)) {
				const int corner = static_cast<int>(s.actor->GetFormID() & 1);  // (its place, while what came last still hangs there)
				place(s.handle, 3 + corner, s.corner[corner] - s.up * (0.008f * kMetre) + s.looks * ((s.lipBones ? 0.004f : 0.01f) * kMetre), s.looks, 0.04f, 0.01f, s.lipBones, 2, corner ? 0.72f : 0.28f, s.up);
			}
		}
	}
	// For the Testing page: who is there, how excited, whose shaft is where, what is inside whom.
	static Clock::time_point told{};
	if (t - told > std::chrono::milliseconds(400)) {
		told = t;
		std::string lines;
		for (const auto& s : all) {
			const float excited = running ? Scenes::Excitement(s.actor->GetFormID()) : -1.0f;
			lines += std::format("{}: {}{}", s.actor->GetDisplayFullName(), excited >= 0 ? std::format("excitement {:.0f}", excited) : std::string("excitement not known"),
				s.shaft ? "" : ", no shaft bones");
			lines += " (OStim: " + s.says + ")";
			bool        mouth = false;
			if (const auto* r = into(s, mouth)) {
				lines += std::format(", shaft in {}'s {}", r->actor->GetDisplayFullName(), mouth ? "mouth" : "bottom");
			}
			if (s.bottom && !s.ringFound) {
				lines += ", no bones round the bottom (its place is a guess)";
			}
			lines += "\n";
		}
		for (const auto& h : g_insides) {
			if (const auto actor = h.who.get()) {
				lines += std::format("In {}'s {}: {:.1f} ml{}\n", actor->GetDisplayFullName(), h.mouth ? "mouth" : "bottom", h.ml, h.plugged ? " (a shaft is in there)" : "");
			}
		}
		Menu::SetSceneStatus(lines);
	}
	static bool said = false;
	if (a_set.drool >= 0.5f && !hasDrool && !std::exchange(said, true)) {
		SKSE::log::info("scenes: the liquid chosen for drool has no file, so nothing drools");
	}
}
