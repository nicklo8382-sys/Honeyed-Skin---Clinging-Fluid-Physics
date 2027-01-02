#include <format>
#include <unordered_set>
#include "pch.h"

#include "render/DrawTest.h"

#include "core/Film.h"
#include "core/Jobs.h"
#include "core/Look.h"
#include "core/StrandTest.h"
#include "core/TubeMesh.h"

#include <unordered_map>
#include "game/BodyReader.h"
#include "game/ChildCheck.h"
#include "game/Scenes.h"
#include "game/Who.h"
#include "ui/Menu.h"

#include <atomic>
#include <fstream>
#include <future>
#include <memory>
#include <chrono>
#include <mutex>

namespace hs::DrawTest
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr float kMetre = 100.0f / 1.42875f;  // game units

		struct Stats
		{
			std::uint64_t frames = 0;    // frames that drew the shape
			std::uint64_t paused = 0;    // of those, with the game paused (the shape stands still on purpose)
			std::uint64_t still = 0;     // of those, not paused but the shape had not moved - must stay 0
			std::uint64_t midFrame = 0;  // shape changed between two draws of one frame
			std::uint64_t writes = 0;
			std::uint64_t updates = 0;  // player updates, for comparison: the game stops these in some scenes
			double        solveUs = 0.0;   // finding out where he is now, and starting the physics
			double        besideUs = 0.0;  // the physics itself, beside the game
			double        waitUs = 0.0;    // waiting for it when it was not done in time
			double        buildUs = 0.0;   // turning it into vertices
			double        uploadUs = 0.0;  // giving those to the graphics card
			double        worst = 0.0;     // all three together
			std::uint64_t over = 0;        // frames over 0.1 ms
			std::uint64_t snaps = 0;
			std::uint64_t again = 0;       // frames the liquid was late for, drawn again on his body as it is now
			double        armsUs = 0.0;    // the first-person arms' copy: all of it
			std::uint64_t armFrames = 0;   // frames it was drawn
			std::uint64_t armMost = 0;     // most drops and strings on it at once
			std::uint64_t armOver = 0;     // times there were more than it draws

			void Add(const Stats& a_o)
			{
				again += a_o.again;
				armsUs += a_o.armsUs;
				armFrames += a_o.armFrames;
				armMost = (std::max)(armMost, a_o.armMost);
				armOver += a_o.armOver;
				frames += a_o.frames;
				paused += a_o.paused;
				still += a_o.still;
				midFrame += a_o.midFrame;
				writes += a_o.writes;
				over += a_o.over;
				snaps += a_o.snaps;
				solveUs += a_o.solveUs;
				besideUs += a_o.besideUs;
				waitUs += a_o.waitUs;
				updates += a_o.updates;
				buildUs += a_o.buildUs;
				uploadUs += a_o.uploadUs;
				worst = (std::max)(worst, a_o.worst);
			}
		};

		std::mutex          g_lock;  // everything in this block
		std::vector<Vertex> g_verts;
		std::vector<Vertex> g_streakVerts;
		std::uint32_t       g_shownStreaks = StreakKind::streaks;
		std::vector<Vertex> g_filmVerts;
		std::vector<char>   g_filmOff;  // on the arms' copy: 1 this spot is not on his forearms or hands, 2 and has been put where one that is lies
		std::vector<std::uint16_t> g_filmCorners;
		std::array<std::uint32_t, Film::kPieces> g_shownFilm{};  // corners the graphics card still shows, for each piece
		std::array<std::uint64_t, Film::kPieces> g_sentMark{};   // and the mark of the ones it has
		// For a frame the liquid is late for: what was drawn last, to draw again where his body is now.
		std::shared_ptr<BodyReader::Ready>      g_lateBody;     // null: nothing to draw again
		std::vector<BonePose>                   g_lateBones;
		std::vector<std::vector<Trails::Held>>  g_lateStreaks;
		struct LateTube  // a strand as it was drawn: the skin each held end hangs from, and where that was
		{
			int  tri[2] = { -1, -1 };
			Pose then[2];
		};
		std::vector<LateTube>                   g_lateTubes;  // one for each tube of the mesh, long ones first
		std::vector<Vertex>                     g_lateVerts;
		RE::NiTransform                         g_tubeWorld;  // where the mesh was when the strands were last built
		bool                                    g_swapping = false;  // the work beside the game is moving the liquid to another body
		std::uint32_t                           g_lookKey = 0;       // the colours the pictures were last made for
		bool                                    g_lookFailed = false;
		Ground                                  g_look;              // the heights found with rays; only this thread uses it
		RE::NiAVObject*                         g_hungRoot = nullptr;  // his body when the mesh was hung up: only ever compared
		bool                                    g_ownEyes = false;  // first person, with the mesh hung beside his body
		// First person: the layer and the streaks on his forearms and hands, drawn on the arms the game shows
		// then. Those are another model on another skeleton, drawn apart from the world (with their own
		// field of view), so this is a second copy of the mesh that hangs on that skeleton; of it only the
		// streaks and the layer's pieces are used. What lies on the body's arms is placed with the bones of
		// the first-person arms in place of the body's own.
		RE::NiPointer<RE::NiNode>                               g_armNode;
		std::atomic<RE::BSGeometry*>                            g_armStreaks{ nullptr };
		std::atomic<RE::BSGeometry*>                            g_armTube{ nullptr };  // the strands on them: see g_armVerts
		std::array<std::atomic<RE::BSGeometry*>, Film::kPieces> g_armFilm{};
		std::array<std::uint32_t, Film::kPieces>                g_armShownFilm{};
		std::array<std::uint64_t, Film::kPieces> g_armSentMark{};
		std::uint32_t                                           g_armShownStreaks = 0;
		std::vector<BonePose>                                   g_armBones;
		std::vector<RE::NiAVObject*>                            g_armFrom;      // for each bone of his body: the first-person node it is placed by (itself, or the nearest above it that the arms have); null: the body's own
		std::vector<char>                                       g_armDirect;    // that node is the bone itself
		std::vector<char>                                       g_armTri;       // for each triangle of his body: on a forearm or a hand
		const void*                                             g_armFor = nullptr;      // the body the three above were made for
		const void*                                             g_armRootFor = nullptr;  // and the first-person skeleton
		bool                                                    g_armsOnly = false;      // the writing that is going on is that of the arms
		bool                                                    g_armsShown = false;
		bool ArmTri(int a_tri) { return a_tri >= 0 && static_cast<std::size_t>(a_tri) < g_armTri.size() && g_armTri[static_cast<std::size_t>(a_tri)]; }
		std::vector<char>                                       g_armHand;      // for each triangle of his body: of a hand or a finger
		std::vector<char>                                       g_armNear;      // for each triangle of his body: of his arms at all, the upper arm too
		std::vector<std::int16_t>                               g_armLead;      // for each of those triangles: the bone it hangs on most (-1: not one of them)
		std::size_t g_armMost = 80;  // drops and strings drawn on his first-person arms at once (a setting)
		// With other people in the body: which of its triangles are his own. In first person only what lies on
		// him is hidden, and what lies on the others stays drawn.
		std::vector<char>        g_hisTri;
		const BodyReader::Ready* g_hisFor = nullptr;
		RE::NiAVObject*          g_hisRoot = nullptr;
		Who::Entry               g_whoHim;  // what the "Which liquid for whom" page says for the player (looked up now and then)
		// Scenes (OStim). While one is going on, and after it until the test bench is used again, liquid
		// only comes when someone in a scene comes: from that one's shaft, as that one's liquid.
		bool                     g_foundScenes = false, g_foundCreatures = false;
		bool                     g_sceneMode = false;
		bool                     g_sceneClean = false;   // a scene has ended and its liquid is to go
		bool                     g_benchHeld = false;    // everything was cleaned away: the test bench waits until it is set off again
		struct Giver  // someone in a scene who has come: liquid comes from that one's shaft for a while
		{
			RE::ActorHandle   who;
			Clock::time_point until;
			Fluid             fluid;       // her or his liquid, in her or his colour
			std::uint32_t     liquid = 0;
			float             amount = 1, force = 1;
			bool              shot = false;  // set off
		};
		std::vector<Giver>       g_givers;               // any number of them at once
		std::vector<RE::Actor*>  g_sceneActors;          // this frame: those in a scene, who are among the people whatever the distance
		bool                     g_hideHis = false;  // this frame his own skin's liquid is left out of his body's copy, the others' is drawn
		void HisMap(const BodyReader::Ready& a_ready)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* own = player ? player->Get3D(false) : nullptr;
			const auto& body = a_ready.body;
			if (g_hisFor == &a_ready && g_hisRoot == own && g_hisTri.size() == body.tris.size()) {
				return;
			}
			g_hisFor = &a_ready;
			g_hisRoot = own;
			std::vector<char> his(a_ready.nodes.size(), 0);
			for (std::size_t i = 0; i < a_ready.nodes.size(); ++i) {
				int climbed = 0;
				for (RE::NiAVObject* up = a_ready.nodes[i].get(); up && climbed < 64; up = up->parent, ++climbed) {
					if (up == own) {
						his[i] = 1;
						break;
					}
				}
			}
			g_hisTri.assign(body.tris.size(), 1);
			for (std::size_t t = 0; t < body.tris.size(); ++t) {
				const auto& point = body.points[body.tris[t].p[0]];
				float       most = -1;
				for (int k = 0; k < 4; ++k) {
					const auto bone = point.link[static_cast<std::size_t>(k)] < body.links.size() ? body.links[point.link[static_cast<std::size_t>(k)]].bone : 0xFFFFFFFFu;
					if (bone < his.size() && point.weight[static_cast<std::size_t>(k)] > most) {
						most = point.weight[static_cast<std::size_t>(k)];
						g_hisTri[t] = his[bone];
					}
				}
			}
			SKSE::log::info("people: {} of the body's {} triangles are his own", std::count(g_hisTri.begin(), g_hisTri.end(), char(1)), g_hisTri.size());
		}
		bool HisTri(int a_tri) { return a_tri < 0 || static_cast<std::size_t>(a_tri) >= g_hisTri.size() || g_hisTri[static_cast<std::size_t>(a_tri)]; }
		// A strand held by or lying on his own skin only (none of it on anyone else).
		bool OnHimself(const Thread& a_t)
		{
			bool his = false;
			for (const int e : { 0, 1 }) {
				if (a_t.Rooted(e)) {
					if (!HisTri(a_t.root[e].tri)) {
						return false;
					}
					his = true;
				}
			}
			for (const auto& touch : a_t.touch) {
				if (touch.shape >= 0) {
					if (!HisTri(touch.shape)) {
						return false;
					}
					his = true;
				}
			}
			return his;
		}

		// The forearm or hand a strand lies on or hangs from: one of its triangles, or -1. Also -1 for one that
		// lies on or hangs from anything else of him as well (his other side, his body): it is moved as a whole
		// with the arm, and its other end would miss what it sticks to.
		int ArmAnchor(const Thread& a_t)
		{
			int on = -1;
			for (const auto& touch : a_t.touch) {
				if (touch.shape >= 0) {
					if (ArmTri(touch.shape)) {
						on = on < 0 ? touch.shape : on;
					} else if (!(static_cast<std::size_t>(touch.shape) < g_armNear.size() && g_armNear[static_cast<std::size_t>(touch.shape)])) {
						return -1;  // the upper arm is his arm too: touching it does not hide the strand
					}
				}
			}
			for (const int e : { 0, 1 }) {
				if (a_t.Rooted(e)) {
					const int tri = a_t.root[e].tri;
					if (ArmTri(tri)) {
						on = on < 0 ? tri : on;
					} else if (!(tri >= 0 && static_cast<std::size_t>(tri) < g_armNear.size() && g_armNear[static_cast<std::size_t>(tri)])) {
						return -1;
					}
				}
			}
			return on;
		}
		// A strand touches or hangs from a hand or a finger.
		bool OnHand(const Thread& a_t)
		{
			const auto is = [](int a_tri) { return a_tri >= 0 && static_cast<std::size_t>(a_tri) < g_armHand.size() && g_armHand[static_cast<std::size_t>(a_tri)]; };
			for (const auto& touch : a_t.touch) {
				if (is(touch.shape)) {
					return true;
				}
			}
			return (a_t.Rooted(0) && is(a_t.root[0].tri)) || (a_t.Rooted(1) && is(a_t.root[1].tri));
		}
		bool IsArmGeom(const RE::BSGeometry* a_geom)
		{
			if (a_geom == g_armTube.load(std::memory_order_relaxed) || a_geom == g_armStreaks.load(std::memory_order_relaxed)) {
				return a_geom != nullptr;
			}
			for (const auto& piece : g_armFilm) {
				if (a_geom && a_geom == piece.load(std::memory_order_relaxed)) {
					return true;
				}
			}
			return false;
		}
		bool                                                    g_armsWant = false;   // first person with his arms shown: the liquid is to be worked out with his arms where those are
		bool                                                    g_armsPosed = false;  // and it is
		float                                                   g_armLift = 0;        // m: how far the arms' copy is drawn off the skin
		int                                                     g_armRef = -1;        // the bone of his chest both skeletons have, and the arms' own node for it:
		RE::NiAVObject*                                         g_armRefFp = nullptr; // his arms are worked out as the first-person arms stand to that
		bool                                                    g_armsPlaced = false; // the liquid is worked out with his arms held as the first-person arms are
		int                                                     g_armShoulder = -1;   // an upper arm bone both have, to see that the two skeletons fit on each other
		int                                                     g_armFit = -1;        // they do (1), do not (0), not looked at yet (-1): once for each pair of them

		// Which bones of his body the first-person arms place, and which of its triangles are forearm or hand.
		void ArmMap(const BodyReader::Ready& a_ready, RE::NiAVObject* a_arms)
		{
			const auto& body = a_ready.body;
			const auto& nodes = a_ready.nodes;
			if (g_armFor == &a_ready && g_armRootFor == a_arms && g_armFrom.size() == nodes.size()) {
				return;
			}
			g_armFor = &a_ready;
			g_armRootFor = a_arms;
			g_armFrom.assign(nodes.size(), nullptr);
			g_armDirect.assign(nodes.size(), 0);
			auto*             player = RE::PlayerCharacter::GetSingleton();
			auto*             own = player ? player->Get3D(false) : nullptr;
			std::vector<char> lower(nodes.size(), 0);  // of a forearm or a hand, not the upper arm
			std::vector<char> hand(nodes.size(), 0);   // of a hand or a finger
			for (std::size_t i = 0; i < nodes.size(); ++i) {
				std::string name(nodes[i] && nodes[i]->name.c_str() ? nodes[i]->name.c_str() : "");
				for (auto& c : name) {
					c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
				const bool arm = name.find("arm") != std::string::npos || name.find("hand") != std::string::npos || name.find("finger") != std::string::npos || name.find("thumb") != std::string::npos;
				if (!arm) {
					continue;
				}
				// Only his own: a partner's arms are part of the same body here.
				bool his = false;
				int  climbed = 0;
				for (RE::NiAVObject* up = nodes[i].get(); up && climbed < 64; up = up->parent, ++climbed) {
					if (up == own) {
						his = true;
						break;
					}
				}
				if (!his) {
					continue;
				}
				lower[i] = name.find("upperarm") == std::string::npos;
				hand[i] = name.find("hand") != std::string::npos || name.find("finger") != std::string::npos || name.find("thumb") != std::string::npos;
				// The bone itself on the first-person arms, or the nearest above it that they have (they
				// leave out the small ones that only turn a sleeve).
				int steps = 0;
				for (RE::NiAVObject* up = nodes[i].get(); up && steps < 4; up = up->parent, ++steps) {
					if (auto* found = a_arms->GetObjectByName(up->name)) {
						g_armFrom[i] = found;
						g_armDirect[i] = steps == 0;
						break;
					}
				}
			}
			g_armRef = -1;
			g_armRefFp = nullptr;
			g_armShoulder = -1;
			g_armFit = -1;
			for (std::size_t i = 0; i < nodes.size() && g_armShoulder < 0; ++i) {
				std::string name(nodes[i] && nodes[i]->name.c_str() ? nodes[i]->name.c_str() : "");
				for (auto& c : name) {
					c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
				if (g_armFrom[i] && g_armDirect[i] && name.find("upperarm") != std::string::npos && name.find("twist") == std::string::npos) {
					g_armShoulder = static_cast<int>(i);
				}
			}
			for (std::size_t i = 0; i < nodes.size() && g_armRef < 0; ++i) {
				std::string name(nodes[i] && nodes[i]->name.c_str() ? nodes[i]->name.c_str() : "");
				for (auto& c : name) {
					c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
				if (name.find("spine2") == std::string::npos) {
					continue;
				}
				int climbed = 0;
				for (RE::NiAVObject* up = nodes[i].get(); up && climbed < 64; up = up->parent, ++climbed) {
					if (up == own) {
						if (auto* found = a_arms->GetObjectByName(nodes[i]->name)) {
							g_armRef = static_cast<int>(i);
							g_armRefFp = found;
						}
						break;
					}
				}
			}
			g_armTri.assign(body.tris.size(), 0);
			g_armLead.assign(body.tris.size(), -1);
			g_armNear.assign(body.tris.size(), 0);
			g_armHand.assign(body.tris.size(), 0);
			for (std::size_t t = 0; t < body.tris.size(); ++t) {
				bool all = true, any = true;
				for (const auto p : body.tris[t].p) {
					const auto& point = body.points[p];
					float       onArm = 0, onLower = 0, sum = 0;
					for (int k = 0; k < 4; ++k) {
						const auto bone = point.link[static_cast<std::size_t>(k)] < body.links.size() ? body.links[point.link[static_cast<std::size_t>(k)]].bone : 0xFFFFFFFFu;
						const auto w = point.weight[static_cast<std::size_t>(k)];
						sum += w;
						if (bone < g_armFrom.size() && g_armFrom[bone]) {
							onArm += w;
							onLower += lower[bone] ? w : 0.0f;
						}
					}
					all = all && sum > 0 && onArm >= 0.9f * sum && onLower >= 0.5f * sum;
					any = any && sum > 0 && onArm >= 0.5f * sum;
				}
				g_armNear[t] = any;
				g_armTri[t] = all;
				if (all) {  // the bone its first corner hangs on most
					const auto& point = body.points[body.tris[t].p[0]];
					float       most = 0;
					for (int k = 0; k < 4; ++k) {
						const auto bone = point.link[static_cast<std::size_t>(k)] < body.links.size() ? body.links[point.link[static_cast<std::size_t>(k)]].bone : 0xFFFFFFFFu;
						if (bone < g_armFrom.size() && g_armFrom[bone] && point.weight[static_cast<std::size_t>(k)] > most) {
							most = point.weight[static_cast<std::size_t>(k)];
							g_armLead[t] = static_cast<std::int16_t>(bone);
						}
					}
					g_armHand[t] = g_armLead[t] >= 0 && hand[static_cast<std::size_t>(g_armLead[t])];
				}
			}
			SKSE::log::info("first person: {} of the body's {} bones are placed by the arms' own, {} of its {} triangles are forearm or hand", std::count_if(g_armFrom.begin(), g_armFrom.end(), [](auto* a_node) { return a_node != nullptr; }), nodes.size(),
				std::count(g_armTri.begin(), g_armTri.end(), char(1)), g_armTri.size());
		}

		// Where a bone of his body is: by the first-person arms if they place it (after ArmMap), else its own.
		RE::NiTransform ArmWorld(const BodyReader::Ready& a_ready, std::size_t a_bone, bool a_arms)
		{
			const auto& nodes = a_ready.nodes;
			if (!a_arms || g_armFor != &a_ready || a_bone >= g_armFrom.size() || !g_armFrom[a_bone]) {
				return nodes[a_bone]->world;
			}
			auto* from = g_armFrom[a_bone];
			if (g_armDirect[a_bone]) {
				return from->world;
			}
			// As it stands to that bone on his body, carried over to the arms
			RE::NiAVObject* above = nodes[a_bone].get();
			while (above && above->name != from->name) {
				above = above->parent;
			}
			return above ? from->world * (above->world.Invert() * nodes[a_bone]->world) : from->world;
		}
		bool                                    g_inner = false;  // the test in use starts inside him: his body is read with what is inside
		std::uint64_t                           g_rays = 0, g_rayHits = 0, g_rayBodies = 0, g_rayNothing = 0;
		std::uint64_t                           g_walls = 0;  // cells with something standing beside them
		std::array<std::uint64_t, 64>           g_rayLayers{};  // what the rays down stopped on, by the game's kind of thing
		std::size_t                             g_lookTurn = 0;
		std::uint64_t                           g_puddleMark = 0;
		std::uint32_t                           g_puddleShown = Film::kTriangles * 3;
		std::vector<BodyReader::Who>            g_who;               // whose skin makes up the body: him, and the partner if there is one
		struct Person
		{
			RE::ActorHandle   who;
			Clock::time_point seen;  // last within reach
		};
		std::vector<Person>                     g_people;            // the others, in the order they came
		std::vector<BodyReader::Who>            g_comers;            // people not near enough yet, the nearest first: their skin is made ahead
		std::vector<std::uint32_t>              g_wetPeople;         // who has liquid on them (from the drawing, where it may be looked at)
		Clock::time_point                       g_wetLooked;
		Clock::time_point                       g_partnerLooked{};
		std::vector<std::uint32_t>              g_leftOut;           // those the search has said it left out, once each
		std::size_t         g_mostSpots = 0;
		std::size_t         g_mostStreaks = 0;
		Stats               g_minute;
		Stats               g_total;
		Clock::time_point   g_lastLog = Clock::now();
		Clock::time_point   g_lastBeat = Clock::now();
		StrandTest          g_test;           // worked on beside the game: Jobs::Wait before touching it
		StrandTest::Event   g_event = StrandTest::kNothing;  // what came of the last update
		bool                g_ahead = false;  // an update has been started since the last one was drawn
		double              g_besideUs = 0;   // what that took
		RE::NiPoint3        g_origin;         // the strand's own zero, in the world
		std::uint32_t       g_shownLong = kLong.tubes, g_shownShort = kShort.tubes;  // tubes the graphics card still shows
		// The same for the strands on his first-person arms. Only when the arms' mesh comes from a file of its
		// own: copies of one file share what is sent to the graphics card, and his body's copy would draw them too.
		std::vector<Vertex>          g_armVerts;
		std::uint32_t                g_armShownLong = kLong.tubes, g_armShownShort = kShort.tubes;
		TestPlace                    g_armPlace;  // as the strands were last shown
		// Looking a bone up by name searches his whole skeleton, so each is looked up once a body.
		std::vector<std::pair<const char*, RE::NiPointer<RE::NiAVObject>>> g_bones;
		std::shared_ptr<BodyReader::Ready> g_body;
		std::shared_ptr<BodyReader::Ready> g_next;     // he changed: the liquid moves over to this one beside the game
		Figure                             g_nextFigure;
		double              g_runUs = 0.0, g_runWorst = 0.0, g_runBeside = 0.0, g_runBesideWorst = 0.0, g_runWait = 0.0;  // cost of the test run going on
		int                 g_runLate = 0;    // frames that went on without waiting for the liquid
		std::uint64_t       g_runFrames = 0, g_runOver = 0;
		int                 g_bentMost = 0, g_held = 0;  // points of skin worked out at once; bones put back on his face
		std::uint64_t       g_snapsLogged = 0;
		bool                g_pausedNow = false;
		std::uint64_t       g_lastDrawnWrite = 0;
		std::uint32_t       g_lastDrawnFrame = 0xFFFFFFFF;

		std::atomic<std::uint32_t>   g_frame{ 0xFFFFFFFF };
		std::atomic<RE::BSGeometry*> g_geom{ nullptr };
		std::atomic<RE::BSGeometry*> g_streaks{ nullptr };  // the second shape, in the same node
		std::array<std::atomic<RE::BSGeometry*>, Film::kPieces> g_film{};  // and those after: the layer's pieces
		std::atomic<int>             g_filmPieces{ 0 };     // how many of them the mesh has
		std::atomic<std::uint64_t>   g_writeSerial{ 0 };
		std::atomic<std::uint64_t>   g_updates{ 0 };
		std::atomic<std::uint32_t>   g_updateThread{ 0 };
		std::atomic<std::uint32_t>   g_attaches{ 0 };
		std::atomic<std::uint32_t>   g_drawThread{ 0 };
		std::atomic<std::int64_t>    g_loadedMs{ 0 };  // when a save last finished loading
		std::atomic<std::uint32_t>   g_sinceAttach{ 0 };  // frames drawn since the last attach
		std::atomic<bool>            g_failed{ false };
		std::atomic<bool>            g_justLoaded{ false };

		// Main thread only: see TryAttach.
		RE::NiPointer<RE::NiNode> g_node;
		RE::NiPointer<RE::NiNode> g_oldNode;  // kept one attach longer, in case a frame still uses it
		RE::NiPointer<RE::NiAVObject> g_hands[2];  // right, left

		std::uint32_t ThreadId()
		{
			static thread_local const auto id = static_cast<std::uint32_t>(REX::W32::GetCurrentThreadId());
			return id;
		}

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
		}

		RE::NiPoint3 ToWorld(const Vec3& a_p) { return g_origin + RE::NiPoint3{ a_p.x, a_p.y, a_p.z } * kMetre; }
		Vec3         FromWorld(const RE::NiPoint3& a_p)
		{
			const auto d = (a_p - g_origin) / kMetre;
			return { d.x, d.y, d.z };
		}

		// The people near him the liquid lands on as well: the nearest first, up to a_most of them within
		// a_reach metres. Children never are: see ChildCheck. Main thread. Looked for twice a second. Someone
		// who is in stays in until they have been further away than a third more for two seconds, so that
		// one who stands at the edge does not come and go (each change has everybody's skin read again).
		void FindPeople(RE::Actor* a_player, bool a_wanted, bool a_again, int a_most, float a_reach, bool a_keepWet)
		{
			// (After a scene as well: those who were in it keep what is on them, like anyone with liquid on them.)
			a_wanted = a_wanted || !g_sceneActors.empty() || g_sceneMode;
			if (!a_wanted) {
				if (!g_people.empty()) {
					SKSE::log::info("people: none (switched off)");
				}
				g_people.clear();
				g_comers.clear();
				return;
			}
			const auto now = Clock::now();
			if (!a_again && now - g_partnerLooked < std::chrono::milliseconds(500)) {
				return;
			}
			g_partnerLooked = now;
			if (a_again) {
				g_leftOut.clear();  // asked again: everyone is looked at afresh
				g_people.clear();
			}
			const std::size_t most = (std::max)(static_cast<std::size_t>(std::clamp(a_most, 1, 8)), (std::min)(g_sceneActors.size(), std::size_t{ 8 }));
			// Their skin takes a second or two to read, and liquid thrown in that time goes through them. So
			// they are taken in 2.5 m before they are near enough: by the time he has walked up to them they
			// are there. (Skin far from any liquid costs nothing while it is only there.)
			const float       reach = (std::clamp(a_reach, 1.0f, 8.0f) + 2.5f) * kMetre, keep = reach * 1.33f;
			const auto        here = a_player->GetPosition();
			const auto        usable = [&](RE::Actor* a_actor, float a_within) {
				return a_actor && a_actor != a_player && a_actor->Is3DLoaded() && a_actor->Get3D(false) && a_actor->GetPosition().GetDistance(here) < a_within;
			};
			const auto name = [](RE::Actor* a_actor) { return a_actor && a_actor->GetDisplayFullName() ? a_actor->GetDisplayFullName() : "someone"; };
			// Someone with liquid on them stays in it however far they walk, for as long as the game has them
			// there (a_keepWet). At most four such besides those who are near; the one away longest goes first.
			const auto wet = [&](RE::Actor* a_actor) {
				return a_keepWet && a_actor && a_actor->Is3DLoaded() && a_actor->Get3D(false) && std::find(g_wetPeople.begin(), g_wetPeople.end(), a_actor->GetFormID()) != g_wetPeople.end();
			};
			std::size_t away_ = 0;
			for (std::size_t i = g_people.size(); i-- > 0;) {
				const auto kept = g_people[i].who.get();
				if (usable(kept.get(), keep)) {
					g_people[i].seen = now;
				} else if (wet(kept.get()) && away_ < 4) {
					++away_;  // (seen is left as it is: it tells how long they have been away)
				} else if (!kept || !kept->Is3DLoaded() || now - g_people[i].seen > std::chrono::seconds(2)) {
					SKSE::log::info("people: {} is out of it (gone or too far away), {} left", name(kept.get()), g_people.size() - 1);
					g_people.erase(g_people.begin() + static_cast<std::ptrdiff_t>(i));
				}
			}
			const std::size_t full = most + away_;  // those kept for their liquid do not take the place of someone near
			while (g_people.size() > full) {  // the limit was lowered: the last to come goes
				SKSE::log::info("people: {} is out of it (over the limit of {})", name(g_people.back().who.get().get()), most);
				g_people.pop_back();
			}
			std::vector<std::pair<float, RE::Actor*>> near_, ahead;
			if (auto* lists = RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					const auto actor = handle.get();
					if (!usable(actor.get(), 15.0f * kMetre)) {
						continue;
					}
					if (std::any_of(g_people.begin(), g_people.end(), [&](const Person& a_p) { return a_p.who == handle; })) {
						continue;
					}
					std::string why;
					if (ChildCheck::IsChild(actor.get(), why)) {
						if (std::find(g_leftOut.begin(), g_leftOut.end(), actor->GetFormID()) == g_leftOut.end()) {
							g_leftOut.push_back(actor->GetFormID());
							SKSE::log::info("people: left out {} ({:08X}), a child: {}", actor->GetDisplayFullName(), actor->GetFormID(), why);
						}
						continue;
					}
					const float d = actor->GetPosition().GetDistance(here);
					// Those in a scene first, however far they are from him (within the 15 m looked at).
					const bool inScene = std::find(g_sceneActors.begin(), g_sceneActors.end(), actor.get()) != g_sceneActors.end();
					(d < reach || inScene ? near_ : ahead).emplace_back(inScene ? 0.0f : d, actor.get());
				}
			}
			std::sort(near_.begin(), near_.end(), [](const auto& a_a, const auto& a_b) { return a_a.first < a_b.first; });
			// Those within 15 m who are not near enough yet: their skin is made ahead, one at a time (BodyReader::Warm).
			std::sort(ahead.begin(), ahead.end(), [](const auto& a_a, const auto& a_b) { return a_a.first < a_b.first; });
			g_comers.clear();
			for (const auto& [d, actor] : ahead) {
				if (g_comers.size() < 5) {
					g_comers.push_back({ actor->Get3D(false), actor->GetFormID() });
				}
			}
			for (const auto& [away, actor] : near_) {
				if (g_people.size() >= full) {
					// Full: someone a good metre nearer than the furthest of them takes that one's place.
					std::size_t furthest = 0;
					float       far_ = -1;
					for (std::size_t i = 0; i < g_people.size(); ++i) {
						const auto  kept = g_people[i].who.get();
						const float d = kept && !wet(kept.get()) ? kept->GetPosition().GetDistance(here) : -2.0f;
						if (d > far_) {
							far_ = d;
							furthest = i;
						}
					}
					if (away + kMetre >= far_) {
						break;
					}
					SKSE::log::info("people: {} is out of it ({} is nearer)", name(g_people[furthest].who.get().get()), name(actor));
					g_people.erase(g_people.begin() + static_cast<std::ptrdiff_t>(furthest));
				}
				g_people.push_back({ actor->GetHandle(), now });
				SKSE::log::info("people: {} ({:08X}) is in, {:.0f} cm away; {} besides him now (at most {}, within {:.1f} m and 2.5 m ahead of that)", name(actor), actor->GetFormID(), away * 1.42875f, g_people.size(), most, reach / kMetre - 2.5f);
			}
		}

		// Whose skin the body is made of this frame.
		void People(RE::NiAVObject* a_root)
		{
			g_who.assign(1, { a_root, 0 });
			for (const auto& person : g_people) {
				if (const auto actor = person.who.get()) {
					if (auto* root = actor->Get3D(false)) {
						g_who.push_back({ root, actor->GetFormID() });
					}
				}
			}
		}

		// What is under a place: the ground, a floor, a bed, a table. One ray straight down through the
		// game's own collision world. Main thread. False when the ray could not be cast.
		std::unordered_map<std::uint64_t, std::uint64_t> g_lookLater;  // places a ray could not get down to, and the frame to ask again
		std::uint64_t                                    g_lookNow = 0;
		std::unordered_map<std::uint64_t, int>           g_lookTries;       // how often each of those was tried
		int                                              g_lookGuessed = 0;  // cells given the height of the puddle beside them
		int                                              g_rayAgain = 0;  // rays of the new kind that found nothing and were cast again the old way
		bool                                             g_sweep = true;  // pieces in the air are stopped by what lies along their way, as an arrow is
		std::uint64_t                                    g_sweeps = 0, g_sweepFloors = 0, g_sweepWalls = 0;
		bool                                             g_pathRays = true;  // rays stop only on what an actor could walk on: not on actors, nor on what hangs on them
		int                                              g_rims = 0, g_rimRays = 0;  // edges of surfaces found between cells, and the rays that took
		std::uint64_t Spot(float a_x, float a_y) { return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(Ground::Number(a_x))) << 32) | static_cast<std::uint32_t>(Ground::Number(a_y)); }

		// What a ray down may stop on: the world that stays where it is. Not people, nor what other mods
		// hang around them to hit or be hit, nor loose things, nor the invisible ramps laid over stairs:
		// liquid that came to lie on those hung in the air.
		bool IsWorld(RE::COL_LAYER a_layer)
		{
			using L = RE::COL_LAYER;
			return a_layer == L::kStatic || a_layer == L::kAnimStatic || a_layer == L::kTransparent || a_layer == L::kTrees || a_layer == L::kTerrain || a_layer == L::kGround;
		}

		// a_top: where to look down from. At least from above the liquid that asks: a ray that starts
		// inside a rock that is taller than the fixed height above his feet goes out through the bottom of
		// it and finds the ground underneath, and strings fell through the rock.
		bool LookDown(RE::bhkWorld* a_world, float a_x, float a_y, float a_flat, float a_top, float& a_height)
		{
			const float scale = RE::bhkWorld::GetWorldScale();
			float       from = a_top;
			const float to = (std::min)(a_flat - 2.0f, a_top - 6.0f);  // far enough down for a hillside
			a_height = a_flat;
			// Through whatever is not the world, a few times over.
			// (Ten: four were not enough under him, with what other mods hang on an actor, and the cells he
			// stood or knelt over stayed without a height: a dry spot in a puddle, that moved with him.)
			// With "what he could walk on" asked for, a ray that finds nothing is cast once more the old way
			// before the place counts as a drop: should that kind of ray miss some ground, the old kind finds it.
			bool path = g_pathRays;
			for (int pass = 0; pass < 10 && from > to + 0.05f; ++pass) {
				const auto      top = ToWorld({ a_x, a_y, from }), bottom = ToWorld({ a_x, a_y, to });
				RE::bhkPickData pick;
				pick.rayInput.from = RE::hkVector4(top.x * scale, top.y * scale, top.z * scale, 0.0f);
				pick.rayInput.to = RE::hkVector4(bottom.x * scale, bottom.y * scale, bottom.z * scale, 0.0f);
				pick.rayInput.filterInfo.filter = static_cast<std::uint32_t>(path ? RE::COL_LAYER::kPathPick : RE::COL_LAYER::kLOS);
				a_world->PickObject(pick);
				++g_rays;
				if (!pick.rayOutput.HasHit() || !(pick.rayOutput.hitFraction < 1.0f)) {
					if (path) {
						path = false;
						++g_rayAgain;
						continue;
					}
					// Nothing for two metres down: a drop, a gap between planks. Liquid falls out of sight
					// there and no puddle hangs in the air at the height of his feet.
					++g_rayNothing;
					a_height = Ground::kNone;
					return true;
				}
				const auto  layer = pick.rayOutput.rootCollidable->GetCollisionLayer();
				const float hit = from - (from - to) * pick.rayOutput.hitFraction;
				++g_rayLayers[static_cast<std::size_t>(layer) & 63];
				if (IsWorld(layer)) {
					++g_rayHits;
					a_height = hit;
					return true;
				}
				++g_rayBodies;
				from = hit - 0.002f;  // 2 mm, not 2 cm: a foot on the floor is nearer to it than that, and the next ray began under the floor
			}
			return false;  // someone or something in the way all the way down: asked again later
		}

		// Whether something of the world stands between two places on the ground, three centimetres up.
		bool Between(RE::bhkWorld* a_world, const Vec3& a_from, const Vec3& a_to)
		{
			const float     scale = RE::bhkWorld::GetWorldScale();
			const auto      from = ToWorld(a_from), to = ToWorld(a_to);
			RE::bhkPickData pick;
			pick.rayInput.from = RE::hkVector4(from.x * scale, from.y * scale, from.z * scale, 0.0f);
			pick.rayInput.to = RE::hkVector4(to.x * scale, to.y * scale, to.z * scale, 0.0f);
			pick.rayInput.filterInfo.filter = static_cast<std::uint32_t>(g_pathRays ? RE::COL_LAYER::kPathPick : RE::COL_LAYER::kLOS);
			a_world->PickObject(pick);
			++g_rays;
			return pick.rayOutput.HasHit() && pick.rayOutput.hitFraction < 1.0f && IsWorld(pick.rayOutput.rootCollidable->GetCollisionLayer());
		}

		// Finds the heights liquid is about to need: under drops that are falling, and beside puddles.
		// Main thread, while nothing else uses g_test.
		// ---- What stands around him, read from the shapes the game draws ----
		// Each shape is read once and kept until it is gone, hidden or stands elsewhere. Whenever the set
		// changes a new Scene is made from all of them beside the game, and given to the test between two
		// of its updates.
		struct ShapeRead
		{
			const void*       buffer = nullptr;  // what it was read from
			RE::NiPoint3      at;
			RE::NiMatrix3     turn;
			float             scale = 1;
			std::uint32_t     owner = 0;
			int               kind = 0;
			bool              soft = false;  // a bed, a bedroll, a pillow, a sack: it takes liquid up
			bool              softModel = false;  // it is one, whether or not that is switched on
			bool              part = false;  // only what was near him then: read again when he has gone on
			Vec3              around;
			std::uint64_t     seen = 0;
			std::vector<Vec3> corners;  // three for each triangle, in metres
		};
		enum ShapeKind
		{
			kFixed,
			kPlant,
			kBook,
			kFood,
			kClutter,
			kArms,
			kNotRead = -1
		};
		std::unordered_map<const RE::BSGeometry*, std::shared_ptr<const ShapeRead>> g_shapes;
		std::shared_ptr<const Scene>                                               g_scene;
		std::future<std::shared_ptr<const Scene>>                                  g_sceneMaking;
		bool                                                                       g_shapesChanged = false;
		std::uint64_t                                                              g_shapesMoved = 0, g_shapePass = 0, g_shapeNext = 0;
		struct ShapeStats
		{
			std::uint64_t passes = 0, read = 0, readTriangles = 0, kept = 0, made = 0;
			double        readMs = 0, worstMs = 0, makeMs = 0;
			int           byKind[6] = {};
			int           notReadable = 0;
			std::uint64_t met = 0;
			int           cells = 0;
		} g_shapeStats;
		std::atomic<double> g_sceneMakeMs = 0;
		std::uint64_t       g_sceneEpoch = 0, g_sceneMakingEpoch = 0;  // goes up when the place everything counts from moves

		// What kind of thing a shape belongs to, by the reference it hangs on.
		// Whether a thing is one that takes liquid up, by the name of its model.
		bool SoftModel(const RE::TESBoundObject* a_base, bool* a_pieces = nullptr)
		{
			const auto* model = a_base ? a_base->As<RE::TESModel>() : nullptr;
			const char* path = model ? model->GetModel() : nullptr;
			if (!path) {
				return false;
			}
			std::string name(path);
			for (auto& c : name) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			for (const char* word : { "bedroll", "pillow", "cushion", "blanket", "mattress", "pelt", "sack", "hammock" }) {
				if (name.find(word) != std::string::npos) {
					return true;
				}
			}
			// And by the name of the file alone (2,269 models of this list looked at for these words): rugs
			// and carpets, wall hangings, curtains, hay, piles and bolts of cloth, linen, towels. Not "fur"
			// (furniture), not "cloth" by itself (a table with a cloth on it is a table), not what only
			// holds one of them up.
			{
				const auto        slash = name.find_last_of("\\/");
				const std::string file = slash == std::string::npos ? name : name.substr(slash + 1);
				const auto        has = [&](const char* a_word) { return file.find(a_word) != std::string::npos; };
				const bool        holder = has("rack") || has("pole") || has("frame") || has("stand") || has("bannered") || has("saddle") || has("drug") || has("marker");
				if (!holder) {
					for (const char* word : { "rug", "carpet", "tapestr", "curtain", "drapery", "banner", "haybale", "haymound", "hayscatter", "haypile", "clothpile", "washcloth", "boltcloth", "linen", "towel" }) {
						if (has(word)) {
							return true;
						}
					}
				}
			}
			// "bed" alone only for furniture: a river bed is no bed.
			if (a_base->GetFormType() == RE::FormType::Furniture && name.find("bed") != std::string::npos) {
				if (a_pieces) {
					*a_pieces = true;  // a frame with bedding on it: piece by piece
				}
				return true;
			}
			return false;
		}

		// A bed is a wooden frame with hay, furs and a pillow on it: which of them one of its shapes is, by
		// its name and the picture it is drawn with. (Common bed: BedHay01, BedPelt01 and Pillow are the
		// bedding; CommonBed01, drawn with the dresser's wood, is the frame.) What is not known to be bedding: frame.
		bool SoftPiece(RE::NiAVObject* a_shape)
		{
			std::string all;
			int         levels = 0;
			for (const RE::NiAVObject* up = a_shape; up && levels < 3 && !up->GetUserData(); up = up->parent, ++levels) {
				all += up->name.c_str() ? up->name.c_str() : "";
				all += ' ';
			}
			if (auto* geom = a_shape->AsGeometry()) {
				const auto& runtime = geom->GetGeometryRuntimeData();
				auto*       lit = runtime.shaderProperty ? netimmerse_cast<RE::BSLightingShaderProperty*>(runtime.shaderProperty.get()) : nullptr;
				auto*       material = lit ? static_cast<RE::BSLightingShaderMaterialBase*>(lit->material) : nullptr;
				const char* picture = material && material->textureSet ? material->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse) : nullptr;
				if (picture) {
					std::string path(picture);
					const auto  slash = path.find_last_of("\\/");
					all += slash == std::string::npos ? path : path.substr(slash + 1);  // the file's name only: "textures\\furniture\\" says nothing
				}
			}
			for (auto& c : all) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			// (Not "fur": the frames are drawn with noblefurnbed01 and FurnitureWood01. 54 beds of this list
			// looked at: the bedding has one of these words in its name or its picture's in nearly all of
			// them, the frame is called anything at all - "Scene Root:1" with upperbeddoublebottom. So what
			// is not known to be bedding is frame.)
			for (const char* word : { "hay", "straw", "pelt", "pillow", "blanket", "mattress", "sheet", "cloth", "cushion", "linen", "quilt", "bedding", "bedroll", "wool", "hide", "fabric", "fold", "drap", "rug0" }) {
				if (all.find(word) != std::string::npos) {
					return true;
				}
			}
			return false;
		}

		int KindOf(RE::NiAVObject* a_from, std::uint32_t& a_owner, bool& a_soft)
		{
			a_soft = false;
			RE::TESObjectREFR* ref = nullptr;
			for (auto* up = a_from; up && !ref; up = up->parent) {
				ref = up->GetUserData();
			}
			a_owner = 0;
			if (!ref) {
				return kFixed;  // the land, and what belongs to the cell itself
			}
			a_owner = ref->GetFormID();
			if (ref->Is(RE::FormType::ActorCharacter)) {
				return kNotRead;
			}
			const auto* base = ref->GetBaseObject();
			if (!base) {
				return kNotRead;
			}
			bool pieces = false;
			a_soft = SoftModel(base, &pieces);
			if (a_soft && pieces) {
				a_soft = SoftPiece(a_from);
			}
			switch (base->GetFormType()) {
			case RE::FormType::Static:
			case RE::FormType::StaticCollection:
			case RE::FormType::MovableStatic:
			case RE::FormType::Furniture:
			case RE::FormType::Container:
			case RE::FormType::Door:
			case RE::FormType::Activator:
				a_owner = base->GetFormType() == RE::FormType::Static || base->GetFormType() == RE::FormType::StaticCollection ? 0 : a_owner;
				return kFixed;
			case RE::FormType::Tree:
			case RE::FormType::Flora:
			case RE::FormType::Grass:
				return kPlant;
			case RE::FormType::Book:
			case RE::FormType::Scroll:
			case RE::FormType::Note:
				return kBook;
			case RE::FormType::AlchemyItem:
			case RE::FormType::Ingredient:
				return kFood;
			case RE::FormType::Misc:
			case RE::FormType::SoulGem:
			case RE::FormType::KeyMaster:
				return kClutter;
			case RE::FormType::Light:
				return static_cast<const RE::TESObjectLIGH*>(base)->CanBeCarried() ? kClutter : kFixed;
			case RE::FormType::Weapon:
			case RE::FormType::Ammo:
			case RE::FormType::Armor:
				return kArms;
			default:
				return kNotRead;  // people, things in flight, hazards
			}
		}

		float HalfFloat(std::uint16_t a_h);

		// Reads one shape's triangles into metres. Dense ones (a loaf of ten thousand triangles) are
		// thinned: corners less than a centimetre or so apart become one.
		bool ReadShape(RE::BSGeometry* a_geom, const Vec3& a_middle, float a_reach, ShapeRead& a_out)
		{
			auto*       shape = a_geom->AsTriShape();
			const auto& runtime = a_geom->GetGeometryRuntimeData();
			const auto* buffer = runtime.rendererData;
			if (!shape || !buffer || !buffer->rawVertexData || !buffer->rawIndexData) {
				return false;
			}
			const int points = shape->GetTrishapeRuntimeData().vertexCount, triangles = shape->GetTrishapeRuntimeData().triangleCount;
			std::uint64_t desc = 0;
			std::memcpy(&desc, &buffer->vertexDesc, sizeof(desc));
			const std::uint32_t stride = (desc & 0xF) * 4;
			const std::uint32_t uv = buffer->vertexDesc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_TEXCOORD0);
			const bool          whole = uv >= 16 || uv == 0;
			if (points <= 0 || triangles <= 0 || stride < 8) {
				return false;
			}
			const auto& world = a_geom->world;
			std::vector<Vec3> at(static_cast<std::size_t>(points));
			const float       radius = a_geom->worldBound.radius / kMetre;
			const float       grain = triangles > 1500 ? std::clamp(radius / 30.0f, 0.008f, 0.03f) : 0.0f;
			for (int k = 0; k < points; ++k) {
				const auto*  from = buffer->rawVertexData + static_cast<std::size_t>(k) * stride;
				RE::NiPoint3 p;
				if (whole) {
					std::memcpy(&p, from, 12);
				} else {
					std::uint16_t h[3];
					std::memcpy(h, from, 6);
					p = { HalfFloat(h[0]), HalfFloat(h[1]), HalfFloat(h[2]) };
				}
				at[static_cast<std::size_t>(k)] = FromWorld(world * p);
			}
			// Thinning: the corners that fall into one box of a lattice become one corner, in the middle of
			// where they were. (Until 0.9.10 it was put in the middle of the box: a finely made flat floor or
			// table top became small steps, many too steep to lie on, and liquid fell through them.)
			std::vector<std::uint32_t> one;
			if (grain > 0) {
				std::unordered_map<std::uint64_t, std::uint32_t> boxes;
				std::vector<Vec3>                                sum;
				std::vector<std::uint32_t>                       count;
				one.resize(at.size());
				for (std::size_t k = 0; k < at.size(); ++k) {
					const Vec3& v = at[k];
					if (!std::isfinite(v.x + v.y + v.z) || std::abs(v.x) > 1e6f || std::abs(v.y) > 1e6f || std::abs(v.z) > 1e6f) {
						one[k] = 0xFFFFFFFF;
						continue;
					}
					const auto key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(v.x / grain))) & 0x1FFFFF) << 42) |
					                 (static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(v.y / grain))) & 0x1FFFFF) << 21) |
					                 (static_cast<std::uint64_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(v.z / grain))) & 0x1FFFFF));
					const auto [it, fresh] = boxes.try_emplace(key, static_cast<std::uint32_t>(sum.size()));
					if (fresh) {
						sum.push_back({});
						count.push_back(0);
					}
					sum[it->second] = sum[it->second] + v;
					++count[it->second];
					one[k] = it->second;
				}
				for (std::size_t k = 0; k < at.size(); ++k) {
					if (one[k] != 0xFFFFFFFF) {
						at[k] = sum[one[k]] * (1.0f / static_cast<float>(count[one[k]]));
					}
				}
			}
			a_out.part = false;
			const float within = a_reach + 3.0f;
			a_out.corners.reserve(static_cast<std::size_t>(triangles) * 3);
			for (int t = 0; t < triangles; ++t) {
				const std::uint16_t* i = buffer->rawIndexData + static_cast<std::size_t>(t) * 3;
				if (i[0] >= points || i[1] >= points || i[2] >= points) {
					continue;
				}
				const Vec3 &a = at[i[0]], &b = at[i[1]], &c = at[i[2]];
				if (!std::isfinite(a.x + a.y + a.z + b.x + b.y + b.z + c.x + c.y + c.z)) {
					continue;
				}
				if (grain > 0 && (one[i[0]] == one[i[1]] || one[i[0]] == one[i[2]] || one[i[1]] == one[i[2]])) {
					continue;  // thinned to nothing
				}
				const Vec3  middle = (a + b + c) * (1.0f / 3.0f);
				const float size = (std::max)({ Length(a - middle), Length(b - middle), Length(c - middle) });
				if (Length(middle - a_middle) - size > within) {
					a_out.part = true;  // too far off to matter now
					continue;
				}
				a_out.corners.push_back(a);
				a_out.corners.push_back(b);
				a_out.corners.push_back(c);
			}
			a_out.buffer = buffer;
			a_out.at = world.translate;
			a_out.turn = world.rotate;
			a_out.scale = world.scale;
			a_out.around = a_middle;
			return true;
		}

		// Every shape in a cell, as the probe walked them (0.9.7 left out whole branches by how far off they
		// were, and the cell itself counted as far off: nothing was read at all). Only a shape's own size
		// and place are gone by.
		void WalkShapes(RE::NiAVObject* a_object, const Vec3& a_middle, float a_reach, const std::function<void(RE::BSGeometry*)>& a_do)
		{
			if (!a_object) {
				return;
			}
			RE::BSVisit::TraverseScenegraphGeometries(a_object, [&](RE::BSGeometry* a_geom) {
				++g_shapeStats.met;
				if (!a_geom->GetAppCulled() && Length(FromWorld(a_geom->worldBound.center) - a_middle) - a_geom->worldBound.radius / kMetre <= a_reach) {
					a_do(a_geom);
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
		}

		void ReadScenery(RE::Actor* a_player, const TestPlace& a_place, const Menu::Settings& a_set)
		{
			// A Scene that was being made is taken when it is done.
			if (g_sceneMaking.valid() && g_sceneMaking.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
				auto made = g_sceneMaking.get();
				if (g_sceneMakingEpoch != g_sceneEpoch) {
					return;  // it was made of shapes counted from another place: not used
				}
				g_scene = std::move(made);
				++g_shapeStats.made;
				if (g_shapeStats.made <= 3 || g_shapeStats.made % 50 == 0) {
					SKSE::log::info("shapes: scene {} made in {:.0f} ms: {} triangles of {} shapes (fixed {}, plants {}, books {}, food {}, clutter {}, arms {})", g_shapeStats.made, g_sceneMakeMs.load(), g_scene ? g_scene->Count() : 0, g_shapeStats.kept,
						g_shapeStats.byKind[0], g_shapeStats.byKind[1], g_shapeStats.byKind[2], g_shapeStats.byKind[3], g_shapeStats.byKind[4], g_shapeStats.byKind[5]);
				}
			}
			if (a_set.shapes < 0.5f) {
				if (!g_shapes.empty() || g_scene) {
					g_shapes.clear();
					g_scene.reset();
				}
				return;
			}
			if (++g_shapePass < g_shapeNext) {
				return;
			}
			const auto  start = std::chrono::steady_clock::now();
			const float reach = std::clamp(a_set.shapesReach, 4.0f, 16.0f);
			const Vec3  middle = a_place.middle;
			bool        wanted[6] = { true, a_set.shapesPlants >= 0.5f, false, false, false, false };
			if (a_set.shapesLoose >= 0.5f) {
				wanted[kBook] = a_set.looseBooks >= 0.5f;
				wanted[kFood] = a_set.looseFood >= 0.5f;
				wanted[kClutter] = a_set.looseClutter >= 0.5f;
				wanted[kArms] = a_set.looseArms >= 0.5f;
			}
			int  budget = g_scene ? 60000 : 150000;  // triangles read in one go: more while there is nothing yet
			bool more = false;
			std::unordered_set<std::uint32_t> boxed;  // the books made into a box in this pass
			++g_shapeStats.passes;
			const auto each = [&](RE::BSGeometry* a_geom) {
				const auto& runtime = a_geom->GetGeometryRuntimeData();
				if (runtime.skinInstance) {
					// People, and what moves with bones. But a book that can be read is such a mesh as well (its
					// bones open it), and so no book was ever among the shapes: strings went through them. A
					// book lying shut is a box: the one its record gives, where its node stands.
					if (!wanted[kBook]) {
						return;
					}
					RE::NiAVObject* root = a_geom;
					while (root && !root->GetUserData()) {
						root = root->parent;
					}
					auto* ref = root ? root->GetUserData() : nullptr;
					auto* base = ref ? ref->GetBaseObject() : nullptr;
					if (!base || base->GetFormType() != RE::FormType::Book) {
						return;
					}
					const auto& w = root->world;
					if (const auto had = g_shapes.find(a_geom); had != g_shapes.end()) {
						const auto& have = *had->second;
						bool        same = have.scale == w.scale && (have.at - w.translate).SqrLength() < 0.25f;
						for (int r = 0; r < 3 && same; ++r) {
							for (int c = 0; c < 3 && same; ++c) {
								same = std::abs(have.turn.entry[r][c] - w.rotate.entry[r][c]) < 0.002f;
							}
						}
						if (same) {
							const_cast<ShapeRead&>(have).seen = g_shapePass;
							boxed.insert(ref->GetFormID());
							return;
						}
						g_shapesMoved += 1;
						g_shapes.erase(had);
						g_shapesChanged = true;
					}
					if (!boxed.insert(ref->GetFormID()).second) {
						return;  // its cover has made the box; this is its pages
					}
					const auto low = ref->GetBoundMin(), high = ref->GetBoundMax();
					if (!(high.x - low.x > 1.0f && high.y - low.y > 1.0f && high.z - low.z > 0.2f) || Length(FromWorld(w.translate) - middle) > reach) {
						return;
					}
					Vec3 corner[8];
					for (int k = 0; k < 8; ++k) {
						const RE::NiPoint3 local{ k & 1 ? high.x : low.x, k & 2 ? high.y : low.y, k & 4 ? high.z : low.z };
						corner[k] = FromWorld(w.rotate * (local * w.scale) + w.translate);
					}
					auto read = std::make_shared<ShapeRead>();
					read->kind = kBook;
					read->owner = ref->GetFormID();
					read->at = w.translate;
					read->turn = w.rotate;
					read->scale = w.scale;
					read->seen = g_shapePass;
					read->around = FromWorld(w.translate);
					static constexpr int sides[12][3] = { { 0, 2, 3 }, { 0, 3, 1 }, { 4, 5, 7 }, { 4, 7, 6 }, { 0, 1, 5 }, { 0, 5, 4 }, { 2, 6, 7 }, { 2, 7, 3 }, { 0, 4, 6 }, { 0, 6, 2 }, { 1, 3, 7 }, { 1, 7, 5 } };
					for (const auto& t : sides) {
						for (const int k : t) {
							read->corners.push_back(corner[k]);
						}
					}
					++g_shapeStats.read;
					g_shapeStats.readTriangles += 12;
					g_shapes[a_geom] = std::move(read);
					g_shapesChanged = true;
					return;
				}
				const auto it = g_shapes.find(a_geom);
				if (it != g_shapes.end()) {
					const auto& have = *it->second;
					const auto& w = a_geom->world;
					bool        same = have.buffer == runtime.rendererData && have.scale == w.scale && (have.at - w.translate).SqrLength() < 0.25f && wanted[have.kind] && (!have.softModel || have.soft == (a_set.shapesSoft >= 0.5f));
					for (int r = 0; r < 3 && same; ++r) {
						for (int c = 0; c < 3 && same; ++c) {
							same = std::abs(have.turn.entry[r][c] - w.rotate.entry[r][c]) < 0.002f;
						}
					}
					if (same && !(have.part && Length(have.around - middle) > 2.5f)) {
						const_cast<ShapeRead&>(have).seen = g_shapePass;  // only this thread reads that
						return;
					}
					if (budget <= 0) {
						const_cast<ShapeRead&>(have).seen = g_shapePass;  // as it was, until there is time to read it again
						more = true;
						return;
					}
					g_shapesMoved += !same;
					g_shapes.erase(it);
					g_shapesChanged = true;
				}
				if (budget <= 0) {
					more = true;
					return;
				}
				// Not what nothing can lie on: light and glow, haze and fog, fire, water, markers, and this
				// mod's own liquid.
				const char* shader = runtime.shaderProperty && runtime.shaderProperty->GetRTTI() ? runtime.shaderProperty->GetRTTI()->GetName() : "";
				bool        out = !shader || std::strstr(shader, "Effect") || std::strstr(shader, "Particle") || std::strstr(shader, "Sky") || std::strstr(shader, "Water") || std::strstr(shader, "Grass") || std::strstr(shader, "DistantTree");
				for (const RE::NiAVObject* up = a_geom; up && !out; up = up->parent) {
					const char* name = up->name.c_str();
					out = name && (std::strstr(name, "Viscous") || std::strstr(name, "Marker") || std::strstr(name, "ParticleLight") || std::strncmp(name, "FX", 2) == 0);  // FX: mist, cobwebs, beams of light
				}
				auto read = std::make_shared<ShapeRead>();
				bool soft = false;
				read->kind = out ? kNotRead : KindOf(a_geom, read->owner, soft);
				read->softModel = soft;
				read->soft = soft && a_set.shapesSoft >= 0.5f;
				read->seen = g_shapePass;
				if (read->kind == kNotRead || !wanted[read->kind]) {
					return;
				}
				if (!ReadShape(a_geom, middle, reach, *read)) {
					++g_shapeStats.notReadable;
					return;
				}
				budget -= static_cast<int>(a_geom->AsTriShape()->GetTrishapeRuntimeData().triangleCount);
				++g_shapeStats.read;
				g_shapeStats.readTriangles += read->corners.size() / 3;
				g_shapes[a_geom] = std::move(read);
				g_shapesChanged = true;
			};
			const auto cellOf = [&](RE::TESObjectCELL* a_cell) {
				auto* data = a_cell && a_cell->IsAttached() ? a_cell->GetRuntimeData().loadedData : nullptr;
				if (data && data->cell3D) {
					++g_shapeStats.cells;
					WalkShapes(data->cell3D.get(), middle, reach, each);
				}
			};
			auto* cell = a_player->GetParentCell();
			auto* tes = RE::TES::GetSingleton();
			if (cell && cell->IsInteriorCell()) {
				cellOf(cell);
			} else if (tes && tes->gridCells) {
				for (std::uint32_t x = 0; x < tes->gridCells->length; ++x) {
					for (std::uint32_t y = 0; y < tes->gridCells->length; ++y) {
						cellOf(tes->gridCells->GetCell(x, y));
					}
				}
			}
			// What was not met this time is gone: taken, hidden, unloaded, or out of reach now.
			for (auto it = g_shapes.begin(); it != g_shapes.end();) {
				if (it->second->seen != g_shapePass) {
					g_shapesMoved += Length((it->second->corners.empty() ? it->second->around : it->second->corners[0]) - middle) < reach;
					it = g_shapes.erase(it);
					g_shapesChanged = true;
				} else {
					++it;
				}
			}
			g_shapeNext = g_shapePass + (more ? 2 : 20);
			if (g_shapeStats.passes <= 2 || (g_shapes.empty() && g_shapeStats.passes % 200 == 0)) {
				SKSE::log::info("shapes: pass {}: {} cells walked, {} shapes met so far, {} kept now, {} read so far ({} could not be), {}", g_shapeStats.passes, g_shapeStats.cells, g_shapeStats.met, g_shapes.size(), g_shapeStats.read, g_shapeStats.notReadable,
					cell ? (cell->IsInteriorCell() ? "inside" : "outside") : "no cell");
			}
			// A new Scene from all of them, beside the game. One at a time.
			if (g_shapesChanged && !g_sceneMaking.valid()) {
				g_shapesChanged = false;
				g_sceneMakingEpoch = g_sceneEpoch;
				std::vector<std::shared_ptr<const ShapeRead>> all;
				all.reserve(g_shapes.size());
				std::fill(std::begin(g_shapeStats.byKind), std::end(g_shapeStats.byKind), 0);
				for (const auto& [geom, read] : g_shapes) {
					all.push_back(read);
					++g_shapeStats.byKind[read->kind];
				}
				g_shapeStats.kept = all.size();
				g_sceneMaking = std::async(std::launch::async, [all = std::move(all), middle, reach, moved = g_shapesMoved]() -> std::shared_ptr<const Scene> {
					const auto began = std::chrono::steady_clock::now();
					auto       scene = std::make_shared<Scene>();
					for (const auto& read : all) {
						for (std::size_t k = 0; k + 2 < read->corners.size(); k += 3) {
							scene->Add(read->corners[k], read->corners[k + 1], read->corners[k + 2], read->owner, read->kind >= kBook, read->soft);
						}
					}
					scene->middle = middle;
					scene->reach = reach + 2.5f;  // a part-read shape is read again before he has gone that far
					scene->moved = moved;
					scene->things = static_cast<int>(all.size());
					scene->Build();
					g_sceneMakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
					return scene;
				});
			}
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			g_shapeStats.readMs += ms;
			g_shapeStats.worstMs = (std::max)(g_shapeStats.worstMs, ms);
		}

		bool g_rayHeights = true;  // the game's rays find the heights for the puddles (not with the shapes read)

		void LookAtGround(RE::Actor* a_player, const TestPlace& a_place, float a_size)
		{
			g_look.Wide(a_size);
			g_test.ground.Wide(a_size);
			g_test.upper.Wide(a_size);
			if (!g_rayHeights && !g_sweep && g_test.ground.waiting.empty()) {
				return;  // all of it comes from the shapes
			}
			++g_lookNow;
			g_look.Centre(a_place.middle, a_place.floor);
			auto* cell = a_player->GetParentCell();
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world) {
				return;
			}
			constexpr int kRays = 384;  // a frame
			int           left = g_rayHeights ? kRays : 64;  // with the shapes read: only where they had nothing under liquid that came down
			// a_else: the height to take when the place can't be looked at for half a second running: that
			// of the puddle beside it.
			const auto look = [&](float a_x, float a_y, float a_top, float a_else = Ground::kUnknown) {
				if (g_look.Knows(a_x, a_y) && !g_test.ground.Knows(a_x, a_y)) {
					g_test.ground.Set(a_x, a_y, g_look.Own(a_x, a_y));  // looked at before the shapes were read: liquid waits there for it
				}
				if (left > 0 && !g_look.Knows(a_x, a_y)) {
					if (const auto it = g_lookLater.find(Spot(a_x, a_y)); it != g_lookLater.end() && it->second > g_lookNow) {
						return;
					}
					float height = a_place.floor;
					--left;
					if (LookDown(world, a_x, a_y, a_place.floor, a_top, height)) {
						g_look.Set(a_x, a_y, height);
						g_test.ground.Set(a_x, a_y, height);
						// And what stands between it and the next cell each way: a wall, a table leg, a candle.
						if (height > 0.5f * Ground::kNone) {
							const Vec3         here{ a_x, a_y, height + 0.03f };
							const std::uint8_t sides = static_cast<std::uint8_t>((Between(world, here, { a_x + Ground::kCell, a_y, here.z }) || Between(world, { a_x + Ground::kCell, a_y, here.z }, here) ? 1 : 0) |
								(Between(world, here, { a_x, a_y + Ground::kCell, here.z }) || Between(world, { a_x, a_y + Ground::kCell, here.z }, here) ? 2 : 0));  // both ways: from inside a post a ray sees nothing
							g_walls += sides != 0;
							g_look.SetWall(a_x, a_y, sides);
							g_test.ground.SetWall(a_x, a_y, sides);
						}
					} else if (auto& tries = g_lookTries[Spot(a_x, a_y)]; ++tries >= 3 && a_else > 0.5f * Ground::kUnknown) {
						g_look.Set(a_x, a_y, a_else);
						g_test.ground.Set(a_x, a_y, a_else);
						++g_lookGuessed;
					} else {
						g_lookLater[Spot(a_x, a_y)] = g_lookNow + 10;  // something in the way all the way down: asked again in a moment
					}
				}
			};
			{
				const RE::BSReadLockGuard hold(world->worldLock);
				// Under every piece in the air first, and where it will be in a twentieth of a second: one cell
				// each, so that all of them are served. Then the cells around, as far as the rays go, each
				// frame starting with another piece. (Nine cells for each piece in turn from the first: with
				// a hundred in the air the later ones had no ground under them when they came down.)
				const std::size_t n = g_test.pieces.size();
				const auto        lowOf = [&](const Thread& t, Vec3& a_low, Vec3& a_ahead) {
					if ((t.held[0] && t.pinned <= 0) || t.held[1] || t.pos.empty()) {
						return false;
					}
					const bool first = t.pos[0].z < t.pos.back().z;
					a_low = first ? t.pos[0] : t.pos.back();
					a_ahead = a_low + (first ? t.vel[0] : t.vel.back()) * 0.05f;
					return true;
				};
				// What waits for a look, because liquid came down there, before anything else.
				for (const auto& w : g_test.ground.waiting) {
					look(w.at.x, w.at.y, a_place.floor + 1.4f);
				}
				for (std::size_t k = 0; k < n && left > kRays / 3 && g_rayHeights; ++k) {
					Vec3 low, ahead;
					const auto& piece = g_test.pieces[(k + g_lookTurn) % n];
					if (lowOf(piece, low, ahead)) {
						const float top = (std::max)(a_place.floor + 1.4f, low.z + 0.25f);
						look(low.x, low.y, top);
						if (!g_sweep) {
							look(ahead.x, ahead.y, top);
						}
						// And under its other end and its middle: a long string comes down along its length.
						for (const std::size_t at : { piece.pos.size() / 2, low.z == piece.pos[0].z ? piece.pos.size() - 1 : std::size_t{ 0 } }) {
							const Vec3& p = piece.pos[at];
							look(p.x, p.y, (std::max)(a_place.floor + 1.4f, p.z + 0.25f));
						}
					}
				}
				// And what lies along the way of each piece, as the game would ask for an arrow: from its
				// first, middle and last point to where each will be in a twentieth of a second and a little
				// further. A floor or a table top found like that gives the ground its height there, in time.
				// Anything steeper is a face: the piece is told where it is and which way it faces, stops at
				// it and sticks. A point that lies against a face asks again each frame whether it is still there.
				if (g_sweep) {
					int rays = 480;
					const float scale = RE::bhkWorld::GetWorldScale();
					for (std::size_t p = 0; p < n && rays > 0; ++p) {
						auto&             t = g_test.pieces[(p + g_lookTurn) % n];
						const std::size_t points = t.pos.size();
						if (points == 0 || t.vel.size() != points || t.touch.size() != points) {
							continue;
						}
						const std::size_t at[3] = { 0, points / 2, points - 1 };
						for (int s = 0; s < 3 && rays > 0; ++s) {
							const std::size_t k = at[s];
							if ((s > 0 && k == at[s - 1]) || t.touch[k].shape >= 0 || (k == 0 && t.held[0]) || (k + 1 == points && t.held[1])) {
								continue;
							}
							auto&       w = t.walls[s];
							const float speed = Length(t.vel[k]);
							Vec3        from, to;
							if (speed > 0.3f) {
								const Vec3 way = t.vel[k] * (1.0f / speed);
								from = t.pos[k] - way * 0.01f;
								to = t.pos[k] + way * (0.06f * speed + 0.04f);
							} else if (w.left > 0) {
								from = t.pos[k] + w.normal * 0.03f;
								to = t.pos[k] - w.normal * 0.05f;
							} else {
								continue;
							}
							const auto      a = ToWorld(from), b = ToWorld(to);
							RE::bhkPickData pick;
							pick.rayInput.from = RE::hkVector4(a.x * scale, a.y * scale, a.z * scale, 0.0f);
							pick.rayInput.to = RE::hkVector4(b.x * scale, b.y * scale, b.z * scale, 0.0f);
							pick.rayInput.filterInfo.filter = static_cast<std::uint32_t>(g_pathRays ? RE::COL_LAYER::kPathPick : RE::COL_LAYER::kLOS);
							world->PickObject(pick);
							--rays;
							++g_sweeps;
							if (!pick.rayOutput.HasHit() || !(pick.rayOutput.hitFraction < 1.0f) || !IsWorld(pick.rayOutput.rootCollidable->GetCollisionLayer())) {
								continue;
							}
							float q[4];
							_mm_storeu_ps(q, pick.rayOutput.normal.quad);
							Vec3        facing{ q[0], q[1], q[2] };
							const float l = Length(facing);
							if (!(l > 1e-4f)) {
								continue;
							}
							facing = facing * (1.0f / l);
							if (Dot(facing, to - from) > 0) {
								facing = facing * -1.0f;  // towards where the piece comes from
							}
							const Vec3 hit = from + (to - from) * pick.rayOutput.hitFraction;
							if (facing.z > 0.7f) {
								++g_sweepFloors;
								if (g_rayHeights && !g_look.Knows(hit.x, hit.y)) {
									g_look.Set(hit.x, hit.y, hit.z);
									g_test.ground.Set(hit.x, hit.y, hit.z);
								}
							} else {
								++g_sweepWalls;
								w.at = hit;
								w.normal = facing;
								w.left = 0.5f;
							}
						}
					}
				}
				for (std::size_t k = 0; k < n && left > kRays / 4; ++k) {
					Vec3 low, ahead;
					if (lowOf(g_test.pieces[(k + g_lookTurn) % n], low, ahead)) {
						for (int c = 0; c < 9; ++c) {
							look(low.x + static_cast<float>(c % 3 - 1) * Ground::kCell, low.y + static_cast<float>(c / 3 - 1) * Ground::kCell, (std::max)(a_place.floor + 1.4f, low.z + 0.25f));
						}
					}
				}
				// Two cells out from every puddle: it only spreads on to ground that is known, so what is
				// known has to stay ahead of it, or its edge follows the squares of what was looked at.
				for (int k = 0; k < 96 && left > 0 && g_rayHeights; ++k) {
					float x = 0, y = 0;
					if (g_test.ground.WetPlace(g_lookTurn++, x, y) == 0) {
						break;
					}
					// From well above his feet, as before, so that a cell has the same height whoever asks: the
					// top of a table and not the floor under it. Higher only for a puddle that lies higher.
					const float top = (std::max)(a_place.floor + 1.4f, g_test.ground.Own(x, y) + 0.5f);
					for (int side = 0; side < 25; ++side) {
						look(x + static_cast<float>(side % 5 - 2) * Ground::kCell, y + static_cast<float>(side / 5 - 2) * Ground::kCell, top, std::abs(side % 5 - 2) <= 1 && std::abs(side / 5 - 2) <= 1 ? g_test.ground.Own(x, y) : Ground::kUnknown);
					}
				}
				// Where a surface ends between two cells, for the puddles drawn up to there: the rim of a
				// table, the foot of a post. Halved four times: to a quarter of a centimetre.
				auto& wants = g_test.ground.wants;
				while (g_rayHeights && !wants.empty() && left >= 4) {
					const auto  w = wants.back();
					wants.pop_back();
					const Vec3  step{ w.side == 0 ? Ground::kCell : 0.0f, w.side == 1 ? Ground::kCell : 0.0f, 0.0f };
					const float a = g_test.ground.Own(w.x, w.y), b = g_test.ground.Own(w.x + step.x, w.y + step.y);
					const float upper = (std::max)(a, b), lower = (std::min)(a, b);
					float       low = 0, high = 1;
					if (upper - lower > 0.1f) {
						for (int k = 0; k < 4; ++k) {
							const float t = 0.5f * (low + high);
							float       found = lower;
							--left;
							++g_rimRays;
							const bool hit = LookDown(world, w.x + step.x * t, w.y + step.y * t, a_place.floor, upper + 0.3f, found);
							const bool up = hit && std::abs(found - upper) < std::abs(found - lower);
							(up == (a > b) ? low : high) = t;
						}
					}
					g_test.ground.SetRim(w.x, w.y, w.side, 0.5f * (low + high));
					++g_rims;
				}
			}
			// Each height found went to both. All of them again only when the test's own has fewer: it was
			// started again, or the two squares were not in the same place for a frame.
			if (g_rayHeights && g_test.ground.known < g_look.known) {
				g_test.ground.Take(g_look.firstX, g_look.firstY, g_look.Heights(), g_look.Walls());
			}
			if (g_lookLater.size() > 20000) {
				g_lookTries.clear();
				g_lookLater.clear();
			}
		}

		// What carries the first-person arms over to his body: they stand to his chest there as they stand to
		// the chest of their own skeleton. So his body's arms are held as he sees them, without being
		// pulled off his shoulders, and move with his body only. False: the skeletons share no chest bone.
		// That carrying is taken in his own frame (where he stands, which way he faces) and followed slowly
		// (a_step): his chest sways, twists and bobs with every breath and stride, and the chest of the
		// first-person skeleton moves in its own way, so taken afresh each frame the two shook his arms
		// about while the arms he sees held still. What is left for the liquid is how the arms he sees
		// move, and how he himself moves.
		float             g_armFollow = 0.35f;  // s: how slowly (a setting)
		float             g_armBlend = 0;       // 0 his arms as his body holds them .. 1 as the first-person arms: goes over in a quarter of a second
		Clock::time_point g_armBlendAt;
		bool              g_armBack = false;    // this frame his arms are on their way back to his body's own pose
		std::uint64_t     g_armStale = 0;       // frames the first-person skeleton was not where he is
		RE::NiTransform   g_armHold;
		bool              g_armHoldSet = false;
		Clock::time_point g_armHoldAt;
		bool ArmCarry(const BodyReader::Ready& a_ready, RE::NiTransform& a_out, bool a_step)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* own = player ? player->Get3D(false) : nullptr;
			if (!own || g_armFor != &a_ready || g_armRef < 0 || !g_armRefFp || static_cast<std::size_t>(g_armRef) >= a_ready.nodes.size()) {
				return false;
			}
			const auto  back = own->world.Invert();
			const auto& chest = a_ready.nodes[static_cast<std::size_t>(g_armRef)]->world;
			if (!a_step && g_armBack) {
				// On the way back to his body's own pose (third person again): the first-person skeleton is no
				// longer moved along with him, so it is taken as it stands to its own chest, nothing followed.
				a_out = chest * g_armRefFp->world.Invert();
				return true;
			}
			if (a_step) {
				// The first-person skeleton is only where he is while he looks through his own eyes, and for a
				// frame or more after a change of view it still stands where he last did so: metres away, or
				// facing another way. Taken like that and then followed slowly (0.9.34 to 0.9.40), his arms
				// were off by that for half a second: strands were thrown across the room. Not used until the
				// two chests are near each other and face much the same way.
				const auto& theirs = g_armRefFp->world;
				float       facing = 0;
				for (int j = 0; j < 3; ++j) {
					for (int k = 0; k < 3; ++k) {
						facing += chest.rotate.entry[j][k] * theirs.rotate.entry[j][k];
					}
				}
				if (chest.translate.GetDistance(theirs.translate) > 2.0f * kMetre || facing < 0) {
					g_armHoldSet = false;
					++g_armStale;
					return false;
				}
				const RE::NiTransform want = (back * chest) * (back * theirs).Invert();
				const auto            now = Clock::now();
				const float           gone = std::chrono::duration<float>(now - g_armHoldAt).count();
				float                 alike = 0;
				for (int j = 0; j < 3; ++j) {
					for (int k = 0; k < 3; ++k) {
						alike += want.rotate.entry[j][k] * g_armHold.rotate.entry[j][k];
					}
				}
				// A step too big to be sway (over 20 cm, or 25 degrees) is taken at once, not followed.
				if (!g_armHoldSet || gone > 0.5f || gone < 0 || want.translate.GetDistance(g_armHold.translate) > 0.2f * kMetre || alike < 2.81f) {
					g_armHold = want;
				} else {
					const float k = g_armFollow > 0.01f ? 1 - std::exp(-gone / g_armFollow) : 1.0f;
					g_armHold.translate += (want.translate - g_armHold.translate) * k;
					g_armHold.scale += (want.scale - g_armHold.scale) * k;
					RE::NiPoint3 row[3];
					for (int j = 0; j < 3; ++j) {
						row[j] = { g_armHold.rotate.entry[j][0] + (want.rotate.entry[j][0] - g_armHold.rotate.entry[j][0]) * k,
							g_armHold.rotate.entry[j][1] + (want.rotate.entry[j][1] - g_armHold.rotate.entry[j][1]) * k,
							g_armHold.rotate.entry[j][2] + (want.rotate.entry[j][2] - g_armHold.rotate.entry[j][2]) * k };
					}
					// a turn again: three rows of length one, square to each other
					const float l0 = row[0].Length();
					RE::NiPoint3 r0 = l0 > 1e-6f ? row[0] / l0 : RE::NiPoint3{ 1, 0, 0 };
					RE::NiPoint3 r1 = row[1] - r0 * r0.Dot(row[1]);
					const float  l1 = r1.Length();
					if (l1 > 1e-6f) {
						r1 = r1 / l1;
						const RE::NiPoint3 r2 = r0.Cross(r1);
						const RE::NiPoint3 rows[3] = { r0, r1, r2 };
						for (int j = 0; j < 3; ++j) {
							g_armHold.rotate.entry[j][0] = rows[j].x;
							g_armHold.rotate.entry[j][1] = rows[j].y;
							g_armHold.rotate.entry[j][2] = rows[j].z;
						}
					} else {
						g_armHold.rotate = want.rotate;
					}
				}
				g_armHoldSet = true;
				g_armHoldAt = now;
			}
			if (!g_armHoldSet) {
				return false;
			}
			a_out = own->world * g_armHold * back;
			return true;
		}
		// Where a bone of his body is for the liquid: an arm bone carried over (a_carry), any other its own.
		// a_part: how far it has gone over from the one to the other (a change of view takes a quarter of a second,
		// so that what lies on his arms is carried across and not thrown).
		RE::NiTransform ArmSim(const BodyReader::Ready& a_ready, std::size_t a_bone, const RE::NiTransform* a_carry, float a_part = 1.0f)
		{
			const auto& own = a_ready.nodes[a_bone]->world;
			if (!a_carry || a_part <= 0 || g_armFor != &a_ready || a_bone >= g_armFrom.size() || !g_armFrom[a_bone]) {
				return own;
			}
			const RE::NiTransform there = *a_carry * ArmWorld(a_ready, a_bone, true);
			if (a_part >= 1) {
				return there;
			}
			const float     s = a_part * a_part * (3 - 2 * a_part);
			RE::NiTransform out;
			out.translate = own.translate + (there.translate - own.translate) * s;
			out.scale = own.scale + (there.scale - own.scale) * s;
			RE::NiPoint3 row[3];
			for (int j = 0; j < 3; ++j) {
				row[j] = { own.rotate.entry[j][0] + (there.rotate.entry[j][0] - own.rotate.entry[j][0]) * s, own.rotate.entry[j][1] + (there.rotate.entry[j][1] - own.rotate.entry[j][1]) * s,
					own.rotate.entry[j][2] + (there.rotate.entry[j][2] - own.rotate.entry[j][2]) * s };
			}
			const float        l0 = row[0].Length();
			const RE::NiPoint3 r0 = l0 > 1e-6f ? row[0] / l0 : RE::NiPoint3{ 1, 0, 0 };
			RE::NiPoint3       r1 = row[1] - r0 * r0.Dot(row[1]);
			const float        l1 = r1.Length();
			if (l0 <= 1e-6f || l1 <= 1e-6f) {  // the two face opposite ways: no half way between them
				out.rotate = s < 0.5f ? own.rotate : there.rotate;
				return out;
			}
			r1 = r1 / l1;
			const RE::NiPoint3 rows[3] = { r0, r1, r0.Cross(r1) };
			for (int j = 0; j < 3; ++j) {
				out.rotate.entry[j][0] = rows[j].x;
				out.rotate.entry[j][1] = rows[j].y;
				out.rotate.entry[j][2] = rows[j].z;
			}
			return out;
		}

		// Puts a figure where his bones are now. a_still: it has not come from anywhere.
		void PoseBody(BodyReader::Ready& a_body, Figure& a_figure, RE::NiAVObject* a_root, bool a_still)
		{
			static std::vector<std::uint32_t> changed;
			BodyReader::Follow(a_body, g_who, g_geom.load(), changed);
			a_figure.before = a_figure.now;
			// First person: his arms are where the game draws them then, not where his hidden body holds them,
			// so that liquid runs down them, hangs from them and lands on them as he sees them.
			auto*      player = RE::PlayerCharacter::GetSingleton();
			auto*      arms = player ? player->Get3D(true) : nullptr;
			const bool posed = g_armsWant && arms && g_armNode && g_armNode->parent == arms;
			RE::NiTransform carry;
			bool            placed = false;
			if (posed) {
				// His body's arms are held as the first-person arms are (see ArmCarry), so the liquid on them
				// is not thrown about by what his hidden body does with its arms. Which way is down on them
				// is taken from the arms he sees.
				ArmMap(a_body, arms);
				placed = ArmCarry(a_body, carry, &a_figure == &g_test.figure);
				// The shoulders must be near each other, or the skeletons do not fit and his arms would be pulled
				// off him. Looked at once: where the shoulder sits does not change, and looking every frame at
				// a bone further down (0.9.31 took a hand) switched this off and on as his hidden arms swung.
				if (placed && g_armFit < 0) {
					const auto  i = static_cast<std::size_t>((std::max)(0, g_armShoulder));
					const float apart = g_armShoulder >= 0 ? (carry * g_armFrom[i]->world).translate.GetDistance(a_body.nodes[i]->world.translate) / kMetre : 0.0f;
					g_armFit = apart <= 0.3f;
					SKSE::log::info("first person: the first-person shoulder lies {:.0f} cm from his body's: his arms are {}", apart * 100, g_armFit ? "held as the game draws them" : "left where his body holds them (the two skeletons do not fit on each other)");
				}
				placed = placed && g_armFit == 1;
				a_figure.leanOf = g_armLead;
				a_figure.lean.assign(a_body.nodes.size() * 9, 0.0f);
				for (std::size_t i = 0; i < a_body.nodes.size(); ++i) {
					const auto turn = g_armFrom[i] ? ArmSim(a_body, i, placed ? &carry : nullptr).rotate * ArmWorld(a_body, i, true).rotate.Transpose() : RE::NiMatrix3();
					for (int j = 0; j < 3; ++j) {
						for (int k = 0; k < 3; ++k) {
							a_figure.lean[i * 9 + static_cast<std::size_t>(j * 3 + k)] = turn.entry[j][k];
						}
					}
				}
			} else {
				a_figure.lean.clear();
				a_figure.leanOf.clear();
			}
			float part = placed ? 1.0f : 0.0f;
			if (&a_figure == &g_test.figure) {
				// They go over from the one to the other in a quarter of a second, not within a frame.
				const auto  at = Clock::now();
				const float gone = std::clamp(std::chrono::duration<float>(at - g_armBlendAt).count(), 0.0f, 0.1f);
				g_armBlendAt = at;
				g_armBlend = placed ? (std::min)(1.0f, g_armBlend + gone / 0.25f) : (std::max)(0.0f, g_armBlend - gone / 0.25f);
				g_armBack = !placed && g_armBlend > 0;
				if (g_armBack) {
					// on the way back: still carried, while the first-person arms are there to ask
					if (!(arms && g_armRootFor == arms && g_armFit == 1 && ArmCarry(a_body, carry, false))) {
						g_armBlend = 0;
						g_armBack = false;
					}
				}
				part = g_armBlend;
				if (part <= 0 && !posed) {
					g_armHoldSet = false;  // taken afresh when he next looks through his own eyes
				}
				if ((part > 0) != g_armsPlaced) {
					SKSE::log::info("first person: his body's arms are now held {} for the liquid ({} frames so far the first-person skeleton was not where he is)", part > 0 ? "as the arms the game draws" : "as his body holds them", g_armStale);
				}
				g_armsPlaced = part > 0;
			}
			for (std::size_t i = 0; i < a_body.nodes.size(); ++i) {
				const auto  world = ArmSim(a_body, i, part > 0 ? &carry : nullptr, part);
				auto&       bone = a_figure.now[i];
				bone.at = FromWorld(world.translate);
				bone.scale = world.scale;
				for (int j = 0; j < 3; ++j) {
					for (int k = 0; k < 3; ++k) {
						bone.turn.m[j][k] = world.rotate.entry[j][k];
					}
				}
			}
			a_figure.gone = a_body.gone;
			const int held = HoldFace(a_body.body, a_figure.now);
			g_held = (std::max)(g_held, held);
			if (a_still) {
				a_figure.before = a_figure.now;
			}
			for (const auto i : changed) {
				a_figure.before[i] = a_figure.now[i];  // another bone: it did not travel from there to here
			}
			if (&a_figure == &g_test.figure && posed != g_armsPosed) {
				g_armsPosed = posed;
				SKSE::log::info("first person: on his arms, down is now taken from {}", posed ? "the arms the game draws" : "his body");
			}
			BodyReader::FollowFaces(a_body, a_figure.rest);
		}

		// His body, where its bones are now. False while there is no body yet.
		bool PlaceBody(RE::NiAVObject* a_root, bool a_empty, bool& a_fresh, const Menu::Settings& a_set)
		{
			// Here and not in his update: that stops during scenes.
			const bool again = Menu::RereadWanted();
			if (again) {
				BodyReader::Forget();
			}
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				FindPeople(player, a_set.partner, again, static_cast<int>(a_set.peopleMost), a_set.peopleReach, a_set.peopleKeep);
				// Which liquid for whom: new races around him are noted, and the test takes his own liquid.
				Who::Look(player);
				static int turn = 0;
				if (turn++ % 30 == 0) {
					g_whoHim = Who::For(player);
					if (!g_sceneMode) {
						Menu::SetGiverLiquid(g_whoHim.liquid, false);
					}
				}
			}
			People(a_root);
			BodyReader::Inner(g_inner);
			BodyReader::Check(g_who, g_geom.load());
			BodyReader::Warm(g_comers, g_geom.load());
			if (g_next) {
				if (g_test.figure.body == &g_next->body) {  // the last update has moved the liquid over
					g_body = g_next;
					g_bones.clear();
				}
				g_next.reset();  // or it did not run, and this is tried again
			}
			auto latest = BodyReader::Latest();
			if (!latest) {
				return false;
			}
			// With no liquid about there is nothing to move over, so it can be done at once.
			a_fresh = !g_body || (g_body->serial != latest->serial && a_empty);
			if (a_fresh) {
				if (g_body) {
					g_test.NewBody(g_body->body, latest->body);
				} else {
					g_test.Restart();
				}
				g_body = latest;
				g_bones.clear();
				g_test.figure.body = &g_body->body;
				g_test.figure.rest = g_body->body.rest;
				g_test.figure.now.assign(g_body->nodes.size(), {});
			}
			PoseBody(*g_body, g_test.figure, a_root, a_fresh || g_test.pieces.empty());
			if (g_body->serial != latest->serial) {
				// He put something on or took it off. This frame is still drawn on the old body; the liquid
				// finds its place on the new one beside the game, which takes a while when there is much.
				g_next = latest;
				g_nextFigure.body = &latest->body;
				g_nextFigure.rest = latest->body.rest;
				g_nextFigure.now.assign(latest->nodes.size(), {});
				PoseBody(*latest, g_nextFigure, a_root, true);
			}
			return true;
		}

		// The bones along a shaft, from its tip back. People and most creatures (More Nasty Critters) have the
		// same ones; a few creatures only the first and the base.
		constexpr const char* kTips[] = { "NPC Genitals06 [Gen06]", "NPC Genitals05 [Gen05]", "NPC Genitals04 [Gen04]", "NPC Genitals03 [Gen03]", "NPC Genitals02 [Gen02]",
			"NPC Genitals01 [Gen01]", "NPC GenitalsBase [GenBase]" };
		RE::NiAVObject* Bone(RE::NiAVObject* a_root, const char* a_name);
		Vec3            FromWorld(const RE::NiPoint3& a_p);
		RE::NiAVObject* Bone(RE::NiAVObject* a_root, const char* a_name)
		{
			for (const auto& [name, node] : g_bones) {
				if (name == a_name) {
					return node.get();
				}
			}
			g_bones.emplace_back(a_name, RE::NiPointer<RE::NiAVObject>(a_root->GetObjectByName(a_name)));
			return g_bones.back().second.get();
		}

		TestPlace Places(RE::NiAVObject* a_root, const Menu::Settings& a_set)
		{
			const auto& turn = a_root->world.rotate.entry;
			const RE::NiPoint3 front{ turn[0][1], turn[1][1], turn[2][1] };
			const auto         base = a_root->world.translate;
			const auto         ahead = front * (a_set.distance * kMetre);
			const float        above = base.z + 128.0f * a_root->world.scale + a_set.height * kMetre;
			const auto         bone = [&](const char* a_name) { return Bone(a_root, a_name); };
			const auto         at = [&](const char* a_name, const RE::NiPoint3& a_else) {
				auto* node = bone(a_name);
				return node ? node->world.translate : a_else;
			};
			const auto raised = [&](RE::NiPoint3 a_p, float a_z) {
				a_p.z = a_z;
				return FromWorld(a_p);
			};

			TestPlace p;
			p.right = FromWorld(g_hands[0]->world.translate + ahead);
			p.left = FromWorld(g_hands[1]->world.translate + ahead);
			p.above = raised(base + ahead, above);
			p.forward = { front.x, front.y, front.z };
			p.floor = FromWorld(base).z;

			if (!UsesBody(a_set.test.kind)) {
				return p;
			}
			// The hand's own bone sits in the wrist, so aim at its back, near the knuckles. From
			// outside and a little above: from straight above, the forearm would catch it.
			const auto wrist = g_hands[0]->world.translate;
			const auto knuckles = at("NPC R Finger20 [RF20]", wrist);
			const auto hand = wrist + (knuckles - wrist) * 0.7f;
			auto       away = hand - at("NPC Pelvis [Pelv]", base);
			away.z = 0;
			const float reach_ = away.Length();
			away = reach_ > 1.0f ? away / reach_ : front;
			away.z = 0.6f;
			away /= away.Length();
			p.hand = FromWorld(hand + away * 12.0f);
			p.handWay = { -away.x, -away.y, -away.z };
			const auto head = at("NPC Head [Head]", base + RE::NiPoint3{ 0, 0, 120 });
			const auto neck = at("NPC Neck [Neck]", head);
			const auto right = at("NPC R UpperArm [RUar]", neck), left = at("NPC L UpperArm [LUar]", neck);
			p.row = { raised(head, above), raised(neck + (right - neck) * 0.55f, above), raised(neck + (left - neck) * 0.55f, above),
				raised(neck + (right - neck) * 1.0f, above), raised(neck + (left - neck) * 1.0f, above) };
			p.middle = FromWorld(at("NPC Pelvis [Pelv]", base + RE::NiPoint3{ 0, 0, 68 }));
			if (a_set.test.kind == TestKind::kRain) {
				p.above = raised(base, above);
			}

			// The face looks along the head's own forward.
			p.face = FromWorld(head + front * 8.0f);
			if (auto* node = bone("NPC Head [Head]")) {
				const auto&        r = node->world.rotate.entry;
				const RE::NiPoint3 looks{ r[0][1], r[1][1], r[2][1] };
				p.face = FromWorld(head + looks * (8.0f * node->world.scale));
				if (a_set.test.kind == TestKind::kFace) {
					p.forward = { looks.x, looks.y, looks.z };
				}
			}

			// Where liquid runs out of him. The bones come from the body as it was read, since those of
			// his face are not in his skeleton. His bottom: the middle of the four bones around it. His
			// mouth: the middle of his lower lip and its two corners. Without them, a guess from the pelvis
			// or the head. The core then finds the skin from there.
			{
				const auto find = [&](const char* a_name) -> RE::NiAVObject* {
					if (g_body) {
						for (std::size_t i = 0; i < g_body->body.bones.size() && i < g_body->nodes.size(); ++i) {
							// Other mods rename the bones of a face: the name wanted is then the end of a longer one.
							if (g_body->body.bones[i].name == a_name || g_body->body.bones[i].name.ends_with(std::string(" ") + a_name)) {
								return g_body->nodes[i].get();
							}
						}
					}
					return bone(a_name);
				};
				const float size = a_root->world.scale;
				if (AtBottom(a_set.test.kind)) {
					const auto   pelvis = at("NPC Pelvis [Pelv]", base + RE::NiPoint3{ 0, 0, 68 });
					RE::NiPoint3 ring{};
					int          found = 0;
					for (const char* name : { "NPC LB Anus2", "NPC RB Anus2", "NPC LT Anus2", "NPC RT Anus2" }) {
						if (auto* node = find(name)) {
							ring += node->world.translate;
							++found;
						}
					}
					const auto opening = found ? ring / static_cast<float>(found) : pelvis - front * (7.0f * size) - RE::NiPoint3{ 0, 0, 9.0f * size };
					auto       out = opening - pelvis;
					out = out.Length() > 0.5f ? out / out.Length() : RE::NiPoint3{ 0, 0, -1 };
					p.seepAt[0] = FromWorld(opening);
					p.seepOut = { out.x, out.y, out.z };
					p.seeps = 1;
					static int said = -1;
					if (said != found) {
						said = found;
						SKSE::log::info("his bottom: {} of the 4 bones around it found{}. The opening itself is looked for on his skin from there", found, found ? "" : ", so the place is a guess from his pelvis");
					}
				} else if (a_set.test.kind == TestKind::kMouth || a_set.test.kind == TestKind::kInMouth) {
					RE::NiPoint3 looks = front, up{ 0, 0, 1 }, side{ 1, 0, 0 };
					float        headSize = size;
					if (auto* node = bone("NPC Head [Head]")) {
						const auto& r = node->world.rotate.entry;
						looks = { r[0][1], r[1][1], r[2][1] };
						up = { r[0][2], r[1][2], r[2][2] };
						side = { r[0][0], r[1][0], r[2][0] };
						headSize = node->world.scale;
					}
					auto* middle = find("Bottom Lip Center");
					auto* upper = find("Upper Lip Center");
					auto* left = find("Corner Lip Left");
					auto* right = find("Corner Lip Right");
					// Without them: where they are on a human head, measured from the bone of the head. Between
					// the lips in the middle, and the two corners.
					const auto guess = head + (looks * 9.9f - up * 1.5f) * headSize;
					const auto corner = head + (looks * 8.65f - up * 1.34f) * headSize;
					// The middle starts on top of his bottom lip: a third of the way from its bone to the upper lip's.
					p.seepAt[0] = FromWorld(middle && upper ? middle->world.translate + (upper->world.translate - middle->world.translate) * 0.35f : middle ? middle->world.translate : guess);
					p.seepAt[1] = FromWorld(left ? left->world.translate : corner - side * (1.77f * headSize));
					p.seepAt[2] = FromWorld(right ? right->world.translate : corner + side * (1.77f * headSize));
					p.seeps = 5;
					// Two more between the middle and the corners, just inside his lips. They start a second
					// after the others, when his chin is already wet.
					for (int k = 0; k < 2; ++k) {
						const Vec3 between = (p.seepAt[0] + p.seepAt[static_cast<std::size_t>(1 + k)]) * 0.5f;
						const auto back = looks * (0.3f * headSize / kMetre);
						p.seepAt[static_cast<std::size_t>(3 + k)] = between - Vec3{ back.x, back.y, back.z };
					}
					p.seepOut = { looks.x, looks.y, looks.z };
					static int said = -1;
					if (const int found = (middle != nullptr) + (left != nullptr) + (right != nullptr); said != found) {
						said = found;
						SKSE::log::info("his mouth: {} of the 3 lip bones found{}", found, found == 3 ? "" : ", so the rest is measured from the bone of his head");
					}
				}
			}

			for (std::size_t i = 0; i + 1 < std::size(kTips); ++i) {
				const auto& tips = kTips;
				auto* tip = bone(tips[i]);
				auto* before = bone(tips[i + 1]);
				if (!tip || !before) {
					continue;
				}
				const auto  d = tip->world.translate - before->world.translate;
				const float l = d.Length();
				if (l > 0.05f) {
					const auto way = d / l;
					p.tipDirection = { way.x, way.y, way.z };
					p.tip = FromWorld(tip->world.translate + way * 3.0f);
					p.hasTip = true;
					break;
				}
			}
			// The same stream from both nipples, of a man or a woman. With the bones of the breasts where a mesh
			// that is worn is moved by them (they sit in the breast, behind the nipple); or measured: level
			// with the upper spine, a good quarter of the way from the middle to each shoulder, in front of
			// the chest. The core then finds the skin from there, back along the way the stream leaves.
			if (a_set.test.kind == TestKind::kStreamNipples) {
				const float size = a_root->world.scale;
				const auto  chest = at("NPC Spine2 [Spn2]", base + RE::NiPoint3{ 0, 0, 92.0f * size });
				const auto  neck = at("NPC Neck [Neck]", chest + RE::NiPoint3{ 0, 0, 17.0f * size });
				auto*       rightArm = bone("NPC R UpperArm [RUar]");
				auto*       leftArm = bone("NPC L UpperArm [LUar]");
				RE::NiPoint3 up = neck - chest;
				up = up.Length() > 0.5f ? up / up.Length() : RE::NiPoint3{ 0, 0, 1 };
				RE::NiPoint3 side = rightArm && leftArm ? rightArm->world.translate - leftArm->world.translate : RE::NiPoint3{ turn[0][0], turn[1][0], turn[2][0] };
				const float  across = rightArm && leftArm ? side.Length() : 34.0f * size;
				side = side.Length() > 0.5f ? side / side.Length() : RE::NiPoint3{ 1, 0, 0 };
				RE::NiPoint3 out{ up.y * side.z - up.z * side.y, up.z * side.x - up.x * side.z, up.x * side.y - up.y * side.x };  // up x right = forward
				out = out.Length() > 0.1f ? out / out.Length() : front;
				const auto worn = [&](std::initializer_list<const char*> a_names) -> RE::NiAVObject* {
					for (const char* name : a_names) {
						for (std::size_t i = 0; g_body && i < g_body->body.bones.size() && i < g_body->nodes.size(); ++i) {
							if (g_body->body.bones[i].name == name) {
								return g_body->nodes[i].get();
							}
						}
					}
					return nullptr;
				};
				int          found = 0;
				RE::NiPoint3 between{};
				for (int k = 0; k < 2; ++k) {
					const float  to = k == 0 ? 1.0f : -1.0f;  // right, then left
					auto*        breast = k == 0 ? worn({ "R Breast03", "R Breast02", "R Breast01", "NPC R Breast" }) : worn({ "L Breast03", "L Breast02", "L Breast01", "NPC L Breast" });
					RE::NiPoint3 way = out + side * (0.15f * to);
					way = way / way.Length();
					// From well outside him, moved as the sliders say: the skin is looked for back from there
					// (To start with as Nick set them by eye: on a man 1.8 cm out and 5.8 cm down from where his
					// breast bones lie, on a woman (3BA) 1.0 cm in and level; COR: 0.2 cm in and 2.2 cm down. The sliders add to that.)
					// (Since 0.9.48 those are the starting values of each race's entry on the "Which liquid for whom" page.)
					const auto   moved = side * ((a_set.nippleSide + g_whoHim.nippleSide) * 0.01f * kMetre * to) + up * ((a_set.nippleUp + g_whoHim.nippleUp) * 0.01f * kMetre);
					const auto   from = (breast ? breast->world.translate : chest + side * (0.28f * across * to)) + moved + way * (26.0f * size);
					found += breast != nullptr;
					between += (from - way * (26.0f * size)) * 0.5f;
					(k == 0 ? p.tip : p.tip2) = FromWorld(from);
					(k == 0 ? p.tipDirection : p.tipDirection2) = { way.x, way.y, way.z };
					// The way it leaves: outward and upward by the sliders (8 degrees outward to start with)
					const float  outward = a_set.nippleAngleOut * 0.017453f, upward = a_set.nippleAngleUp * 0.017453f;
					RE::NiPoint3 aim = out * (std::cos(outward) * std::cos(upward)) + side * (to * std::sin(outward) * std::cos(upward)) + up * std::sin(upward);
					aim = aim / (std::max)(0.01f, aim.Length());
					(k == 0 ? p.tipAim : p.tipAim2) = { aim.x, aim.y, aim.z };
				}
				p.hasTip = p.hasTip2 = true;
				p.hasAim = true;
				p.tipReach = 0.5f;
				p.tipBack = 26.0f * size / kMetre;
				p.tipForward = (a_set.nippleForward + g_whoHim.nippleForward) * 0.01f;
				p.spot = FromWorld(between);  // between the two: his chest is worked out round there, so that the skin can be found before any liquid is near it
				p.hasSpot = true;
				static int said = -1;
				if (said != found) {
					said = found;
					SKSE::log::info("stream: nipples - {} of the 2 breasts have a bone that a worn mesh is moved by{}", found, found == 2 ? "" : "; the rest is measured from the spine and the shoulders");
				}
			}
			// The same stream from another place. The anus: the core finds the opening itself, as for "Runs out
			// of his bottom", from the middle of the four bones round it. The vagina: of a woman (or with
			// StreamUses = 1); a man, or StreamUses = 2, keeps the shaft. Its bones are the skeleton's: the body
			// worn here is not moved by them (0.9.19 asked for that, and found none on a woman).
			if (a_set.test.kind == TestKind::kStreamAnus) {
				const float  size = a_root->world.scale;
				const auto   pelvis = at("NPC Pelvis [Pelv]", base + RE::NiPoint3{ 0, 0, 68 });
				RE::NiPoint3 ring{};
				int          found = 0;
				for (const char* name : { "NPC LB Anus2", "NPC RB Anus2", "NPC LT Anus2", "NPC RT Anus2" }) {
					RE::NiAVObject* node = bone(name);
					for (std::size_t i = 0; !node && g_body && i < g_body->body.bones.size() && i < g_body->nodes.size(); ++i) {
						if (g_body->body.bones[i].name == name) {
							node = g_body->nodes[i].get();
						}
					}
					if (node) {
						ring += node->world.translate;
						++found;
					}
				}
				const auto opening = found ? ring / static_cast<float>(found) : pelvis - front * (7.0f * size) - RE::NiPoint3{ 0, 0, 9.0f * size };
				auto       way = opening - pelvis;
				way = way.Length() > 0.5f ? way / way.Length() : RE::NiPoint3{ 0, 0, -1 };
				p.seepAt[0] = FromWorld(opening);
				p.seepOut = { way.x, way.y, way.z };
				p.tipDirection = { way.x, way.y, way.z };
				p.tip = FromWorld(opening + way * (5.2f * size));  // (only if the opening is not found on his skin)
				p.hasTip = true;
			}
			if (a_set.test.kind == TestKind::kStreamVagina) {
				const auto* player = RE::PlayerCharacter::GetSingleton();
				const auto* being = player ? player->GetActorBase() : nullptr;
				const int   uses = static_cast<int>(a_set.streamUses + 0.5f);
				const bool  vagina = uses == 1 || (uses == 0 && being && being->IsFemale());
				static int  said = -2;
				if (vagina) {
					const float  size = a_root->world.scale;
					const auto   pelvis = at("NPC Pelvis [Pelv]", base + RE::NiPoint3{ 0, 0, 68 });
					RE::NiPoint3 sum{};
					int          found = 0;
					for (const char* name : { "NPC L Pussy02", "NPC R Pussy02", "VaginaB1", "Clitoral1" }) {
						if (auto* node = bone(name)) {
							sum += node->world.translate;
							++found;
						}
					}
					const auto opening = found ? sum / static_cast<float>(found) : pelvis + front * (2.0f * size) - RE::NiPoint3{ 0, 0, 10.0f * size };
					// The skin is looked for straight up between the legs, from under the opening: looked for
					// along a line that leant forward, it was a thigh's as often as not (0.9.20). The stream
					// then leaves between straight down and forward and down, as StreamAngle says.
					auto way = opening - pelvis;
					way = way.Length() > 0.5f ? way / way.Length() : RE::NiPoint3{ 0, 0, -1 };
					way = way + RE::NiPoint3{ 0, 0, -1.5f };
					way = way / way.Length();
					auto aim = RE::NiPoint3{ 0, 0, -1 } + front * 0.9f;
					aim = aim / aim.Length();
					p.tipDirection = { way.x, way.y, way.z };
					p.tipAim = { aim.x, aim.y, aim.z };
					p.hasAim = true;
					p.tip = FromWorld(opening + way * (14.0f * size));  // from outside: the skin is looked for back from there
					p.spot = FromWorld(opening);
					p.hasSpot = true;
					p.tipReach = 0.3f;
					p.hasTip = true;
					if (said != found) {
						said = found;
						SKSE::log::info("stream: vagina - {} of the 4 bones in the skeleton{}", found, found ? "" : ", so the place is a guess from the pelvis");
					}
				} else if (said != -1) {
					said = -1;
					SKSE::log::info("stream: vagina - from the shaft (StreamUses {}, {})", uses, being && being->IsFemale() ? "a woman" : "a man");
				}
			}
			return p;
		}

		// One line for each finished run, in the menu and the log.
		void Report(const Menu::Settings& a_set)
		{
			static constexpr const char* names[] = { "pull", "held", "blob", "drop", "five", "rain", "face", "shaft", "stress", "bottom", "mouth", "inside his bottom", "inside his mouth", "stream", "burst", "pour", "stream from the vagina", "stream from the anus", "stream from the nipples" };
			static_assert(std::size(names) == static_cast<std::size_t>(TestKind::kTotal));  // 0.8.3 crashed here: two tests more than names
			const auto&                  r = g_test.last;
			const auto&                  t = a_set.test;
			std::string                  line;
			bool                         full = false;  // the layer was at the most that can be drawn
			std::size_t                  room = Film::kSpots;
			if (UsesBody(r.kind)) {
				line = std::format("{}: {:.1f} ml, on skin {:.0f}%, on the ground {:.0f}%, up to {} pieces, {} joined, {} splashed, {} let go, hardest hit {:.1f} m/s, skin jumped {} times",
					names[static_cast<int>(r.kind)], r.poured, r.onSkin * 100.0f, r.onFloor * 100.0f, r.mostPieces, r.merged, r.splashes, r.letGo, r.hardest, r.jumps);
				if (FromShaft(r.kind)) {
					line += std::format(", reached {:.2f} m", r.reach);
				}
				if (r.kind == TestKind::kStress || r.kind == TestKind::kBurst) {
					line = std::format("{:.0f} shots, ", t.jets) + line;
				}
				line += std::format(", {} strings from skin, {} strings let go, squashed {} times", r.strung, r.parted, r.pressed);
				line += std::format(", stuck to the side of something {} times, {} strands left the rim of something", r.onWalls, r.offRims);
				line += std::format(", {} times a piece was not drawn up into one above it, drops on skin with no streak so far (frames, by cause 0-5): {} {} {} {} {} {}", r.upward, r.noTrail[0], r.noTrail[1], r.noTrail[2],
					r.noTrail[3], r.noTrail[4], r.noTrail[5]);
				if (AtBottom(r.kind)) {
					line += std::format(", moving added up to {:.0f}% to what ran out", r.shaken * 100);
				}
				if (g_test.film.shown.stretched > 0) {
					line += std::format(", {} stretched triangles of the layer left out just now", g_test.film.shown.stretched);
				}
				line += std::format(", longest strand hanging {:.0f} cm, between skin {:.0f} cm, loose and partly on skin {:.0f} cm, lying on skin {:.0f} cm, in the air {:.0f} cm", r.longest[0] * 100, r.longest[1] * 100, r.longest[2] * 100, r.longest[4] * 100, r.longest[3] * 100);
				line += std::format(", {:.1f} ml came down in puddles ({:.1f} ml outside their square; {} cells dried away because there were more than can be drawn), heights known for {} cells from {} rays ({} stopped on the world, {} went through something else, {} found nothing below; by kind:",
					g_test.ground.landed * 1e6f, g_test.ground.missed * 1e6f, g_test.ground.faded + g_test.upper.faded, g_test.ground.known, g_rays, g_rayHits, g_rayBodies, g_rayNothing);
				line += std::format(" {} cells have something standing beside them, {} edges of surfaces found with {} rays, {} cells nobody could look at took the puddle's height, rays for {} ({} found nothing and were cast again the old way);", g_walls, g_rims, g_rimRays, g_lookGuessed, g_pathRays ? "what he could walk on" : "line of sight", g_rayAgain);
				line += std::format(" {} rays along the way of pieces: {} found a floor or a top, {} a face;", g_sweeps, g_sweepFloors, g_sweepWalls);
				if (g_scene) {
					const auto& st = g_shapeStats;
					std::string nones;
					for (const auto& n : g_test.shapes.nones) {
						nones += std::format("{:.2f},{:.2f},{:.2f}/{}/{:.2f} ", n.at.x, n.at.y, n.at.z, n.who, n.under);
					}
					line += std::format(" SHAPES: {} triangles of {} shapes within {:.0f} m in use (fixed {}, plants {}, books {}, food {}, clutter {}, arms {}; {} could not be read), read in {} passes taking {:.1f} ms in all, worst {:.1f} ms, {} shapes read with {} triangles kept, made into a scene {} times, the last in {:.0f} ms, {} times something had moved or gone; strands {} puddles {} faces {}: {} cells looked up, {} handed from the upper level to the lower, {} let go, {} times liquid came down where no shape was (the last, as metres from him / who asked / how far under it anything is: {}), {} strings became runs, {} runs now ({} joined, {} reached something to lie on, {} dripped off), upper level {:.1f} ml on {} cells;",
						g_scene->Count(), g_scene->things, g_scene->reach, st.byKind[0], st.byKind[1], st.byKind[2], st.byKind[3], st.byKind[4], st.byKind[5], st.notReadable, st.passes, st.readMs, st.worstMs, st.read, st.readTriangles, st.made, g_sceneMakeMs.load(), g_shapesMoved,
						a_set.test.realStrands ? "on" : "off", a_set.test.realPuddles ? "on" : "off", a_set.test.realFaces ? "on" : "off", g_test.shapes.learned, g_test.shapes.handed, g_test.shapes.letGo, g_test.shapes.none, nones, g_test.shapes.toFaces, g_test.runs.runs.size(), g_test.runs.joined,
						g_test.runs.landed, g_test.runs.fell, g_test.upper.Volume() * 1e6f, g_test.upper.Wet());
				}
				for (std::size_t k = 0; k < g_rayLayers.size(); ++k) {
					if (g_rayLayers[k] > 0) {
						line += std::format(" {}x{}", k, g_rayLayers[k]);
					}
				}
				line += ")";
				if (g_test.ground.Wet() > 0) {
					line += std::format(", puddles now on {} cells from {:.0f} cm below his feet to {:.0f} cm above, {} squares left out at a step, {} corners with a height borrowed from beside",
						g_test.ground.Wet(), (g_test.ground.flat - g_test.ground.lowest) * 100, (g_test.ground.highest - g_test.ground.flat) * 100, g_test.ground.cut, g_test.ground.lent);
				}
				g_test.ground.landed = g_test.ground.missed = 0;
				if (r.swapStreaks > 1e-9f || r.swapLayer > 1e-9f) {
					line += std::format(", on a change of clothes {:.3f} ml of streaks and {:.3f} ml of the layer went missing", r.swapStreaks * 1e6f, r.swapLayer * 1e6f);
				}
				line += std::format(", {:.0f}% left in up to {} streaks", r.streaks * 100.0f, std::exchange(g_mostStreaks, 0));
				const auto mostSpots = std::exchange(g_mostSpots, 0);
				const auto pieces = static_cast<std::size_t>(std::clamp(g_test.film.use, 1, (std::max)(1, g_test.film.have)));
				full = mostSpots >= Film::kSpots * pieces * 95 / 100;
				room = Film::kSpots * pieces;
				line += std::format(", {:.0f}% in a layer of up to {} spots, thickest {:.1f} mm", r.film * 100.0f, mostSpots, r.thickest);
				if (r.roll > 0) {
					line += std::format(", shot number {}", r.roll);
				}
				if (r.removed > 0.001f) {
					line += std::format(", {:.0f}% taken away (too many pieces)", r.removed * 100.0f);
				}
			} else {
				line = std::format("{}: {} after {:.1f} s at {:.0f} cm, {} breaks, up to {} pieces, biggest loose piece {:.0f}%", names[static_cast<int>(r.kind)],
					r.snapTime >= 0 ? "snapped" : "NEVER BROKE UP", r.snapTime >= 0 ? r.snapTime : r.seconds, r.snapLength * 100.0f, r.snaps, r.mostPieces, r.biggestDrop * 100.0f);
			}
			line += std::format(", {:.2f}% lost", r.lost * 100.0f);
			const double n = static_cast<double>((std::max<std::uint64_t>)(1, g_runFrames));
			const auto   cost = std::format("cost a frame {:.0f} us, worst {:.0f} us, {:.0f}% of frames over 100 us (beside the game {:.0f} us, worst {:.0f}, waited {:.0f}, not waited for {} times), up to {} points of skin in use, {} face bones held", g_runUs / n, g_runWorst, 100.0 * g_runOver / n, g_runBeside / n, g_runBesideWorst, g_runWait / n, std::exchange(g_runLate, 0), g_bentMost, g_held);
			Menu::SetStatus("Last run - " + line + "\n" + cost + (full ? std::format("\nWARNING: the layer was at its limit of {} spots, so the thinnest liquid was not drawn. Use smaller or fewer drops{}.", room, g_test.film.use < g_test.film.have ? ", or let the layer fill more pieces (slider below)" : "") : std::string{}));
			g_runUs = g_runWorst = g_runBeside = g_runBesideWorst = g_runWait = 0.0;
			g_runFrames = g_runOver = 0;
			g_bentMost = g_held = 0;
			if (++g_snapsLogged <= 300) {
				const auto& f = t.fluid;
				SKSE::log::info("{} | {}", line, cost);
				SKSE::log::info("    {}: beading {:.2f}, coating {:.2f}, hold {:.0f}, warming {:.2f}, drying {:.2f}, holds together {:.2f}, sticky {:.2f}, strings {:.2f} | {:.0f} release(s), {:.1f} s apart, fade {:.2f}, tiring {:.2f}, dribble {:.2f}, varied {:.2f}",
					a_set.liquid, f.beading, f.coating, f.hold, f.warming, f.drying, f.together, f.sticky, f.hanging, t.releases, t.releaseGap, t.fade, t.tiring, t.dribble, t.varied);
				SKSE::log::info("    viscosity {:.0f}, runny {:.1f}, thinning {:.2f}, spring {:.0f}, breaks {:.2f} mm, tension {:.3f}, skin {:.1f}, grip {:.0f}, splatter {:.2f} | strand {:.1f} ml, blob {:.0f} ml, drops {:.2f} ml at {:.1f} a second, shots {:.1f} ml at {:.1f} m/s, {:.0f} spurts, speed {:.2f} | splash above {:.1f} m/s and {:.0f} cm, leaves {:.2f} mm, dry in {:.0f} s, puddles {:.2f}",
					f.viscosity, f.runny, f.thinning, f.spring, f.breakRadius * 1000.0f, f.surfaceTension, f.skin, f.grip, f.splatter, t.amount, t.blob, t.dropSize, t.dropRate, t.jetAmount, t.strength, t.spurts, a_set.speed,
					f.splashSpeed, f.splashFlight * 100.0f, f.coat * 1000.0f, f.stay, f.puddle);
			}
		}

		// Where he is now, and the liquid placed on him as it was worked out beside the last frame.
		// Then the next bit is started, see Continue. Drawing thread, with g_lock held.
		struct Now
		{
			TestPlace place;
			bool      visible = false;
			bool      done = false;  // worked out already for this frame
		};
		// Everything that was read and learned about the world counts from one place and belongs to one
		// room: the shapes, the scene made of them, the heights of the ground. When the place it counts
		// from moves, or he is in another room, all of it goes and is read again. (Until 0.9.12 it was
		// kept: after a walk of 30 m the liquid had the room 30 m to one side, and nothing came down on
		// anything.)
		const void* g_lastRoom = nullptr;
		void        ForgetWorld(const char* a_why)
		{
			g_shapes.clear();
			g_scene.reset();
			++g_sceneEpoch;
			g_shapesChanged = false;
			g_shapeNext = 0;
			g_look.Unlearn();
			g_lookLater.clear();
			g_lookTries.clear();
			g_test.ground.Unlearn();
			g_test.upper.Unlearn();
			g_test.runs.Clear();
			g_test.ForgetFar();  // what was kept out of reach counted from the same place and room
			g_test.scene.reset();
			SKSE::log::info("shapes: {}; all shapes are read again", a_why);
		}

