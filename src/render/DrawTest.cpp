#include "pch.h"

#include "render/DrawTest.h"

#include "core/StrandTest.h"
#include "core/TubeMesh.h"
#include "ui/Menu.h"

#include <atomic>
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
			double        solveUs = 0.0;   // the strand's physics
			double        buildUs = 0.0;   // turning it into vertices
			double        uploadUs = 0.0;  // giving those to the graphics card
			double        worst = 0.0;     // all three together
			std::uint64_t over = 0;        // frames over 0.1 ms
			std::uint64_t snaps = 0;

			void Add(const Stats& a_o)
			{
				frames += a_o.frames;
				paused += a_o.paused;
				still += a_o.still;
				midFrame += a_o.midFrame;
				writes += a_o.writes;
				over += a_o.over;
				snaps += a_o.snaps;
				solveUs += a_o.solveUs;
				updates += a_o.updates;
				buildUs += a_o.buildUs;
				uploadUs += a_o.uploadUs;
				worst = (std::max)(worst, a_o.worst);
			}
		};

		std::mutex          g_lock;  // everything in this block
		std::vector<Vertex> g_verts;
		Stats               g_minute;
		Stats               g_total;
		Clock::time_point   g_lastLog = Clock::now();
		Clock::time_point   g_lastBeat = Clock::now();
		StrandTest          g_test;
		RE::NiPoint3        g_origin;         // the strand's own zero, in the world
		std::uint32_t       g_shownTubes = kTubes;  // tubes the graphics card still shows
		std::uint64_t       g_snapsLogged = 0;
		bool                g_pausedNow = false;
		std::uint64_t       g_lastDrawnWrite = 0;
		std::uint32_t       g_lastDrawnFrame = 0xFFFFFFFF;

		std::atomic<std::uint32_t>   g_frame{ 0xFFFFFFFF };
		std::atomic<RE::BSGeometry*> g_geom{ nullptr };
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

		// Moves the strand on. Drawing thread, with g_lock held.
		bool Simulate(const Menu::Settings& a_set, float a_dt)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			if (!root || !g_hands[0] || !g_hands[1]) {
				return false;
			}
			const RE::NiPoint3 front{ root->world.rotate.entry[0][1], root->world.rotate.entry[1][1], root->world.rotate.entry[2][1] };
			const auto         ahead = front * (a_set.distance * kMetre);
			const auto         right = g_hands[0]->world.translate + ahead;
			const auto         left = g_hands[1]->world.translate + ahead;
			auto               above = root->world.translate + ahead;
			above.z += 128.0f * root->world.scale + a_set.height * kMetre;
			if (Menu::RestartWanted()) {
				g_test.Restart();
			}
			// Positions far from the world's middle are coarse, so the strand counts from where he stands.
			if (g_test.pieces.empty() || right.GetDistance(g_origin) > 2000.0f) {
				if (!g_test.pieces.empty()) {
					g_test.Restart();
				}
				g_origin = right;
			}
			const TestPlace place{ FromWorld(right), FromWorld(left), FromWorld(above), { front.x, front.y, front.z }, FromWorld(root->world.translate).z };
			const auto      event = g_test.Update(a_set.test, place, a_dt * a_set.speed);
			if (event == StrandTest::kFirstSnap) {
				++g_minute.snaps;
			} else if (event == StrandTest::kRunEnded) {
				static constexpr const char* names[] = { "pull", "held", "blob" };
				const auto&                  r = g_test.last;
				const auto line = std::format("{}: {} after {:.1f} s at {:.0f} cm, {} breaks, up to {} pieces, biggest loose piece {:.0f}% of the liquid, {:.2f}% lost",
					names[static_cast<int>(r.kind)], r.snapTime >= 0 ? "snapped" : "NEVER BROKE UP", r.snapTime >= 0 ? r.snapTime : r.seconds,
					r.snapLength * 100.0f, r.snaps, r.mostPieces, r.biggestDrop * 100.0f, r.lost * 100.0f);
				Menu::SetStatus("Last run - " + line);
				if (++g_snapsLogged <= 150) {
					const auto& t = a_set.test;
					SKSE::log::info("{} | viscosity {:.0f}, runny {:.1f}, breaks at {:.2f} mm, tension {:.3f}, {:.1f} ml, blob {:.0f} ml, pull {:.1f} s, speed {:.2f}", line,
						t.fluid.viscosity, t.fluid.runny, t.fluid.breakRadius * 1000.0f, t.fluid.surfaceTension, t.amount, t.blob, t.pullSeconds, a_set.speed);
				}
			}
			return true;
		}

		// The surface settings, straight from the menu. The material is only ever used by us.
		void SetSurface(RE::BSGeometry* a_geom, const Menu::Settings& a_set)
		{
			auto* prop = a_geom->GetGeometryRuntimeData().shaderProperty.get();
			auto* material = prop ? prop->material : nullptr;
			if (!material || material->GetFeature() != RE::BSShaderMaterial::Feature::kEnvironmentMap) {
				return;
			}
			auto* env = static_cast<RE::BSLightingShaderMaterialEnvmap*>(material);
			env->specularColorScale = a_set.shine;
			env->specularPower = a_set.sharpness;
			env->envMapScale = a_set.reflection;
		}

		// Drawing thread, with g_lock held.
		void Write(RE::BSGeometry* a_geom, const Menu::Settings& a_set, float a_dt)
		{
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			auto* context = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().context;
			if (!tri || !tri->vertexBuffer || !context) {
				return;
			}
			SetSurface(a_geom, a_set);
			const auto t0 = Clock::now();
			const bool visible = a_set.show && Simulate(a_set, a_dt);
			const auto t1 = Clock::now();

			std::uint32_t used = 0;
			if (visible) {
				static std::vector<Vec3>  points;
				static std::vector<float> radii;
				const auto&               world = a_geom->world;
				const auto                turn = world.rotate.Transpose();
				const float               shrink = 1.0f / world.scale;
				// Never drawn much finer than a pixel, or a thin thread flickers into dots.
				auto*       camera = RE::PlayerCamera::GetSingleton();
				const auto  eye = camera && camera->cameraRoot ? camera->cameraRoot->world.translate : world.translate;
				const float finest = std::clamp(eye.GetDistance(ToWorld(g_test.ends[0])) * 0.0008f, 0.02f, 0.5f);
				for (const auto& piece : g_test.pieces) {
					if (used == kTubes) {
						break;
					}
					points.clear();
					for (const auto& p : piece.pos) {
						const auto l = turn * (ToWorld(p) - world.translate) * shrink;
						points.push_back({ l.x, l.y, l.z });
					}
					PointRadii(piece, radii);
					for (float& r : radii) {
						r = (std::max)(r * kMetre, finest) * shrink;
					}
					BuildTube(g_verts.data() + used++ * kTubeVerts, points, radii);
				}
			}
			const auto send = (std::max)(used, g_shownTubes);  // also clears tubes that are no longer used
			for (auto n = used; n < send; ++n) {
				HideTube(g_verts.data() + n * kTubeVerts);
			}
			const auto t2 = Clock::now();
			if (send > 0) {
				const REX::W32::D3D11_BOX box{ 0, 0, 0, send * kTubeVerts * static_cast<std::uint32_t>(sizeof(Vertex)), 1, 1 };
				context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, &box, g_verts.data(), 0, 0);
			}
			const auto t3 = Clock::now();
			g_shownTubes = used;

			const auto us = [](Clock::duration a_d) { return std::chrono::duration<double, std::micro>(a_d).count(); };
			++g_writeSerial;
			++g_minute.writes;
			g_minute.solveUs += us(t1 - t0);
			g_minute.buildUs += us(t2 - t1);
			g_minute.uploadUs += us(t3 - t2);
			g_minute.worst = (std::max)(g_minute.worst, us(t3 - t0));
			g_minute.over += us(t3 - t0) > 100.0;
		}

		void LogLine(const char* a_label, const Stats& a_s)
		{
			const double n = static_cast<double>((std::max<std::uint64_t>)(1, a_s.writes));
			SKSE::log::info("{}: cost a frame {:.0f} us = strand {:.0f} + shape {:.0f} + upload {:.0f} | worst {:.0f} us, {} of {} frames over 100 us | {} snaps",
				a_label, (a_s.solveUs + a_s.buildUs + a_s.uploadUs) / n, a_s.solveUs / n, a_s.buildUs / n, a_s.uploadUs / n, a_s.worst, a_s.over, a_s.writes, a_s.snaps);
			SKSE::log::info("{}: drawn {} frames ({} paused), stood still {}, changed mid-frame {} | player updates {}",
				a_label, a_s.frames, a_s.paused, a_s.still, a_s.midFrame, a_s.updates);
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
			SKSE::log::info("threads: player update {}, draw {} | attached {} times", g_updateThread.load(), g_drawThread.load(), g_attaches.load());
		}

		bool CheckMesh(RE::BSGeometry* a_geom)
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
			constexpr std::uint32_t bytes = kVerts * sizeof(Vertex);
			if (verts != kVerts || desc.byteWidth != bytes) {
				SKSE::log::error("test mesh does not match this DLL (expected {} vertices, {} bytes)", kVerts, bytes);
				return false;
			}
			if (desc.usage == REX::W32::D3D11_USAGE_DEFAULT) {
				return true;
			}

			// This buffer can't be written, so swap in one of ours. The mesh is only ever used by us.
			auto* device = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().forwarder;
			std::vector<Vertex> verts0;
			verts0.resize(kVerts);
			for (std::uint32_t n = 0; n < kTubes; ++n) {
				HideTube(verts0.data() + n * kTubeVerts);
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

		RE::BSGeometry* FindGeometry(RE::NiNode* a_node)
		{
			for (auto& child : a_node->GetChildren()) {
				if (child) {
					if (auto* geom = child->AsGeometry()) {
						return geom;
					}
				}
			}
			return nullptr;
		}

		void Fail(const char* a_why)
		{
			SKSE::log::error("strand test stopped: {}", a_why);
			g_failed = true;
		}

		// Takes any tube of ours off him. A save load usually keeps his skeleton, and everything on it.
		void RemoveOld(RE::NiNode* a_root)
		{
			std::vector<RE::NiPointer<RE::NiAVObject>> old;
			for (auto& child : a_root->GetChildren()) {
				if (child && child->name == "HoneyedSkinTestTube"sv) {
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
			if (RE::BSModelDB::Demand("HoneyedSkin\\TestTube.nif", model, args) != RE::BSResource::ErrorCode::kNone || !model) {
				RE::BSModelDB::Demand("meshes\\HoneyedSkin\\TestTube.nif", model, args);
			}
			if (!model) {
				return Fail("could not load meshes\\HoneyedSkin\\TestTube.nif");
			}
			auto* copy = model->Clone();
			auto* node = copy ? copy->AsNode() : nullptr;
			auto* geom = node ? FindGeometry(node) : nullptr;
			if (!geom) {
				return Fail("the test mesh has no shape in it");
			}

			RemoveOld(parent);
			g_geom = nullptr;
			g_oldNode = g_node;
			g_node.reset(node);
			if (!CheckMesh(geom)) {
				return Fail("the test mesh can't be used");
			}

			geom->GetModelData().modelBound = { { 0.0f, 0.0f, 64.0f }, 260.0f };
			if (auto* prop = geom->GetGeometryRuntimeData().shaderProperty.get()) {
				prop->fadeNode = root->AsFadeNode();
			}
			parent->AttachChild(node, true);
			RE::NiUpdateData data{};
			node->Update(data);

			g_sinceAttach = 0;
			{
				const std::scoped_lock lock(g_lock);
				g_shownTubes = kTubes;
				g_verts.resize(kVerts);
				g_test.Restart();
				g_hands[0].reset(hands[0]);
				g_hands[1].reset(hands[1]);
			}
			g_geom = geom;
			SKSE::log::info("test strand attached to the player (from {}, thread {}, time {})", a_from, ThreadId(), ++g_attaches);
		}

		// Looks for our own tube among his children, rather than trusting what we remember.
		bool IsOnHim(RE::NiNode* a_root)
		{
			for (auto& child : a_root->GetChildren()) {
				if (child && child.get() == g_node.get()) {
					return true;
				}
			}
			return false;
		}

		// Dirt, blood and frost put their own layer on everything he wears or carries. Not on us.
		// Main thread, between frames.
		void KeepClean()
		{
			auto* prop = g_geom.load()->GetGeometryRuntimeData().shaderProperty.get();
			if (prop && prop->effectData) {
				prop->SetEffectShaderData(RE::BSTSmartPointer<RE::BSEffectShaderData>{});
				static std::uint32_t count = 0;
				if (++count <= 3) {
					SKSE::log::info("took a dirt or blood layer off the strand");
				}
			}
		}

		// Adding to his skeleton from any other thread can corrupt it while the game is using it.
		// SKSE tasks do NOT run on the main thread in every setup, so they are never used here.
		// Actor updates happen before drawing; the thread check makes sure of the right one.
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
			const bool loaded = g_justLoaded.exchange(false);
			if (g_geom.load() && IsOnHim(parent)) {
				if (loaded) {
					SKSE::log::info("the strand is still on the player after the load: kept, not attached again");
					g_sinceAttach = 0;
				}
				KeepClean();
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
					Write(geom, Menu::Get(), static_cast<float>((std::min)(step, 0.1)));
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
		const auto set = Menu::Get();
		SKSE::log::info("strand test: enabled {}, test {}, viscosity {}", set.enable, static_cast<int>(set.test.kind), set.test.fluid.viscosity);
		if (!set.enable) {
			return;
		}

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
		Menu::ReadIni();
		g_loadedMs = NowMs();
		g_justLoaded = true;
		SKSE::log::info("save loaded: checking the strand once the game has settled");
	}
}
