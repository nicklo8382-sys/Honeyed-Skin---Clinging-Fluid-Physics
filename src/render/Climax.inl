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

// What of someone in a scene matters here, in the game's own units.
struct InScene
{
	RE::Actor*      actor = nullptr;
	RE::ActorHandle handle;
	bool            shaft = false, mouth = false, bottom = false;
	RE::NiPoint3    tip, base, way;            // of the shaft
	RE::NiPoint3    lips, looks, corner[2];    // between the lips, the way the face looks, the corners of the mouth
	RE::NiPoint3    hole, out;                 // about where the skin of the bottom's opening is, and the way out of it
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
			break;
		}
	}
	const float size = root->world.scale;
	if (auto* head = Other(root, "NPC Head [Head]")) {
		const auto& r = head->world.rotate.entry;
		const RE::NiPoint3 looks{ r[0][1], r[1][1], r[2][1] }, up{ r[0][2], r[1][2], r[2][2] }, side{ r[0][0], r[1][0], r[2][0] };
		const float        big = head->world.scale;
		auto*              middle = Other(root, "Bottom Lip Center");
		auto*              left = Other(root, "Corner Lip Left");
		auto*              right = Other(root, "Corner Lip Right");
		// Without bones for the lips: where they are on a human head, measured from the bone of the head.
		const auto corner = head->world.translate + (looks * 8.65f - up * 1.34f) * big;
		s.lips = middle ? middle->world.translate : head->world.translate + (looks * 9.9f - up * 1.5f) * big;
		s.corner[0] = left ? left->world.translate : corner - side * (1.77f * big);
		s.corner[1] = right ? right->world.translate : corner + side * (1.77f * big);
		s.looks = looks;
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
		s.bottom = true;
	}
	return s;
}

// His shaft goes in through that opening: it passes close by it, its tip further in, its base outside.
bool Through(const InScene& a_g, const RE::NiPoint3& a_at, const RE::NiPoint3& a_out, float a_beside, float a_inBy)
{
	const auto  d = a_g.tip - a_g.base;
	const float l2 = d.SqrLength();
	if (!a_g.shaft || l2 < 1.0f) {
		return false;
	}
	const float t = std::clamp((a_at - a_g.base).Dot(d) / l2, 0.0f, 1.0f);
	return (a_at - (a_g.base + d * t)).Length() < a_beside && (a_g.tip - a_at).Dot(a_out) < a_inBy && (a_g.base - a_at).Dot(a_out) > -2.0f;
}
bool InMouth(const InScene& a_g, const InScene& a_r) { return a_r.mouth && a_g.actor != a_r.actor && Through(a_g, a_r.lips, a_r.looks, 6.0f, 1.5f); }
bool InBottom(const InScene& a_g, const InScene& a_r) { return a_r.bottom && a_g.actor != a_r.actor && Through(a_g, a_r.hole, a_r.out, 6.0f, -1.0f); }

// A number for each place liquid can come from: 0 a shaft's tip, 1 a mouth, 2 a bottom, 3 and 4 the
// corners of a mouth, 5 and 6 what spurts out of a mouth or a bottom, 7 a shaft's tip for dribbling.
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
	h.ml += a_ml * (a_whole ? 1.0f - std::clamp(rules.swallow, 0.0f, 1.0f) : 1.0f);
	const float over = h.ml - rules.holds;
	if (over > 0.05f && a_whole) {
		h.ml = rules.holds;
		const bool went = g_test.Leak(PartId(a_r.handle, a_mouth ? 5 : 6), a_fluid, a_liquid, over * (1 + rules.extra), rules.spurt, 1.5f);
		SKSE::log::info("scenes: {:.1f} ml more than fits in {}'s {}: it spurts out{}", over, a_r.actor->GetDisplayFullName(), a_mouth ? "mouth" : "bottom", went ? "" : " (could not be set off)");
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
	const auto place = [&](const RE::ActorHandle& a_h, int a_kind, const RE::NiPoint3& a_at, const RE::NiPoint3& a_way, float a_reach, float a_back) {
		TestPlace::Giver g;
		g.id = PartId(a_h, a_kind);
		g.tip = FromWorld(a_at);
		g.direction = { a_way.x, a_way.y, a_way.z };
		g.reach = a_reach;
		g.back = a_back;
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
			SKSE::log::info("scenes: {}'s load goes into {}'s {}: {:.1f} ml, {:.1f} ml in there now", s->actor->GetDisplayFullName(), r->actor->GetDisplayFullName(), mouth ? "mouth" : "bottom", ml,
				InsideOf(*r, mouth).ml);
		} else if (g_test.Shoot(PartId(g.who, 0), g.fluid, g.liquid, g.amount, g.force)) {
			// (Not yet, in the frames in which the scene has only just begun for the liquid: asked again until it is set off.)
			g.shot = true;
			SKSE::log::info("scenes: {}'s shot is set off from the tip of the shaft (in nobody), {} going at once", s->actor->GetDisplayFullName(), g_test.Shooting());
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
		const auto& at = h.mouth ? r->lips : r->hole;
		const auto& way = h.mouth ? r->looks : r->out;
		const int   id = h.mouth ? place(h.who, 1, at + way * (0.10f * kMetre), way, 0.16f, 0.10f) : place(h.who, 2, at + way * (0.05f * kMetre), way, 0.12f, 0.05f);
		place(h.who, h.mouth ? 5 : 6, at + way * (h.mouth ? 0.10f : 0.05f) * kMetre, way, h.mouth ? 0.16f : 0.12f, h.mouth ? 0.10f : 0.05f);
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
			if (g_test.Leak(id, h.fluid, h.liquid, h.carry, 0.05f, 0.8f)) {
				h.carry = 0;
				h.sent = t;
			}
		}
	}
	std::erase_if(g_insides, [&](const Inside& a_h) { return (a_h.ml < 0.02f && a_h.carry < 0.05f) || t - a_h.filled > std::chrono::minutes(20); });

	// Before the climax it dribbles; and drool.
	Fluid         droolFluid;
	std::uint32_t droolLiquid = 0;
	const bool    hasDrool = a_set.drool >= 0.5f && Menu::LiquidByName("Drool", droolFluid, droolLiquid);
	for (const auto& s : all) {
		auto& p = ComerOf(s.handle);
		if (running && t - p.asked > std::chrono::milliseconds(1000)) {
			p.asked = t;
			Scenes::AskExcitement(s.actor);
		}
		const float excited = running ? Scenes::Excitement(s.actor->GetFormID()) : -1.0f;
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
				const int   id = place(s.handle, 3 + corner, s.corner[corner] + s.looks * (0.06f * kMetre), s.looks, 0.14f, 0.06f);
				Fluid       fluid = droolFluid;
				fluid.jerk = a_set.sceneJerk;
				if (g_test.Leak(id, fluid, droolLiquid, p.drool, 0.02f, 0.8f)) {
					p.drool = 0;
				}
				p.drooled = t;
			} else if (t - p.drooled < std::chrono::seconds(4)) {
				const int corner = static_cast<int>(s.actor->GetFormID() & 1);  // (its place, while what came last still hangs there)
				place(s.handle, 3 + corner, s.corner[corner] + s.looks * (0.06f * kMetre), s.looks, 0.14f, 0.06f);
			}
		}
	}
	static bool said = false;
	if (a_set.drool >= 0.5f && !hasDrool && !std::exchange(said, true)) {
		SKSE::log::info("scenes: there is no Liquids/Drool.ini, so nothing drools");
	}
}