#include "render/Climax.inl"

		Now Simulate(const Menu::Settings& a_set, float a_dt)
		{
			const auto finish = [&] {
				if (g_event == StrandTest::kFirstSnap) {
					++g_minute.snaps;
				} else if (g_event == StrandTest::kRunEnded) {
					Report(a_set);
				}
				g_event = StrandTest::kNothing;
				// Where the tests at his bottom start, said once for each body.
				static const Body* said = nullptr;
				if (AtBottom(a_set.test.kind) && g_test.seepBody && g_test.seepBody != said) {
					said = g_test.seepBody;
					static constexpr const char* how[] = { "nothing found on his skin, so it starts at a guess from the bones", "at the edge of the hole in his skin (the rim's outer edge)",
						"at the rim itself", "at the rim itself, and the passage behind it is part of him" };
					int parts[4] = {};
					for (const auto& p : g_test.seepBody->points) {
						++parts[p.inner & 3];
					}
					SKSE::log::info("his bottom: {}. Points read of the rim {}, of the passage {}, of the lining of his mouth {}", how[std::clamp(g_test.seepFound, 0, 3)], parts[1], parts[2], parts[3]);
				}
			};
			if (std::exchange(g_ahead, false)) {
				g_minute.besideUs += g_besideUs;
				g_runBeside += g_besideUs;
				g_runBesideWorst = (std::max)(g_runBesideWorst, g_besideUs);
				g_bentMost = (std::max)(g_bentMost, g_test.Skin().BentPoints());
				finish();
			}
			Now   now;
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			if (!root || !g_hands[0] || !g_hands[1]) {
				return now;
			}
			bool fresh = g_test.pieces.empty() && g_test.trails.lines.empty() && g_test.film.Empty();  // nothing yet to draw
			if (Menu::RestartWanted()) {
				g_benchHeld = false;
				g_test.Restart();
				fresh = true;
				g_sceneMode = Scenes::Running() || a_set.testOff >= 0.5f;  // the test bench is in use again
			}
			if (Menu::CleanWanted()) {
				g_test.Restart();
				g_insides.clear();
				fresh = true;
				g_benchHeld = true;  // and the test bench does not fire again by itself
				SKSE::log::info("all liquid is cleaned away (the Testing page's button or key); the test bench waits until it is set off again");
			}
			if (std::exchange(g_sceneClean, false)) {
				g_test.Restart();
				g_insides.clear();
				fresh = true;
				SKSE::log::info("scenes: the last scene has ended, and its liquid is cleaned away (as chosen)");
			}
			if (Menu::KeyPressed() && a_set.testOff < 0.5f) {
				const bool held = std::exchange(g_benchHeld, false);
				g_sceneMode = Scenes::Running();
				if (!held && a_set.test.keepGoing && UsesBody(a_set.test.kind)) {
					g_test.More();
				} else {
					g_test.Restart();
					fresh = true;
				}
			}
			// Positions far from the world's middle are coarse, so everything counts from where he stands.
			// (28 m, as a safety net: everything is dropped then. Switched off, not before 500 m: positions are
			// still fine to a thirtieth of a millimetre there.)
			if (root->world.translate.GetDistance(g_origin) > (a_set.dropFar ? 2000.0f : 35000.0f)) {
				g_test.Restart();
				g_origin = root->world.translate;
				g_test.pieces.clear();
				fresh = true;
				ForgetWorld("he has gone more than 28 m from where the liquid counted from: it counts from here now");
			}
			bool other = false;
			g_inner = a_set.test.kind == TestKind::kMouth || a_set.test.kind == TestKind::kInMouth;  // his tongue is read for these: two of the places are on it
			if (UsesBody(a_set.test.kind) && !PlaceBody(root, fresh, other, a_set)) {
				Menu::SetStatus("Waiting for his body to be read.");
				return now;
			}
			now.place = Places(root, a_set);
			SceneFrame(a_set, now);  // those in a scene: see Climax.inl
			if (FromShaft(a_set.test.kind) && !now.place.hasTip && !g_sceneMode) {
				Menu::SetStatus(a_set.test.kind == TestKind::kStreamVagina ? "This body has neither vagina nor shaft bones, so this test can't run." : "He has no shaft bones, so this test can't run.");
				return now;
			}
			now.visible = true;
			g_pathRays = a_set.pathRays >= 0.5f;
			{
				// Another room: what was learned belongs to the one before.
				auto*       cell = player->GetParentCell();
				const void* room = cell && cell->IsInteriorCell() ? static_cast<const void*>(cell) : static_cast<const void*>(player->GetWorldspace());
				if (room != g_lastRoom) {
					if (g_lastRoom) {
						ForgetWorld("he is in another place than before");
					}
					g_lastRoom = room;
				}
			}
			ReadScenery(player, now.place, a_set);
			g_test.scene = g_scene;
			{
				const bool real = g_scene && g_scene->Count() > 0;
				g_sweep = a_set.sweep >= 0.5f && !(real && a_set.test.realStrands);
				g_rayHeights = !(real && a_set.test.realPuddles);
			}
			LookAtGround(player, now.place, a_set.groundSize);
			g_test.slowMotion = a_set.speed;
			if (other || fresh) {
				// Another body: the liquid has to find its place on that before it can be drawn.
				g_event = g_test.Update(a_set.test, now.place, a_dt * a_set.speed);
				finish();
				now.done = true;
			}
			g_test.Repose();
			return now;
		}

		// Works out the next bit while the game draws. Nothing may touch g_test until Jobs::Wait.
		void Continue(const Menu::Settings& a_set, const TestPlace& a_place, float a_dt)
		{
			g_ahead = true;
			const auto next = g_next;
			g_swapping = next != nullptr;
			Jobs::Start([next, set = a_set.test, place = a_place, dt = a_dt * a_set.speed] {
				const auto t0 = Clock::now();
				if (next) {
					g_test.NewBody(*g_test.figure.body, next->body);
					g_test.figure = g_nextFigure;
				}
				g_event = g_test.Update(set, place, dt);
				g_besideUs = std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
			});
		}

		// The surface settings, straight from the menu. The material is only ever used by us.
		void SetSurface(RE::BSGeometry* a_geom, const Menu::Settings& a_set, float a_reflection = -1.0f)
		{
			auto* prop = a_geom->GetGeometryRuntimeData().shaderProperty.get();
			auto* material = prop ? prop->material : nullptr;
			if (!material || material->GetFeature() != RE::BSShaderMaterial::Feature::kEnvironmentMap) {
				return;
			}
			auto* env = static_cast<RE::BSLightingShaderMaterialEnvmap*>(material);
			env->specularColorScale = a_set.shine;
			env->specularPower = a_set.sharpness;
			env->envMapScale = a_reflection >= 0 ? a_reflection : a_set.reflection;
		}

		// Where a triangle of his skin is now. a_late: the liquid is still being worked out beside the game,
		// so only what that work leaves alone may be used.
		Pose SkinNow(int a_tri, bool a_late)
		{
			if (!a_late) {
				return g_test.Skin().Placed(a_tri);
			}
			Pose pose{};
			Bodies::LatePlaced(g_lateBody->body, g_test.figure.rest, a_tri, pose);
			return pose;
		}
		void RunNow(bool a_late, int a_count, const std::function<void(int)>& a_work) { a_late ? Jobs::RunAside(a_count, a_work) : Jobs::Run(a_count, a_work); }

		// The streaks, after the strands. Drawing thread, with g_lock held.
		void WriteStreaks(const Menu::Settings& a_set, bool a_visible, REX::W32::ID3D11DeviceContext* a_context, double& a_upload, bool a_late = false)
		{
			auto* geom = g_streaks.load();
			auto* tri = geom ? geom->GetGeometryRuntimeData().rendererData : nullptr;
			if (!tri || !tri->vertexBuffer) {
				return;
			}
			SetSurface(geom, a_set);
			if (!g_armsOnly) {  // as for the layer: not drawn while the arms' copy is
				static bool put = false;
				const bool  away = !a_visible && g_armsShown;
				if (away != put) {
					put = away;
					geom->SetAppCulled(away);
				}
			}
			std::uint32_t used = 0;
			if (a_visible && a_set.showLayer) {  // the streaks go with the layer
				const auto& world = geom->world;
				const auto  turn = world.rotate.Transpose();
				const float shrink = 1.0f / world.scale;
				if (!a_late) {
					const auto& lines = g_test.trails.lines;
					used = (std::min)(static_cast<std::uint32_t>(lines.size()), StreakKind::streaks);
					g_mostStreaks = (std::max)(g_mostStreaks, lines.size());
					g_lateStreaks.resize(used);
					Jobs::Run(static_cast<int>(used), [&](int a_index) {  // kept, in case the next frame is one the liquid is late for
						g_lateStreaks[static_cast<std::size_t>(a_index)] = lines[static_cast<std::size_t>(a_index)].ready;
					});
				} else {
					used = (std::min)(static_cast<std::uint32_t>(g_lateStreaks.size()), g_shownStreaks);
				}
				RunNow(a_late, static_cast<int>(used), [&](int a_index) {
					static thread_local std::vector<Rib> ribs;
					ribs.clear();
					for (const auto& h : g_lateStreaks[static_cast<std::size_t>(a_index)]) {
						const Pose here = SkinNow(h.tri, a_late);
						Rib        r = h.rib;
						const bool off = g_armsOnly ? !ArmTri(h.tri) : g_hideHis && HisTri(h.tri);  // not on an arm (or, on his body's copy, on himself): drawn as nothing
						const Vec3 out = here.ToWorld(r.out) - here.a;
						for (auto& p : r.at) {
							const auto l = turn * (ToWorld(off ? here.a : g_armsOnly ? here.ToWorld(p) + out * g_armLift : here.ToWorld(p)) - world.translate) * shrink;
							p = { l.x, l.y, l.z };
						}
						const auto n = turn * RE::NiPoint3{ out.x, out.y, out.z };
						r.out = { n.x, n.y, n.z };
						r.high *= kMetre * shrink;
						if (off) {
							// Nothing at all: with its height left it stood up from the skin as a thin solid fin
							// along the whole streak, on skin that is not to show any liquid.
							r.high = 0;
							r.solid = 0;
						}
						ribs.push_back(r);
					}
					BuildStreak(g_streakVerts.data() + static_cast<std::size_t>(a_index) * StreakKind::kEach, ribs);
				});
			}
			const auto most = (std::max)(used, g_shownStreaks);  // also clears those no longer used
			for (auto n = used; n < most; ++n) {
				BuildStreak(g_streakVerts.data() + n * StreakKind::kEach, {});
			}
			g_shownStreaks = used;
			if (most > 0) {
				const auto                t0 = Clock::now();
				const REX::W32::D3D11_BOX box{ 0, 0, 0, static_cast<std::uint32_t>(most * StreakKind::kEach * sizeof(Vertex)), 1, 1 };
				a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, &box, g_streakVerts.data(), 0, 0);
				a_upload += std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
			}
		}

		// The layer on the skin. Its triangles change as it spreads, so they are sent too, but only then.
		// Drawing thread, with g_lock held.
		void WriteFilm(const Menu::Settings& a_set, bool a_visible, REX::W32::ID3D11DeviceContext* a_context, double& a_upload, bool a_late = false)
		{
			const auto& film = g_test.film.shown;  // never touched by the work beside the game
			const bool  shown = a_visible && a_set.showLayer;
			const int   all = g_filmPieces.load(), have = all > 1 ? all - 1 : all;  // the last piece is the puddles'
			g_mostSpots = (std::max)(g_mostSpots, shown ? film.drawn.size() : std::size_t{ 0 });
			for (int p = 0; p < have; ++p) {
				auto* geom = g_film[static_cast<std::size_t>(p)].load();
				auto* tri = geom ? geom->GetGeometryRuntimeData().rendererData : nullptr;
				if (!tri || !tri->vertexBuffer || !tri->indexBuffer) {
					continue;
				}
				const auto* piece = shown && static_cast<std::size_t>(p) < film.pieces.size() ? &film.pieces[static_cast<std::size_t>(p)] : nullptr;
				const auto  spots = piece ? (std::min)(piece->spots.size(), static_cast<std::size_t>(Film::kSpots)) : 0;
				const auto  corners = spots > 0 ? static_cast<std::uint32_t>((std::min)(piece->corners.size(), static_cast<std::size_t>(Film::kTriangles) * 3)) : 0;
				auto&       before = g_shownFilm[static_cast<std::size_t>(p)];
				// A piece the layer may not fill is not drawn at all. One it may fill always is, even with
				// nothing in it: switching it on only shows a frame later. The first always is.
				// While the arms' copy is drawn, his body's own is not: the two are copies of one mesh and may
				// share what is sent to the card, and then the arms' liquid would show where his body is as well.
				const bool away = !g_armsOnly && !a_visible && g_armsShown;
				const bool hide = away || (p > 0 && p >= film.use && corners == 0);
				if ((p > 0 || !g_armsOnly) && geom->GetAppCulled() != hide) {
					geom->SetAppCulled(hide);
				}
				if (corners == 0 && before == 0) {
					continue;
				}
				SetSurface(geom, a_set);
				if (corners > 0) {
					const auto&   world = geom->world;
					const auto    turn = world.rotate.Transpose();
					const float   shrink = 1.0f / world.scale;
					constexpr int each = 256;
					RunNow(a_late, (static_cast<int>(spots) + each - 1) / each, [&](int a_index) {
						int  last = -1;
						Pose pose;
						for (auto k = static_cast<std::size_t>(a_index) * each; k < (std::min)(spots, static_cast<std::size_t>(a_index + 1) * each); ++k) {
							const auto& d = film.drawn[piece->spots[k]];
							if (d.tri != last) {
								pose = SkinNow(d.tri, a_late);
								last = d.tri;
							}
							const Vec3 out = pose.ToWorld(d.out) - pose.a;
							// On his arms: off the skin of that other mesh, and its dry rim well under it, so the rim
							// of the mesh never shows as a line.
							const float shown = (g_armsOnly ? !ArmTri(d.tri) : g_hideHis && HisTri(d.tri)) ? 0.0f : d.deep;
							const float up = g_armLift - 0.003f * (1 - std::clamp(shown / 0.0002f, 0.0f, 1.0f));
							auto        l = turn * (ToWorld(g_armsOnly ? pose.ToWorld(d.at) + out * up : pose.ToWorld(d.at)) - world.translate) * shrink;
							// His own skin's liquid, left out of his body's copy while he looks through his own eyes
							// with other people about: all of it in one point, so that no triangle of it is drawn.
							// As a layer of no depth it still stood there, and showed as a dim figure in front of him.
							if (!g_armsOnly && g_hideHis && HisTri(d.tri)) {
								l = RE::NiPoint3{};
							}
							if (g_armsOnly) {
								g_filmOff[k] = !ArmTri(d.tri);  // (each spot by one thread only)
							}
							const auto n = turn * RE::NiPoint3{ out.x, out.y, out.z };
							BuildSpot(g_filmVerts[k], { l.x, l.y, l.z }, { n.x, n.y, n.z }, shown, d.dry, d.hue);
						}
					});
				}
				// The arms' copy holds the layer of his whole body and of everyone with him, and only what is on
				// his forearms and hands is to show. The rest had no depth and lay 3 mm under the skin, which
				// is still drawn: in the pass for his arms, over everything else, as a dim figure where he or
				// the others stand. Now the rest is no triangle at all. The spots right beside his arms stay
				// where they are (the layer thins out to them); every other spot off his arms goes to where
				// one of those lies if it shares a triangle with one, and to one point if not.
				if (g_armsOnly && corners > 0) {
					const auto three = [&](std::uint32_t c, std::size_t v[3]) {
						v[0] = piece->corners[c], v[1] = piece->corners[c + 1], v[2] = piece->corners[c + 2];
						return v[0] < spots && v[1] < spots && v[2] < spots;
					};
					std::size_t v[3];
					for (std::uint32_t c = 0; c + 2 < corners; c += 3) {
						if (three(c, v) && (!g_filmOff[v[0]] || !g_filmOff[v[1]] || !g_filmOff[v[2]])) {
							for (const auto e : v) {
								g_filmOff[e] = g_filmOff[e] ? 3 : 0;  // beside his arms
							}
						}
					}
					for (std::uint32_t c = 0; c + 2 < corners; c += 3) {
						if (!three(c, v)) {
							continue;
						}
						const auto stays = [&](std::size_t e) { return g_filmOff[e] == 0 || g_filmOff[e] == 3; };
						const int  at = stays(v[0]) ? 0 : stays(v[1]) ? 1 : stays(v[2]) ? 2 : -1;
						for (const auto e : v) {
							if (stays(e)) {
								continue;
							}
							auto& p = g_filmVerts[e].pos;
							if (at >= 0) {
								const auto& q = g_filmVerts[v[static_cast<std::size_t>(at)]].pos;
								p[0] = q[0], p[1] = q[1], p[2] = q[2];
								g_filmOff[e] = 2;  // placed
							} else if (g_filmOff[e] == 1) {
								p[0] = p[1] = p[2] = 0;
							}
						}
					}
				}
				const auto t0 = Clock::now();
				const auto send = [&](auto* a_buffer, const void* a_from, std::size_t a_bytes) {
					const REX::W32::D3D11_BOX box{ 0, 0, 0, static_cast<std::uint32_t>(a_bytes), 1, 1 };
					a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(a_buffer), 0, &box, a_from, 0, 0);
				};
				if (corners > 0) {
					send(tri->vertexBuffer, g_filmVerts.data(), spots * sizeof(Vertex));
				}
				// Its triangles only when they have changed: that is told by their mark.
				auto&      sent = g_sentMark[static_cast<std::size_t>(p)];
				const auto mark = corners > 0 ? piece->mark : 0;
				if (corners != before || mark != sent) {
					if (corners > 0) {
						std::copy_n(piece->corners.begin(), corners, g_filmCorners.begin());
					}
					const auto most = (std::max)(corners, before);
					std::fill(g_filmCorners.begin() + corners, g_filmCorners.begin() + most, std::uint16_t{ 0 });  // the rest are no triangles at all
					send(tri->indexBuffer, g_filmCorners.data(), most * sizeof(std::uint16_t));
					before = corners;
					sent = mark;
				}
				a_upload += std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
			}
		}

		// A look at what the game draws around him, to find out whether liquid can be made to lie on that and
		// not on what rays find of its collision: every shape within three metres, what kind it is, how many
		// points and triangles, and whether its points can be read here. What could be read is shown in
		// place of the puddles, half a centimetre off the surface, so it can be seen whether it matches.
		// Changes nothing else. Same thread and lock as Show.
		float HalfFloat(std::uint16_t a_h)
		{
			const int   e = (a_h >> 10) & 31;
			const float m = static_cast<float>(a_h & 1023) / 1024.0f;
			const float v = e == 0 ? std::ldexp(m, -14) : std::ldexp(1.0f + m, e - 15);
			return (a_h & 0x8000) ? -v : v;
		}

		// Writes what was read to a file beside the log, once each time the probe is set to 2: the shapes
		// as the liquid has them, where he stands, and the places liquid last came down on nothing. For
		// trying a room again outside the game.
		void DumpScene(bool a_on, const TestPlace& a_place)
		{
			static bool was = false;
			const bool  now = a_on && !was;
			was = a_on;
			const auto dir = SKSE::log::log_directory();
			if (!now || !g_scene || !dir) {
				return;
			}
			const auto    path = *dir / "Viscous_scene.bin";
			std::ofstream out(path, std::ios::binary | std::ios::trunc);
			if (!out) {
				SKSE::log::info("shapes: could not write {}", path.string());
				return;
			}
			const auto put = [&](const void* a_data, std::size_t a_size) { out.write(static_cast<const char*>(a_data), static_cast<std::streamsize>(a_size)); };
			const std::uint32_t head[4] = { 0x43535348, 2, static_cast<std::uint32_t>(g_scene->Count()), static_cast<std::uint32_t>(g_test.shapes.nones.size()) };
			put(head, sizeof(head));
			const float where[7] = { a_place.middle.x, a_place.middle.y, a_place.middle.z, a_place.floor, a_place.forward.x, a_place.forward.y, a_place.forward.z };
			put(where, sizeof(where));
			for (const auto& t : g_scene->Tris()) {
				const float         corners[9] = { t.a.x, t.a.y, t.a.z, t.b.x, t.b.y, t.b.z, t.c.x, t.c.y, t.c.z };
				const std::uint32_t more[2] = { t.owner, (t.loose ? 1u : 0u) + (t.soft ? 2u : 0u) };
				put(corners, sizeof(corners));
				put(more, sizeof(more));
			}
			for (const auto& n : g_test.shapes.nones) {
				const float one[5] = { n.at.x, n.at.y, n.at.z, static_cast<float>(n.who), n.under };
				put(one, sizeof(one));
			}
			// And what the liquid has made of it: every wet cell of both levels, and every drop and stain.
			std::uint32_t cells = 0;
			for (const auto* g : { &g_test.ground, &g_test.upper }) {
				cells += static_cast<std::uint32_t>(g->Wet());
			}
			put(&cells, sizeof(cells));
			for (const auto* g : { &g_test.ground, &g_test.upper }) {
				for (std::size_t k = 0; k < g->Wet(); ++k) {
					float x = 0, y = 0;
					g->WetPlace(k, x, y);
					const float one[5] = { x, y, g->Own(x, y), g->Deep(x, y), g == &g_test.upper ? 1.0f : 0.0f };
					put(one, sizeof(one));
				}
			}
			const std::uint32_t drops = static_cast<std::uint32_t>(g_test.runs.runs.size());
			put(&drops, sizeof(drops));
			for (const auto& r : g_test.runs.runs) {
				const float one[8] = { r.at.x, r.at.y, r.at.z, r.normal.x, r.normal.y, r.normal.z, r.volume * 1e6f, (r.rests ? 1.0f : 0.0f) + (r.loose ? 2.0f : 0.0f) + (r.soft ? 4.0f : 0.0f) };
				put(one, sizeof(one));
			}
			// And every cell either level knows the height of within 1.6 m of him, wet or dry: where a puddle
			// stops at a straight line, this says whether the cells past it were ever looked at, and how high.
			{
				std::vector<float> known;
				const Vec3         from = g_scene->middle;
				int                level = 0;
				for (const auto* g : { &g_test.ground, &g_test.upper }) {
					for (int y = -40; y <= 40; ++y) {
						for (int x = -40; x <= 40; ++x) {
							const float px = from.x + static_cast<float>(x) * Ground::kCell, py = from.y + static_cast<float>(y) * Ground::kCell;
							if (g->Knows(px, py)) {
								known.insert(known.end(), { px, py, g->Own(px, py), g->Deep(px, py), static_cast<float>(level) });
							}
						}
					}
					++level;
				}
				const std::uint32_t count = static_cast<std::uint32_t>(known.size() / 5);
				put(&count, sizeof(count));
				if (count) {
					put(known.data(), known.size() * sizeof(float));
				}
			}
			SKSE::log::info("shapes: wrote {} triangles, {} places, {} wet cells and {} drops to {}", g_scene->Count(), g_test.shapes.nones.size(), cells, drops, path.string());
		}

		void ProbeShapes(bool a_on)
		{
			static bool          was = false;
			static std::uint64_t last = 0;
			static std::size_t   said = 0;
			auto&                ground = g_test.ground;
			if (!a_on) {
				if (was) {
					ground.frozen = false;
					was = false;
					said = 0;
				}
				return;
			}
			if (was && g_lookNow - last < 90) {
				return;  // every second and a half
			}
			last = g_lookNow;
			was = true;
			ground.frozen = true;
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* cell = player ? player->GetParentCell() : nullptr;
			auto* data = cell ? cell->GetRuntimeData().loadedData : nullptr;
			auto* root = data ? data->cell3D.get() : nullptr;
			if (!root) {
				return;
			}
			const Vec3 here = FromWorld(player->GetPosition()) + Vec3{ 0, 0, 0.8f };
			struct Seen
			{
				std::string name, kind, how;
				int         points = 0, triangles = 0, shown = 0;
				bool        read = false;
				float       away = 0;
			};
			struct Triangle
			{
				Vec3  a, b, c;
				float away = 0;
			};
			std::vector<Seen>     seen;
			std::vector<Triangle> triangles;
			int                   skinned = 0, all = 0, effects = 0;
			if (g_scene && g_scene->Count() > 0) {
				// With the shapes read: what was read, as the liquid has it.
				for (const auto& t : g_scene->Tris()) {
					Triangle tri{ t.a, t.b, t.c };
					// By the nearest of its corners and its middle: a wall of a few big triangles stands right beside
					// him with their middles further off, and was not outlined.
					tri.away = (std::min)((std::min)(Length(t.a - here), Length(t.b - here)), (std::min)(Length(t.c - here), Length((t.a + t.b + t.c) * (1.0f / 3.0f) - here)));
					if (tri.away < 3.0f) {
						triangles.push_back(tri);
					}
				}
			} else
			RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geom) {
				++all;
				const float away = Length(FromWorld(a_geom->worldBound.center) - here) - a_geom->worldBound.radius / kMetre;
				if (away > 3.0f || a_geom->GetAppCulled()) {
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				const auto& runtime = a_geom->GetGeometryRuntimeData();
				if (runtime.skinInstance) {
					++skinned;  // people, and what moves with bones
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				// Not what nothing can lie on: light and glow, haze and fog, fire (they are drawn with the
				// effect shader), markers, and this mod's own liquid.
				const char* shader = runtime.shaderProperty && runtime.shaderProperty->GetRTTI() ? runtime.shaderProperty->GetRTTI()->GetName() : "";
				bool        out = !shader || std::strstr(shader, "Effect") || std::strstr(shader, "Particle") || std::strstr(shader, "Sky") || std::strstr(shader, "Water");
				for (const RE::NiAVObject* up = a_geom; up && !out; up = up->parent) {
					const char* name = up->name.c_str();
					out = name && (std::strstr(name, "Viscous") || std::strstr(name, "Marker") || std::strstr(name, "ParticleLight") || std::strstr(name, "EditorMarker"));
				}
				if (out) {
					++effects;
					return RE::BSVisit::BSVisitControl::kContinue;
				}
				Seen s;
				s.name = a_geom->name.c_str() ? a_geom->name.c_str() : "";
				for (auto* up = a_geom->parent; up && s.name.size() < 90; up = up->parent) {
					if (up->name.c_str() && *up->name.c_str()) {
						s.name += " < "s + up->name.c_str();
					}
				}
				s.kind = a_geom->GetRTTI() && a_geom->GetRTTI()->GetName() ? a_geom->GetRTTI()->GetName() : "?";
				s.away = (std::max)(0.0f, away);
				auto*       shape = a_geom->AsTriShape();
				const auto* buffer = runtime.rendererData;
				s.points = shape ? shape->GetTrishapeRuntimeData().vertexCount : 0;
				s.triangles = shape ? shape->GetTrishapeRuntimeData().triangleCount : 0;
				if (!shape) {
					s.how = "not a triangle shape";
				} else if (!buffer) {
					s.how = "nothing to draw it from";
				} else if (!buffer->rawVertexData || !buffer->rawIndexData) {
					s.how = !buffer->rawVertexData ? "its points are not kept" : "its triangles are not kept";
				} else if (s.points <= 0 || s.triangles <= 0) {
					s.how = "empty";
				} else {
					std::uint64_t desc = 0;
					std::memcpy(&desc, &buffer->vertexDesc, sizeof(desc));
					const std::uint32_t stride = (desc & 0xF) * 4;
					const std::uint32_t uv = buffer->vertexDesc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_TEXCOORD0);
					const bool          whole = uv >= 16 || uv == 0;
					if (stride < 8) {
						s.how = "points too short to read";
					} else {
						s.read = true;
						s.how = std::format("{} bytes a point, {} numbers", stride, whole ? "whole" : "half");
						const auto& world = a_geom->world;
						const auto  point = [&](std::uint16_t a_index) {
							const auto*  at = buffer->rawVertexData + static_cast<std::size_t>(a_index) * stride;
							RE::NiPoint3 p;
							if (whole) {
								std::memcpy(&p, at, 12);
							} else {
								std::uint16_t h[3];
								std::memcpy(h, at, 6);
								p = { HalfFloat(h[0]), HalfFloat(h[1]), HalfFloat(h[2]) };
							}
							return FromWorld(world * p);
						};
						for (int t = 0; t < s.triangles; ++t) {
							const std::uint16_t* i = buffer->rawIndexData + static_cast<std::size_t>(t) * 3;
							if (i[0] >= s.points || i[1] >= s.points || i[2] >= s.points) {
								continue;
							}
							Triangle tri{ point(i[0]), point(i[1]), point(i[2]) };
							tri.away = Length((tri.a + tri.b + tri.c) * (1.0f / 3.0f) - here);
							if (tri.away < 3.0f && std::isfinite(tri.away)) {
								triangles.push_back(tri);
								++s.shown;
							}
						}
					}
				}
				seen.push_back(std::move(s));
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			// The nearest ten thousand, each with corners of its own.
			std::sort(triangles.begin(), triangles.end(), [](const Triangle& a, const Triangle& b) { return a.away < b.away; });
			const std::size_t most = (std::min)(triangles.size(), static_cast<std::size_t>(Film::kSpots) / 3 - 1);
			auto&             shown = ground.shown;
			shown.spots.clear();
			shown.corners.clear();
			for (std::size_t k = 0; k < most; ++k) {
				const auto& t = triangles[k];
				Vec3        n = Cross(t.b - t.a, t.c - t.a);
				const float l = Length(n);
				n = l > 1e-9f ? n * (1.0f / l) : Vec3{ 0, 0, 1 };
				for (const Vec3* p : { &t.a, &t.b, &t.c }) {
					Ground::Spot spot;
					spot.at = *p + n * 0.005f;
					spot.normal = n;
					spot.deep = 0.001f;
					shown.corners.push_back(static_cast<std::uint16_t>(shown.spots.size()));
					shown.spots.push_back(spot);
				}
			}
			shown.mark = 0x9E3779B97F4A7C15ull ^ (g_lookNow * 1099511628211ull);
			if (seen.size() != said) {
				said = seen.size();
				std::sort(seen.begin(), seen.end(), [](const Seen& a, const Seen& b) { return a.away < b.away; });
				int         read = 0;
				std::map<std::string, std::array<int, 2>> kinds;
				for (const auto& s : seen) {
					read += s.read;
					++kinds[s.kind][s.read ? 0 : 1];
				}
				SKSE::log::info("probe: {} shapes drawn in this cell, {} within 3 m of him to lie on ({} that move with bones and {} lights, effects, markers and this mod's own were left out): {} could be read, {} could not. {} triangles within 3 m, {} of them shown",
					all, seen.size(), skinned, effects, read, seen.size() - static_cast<std::size_t>(read), triangles.size(), most);
				for (const auto& [kind, n] : kinds) {
					SKSE::log::info("probe:   kind {}: {} read, {} not", kind, n[0], n[1]);
				}
				for (std::size_t k = 0; k < seen.size() && k < 80; ++k) {
					const auto& s = seen[k];
					SKSE::log::info("probe:   {:.1f} m  {}  {} points, {} triangles ({} near)  {}  {}  |  {}", s.away, s.kind, s.points, s.triangles, s.shown, s.read ? "READ" : "NOT READ", s.how, s.name);
				}
			}
		}

		// The puddles on the ground, in the last piece of the layer's mesh. They lie in the world, and the
		// mesh hangs on him, so they are placed anew every frame. Drawing thread, with g_lock held.
		void WritePuddles(const Menu::Settings& a_set, bool a_visible, REX::W32::ID3D11DeviceContext* a_context, double& a_upload)
		{
			const int have = g_filmPieces.load();
			auto*     geom = have > 1 ? g_film[static_cast<std::size_t>(have - 1)].load() : nullptr;
			auto*     tri = geom ? geom->GetGeometryRuntimeData().rendererData : nullptr;
			if (!tri || !tri->vertexBuffer || !tri->indexBuffer) {
				return;
			}
			const auto& shown = g_test.ground.shown;
			const bool  draw = a_visible && a_set.showLayer;
			const auto  spots = draw ? (std::min)(shown.spots.size(), static_cast<std::size_t>(Film::kSpots)) : 0;
			const auto  corners = spots > 0 ? static_cast<std::uint32_t>((std::min)(shown.corners.size(), static_cast<std::size_t>(Film::kTriangles) * 3)) : 0;
			if (geom->GetAppCulled() != (corners == 0)) {
				geom->SetAppCulled(corners == 0);
			}
			if (corners == 0 && g_puddleShown == 0) {
				return;
			}
			SetSurface(geom, a_set, a_set.puddleReflection);
			const auto& world = geom->world;
			const auto  turn = world.rotate.Transpose();
			const float shrink = 1.0f / world.scale;
			for (std::size_t k = 0; k < spots; ++k) {
				const auto& s = shown.spots[k];
				const auto  l = turn * (ToWorld(s.at) - world.translate) * shrink;
				const auto  n = turn * RE::NiPoint3{ s.normal.x, s.normal.y, s.normal.z };
				BuildSpot(g_filmVerts[k], { l.x, l.y, l.z }, { n.x, n.y, n.z }, s.deep, s.dry, s.hue);
			}
			const auto t0 = Clock::now();
			const auto send = [&](auto* a_buffer, const void* a_from, std::size_t a_bytes) {
				const REX::W32::D3D11_BOX box{ 0, 0, 0, static_cast<std::uint32_t>(a_bytes), 1, 1 };
				a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(a_buffer), 0, &box, a_from, 0, 0);
			};
			if (corners > 0) {
				send(tri->vertexBuffer, g_filmVerts.data(), spots * sizeof(Vertex));
			}
			const auto mark = corners > 0 ? shown.mark : 0;
			if (corners != g_puddleShown || mark != g_puddleMark) {
				if (corners > 0) {
					std::copy_n(shown.corners.begin(), corners, g_filmCorners.begin());
				}
				const auto most = (std::max)(corners, g_puddleShown);
				std::fill(g_filmCorners.begin() + corners, g_filmCorners.begin() + most, std::uint16_t{ 0 });
				send(tri->indexBuffer, g_filmCorners.data(), most * sizeof(std::uint16_t));
				g_puddleShown = corners;
				g_puddleMark = mark;
			}
			a_upload += std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
		}

		// A frame the liquid is late for: the layer and the streaks of the frame before are drawn again
		// where his body is now, so they do not trail behind him. Strands and loose drops stay as they
		// were for this one frame. Drawing thread, with g_lock held, while the work beside the game goes on.
		// Held by his skin, or lying on it.
		bool OnHim(const Thread& a_t)
		{
			if (a_t.Rooted(0) || a_t.Rooted(1)) {
				return true;
			}
			for (const auto& touch : a_t.touch) {
				if (touch.shape >= 0) {
					return true;
				}
			}
			return false;
		}

		// The strands on a late frame. They were built for where he was; he has moved on. An end held by
		// skin goes with that skin, an end in the air stays where it was in the world, and what lies
		// between is shared out along the strand. Drawing thread, with g_lock held.
		void WriteTubesAgain(REX::W32::ID3D11DeviceContext* a_context)
		{
			auto* geom = g_geom.load();
			auto* tri = geom ? geom->GetGeometryRuntimeData().rendererData : nullptr;
			if (!tri || !tri->vertexBuffer || g_lateTubes.size() != kLong.tubes + kShort.tubes || g_verts.size() < kVerts || g_shownLong + g_shownShort == 0) {
				return;
			}
			g_lateVerts.resize(g_verts.size());
			const auto  then = g_tubeWorld;
			const auto& world = geom->world;
			const auto  turn = world.rotate.Transpose();
			const float shrink = 1.0f / world.scale;
			const auto  tubes = static_cast<int>(g_shownLong + g_shownShort);
			Jobs::RunAside(tubes, [&](int a_index) {
				const bool          isLong = static_cast<std::uint32_t>(a_index) < g_shownLong;
				const auto&         kind = isLong ? kLong : kShort;
				const std::uint32_t nth = isLong ? static_cast<std::uint32_t>(a_index) : static_cast<std::uint32_t>(a_index) - g_shownLong;
				const std::uint32_t first = isLong ? nth * kLong.TubeVerts() : kLong.Verts() + nth * kShort.TubeVerts();
				const auto&         late = g_lateTubes[isLong ? nth : kLong.tubes + nth];
				Pose                nowAt[2];
				bool                has[2];
				for (int e = 0; e < 2; ++e) {
					has[e] = late.tri[e] >= 0 && Bodies::LatePlaced(g_lateBody->body, g_test.figure.rest, late.tri[e], nowAt[e]);
				}
				for (std::uint32_t v = 0; v < kind.TubeVerts(); ++v) {
					Vertex     out = g_verts[first + v];
					const auto was = then.rotate * (RE::NiPoint3{ out.pos[0], out.pos[1], out.pos[2] } * then.scale) + then.translate;
					const Vec3  p = FromWorld(was);
					const float along = static_cast<float>(v / kind.RingVerts()) / static_cast<float>(kind.rings - 1);
					const Vec3  a = has[0] ? nowAt[0].ToWorld(late.then[0].ToLocal(p)) : p, b = has[1] ? nowAt[1].ToWorld(late.then[1].ToLocal(p)) : p;
					const auto  l = turn * (ToWorld(a * (1 - along) + b * along) - world.translate) * shrink;
					out.pos[0] = l.x;
					out.pos[1] = l.y;
					out.pos[2] = l.z;
					g_lateVerts[first + v] = out;
				}
			});
			const auto send = [&](std::uint32_t a_first, std::uint32_t a_count) {
				if (a_count > 0) {
					constexpr auto            size = static_cast<std::uint32_t>(sizeof(Vertex));
					const REX::W32::D3D11_BOX box{ a_first * size, 0, 0, (a_first + a_count) * size, 1, 1 };
					a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, &box, g_lateVerts.data() + a_first, 0, 0);
				}
			};
			send(0, g_shownLong * kLong.TubeVerts());
			send(kLong.Verts(), g_shownShort * kShort.TubeVerts());
		}

		// See g_armNode. Drawing thread, with g_lock held. a_fresh: the liquid's own work is done for this frame,
		// so the streaks can be taken from it; if not, those kept from the last such frame are used.
		// The drops and strings on his forearms and hands, on the arms the game draws: each is moved as a
		// whole from the skin of his body it lies on or hangs from to where that skin is on those arms.
		// After Bodies::Late with the arms' bones, on the drawing thread, while no work goes on beside the game.
		void WriteArmTubes(const Menu::Settings& a_set, REX::W32::ID3D11DeviceContext* a_context)
		{
			auto* geom = g_armTube.load();
			auto* tri = geom ? geom->GetGeometryRuntimeData().rendererData : nullptr;
			if (!tri || !tri->vertexBuffer || !g_lateBody) {
				return;
			}
			g_armVerts.resize(kVerts);
			const auto& world = geom->world;
			const auto  turn = world.rotate.Transpose();
			const float shrink = 1.0f / world.scale;
			struct Job
			{
				const Thread*   piece;
				const TubeKind* kind;
				Vertex*         out;
				int             tri;
			};
			static std::vector<Job> jobs;
			jobs.clear();
			std::uint32_t usedLong = 0, usedShort = 0;
			for (const auto& piece : g_test.pieces) {
				if (!(piece.Segments() == 2 ? a_set.showDrops : a_set.showStrings)) {
					continue;
				}
				const int on = ArmAnchor(piece);
				if (on < 0) {
					continue;
				}
				// Strings on his hands are left out: the fist he sees is shaped unlike his body's hand, and
				// strings between its fingers were dragged about. Drops, the layer and the streaks stay.
				if (piece.Segments() > 2 && !a_set.firstHands && OnHand(piece)) {
					continue;
				}
				g_armMost = static_cast<std::size_t>(std::clamp(a_set.firstMost, 10.0f, 200.0f));
				if (jobs.size() >= g_armMost) {
					++g_minute.armOver;
					break;
				}
				const bool wantsLong = piece.Segments() > 6;
				if ((wantsLong && usedLong < kLong.tubes) || (usedShort == kShort.tubes && usedLong < kLong.tubes)) {
					jobs.push_back({ &piece, &kLong, g_armVerts.data() + usedLong * kLong.TubeVerts(), on });
					++usedLong;
				} else if (usedShort < kShort.tubes) {
					jobs.push_back({ &piece, &kShort, g_armVerts.data() + kLong.Verts() + usedShort * kShort.TubeVerts(), on });
					++usedShort;
				}
			}
			g_minute.armMost = (std::max)(g_minute.armMost, static_cast<std::uint64_t>(jobs.size()));
			const auto& body = g_lateBody->body;
			Jobs::Run(static_cast<int>(jobs.size()), [&](int a_index) {
				static thread_local std::vector<Vec3>  points, press, at;
				static thread_local std::vector<float> radii, solid;
				const auto&                            job = jobs[static_cast<std::size_t>(a_index)];
				const Pose                             then = g_test.Skin().Placed(job.tri);
				Pose                                   here;
				if (!Bodies::LatePlaced(body, g_test.figure.rest, job.tri, here)) {
					HideTube(*job.kind, job.out);
					return;
				}
				points.clear();
				g_test.Shown(*job.piece, g_armPlace, at, press);
				for (const auto& p : at) {
					const auto l = turn * (ToWorld(here.ToWorld(then.ToLocal(p))) - world.translate) * shrink;
					points.push_back({ l.x, l.y, l.z });
				}
				for (auto& p : press) {
					const Vec3 d = here.ToWorld(then.ToLocal(then.a + p)) - here.a;
					const auto n = turn * RE::NiPoint3{ d.x, d.y, d.z };
					p = { n.x, n.y, n.z };
				}
				PointRadii(*job.piece, radii);
				solid.clear();
				for (float& r : radii) {
					solid.push_back(r / kSolid);
					r = (std::max)(r * kMetre, 0.02f) * shrink;
				}
				BuildTube(*job.kind, job.out, points, radii, press, solid, DryLook(a_set.test.fluid, job.piece->warm), job.piece->hue);
			});
			const auto sendLong = (std::max)(usedLong, g_armShownLong), sendShort = (std::max)(usedShort, g_armShownShort);  // also clears tubes no longer used
			for (auto n = usedLong; n < sendLong; ++n) {
				HideTube(kLong, g_armVerts.data() + n * kLong.TubeVerts());
			}
			for (auto n = usedShort; n < sendShort; ++n) {
				HideTube(kShort, g_armVerts.data() + kLong.Verts() + n * kShort.TubeVerts());
			}
			const auto send = [&](std::uint32_t a_first, std::uint32_t a_count) {
				if (a_count > 0) {
					constexpr auto            size = static_cast<std::uint32_t>(sizeof(Vertex));
					const REX::W32::D3D11_BOX box{ a_first * size, 0, 0, (a_first + a_count) * size, 1, 1 };
					a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, &box, g_armVerts.data() + a_first, 0, 0);
				}
			};
			send(0, sendLong * kLong.TubeVerts());
			send(kLong.Verts(), sendShort * kShort.TubeVerts());
			g_armShownLong = usedLong;
			g_armShownShort = usedShort;
			const bool none = usedLong + usedShort == 0;
			if (geom->GetAppCulled() != none) {
				geom->SetAppCulled(none);
			}
		}

		// The settings as they are in use: in a scene, liquid only comes when someone comes.
		Menu::Settings Effective()
		{
			auto s = Menu::Get();
			g_sceneActors.clear();
			// With the test bench switched off (or waiting, after everything was cleaned away), liquid only
			// ever comes from scenes and the Testing page's buttons.
			const bool scenes = g_foundScenes && s.scenes;
			const bool off = s.testOff >= 0.5f || g_benchHeld;
			if (!s.show || (!scenes && !off)) {
				if (std::exchange(g_sceneMode, false)) {
					Menu::SetGiverLiquid({}, false);
				}
				if (s.testColourOn >= 0.5f) {
					std::copy(std::begin(s.testColour), std::end(s.testColour), std::begin(s.test.fluid.colour));  // the bench's own colour
				}
				return s;
			}
			const bool running = scenes && Scenes::Running();
			if ((running || off) && !std::exchange(g_sceneMode, true)) {
				SKSE::log::info("{}", off ? "the test bench is off or waiting: liquid only comes from scenes" : "scenes: a scene is going on: liquid comes from those in it from now on (until the test bench is used again)");
			}
			if (!g_sceneMode && s.testColourOn >= 0.5f) {
				std::copy(std::begin(s.testColour), std::end(s.testColour), std::begin(s.test.fluid.colour));
			}
			Who::Creatures(g_foundCreatures && s.creatures);
			auto* player = RE::PlayerCharacter::GetSingleton();
			for (const auto& handle : Scenes::Actors()) {
				const auto  actor = handle.get();
				std::string why;
				if (!actor || actor.get() == player || !actor->Is3DLoaded() || ChildCheck::IsChild(actor.get(), why)) {
					continue;
				}
				// A creature only with the part for creatures switched on (and More Nasty Critters there).
				if (!actor->HasKeywordString("ActorTypeNPC") && !(g_foundCreatures && s.creatures)) {
					continue;
				}
				g_sceneActors.push_back(actor.get());
			}
			if (const int want = Menu::ComeWanted()) {  // the Testing page's buttons: as if she or he had come in a scene
				Scenes::Pretend(want == 1 && player ? player->GetHandle() : Who::LookedAt());
			}
			RE::ActorHandle came;
			while (Scenes::TakeClimax(came)) {
				const auto  actor = came.get();
				std::string why;
				if (!actor || !actor->Is3DLoaded() || ChildCheck::IsChild(actor.get(), why) || (!actor->HasKeywordString("ActorTypeNPC") && !(g_foundCreatures && s.creatures))) {
					continue;
				}
				const auto entry = Who::For(actor.get());
				std::erase_if(g_givers, [&](const Giver& a_g) { return a_g.who == came; });  // again: from the start
				// Coming again soon after gives less: what there is comes back over some minutes.
				auto&      person = ComerOf(came);
				const auto when = Clock::now();
				if (person.came.time_since_epoch().count()) {
					person.supply = (std::min)(1.0f, person.supply + std::chrono::duration<float>(when - person.came).count() / (60.0f * (std::max)(0.5f, s.climaxRecover)));
				}
				person.came = when;
				Giver g;
				g.who = came;
				g.until = when + std::chrono::seconds(20);
				const bool has = GiverFluid(actor.get(), entry, s, g.fluid, g.liquid);
				g.amount = entry.amount * person.supply;
				g.force = entry.force;
				person.supply *= 1.0f - std::clamp(s.climaxLess, 0.0f, 0.9f);
				person.dribble = 0;
				if (g_givers.size() < 12) {
					g_givers.push_back(g);
				}
				g_sceneMode = true;
				SKSE::log::info("scenes: liquid from {}: \"{}\"{}, {:.2f} times the amount, colour {:.0f} {:.0f} {:.0f}", actor->GetDisplayFullName(), entry.liquid.empty() ? s.liquid : entry.liquid,
					has ? "" : " (no such file: the Liquids page's)", g.amount, g.fluid.colour[0], g.fluid.colour[1], g.fluid.colour[2]);
			}
			if (Scenes::TakeEnded() && !running && s.cleanAfterScene) {
				g_sceneClean = true;
			}
			if (g_sceneMode) {
				s.test.kind = TestKind::kShaft;
				s.test.keepGoing = true;
				s.test.quiet = true;
				s.test.keepAll = s.keepAtStart >= 0.5f;
				// Bodies in a scene move hard and in time: what would shake liquid off a walker must not here.
				s.test.fluid.jerk = s.sceneJerk;
				s.test.fluid.fling *= s.sceneFling;
			}
			return s;
		}

		void DrawArms(const Menu::Settings& a_set, REX::W32::ID3D11DeviceContext* a_context, bool a_fresh, bool a_on)
		{
			auto* streaks = g_armStreaks.load();
			auto* node = g_armNode.get();
			if (!node || !streaks) {
				return;
			}
			const auto each = [&](const std::function<void(RE::BSGeometry*)>& a_do) {
				a_do(streaks);
				for (auto& piece : g_armFilm) {
					if (auto* geom = piece.load()) {
						a_do(geom);
					}
				}
			};
			auto*      player = RE::PlayerCharacter::GetSingleton();
			auto*      arms = player ? player->Get3D(true) : nullptr;
			// (Not with the liquid switched off for first person: the arms' copy went on showing what it last held.)
			const bool on = a_on && a_set.show && a_set.inFirst && a_set.firstArms && g_lateBody && arms && node->parent == arms && !g_swapping;
			if (!on) {
				if (std::exchange(g_armsShown, false)) {
					each([](RE::BSGeometry* a_geom) { a_geom->SetAppCulled(true); });
					if (auto* tube = g_armTube.load()) {
						tube->SetAppCulled(true);
					}
					// His body's own copy is written out afresh, whatever the arms' left there.
					g_shownFilm.fill(Film::kTriangles * 3);
					g_sentMark.fill(0);
					g_shownStreaks = StreakKind::streaks;
				}
				return;
			}
			const auto  begun = Clock::now();
			const auto& body = g_lateBody->body;
			const auto& nodes = g_lateBody->nodes;
			ArmMap(*g_lateBody, arms);
			g_armBones.resize(nodes.size());
			for (std::size_t i = 0; i < nodes.size(); ++i) {
				const auto world = ArmWorld(*g_lateBody, i, true);
				auto& bone = g_armBones[i];
				bone.at = FromWorld(world.translate);
				bone.scale = world.scale;
				for (int j = 0; j < 3; ++j) {
					for (int k = 0; k < 3; ++k) {
						bone.turn.m[j][k] = world.rotate.entry[j][k];
					}
				}
			}
			Bodies::Late(body, g_armBones);
			if (a_fresh) {
				const auto& lines = g_test.trails.lines;
				const auto  used = (std::min)(static_cast<std::uint32_t>(lines.size()), StreakKind::streaks);
				g_lateStreaks.resize(used);
				for (std::uint32_t i = 0; i < used; ++i) {
					g_lateStreaks[i] = lines[i].ready;
				}
			}
			if (!std::exchange(g_armsShown, true)) {
				streaks->SetAppCulled(false);
				if (auto* first = g_armFilm[0].load()) {
					first->SetAppCulled(false);
				}
			}
			// The same writing as for his body, into the arms' copy of the mesh
			const auto swap = [&] {
				for (std::size_t p = 0; p < g_film.size(); ++p) {
					auto* mine = g_film[p].load();
					g_film[p] = g_armFilm[p].load();
					g_armFilm[p] = mine;
				}
				auto* mine = g_streaks.load();
				g_streaks = g_armStreaks.load();
				g_armStreaks = mine;
				std::swap(g_shownFilm, g_armShownFilm);
				std::swap(g_sentMark, g_armSentMark);
				std::swap(g_shownStreaks, g_armShownStreaks);
			};
			swap();
			g_armsOnly = true;
			double upload = 0;
			WriteStreaks(a_set, true, a_context, upload, true);
			WriteFilm(a_set, true, a_context, upload, true);
			g_armsOnly = false;
			swap();
			if (a_fresh) {  // on a late frame they stay as they are: they hang on the arms and go along
				WriteArmTubes(a_set, a_context);
				++g_minute.armFrames;
			}
			g_minute.armsUs += std::chrono::duration<double, std::micro>(Clock::now() - begun).count();
		}

		void DrawAgain(const Menu::Settings& a_set)
		{
			auto* context = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().context;
			if (!g_lateBody || g_swapping || !context) {
				return;
			}
			// Nothing is drawn again in a view the liquid is switched off for: it has been cleared there.
			if (auto* view = RE::PlayerCamera::GetSingleton(); !a_set.show || !(view && view->IsInFirstPerson() ? a_set.inFirst : a_set.inThird)) {
				return;
			}
			const auto& nodes = g_lateBody->nodes;
			g_lateBones.resize(nodes.size());
			RE::NiTransform carry;
			const bool      placed = g_armsPlaced && ArmCarry(*g_lateBody, carry, false);
			for (std::size_t i = 0; i < nodes.size(); ++i) {
				const auto  world = ArmSim(*g_lateBody, i, placed ? &carry : nullptr, g_armBlend);
				auto&       bone = g_lateBones[i];
				bone.at = FromWorld(world.translate);
				bone.scale = world.scale;
				for (int j = 0; j < 3; ++j) {
					for (int k = 0; k < 3; ++k) {
						bone.turn.m[j][k] = world.rotate.entry[j][k];
					}
				}
			}
			HoldFace(g_lateBody->body, g_lateBones);
			Bodies::Late(g_lateBody->body, g_lateBones);
			double upload = 0;
			WriteStreaks(a_set, !g_ownEyes || g_hideHis, context, upload, true);
			WriteFilm(a_set, !g_ownEyes || g_hideHis, context, upload, true);
			WritePuddles(a_set, true, context, upload);
			if (auto* camera = RE::PlayerCamera::GetSingleton()) {
				DrawArms(a_set, context, false, g_ownEyes && camera->IsInFirstPerson());
			}
			WriteTubesAgain(context);
			++g_minute.again;
		}

		// The pictures the liquid is drawn with, made again when its colours change. If the game's copy
		// can't be written to, the ones on disk stay in use.
		void Recolour(const Fluid& a_f, REX::W32::ID3D11DeviceContext* a_context)
		{
			const auto key = Look::Key(a_f);
			if (key == g_lookKey || g_lookFailed) {
				return;
			}
			g_lookKey = key;
			static std::vector<std::uint8_t> pixels;
			const auto                       put = [&](RE::BSGeometry* a_geom, int a_wide, void (*a_make)(const Fluid&, std::vector<std::uint8_t>&), const char* a_name) {
				auto* prop = a_geom ? netimmerse_cast<RE::BSLightingShaderProperty*>(a_geom->GetGeometryRuntimeData().shaderProperty.get()) : nullptr;
				auto* material = prop ? static_cast<RE::BSLightingShaderMaterialBase*>(prop->material) : nullptr;
				auto* source = material ? material->diffuseTexture.get() : nullptr;
				auto* texture = source && source->rendererTexture ? reinterpret_cast<REX::W32::ID3D11Texture2D*>(source->rendererTexture->texture) : nullptr;
				if (!texture) {
					SKSE::log::warn("colours: {} has no picture to write to", a_name);
					return false;
				}
				REX::W32::D3D11_TEXTURE2D_DESC desc{};
				texture->GetDesc(&desc);
				const bool blueFirst = desc.format == REX::W32::DXGI_FORMAT_B8G8R8A8_UNORM || desc.format == REX::W32::DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
				const bool redFirst = desc.format == REX::W32::DXGI_FORMAT_R8G8B8A8_UNORM || desc.format == REX::W32::DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
				if (desc.width != static_cast<std::uint32_t>(a_wide) || desc.height != static_cast<std::uint32_t>(Look::kHigh) || desc.mipLevels != 1 || (!blueFirst && !redFirst) ||
					desc.usage != REX::W32::D3D11_USAGE_DEFAULT) {
					SKSE::log::warn("colours: the picture of {} is {} x {} with {} sizes, kind {}, use {}: it can't be changed while the game runs", a_name, desc.width, desc.height, desc.mipLevels, static_cast<int>(desc.format), static_cast<int>(desc.usage));
					return false;
				}
				a_make(a_f, pixels);
				if (redFirst) {
					for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
						std::swap(pixels[i], pixels[i + 2]);
					}
				}
				a_context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(texture), 0, nullptr, pixels.data(), static_cast<std::uint32_t>(a_wide) * 4, 0);
				return true;
			};
			// All pieces of the layer share one picture.
			const bool ok = put(g_film[0].load(), Look::kLayerWide, Look::Layer, "the layer") && put(g_streaks.load(), Look::kStringWide, Look::Streak, "the streaks") &&
							put(g_geom.load(), Look::kStringWide, Look::String, "the strands");
			if (!ok) {
				g_lookFailed = true;
				SKSE::log::warn("colours: the liquid keeps the colours of the pictures on disk");
				return;
			}
			static int said = 0;
			if (++said <= 20) {
				SKSE::log::info("colours: fresh {:.0f} {:.0f} {:.0f}, dried {:.0f} {:.0f} {:.0f}, changes {:.2f}", a_f.colour[0], a_f.colour[1], a_f.colour[2], a_f.dried[0], a_f.dried[1], a_f.dried[2], a_f.changes);
			}
		}

		// Drawing thread, with g_lock held.
		void Write(RE::BSGeometry* a_geom, const Menu::Settings& a_set, float a_dt)
		{
			const auto begun = Clock::now();
			// The liquid is worked out beside the game. If that is late for once, the game does not
			// wait for it: this frame shows what the last one did, and the time is made up after.
			static float owed = 0;
			static int   late = 0;
			if (late < 3 && !Jobs::WaitFor(1.5)) {
				++late;
				++g_runLate;
				owed += a_dt;
				DrawAgain(a_set);
				return;
			}
			Jobs::Wait();
			g_swapping = false;
			late = 0;
			a_dt += std::exchange(owed, 0.0f);
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			auto* context = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().context;
			if (!tri || !tri->vertexBuffer || !context) {
				return;
			}
			SetSurface(a_geom, a_set);
			const auto t0 = Clock::now();
			// Someone who only ever plays in one view switches the other off: nothing is worked out or drawn there.
			auto*      view = RE::PlayerCamera::GetSingleton();
			const bool viewOn = view && view->IsInFirstPerson() ? a_set.inFirst : a_set.inThird;
			const auto now = a_set.show && viewOn ? Simulate(a_set, a_dt) : Now{};
			const bool visible = now.visible;
			const auto t1 = Clock::now();

			// In first person the game does not draw his body, and the mesh hangs beside it so that drops in
			// the air and puddles stay. What lies on him or hangs from him must then not be drawn either:
			// it showed as a ghost of him. (On a partner too, for now: they are one body to the liquid.)
			auto*      camera_ = RE::PlayerCamera::GetSingleton();
			auto*      player_ = RE::PlayerCharacter::GetSingleton();
			auto*      body_ = player_ ? player_->Get3D(false) : nullptr;
			// Also while his body is hidden for any other reason: the free camera, started from first
			// person, leaves it hidden.
			// (Not hidden in first person: a mod that shows his whole body there. The liquid on it is then drawn as ever.)
			const bool ownEyes = a_set.firstPerson && body_ && body_->GetAppCulled() && ((camera_ && camera_->IsInFirstPerson()) || body_ == g_hungRoot);
			g_ownEyes = ownEyes;
			// Other people are part of the body: what lies on them stays drawn, only his own is left out. (Not
			// when the arms' copy shares his body's mesh file: then his body's copy cannot be drawn beside it.)
			const bool split = ownEyes && g_who.size() > 1 && g_body && (g_armTube.load() || !g_armNode);
			if (split) {
				HisMap(*g_body);
			}
			if (split != g_hideHis) {  // what is drawn of the layer changes without the layer changing: all of it is written out afresh
				g_shownFilm.fill(Film::kTriangles * 3);
				g_sentMark.fill(0);
				g_shownStreaks = StreakKind::streaks;
			}
			g_hideHis = split;
			// Who has liquid on them, for FindPeople: looked at here, where nothing works beside the game.
			if (g_body && Clock::now() - g_wetLooked > std::chrono::milliseconds(400)) {
				g_wetLooked = Clock::now();
				g_wetPeople.clear();
				const auto& people = g_body->people;
				const auto  whose = [&](int a_tri) {
					for (const auto& p : people) {
						if (a_tri >= 0 && static_cast<std::uint32_t>(a_tri) >= p[1] && static_cast<std::uint32_t>(a_tri) < p[2]) {
							if (p[0] != 0 && std::find(g_wetPeople.begin(), g_wetPeople.end(), p[0]) == g_wetPeople.end()) {
								g_wetPeople.push_back(p[0]);
							}
							return;
						}
					}
				};
				if (people.size() > 1) {
					int last = -1;
					for (const auto& d : g_test.film.drawn) {
						if (d.deep > 0 && d.tri != last) {
							whose(last = d.tri);
						}
					}
					for (const auto& piece : g_test.pieces) {
						for (const auto& touch : piece.touch) {
							if (touch.shape >= 0) {
								whose(touch.shape);
								break;
							}
						}
					}
				}
			}
			g_armsWant = ownEyes && a_set.firstArms && camera_ && camera_->IsInFirstPerson();
			g_armLift = a_set.firstLift * 0.001f;
			g_armFollow = std::clamp(a_set.firstFollow, 0.0f, 1.0f);
			// First person: a loose piece right at his eyes (let go of his head or chest) would fill his view.
			const Vec3 eyeAt = camera_ && camera_->cameraRoot ? FromWorld(camera_->cameraRoot->world.translate) : Vec3{};
			const auto atEyes = [&](const Thread& a_t) {
				for (const auto& q : a_t.pos) {
					const Vec3 d = q - eyeAt;
					if (Dot(d, d) < 0.35f * 0.35f) {
						return true;
					}
				}
				return false;
			};
			std::uint32_t usedLong = 0, usedShort = 0;
			if (visible) {
				const auto& world = a_geom->world;
				const auto  turn = world.rotate.Transpose();
				const float shrink = 1.0f / world.scale;
				// Never drawn much finer than a pixel, or a thin thread flickers into dots.
				auto*       camera = RE::PlayerCamera::GetSingleton();
				const auto  eye = camera && camera->cameraRoot ? camera->cameraRoot->world.translate : world.translate;
				const float finest = std::clamp(eye.GetDistance(ToWorld(g_test.ends[0])) * 0.0008f, 0.02f, 0.5f);

				// Strands with many points get the long tubes while there are any, the rest the short ones.
				struct Job
				{
					const Thread*   piece;
					const TubeKind* kind;
					Vertex*         out;
					std::uint32_t   slot;
				};
				g_lateTubes.resize(kLong.tubes + kShort.tubes);
				g_tubeWorld = world;
				static std::vector<Job> jobs;
				jobs.clear();
				for (const auto& piece : g_test.pieces) {
					if (!(piece.Segments() == 2 ? a_set.showDrops : a_set.showStrings)) {
						continue;
					}
					if (ownEyes && ((split ? OnHimself(piece) : OnHim(piece)) || atEyes(piece))) {
						continue;  // on a body that is not drawn: it would hang in the air where the body is
					}
					const bool wantsLong = piece.Segments() > 6;
					if ((wantsLong && usedLong < kLong.tubes) || (usedShort == kShort.tubes && usedLong < kLong.tubes)) {
						jobs.push_back({ &piece, &kLong, g_verts.data() + usedLong * kLong.TubeVerts(), usedLong });
						++usedLong;
					} else if (usedShort < kShort.tubes) {
						jobs.push_back({ &piece, &kShort, g_verts.data() + kLong.Verts() + usedShort * kShort.TubeVerts(), kLong.tubes + usedShort });
						++usedShort;
					}
				}
				Jobs::Run(static_cast<int>(jobs.size()), [&](int a_index) {
					static thread_local std::vector<Vec3>  points, press, at;
					static thread_local std::vector<float> radii, solid;
					const auto&                            job = jobs[static_cast<std::size_t>(a_index)];
					points.clear();
					// For a late frame: the skin its held ends hang from, as it lies now.
					auto& late = g_lateTubes[job.slot];
					for (int e = 0; e < 2; ++e) {
						late.tri[e] = UsesBody(a_set.test.kind) && job.piece->Rooted(e) ? job.piece->root[e].tri : -1;
						if (late.tri[e] >= 0) {
							late.then[e] = g_test.Skin().Placed(late.tri[e]);
						}
					}
					g_test.Shown(*job.piece, now.place, at, press);
					for (const auto& p : at) {
						const auto l = turn * (ToWorld(p) - world.translate) * shrink;
						points.push_back({ l.x, l.y, l.z });
					}
					for (auto& p : press) {
						const auto n = turn * RE::NiPoint3{ p.x, p.y, p.z };
						p = { n.x, n.y, n.z };
					}
					PointRadii(*job.piece, radii);
					if (job.piece->wide > 1.05f && !radii.empty()) {
						// A stream drawn wider than it is. No part of it much thicker than the rest: where two
						// lengths of it meet, the bead at the end showed as a collar.
						float mean = 0;
						for (const float r : radii) {
							mean += r;
						}
						mean /= static_cast<float>(radii.size());
						for (float& r : radii) {
							r = (std::min)(r, 1.25f * mean) * job.piece->wide;
						}
					}
					solid.clear();
					for (float& r : radii) {
						solid.push_back(r / kSolid);
						r = (std::max)(r * kMetre, finest) * shrink;
					}
					BuildTube(*job.kind, job.out, points, radii, press, solid, DryLook(a_set.test.fluid, job.piece->warm), job.piece->hue);
				});
			}
			const auto sendLong = (std::max)(usedLong, g_shownLong), sendShort = (std::max)(usedShort, g_shownShort);  // also clears tubes no longer used
			for (auto n = usedLong; n < sendLong; ++n) {
				HideTube(kLong, g_verts.data() + n * kLong.TubeVerts());
			}
			for (auto n = usedShort; n < sendShort; ++n) {
				HideTube(kShort, g_verts.data() + kLong.Verts() + n * kShort.TubeVerts());
			}
			double streakUpload = 0;
			g_test.film.Show();  // the work beside the game is done, and not yet started again
			g_test.ground.Show();
			ProbeShapes(a_set.probe >= 0.5f);
			DumpScene(a_set.probe >= 1.5f, now.place);
			{
				// The pictures are those of a white liquid, whatever liquids are about: each point of the
				// mesh has its liquid's own colour (see Hue). So they are made once.
				static const Fluid white = [] {
					Fluid f;
					for (int k = 0; k < 3; ++k) {
						f.colour[k] = f.dried[k] = f.stain[k] = 255.0f;
					}
					f.stainOwn = 1.0f;
					return f;
				}();
				Recolour(white, context);
			}
			WriteStreaks(a_set, visible && (!ownEyes || split), context, streakUpload);
			WriteFilm(a_set, visible && (!ownEyes || split), context, streakUpload);
			WritePuddles(a_set, visible, context, streakUpload);
			g_lateBody = visible && UsesBody(a_set.test.kind) && g_body && g_test.figure.body == &g_body->body ? g_body : nullptr;
			g_armPlace = now.place;
			DrawArms(a_set, context, true, ownEyes && camera_ && camera_->IsInFirstPerson());
			const auto t2 = Clock::now();
			const auto send = [&](std::uint32_t a_first, std::uint32_t a_count) {
				if (a_count > 0) {
					constexpr auto            size = static_cast<std::uint32_t>(sizeof(Vertex));
					const REX::W32::D3D11_BOX box{ a_first * size, 0, 0, (a_first + a_count) * size, 1, 1 };
					context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, &box, g_verts.data() + a_first, 0, 0);
				}
			};
			send(0, sendLong * kLong.TubeVerts());
			send(kLong.Verts(), sendShort * kShort.TubeVerts());
			if (visible && !now.done) {
				Continue(a_set, now.place, a_dt);
			}
			const auto t3 = Clock::now();
			g_shownLong = usedLong;
			g_shownShort = usedShort;

			const auto us = [](Clock::duration a_d) { return std::chrono::duration<double, std::micro>(a_d).count(); };
			++g_writeSerial;
			++g_minute.writes;
			const double waited = us(t0 - begun);  // part of what the frame costs
			g_minute.waitUs += waited;
			g_runWait += waited;
			g_minute.solveUs += us(t1 - t0);
			g_minute.buildUs += us(t2 - t1) - streakUpload;
			g_minute.uploadUs += us(t3 - t2) + streakUpload;
			g_minute.worst = (std::max)(g_minute.worst, us(t3 - begun));
			g_minute.over += us(t3 - begun) > 100.0;
			g_runUs += us(t3 - begun);
			g_runWorst = (std::max)(g_runWorst, us(t3 - begun));
			g_runOver += us(t3 - begun) > 100.0;
			++g_runFrames;
		}

		void LogLine(const char* a_label, const Stats& a_s)
		{
			const double n = static_cast<double>((std::max<std::uint64_t>)(1, a_s.writes));
			SKSE::log::info("{}: cost a frame {:.0f} us = place {:.0f} + shape {:.0f} + upload {:.0f} + waiting {:.0f} | worst {:.0f} us, {} of {} frames over 100 us | beside the game {:.0f} us | {} snaps",
				a_label, (a_s.solveUs + a_s.buildUs + a_s.uploadUs + a_s.waitUs) / n, a_s.solveUs / n, a_s.buildUs / n, a_s.uploadUs / n, a_s.waitUs / n, a_s.worst, a_s.over, a_s.writes, a_s.besideUs / n, a_s.snaps);
			SKSE::log::info("{}: drawn {} frames ({} paused), stood still {}, changed mid-frame {}, drawn again on a late frame {} | player updates {}",
				a_label, a_s.frames, a_s.paused, a_s.still, a_s.midFrame, a_s.again, a_s.updates);
			if (a_s.armFrames > 0) {
				SKSE::log::info("{}: first-person arms drawn {} frames, cost a frame {:.0f} us, up to {} drops and strings on them ({} times more than the {} it draws)",
					a_label, a_s.armFrames, a_s.armsUs / static_cast<double>(a_s.armFrames), a_s.armMost, a_s.armOver, g_armMost);
			}
		}

		// With g_lock held.
		void MinuteLog()
		{
			const auto now = Clock::now();
			if (now - g_lastLog < std::chrono::seconds(60)) {
				return;
			}
			g_lastLog = now;
			g_minute.updates = g_updates.exchange(0);
			LogLine("last minute", g_minute);
			g_total.Add(g_minute);
			g_minute = {};
			LogLine("TOTAL", g_total);
			{
				const auto& f = g_test.outThere;
				SKSE::log::info("out of reach: {} puddle cells and {} strings are kept there now | so far {} cells kept, {} back; {} strings kept, {} back; {} cleared by the safety net (its time {:.0f} min), {} for being too many, everything cleared {} times",
					g_test.parked[0].size() + g_test.parked[1].size(), g_test.asleep.size(), f.parked, f.back, f.slept, f.woke, f.expired,
					(Menu::Get().test.fluid.lasts > 0 ? Menu::Get().test.fluid.lasts : Menu::Get().test.keepFor) / 60.0f, f.over, f.wiped);
			}
			SKSE::log::info("threads: player update {}, draw {} | attached {} times", g_updateThread.load(), g_drawThread.load(), g_attaches.load());
		}

		bool CheckMesh(RE::BSGeometry* a_geom, std::uint32_t a_verts)
		{
			auto* shape = a_geom->AsTriShape();
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			if (!shape || !tri || !tri->vertexBuffer) {
				SKSE::log::error("test mesh has no graphics buffer");
				return false;
			}
			REX::W32::D3D11_BUFFER_DESC desc{};
			auto*                       buffer = reinterpret_cast<REX::W32::ID3D11Buffer*>(tri->vertexBuffer);
			buffer->GetDesc(&desc);
			const auto verts = shape->GetTrishapeRuntimeData().vertexCount;
			SKSE::log::info("test mesh: {} vertices, buffer {} bytes, usage {}, cpu access {}", verts, desc.byteWidth, static_cast<int>(desc.usage), desc.cpuAccessFlags);
			const auto bytes = static_cast<std::uint32_t>(a_verts * sizeof(Vertex));
			if (verts != a_verts || desc.byteWidth != bytes) {
				SKSE::log::error("test mesh does not match this DLL (expected {} vertices, {} bytes)", a_verts, bytes);
				return false;
			}
			if (desc.usage == REX::W32::D3D11_USAGE_DEFAULT) {
				return true;
			}

			// This buffer can't be written, so swap in one of ours. The mesh is only ever used by us.
			auto* device = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().forwarder;
			std::vector<Vertex> verts0(a_verts);  // all in one point, so nothing shows until it is filled
			for (auto& v : verts0) {
				BuildSpot(v, {}, { 0, 0, 1 }, 0, 0);
			}
			desc.usage = REX::W32::D3D11_USAGE_DEFAULT;
			desc.cpuAccessFlags = 0;
			REX::W32::D3D11_SUBRESOURCE_DATA init{};
			init.sysMem = verts0.data();
			REX::W32::ID3D11Buffer* mine = nullptr;
			if (!device || device->CreateBuffer(&desc, &init, &mine) < 0 || !mine) {
				SKSE::log::error("could not make a writable buffer");
				return false;
			}
			tri->vertexBuffer = reinterpret_cast<decltype(tri->vertexBuffer)>(mine);
			buffer->Release();
			SKSE::log::info("test mesh: replaced its fixed buffer with a writable one");
			return true;
		}

		// The layer's triangles have to be writable as well: in most setups the game makes them fixed.
		bool CheckCorners(RE::BSGeometry* a_geom)
		{
			auto* shape = a_geom->AsTriShape();
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			if (!shape || !tri || !tri->indexBuffer) {
				SKSE::log::error("test mesh has no triangles");
				return false;
			}
			REX::W32::D3D11_BUFFER_DESC desc{};
			auto*                       buffer = reinterpret_cast<REX::W32::ID3D11Buffer*>(tri->indexBuffer);
			buffer->GetDesc(&desc);
			constexpr auto bytes = static_cast<std::uint32_t>(Film::kTriangles * 3 * sizeof(std::uint16_t));
			SKSE::log::info("test mesh: {} triangles, buffer {} bytes, usage {}", shape->GetTrishapeRuntimeData().triangleCount, desc.byteWidth, static_cast<int>(desc.usage));
			if (desc.byteWidth != bytes) {
				SKSE::log::error("test mesh does not match this DLL (expected {} bytes of triangles)", bytes);
				return false;
			}
			if (desc.usage == REX::W32::D3D11_USAGE_DEFAULT) {
				return true;
			}
			auto*                            device = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().forwarder;
			const std::vector<std::uint16_t> none(Film::kTriangles * 3, 0);
			desc.usage = REX::W32::D3D11_USAGE_DEFAULT;
			desc.cpuAccessFlags = 0;
			REX::W32::D3D11_SUBRESOURCE_DATA init{};
			init.sysMem = none.data();
			REX::W32::ID3D11Buffer* mine = nullptr;
			if (!device || device->CreateBuffer(&desc, &init, &mine) < 0 || !mine) {
				SKSE::log::error("could not make a writable buffer for triangles");
				return false;
			}
			tri->indexBuffer = reinterpret_cast<decltype(tri->indexBuffer)>(mine);
			buffer->Release();
			SKSE::log::info("test mesh: replaced its fixed triangles with writable ones");
			return true;
		}

		// The strands' shape comes first, then the streaks', then the layer's pieces.
		std::vector<RE::BSGeometry*> FindGeometry(RE::NiNode* a_node)
		{
			std::vector<RE::BSGeometry*> found;
			for (auto& child : a_node->GetChildren()) {
				auto* geom = child ? child->AsGeometry() : nullptr;
				if (geom && found.size() < 2 + static_cast<std::size_t>(Film::kPieces)) {
					found.push_back(geom);
				}
			}
			return found;
		}

		void Fail(const char* a_why)
		{
			SKSE::log::error("strand test stopped: {}", a_why);
			g_failed = true;
		}

		// Takes any tube of ours off him. A save load usually keeps his skeleton, and everything on it.
		// What the mesh hangs on. His own body is not drawn in first person, and all of the liquid went with
		// it: drops in the air and puddles too. Hung beside his body instead, on what his body hangs on, it
		// stays drawn; it is then moved along with him every frame (see Follow).
		RE::NiNode* Wanted(RE::NiAVObject* a_root, RE::NiNode* a_body)
		{
			return Menu::Get().firstPerson && a_root->parent ? a_root->parent : a_body;
		}

		// Once a frame, before anything of ours is written: beside his body, the mesh has to be put where he is.
		void Follow()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			if (!root || !g_node || !g_node->parent || root != g_hungRoot || g_node->parent == root) {
				return;
			}
			g_node->local = root->local;
			RE::NiUpdateData data{};
			g_node->Update(data);
			// What the game does to his body in first person, said once: for the next step if nothing shows.
			static int said = -1;
			auto*      camera = RE::PlayerCamera::GetSingleton();
			if (const int first = camera && camera->IsInFirstPerson() ? 1 : 0; first != said) {
				said = first;
				auto* fade = root->AsFadeNode();
				SKSE::log::info("first person {}: his body is {}, its fade {:.2f}, its flags {:08X}; the liquid hangs beside it", first ? "on" : "off", root->GetAppCulled() ? "hidden" : "not hidden",
					fade ? fade->GetRuntimeData().currentFade : -1.0f, static_cast<std::uint32_t>(root->GetFlags().underlying()));
			}
		}

		void RemoveOld(RE::NiNode* a_root)
		{
			std::vector<RE::NiPointer<RE::NiAVObject>> old;
			for (auto& child : a_root->GetChildren()) {
				if (child && child->name == "ViscousTestTube"sv) {
					old.push_back(child);
				}
			}
			for (auto& tube : old) {
				a_root->DetachChild(tube.get());
			}
			if (!old.empty()) {
				SKSE::log::info("took {} old tube(s) off the player first", old.size());
			}
		}

		// Only ever on the main thread, between frames: see TryAttach.
		void Attach(const char* a_from)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			auto* parent = root ? root->AsNode() : nullptr;
			if (!parent) {
				return;
			}

			static constexpr const char* names[2] = { "NPC R Hand [RHnd]", "NPC L Hand [LHnd]" };
			RE::NiAVObject*              hands[2] = { root->GetObjectByName(names[0]), root->GetObjectByName(names[1]) };
			if (!hands[0] || !hands[1]) {
				static bool said = false;
				if (!std::exchange(said, true)) {
					SKSE::log::info("waiting: he has no hand bones right now");
				}
				return;
			}

			RE::NiPointer<RE::NiNode>               model;
			const RE::BSModelDB::DBTraits::ArgsType args{};
			if (RE::BSModelDB::Demand("Viscous\\TestTube.nif", model, args) != RE::BSResource::ErrorCode::kNone || !model) {
				RE::BSModelDB::Demand("meshes\\Viscous\\TestTube.nif", model, args);
			}
			if (!model) {
				return Fail("could not load meshes\\Viscous\\TestTube.nif");
			}
			auto* copy = model->Clone();
			auto* node = copy ? copy->AsNode() : nullptr;
			const auto shapes = node ? FindGeometry(node) : std::vector<RE::BSGeometry*>{};
			if (shapes.size() < 3) {
				return Fail("the test mesh is from another version: it needs three shapes or more");
			}
			auto*     geom = shapes[0];
			const int layers = static_cast<int>(shapes.size()) - 2;

			RemoveOld(parent);
			if (g_node && g_node->parent) {
				g_node->parent->DetachChild(g_node.get());  // it may hang beside him, see Wanted
			}
			g_geom = nullptr;
			g_streaks = nullptr;
			g_filmPieces = 0;
			for (auto& piece : g_film) {
				piece = nullptr;
			}
			g_oldNode = g_node;
			g_node.reset(node);
			if (!CheckMesh(geom, kVerts) || !CheckMesh(shapes[1], StreakKind::kVerts)) {
				return Fail("the test mesh can't be used");
			}
			for (int p = 0; p < layers; ++p) {
				if (!CheckMesh(shapes[static_cast<std::size_t>(p) + 2], Film::kSpots) || !CheckCorners(shapes[static_cast<std::size_t>(p) + 2])) {
					return Fail("the test mesh can't be used");
				}
			}
			SKSE::log::info("the test mesh has {} piece{} for the layer on skin, {} spots each", layers, layers == 1 ? "" : "s", Film::kSpots);

			for (auto* shape : shapes) {
				shape->GetModelData().modelBound = { { 0.0f, 0.0f, 64.0f }, 1600.0f };  // wide enough for the biggest square of ground the puddles lie on
				if (auto* prop = shape->GetGeometryRuntimeData().shaderProperty.get()) {
					prop->fadeNode = root->AsFadeNode();
				}
			}
			auto* wanted = Wanted(root, parent);
			if (wanted != parent) {
				node->local = root->local;
			}
			wanted->AttachChild(node, true);
			g_hungRoot = root;
			RE::NiUpdateData data{};
			node->Update(data);

			g_sinceAttach = 0;
			{
				const std::scoped_lock lock(g_lock);
				Jobs::Wait();
				g_shownLong = kLong.tubes;
				g_shownShort = kShort.tubes;
				g_shownStreaks = StreakKind::streaks;
				g_verts.resize(kVerts);
				g_streakVerts.resize(StreakKind::kVerts);
				g_filmVerts.resize(Film::kSpots);
				g_filmOff.resize(Film::kSpots);
				g_filmCorners.assign(Film::kTriangles * 3, 0);
				g_shownFilm.fill(Film::kTriangles * 3);
				g_sentMark.fill(0);
				g_lateBody.reset();
				g_lookKey = 0;  // a new copy of the mesh: its pictures are made again
				g_lookFailed = false;
				g_test.film.have = layers > 1 ? layers - 1 : layers;  // the last piece is the puddles'
				g_puddleShown = Film::kTriangles * 3;
				g_puddleMark = 0;
				g_test.Restart();
				g_bones.clear();
				g_hands[0].reset(hands[0]);
				g_hands[1].reset(hands[1]);
			}
			for (int p = 0; p < layers; ++p) {
				g_film[static_cast<std::size_t>(p)] = shapes[static_cast<std::size_t>(p) + 2];
			}
			g_filmPieces = layers;
			g_streaks = shapes[1];
			g_geom = geom;
			SKSE::log::info("test strand attached to the player (from {}, thread {}, time {})", a_from, ThreadId(), ++g_attaches);
		}

		bool IsLayer(const RE::BSGeometry* a_geometry)
		{
			for (const auto& piece : g_film) {
				if (a_geometry == piece.load(std::memory_order_relaxed)) {
					return true;
				}
			}
			return false;
		}

		// Dirt, blood and frost put their own layer on everything he wears or carries. Not on us.
		// Taken off just before the game lists what to draw for us: his update stops during scenes, and
		// once a layer is listed it is too late to take it off safely.
		struct ListPasses
		{
			static RE::BSShaderProperty::RenderPassArray* thunk(RE::BSLightingShaderProperty* a_this, RE::BSGeometry* a_geometry, std::uint32_t a_arg2, RE::BSShaderAccumulator* a_accumulator)
			{
				if (a_geometry && (a_geometry == g_geom.load(std::memory_order_relaxed) || a_geometry == g_streaks.load(std::memory_order_relaxed) || IsLayer(a_geometry) || IsArmGeom(a_geometry)) && a_this->effectData) {
					a_this->SetEffectShaderData(RE::BSTSmartPointer<RE::BSEffectShaderData>{});
					static std::atomic<std::uint32_t> count{ 0 };
					if (++count <= 3) {
						SKSE::log::info("took a dirt or blood layer off the liquid");
					}
				}
				return func(a_this, a_geometry, a_arg2, a_accumulator);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// Adding to his skeleton from any other thread can corrupt it while the game is using it.
		// SKSE tasks do NOT run on the main thread in every setup, so they are never used here.
		// Actor updates happen before drawing; the thread check makes sure of the right one.
		// The arms' copy of the mesh (see g_armNode): on the first-person skeleton, made again when the game
		// has made that skeleton again, taken off when the setting is off. Only ever where Attach is called.
		void EnsureArms()
		{
			auto*      player = RE::PlayerCharacter::GetSingleton();
			auto*      arms = player ? player->Get3D(true) : nullptr;
			auto*      parent = arms ? arms->AsNode() : nullptr;
			const bool wanted = Menu::Get().inFirst && Menu::Get().firstPerson && Menu::Get().firstArms && parent && g_geom.load();
			if (g_armNode && (!wanted || g_armNode->parent != parent)) {
				const std::scoped_lock lock(g_lock);
				Jobs::Wait();
				g_armStreaks = nullptr;
				g_armTube = nullptr;
				for (auto& piece : g_armFilm) {
					piece = nullptr;
				}
				if (g_armNode->parent) {
					g_armNode->parent->DetachChild(g_armNode.get());
				}
				g_armNode.reset();
				g_armsShown = false;
				g_armFor = nullptr;
			}
			static RE::NiAVObject* failedOn = nullptr;  // not tried again on the same skeleton
			if (!wanted || g_armNode || failedOn == arms) {
				return;
			}
			failedOn = arms;
			RE::NiPointer<RE::NiNode>               model;
			const RE::BSModelDB::DBTraits::ArgsType args{};
			// A file of their own, the same mesh under another name: see g_armTube.
			bool own = RE::BSModelDB::Demand("Viscous\\TestTubeArms.nif", model, args) == RE::BSResource::ErrorCode::kNone && model;
			if (!own) {
				own = RE::BSModelDB::Demand("meshes\\Viscous\\TestTubeArms.nif", model, args) == RE::BSResource::ErrorCode::kNone && model;
			}
			if (!own && (RE::BSModelDB::Demand("Viscous\\TestTube.nif", model, args) != RE::BSResource::ErrorCode::kNone || !model)) {
				RE::BSModelDB::Demand("meshes\\Viscous\\TestTube.nif", model, args);
			}
			auto*      copy = model ? model->Clone() : nullptr;
			auto*      node = copy ? copy->AsNode() : nullptr;
			const auto shapes = node ? FindGeometry(node) : std::vector<RE::BSGeometry*>{};
			const int  layers = static_cast<int>(shapes.size()) - 2;
			if (layers < 2 || layers != g_filmPieces.load() || !CheckMesh(shapes[1], StreakKind::kVerts)) {
				SKSE::log::info("first person: the arms get no liquid (the mesh for it could not be made)");
				return;
			}
			for (int p = 0; p < layers; ++p) {
				if (!CheckMesh(shapes[static_cast<std::size_t>(p) + 2], Film::kSpots) || !CheckCorners(shapes[static_cast<std::size_t>(p) + 2])) {
					SKSE::log::info("first person: the arms get no liquid (the mesh for it can't be used)");
					return;
				}
			}
			std::vector<RE::NiPointer<RE::NiAVObject>> old;
			for (auto& child : parent->GetChildren()) {
				if (child && child->name == "ViscousArms"sv) {
					old.push_back(child);
				}
			}
			for (auto& one : old) {
				parent->DetachChild(one.get());
			}
			node->name = "ViscousArms";
			for (auto* shape : shapes) {
				shape->GetModelData().modelBound = { { 0.0f, 0.0f, 64.0f }, 400.0f };
				if (auto* prop = shape->GetGeometryRuntimeData().shaderProperty.get(); prop && arms->AsFadeNode()) {
					prop->fadeNode = arms->AsFadeNode();
				}
				shape->SetAppCulled(true);  // all of it until there is something to draw; the strands and the puddles of this copy never
			}
			parent->AttachChild(node, true);
			RE::NiUpdateData data{};
			node->Update(data);
			{
				const std::scoped_lock lock(g_lock);
				Jobs::Wait();
				g_armNode.reset(node);
				g_armShownFilm.fill(Film::kTriangles * 3);
				g_armSentMark.fill(0);
				g_armShownStreaks = StreakKind::streaks;
				g_armsShown = false;
				g_armFor = nullptr;
				for (int p = 0; p < layers - 1; ++p) {  // the last piece is the puddles'
					g_armFilm[static_cast<std::size_t>(p)] = shapes[static_cast<std::size_t>(p) + 2];
				}
				g_armStreaks = shapes[1];
				g_armTube = own && CheckMesh(shapes[0], kVerts) ? shapes[0] : nullptr;
				g_armShownLong = kLong.tubes;
				g_armShownShort = kShort.tubes;
			}
			failedOn = nullptr;
			SKSE::log::info("first person: a copy of the liquid's mesh hangs on his first-person arms ({} pieces for the layer; drops and strings on them {})", layers - 1,
				g_armTube.load() ? "are shown" : own ? "are not shown (the mesh for them can't be used)" : "are not shown (meshes\\Viscous\\TestTubeArms.nif is missing)");
		}

		void TryAttach(const char* a_from)
		{
			constexpr std::int64_t settleMs = 2000;  // let the game finish loading first
			if (g_failed || ThreadId() != g_drawThread.load() || NowMs() - g_loadedMs.load() < settleMs) {
				return;
			}
			static std::uint32_t lastFrame = 0xFFFFFFFF;  // once a frame is enough
			if (g_frame.load() == lastFrame) {
				return;
			}
			lastFrame = g_frame.load();

			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			auto* parent = root ? root->AsNode() : nullptr;
			auto* ui = RE::UI::GetSingleton();
			if (!parent || !ui || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				return;
			}
			EnsureArms();
			const bool loaded = g_justLoaded.exchange(false);
			auto*      wanted = Wanted(root, parent);
			if (g_geom.load() && g_node && g_node->parent && g_node->parent != wanted && root == g_hungRoot) {
				// The setting was changed, or he was moved to another part of the world: hung up again.
				if (wanted == parent) {
					g_node->local = RE::NiTransform{};
				}
				wanted->AttachChild(g_node.get(), true);
				SKSE::log::info("the liquid's mesh now hangs {}", wanted == parent ? "on his body" : "beside his body, so that it stays drawn in first person");
			}
			if (g_geom.load() && g_node && g_node->parent == wanted && root == g_hungRoot) {
				if (loaded) {
					SKSE::log::info("the strand is still on the player after the load: kept, not attached again");
					g_sinceAttach = 0;
				}
				People(root);  // the same people as PlaceBody reads, or the two would keep reading him anew in turn
				BodyReader::Inner(g_inner);
				BodyReader::Check(g_who, g_geom.load());
				return;
			}
			Attach(a_from);
		}

		// Once a frame, just before the first thing of that frame is drawn. Unlike the player's
		// update, this keeps running during OStim scenes.
		void OnFrame()
		{
			const std::scoped_lock lock(g_lock);
			g_drawThread = ThreadId();
			const auto   now = Clock::now();
			const double step = std::chrono::duration<double>(now - g_lastBeat).count();
			g_lastBeat = now;

			// Loading screens are drawn from another thread while the main one swaps the world out:
			// touch nothing then.
			auto* ui = RE::UI::GetSingleton();
			const bool loading = g_drawThread.load() != g_updateThread.load() || !ui || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
			g_pausedNow = loading || (ui->GameIsPaused() && !Menu::PageOpen());  // our own menu page keeps it moving
			if (!g_pausedNow) {
				if (auto* geom = g_geom.load()) {
					Follow();
					Write(geom, Effective(), static_cast<float>((std::min)(step, 0.1)));
				}
			}
			MinuteLog();
		}

		// Each time our own shape is about to be drawn: checks only, no writing.
		void OnDraw()
		{
			const std::scoped_lock lock(g_lock);
			const auto             frame = g_frame.load();
			const auto             serial = g_writeSerial.load();
			if (frame == g_lastDrawnFrame) {
				if (serial != g_lastDrawnWrite) {
					++g_minute.midFrame;
				}
			} else {
				g_lastDrawnFrame = frame;
				++g_minute.frames;
				// Written straight away, so a freeze can be placed before or after these.
				if (const auto n = ++g_sinceAttach; n == 1 || n == 10 || n == 300) {
					SKSE::log::info("frame {} since the tube was attached: drawn", n);
				}
				if (g_pausedNow) {
					++g_minute.paused;
				} else if (serial == g_lastDrawnWrite) {
					++g_minute.still;
				}
			}
			g_lastDrawnWrite = serial;
		}

		struct PlayerUpdate
		{
			static void thunk(RE::PlayerCharacter* a_this, float a_delta)
			{
				func(a_this, a_delta);
				++g_updates;
				g_updateThread = ThreadId();
				TryAttach("player update");
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The player's update stops during scenes, so anyone else's near him will do.
		struct CharacterUpdate
		{
			static void thunk(RE::Character* a_this, float a_delta)
			{
				func(a_this, a_delta);
				TryAttach("someone else's update");
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		template <int N>
		struct SetupGeometry
		{
			static void thunk(RE::BSShader* a_this, RE::BSRenderPass* a_pass, std::uint32_t a_flags)
			{
				if (const auto* state = RE::BSGraphics::State::GetSingleton()) {
					const auto frame = state->frameCount;
					if (g_frame.load(std::memory_order_relaxed) != frame && g_frame.exchange(frame) != frame) {
						OnFrame();
					}
				}
				if (a_pass && a_pass->geometry && a_pass->geometry == g_geom.load()) {
					OnDraw();
				}
				func(a_this, a_pass, a_flags);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Install()
	{
		Menu::Install();
		Who::Read();
		{
			auto*      data = RE::TESDataHandler::GetSingleton();
			const bool ostim = REX::W32::GetModuleHandleW(L"OStim.dll") != nullptr || (data && data->LookupModByName("OStim.esp"));
			const bool critters = data && data->LookupModByName("MoreNastyCritters.esp");
			Menu::SetFound(ostim, critters);
			g_foundScenes = ostim;
			g_foundCreatures = critters;
			if (ostim) {
				Scenes::Install();
			}
			SKSE::log::info("other mods: OStim {}, More Nasty Critters {}", ostim ? "found" : "not found", critters ? "found" : "not found");
		}
		const auto set = Menu::Get();
		SKSE::log::info("strand test: enabled {}, test {}, viscosity {}", set.enable, static_cast<int>(set.test.kind), set.test.fluid.viscosity);
		if (!set.enable) {
			return;
		}

		REL::Relocation<std::uintptr_t> property{ RE::VTABLE_BSLightingShaderProperty[0] };
		ListPasses::func = property.write_vfunc(0x2A, ListPasses::thunk);
		REL::Relocation<std::uintptr_t> lighting{ RE::VTABLE_BSLightingShader[0] };
		SetupGeometry<0>::func = lighting.write_vfunc(0x6, SetupGeometry<0>::thunk);
		REL::Relocation<std::uintptr_t> utility{ RE::VTABLE_BSUtilityShader[0] };  // shadows and depth
		SetupGeometry<1>::func = utility.write_vfunc(0x6, SetupGeometry<1>::thunk);
		REL::Relocation<std::uintptr_t> player{ RE::VTABLE_PlayerCharacter[0] };
		PlayerUpdate::func = player.write_vfunc(REL::Relocate(0xAD, 0xAD, 0xAF), PlayerUpdate::thunk);
		REL::Relocation<std::uintptr_t> character{ RE::VTABLE_Character[0] };
		CharacterUpdate::func = character.write_vfunc(REL::Relocate(0xAD, 0xAD, 0xAF), CharacterUpdate::thunk);
		SKSE::log::info("strand test: hooks in place");
	}

	void OnSaveLoad()
	{
		Menu::ReadIniIfChanged();  // what was changed in the menu stays, saved or not
		g_loadedMs = NowMs();
		g_justLoaded = true;
		SKSE::log::info("save loaded: checking the strand once the game has settled");
	}
}
