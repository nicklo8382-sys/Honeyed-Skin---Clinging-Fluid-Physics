#include "pch.h"

#include "render/DrawTest.h"

#include "core/TubeMesh.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <thread>

namespace hs::DrawTest
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		struct Settings
		{
			bool enable = true;
		} g_set;

		struct Stats
		{
			std::uint64_t frames = 0;    // frames that drew the shape
			std::uint64_t paused = 0;    // of those, with the game paused (the shape stands still on purpose)
			std::uint64_t still = 0;     // of those, not paused but the shape had not moved - must stay 0
			std::uint64_t midFrame = 0;  // shape changed between two draws of one frame
			std::uint64_t writes = 0;
			std::uint64_t slow = 0;     // uploads over 0.3 ms
			std::uint64_t updates = 0;  // player updates, for comparison: the game stops these in some scenes
			double        buildUs = 0.0;
			double        uploadUs = 0.0;
			double        uploadMax = 0.0;

			void Add(const Stats& a_o)
			{
				frames += a_o.frames;
				paused += a_o.paused;
				still += a_o.still;
				midFrame += a_o.midFrame;
				writes += a_o.writes;
				slow += a_o.slow;
				updates += a_o.updates;
				buildUs += a_o.buildUs;
				uploadUs += a_o.uploadUs;
				uploadMax = (std::max)(uploadMax, a_o.uploadMax);
			}
		};

		std::mutex          g_lock;  // everything in this block
		std::vector<Vertex> g_verts;
		Stats               g_minute;
		Stats               g_total;
		Clock::time_point   g_lastLog = Clock::now();
		Clock::time_point   g_lastBeat = Clock::now();
		double              g_time = 0.0;  // seconds the shape has been moving; stands still while paused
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

		std::uint32_t ThreadId()
		{
			static thread_local const auto id = static_cast<std::uint32_t>(REX::W32::GetCurrentThreadId());
			return id;
		}

		double Micro(Clock::time_point a_from)
		{
			return std::chrono::duration<double, std::micro>(Clock::now() - a_from).count();
		}

		void ReadSettings()
		{
			std::ifstream in("Data/SKSE/Plugins/HoneyedSkin.ini");
			std::string   line;
			while (std::getline(in, line)) {
				std::erase_if(line, [](unsigned char a_c) { return std::isspace(a_c); });
				const auto eq = line.find('=');
				if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) {
					continue;
				}
				const auto key = line.substr(0, eq);
				const auto val = line.substr(eq + 1);
				if (key == "Enable") {
					g_set.enable = val != "0";
				}
			}
		}

		std::int64_t NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
		}

		// Drawing thread, with g_lock held.
		void Write(RE::BSGeometry* a_geom)
		{
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			auto* context = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().context;
			if (!tri || !tri->vertexBuffer || !context) {
				return;
			}
			const auto t0 = Clock::now();
			BuildTube(g_verts, static_cast<float>(std::fmod(g_time, 3600.0)), true);
			g_minute.buildUs += Micro(t0);

			const auto t1 = Clock::now();
			context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, nullptr, g_verts.data(), 0, 0);
			const double us = Micro(t1);
			++g_writeSerial;
			++g_minute.writes;
			g_minute.uploadUs += us;
			g_minute.uploadMax = (std::max)(g_minute.uploadMax, us);
			if (us > 300.0) {
				++g_minute.slow;
			}
		}

		void LogLine(const char* a_label, const Stats& a_s)
		{
			const double n = static_cast<double>((std::max<std::uint64_t>)(1, a_s.writes));
			SKSE::log::info("{}: drawn {} frames ({} paused), stood still {}, changed mid-frame {} | {} writes, upload {:.0f} us average, {:.0f} us worst, {} over 300 us | build {:.0f} us average | player updates {}",
				a_label, a_s.frames, a_s.paused, a_s.still, a_s.midFrame, a_s.writes,
				a_s.uploadUs / n, a_s.uploadMax, a_s.slow, a_s.buildUs / n, a_s.updates);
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
			BuildTube(verts0, 0.0f, false);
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
			SKSE::log::error("drawing test stopped: {}", a_why);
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

			node->local.translate = { 40.0f, 0.0f, 115.0f };  // to the player's right, from about head height
			if (auto* prop = geom->GetGeometryRuntimeData().shaderProperty.get()) {
				prop->fadeNode = root->AsFadeNode();
			}
			parent->AttachChild(node, true);
			RE::NiUpdateData data{};
			node->Update(data);

			g_sinceAttach = 0;
			g_geom = geom;
			SKSE::log::info("test tube attached to the player (from {}, thread {}, time {})", a_from, ThreadId(), ++g_attaches);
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
					SKSE::log::info("the tube is still on the player after the load: kept, not attached again");
					g_sinceAttach = 0;
				}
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
			g_pausedNow = g_drawThread.load() != g_updateThread.load() || (ui && ui->GameIsPaused());
			if (!g_pausedNow) {
				g_time += (std::min)(step, 0.1);
				if (auto* geom = g_geom.load()) {
					Write(geom);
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
		ReadSettings();
		SKSE::log::info("drawing test: enabled {}, writes once a frame before drawing starts", g_set.enable);
		if (!g_set.enable) {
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
		SKSE::log::info("drawing test: hooks in place");
	}

	void OnSaveLoad()
	{
		g_loadedMs = NowMs();
		g_justLoaded = true;
		SKSE::log::info("save loaded: checking the tube once the game has settled");
	}
}
