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

		enum Mode : std::uint32_t
		{
			kUpdate = 0,  // write in the player's update, before the frame is drawn
			kDraw = 1     // write when the shape is first drawn in a frame
		};
		constexpr std::array<const char*, 2> kModeName{ "update", "draw" };

		struct Settings
		{
			bool  enable = true;
			int   writeAt = 2;  // 0 update, 1 draw, 2 alternate
			float switchSeconds = 60.0f;
		} g_set;

		struct Stats
		{
			std::uint64_t frames = 0;    // rendered frames that drew the shape
			std::uint64_t missed = 0;    // drawn again with an old shape while the game was running
			std::uint64_t midFrame = 0;  // shape changed between two draws of one frame
			std::uint64_t overlap = 0;   // drawn on one thread while another was writing it
			std::uint64_t writes = 0;
			std::uint64_t slow = 0;  // uploads over 0.3 ms
			double        buildUs = 0.0;
			double        uploadUs = 0.0;
			double        uploadMax = 0.0;

			void Add(const Stats& a_o)
			{
				frames += a_o.frames;
				missed += a_o.missed;
				midFrame += a_o.midFrame;
				overlap += a_o.overlap;
				writes += a_o.writes;
				slow += a_o.slow;
				buildUs += a_o.buildUs;
				uploadUs += a_o.uploadUs;
				uploadMax = (std::max)(uploadMax, a_o.uploadMax);
			}
		};

		// Lock order is always: renderer lock, then g_lock. The drawing thread may already hold
		// the renderer lock when it reaches OnDraw, so g_lock must never be held while waiting for it.
		std::mutex           g_lock;
		std::vector<Vertex>  g_updateVerts;  // update thread only
		std::vector<Vertex>  g_drawVerts;    // drawing thread only
		std::array<Stats, 2> g_minute;
		std::array<Stats, 2> g_total;
		Clock::time_point    g_start = Clock::now();
		Clock::time_point    g_lastLog = Clock::now();
		Clock::time_point    g_lastSwitch = Clock::now();
		std::uint32_t        g_lastFrame = 0xFFFFFFFF;
		std::uint64_t        g_lastDrawnWrite = 0;
		std::uint64_t        g_drawTick = 0;
		std::uint32_t        g_updateThread = 0;
		std::uint32_t        g_drawThread = 0;

		std::atomic<RE::BSGeometry*> g_geom{ nullptr };
		std::atomic<std::uint32_t>   g_mode{ kUpdate };
		std::atomic<std::uint64_t>   g_writeSerial{ 0 };
		std::atomic<std::uint64_t>   g_tick{ 0 };
		std::atomic<std::uint32_t>   g_writer{ 0 };  // thread writing now, 0 = none
		std::atomic<std::uint32_t>   g_attaches{ 0 };
		std::atomic<bool>            g_attaching{ false };
		std::atomic<bool>            g_failed{ false };

		// Main thread only.
		RE::NiPointer<RE::NiNode> g_node;
		RE::NiPointer<RE::NiNode> g_oldNode;  // kept one attach longer, in case a frame still uses it
		RE::NiAVObject*           g_parent = nullptr;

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
				} else if (key == "WriteAt") {
					g_set.writeAt = val == "update" ? 0 : val == "draw" ? 1 : 2;
				} else if (key == "SwitchSeconds") {
					g_set.switchSeconds = (std::max)(5.0f, std::strtof(val.c_str(), nullptr));
				}
			}
			g_mode = g_set.writeAt == 1 ? kDraw : kUpdate;
		}

		double Build(std::vector<Vertex>& a_verts, std::uint32_t a_mode)
		{
			const auto  t0 = Clock::now();
			const float time = std::chrono::duration<float>(t0 - g_start).count();
			BuildTube(a_verts, std::fmod(time, 3600.0f), a_mode == kDraw);
			return Micro(t0);
		}

		// Call with g_lock held. a_started is when this write began, so waiting for locks counts too.
		void Upload(RE::BSGeometry* a_geom, const std::vector<Vertex>& a_verts, std::uint32_t a_mode, double a_buildUs, Clock::time_point a_started)
		{
			auto* tri = a_geom->GetGeometryRuntimeData().rendererData;
			auto* context = RE::BSGraphics::Renderer::GetSingleton()->GetRuntimeData().context;
			if (!tri || !tri->vertexBuffer || !context) {
				return;
			}
			g_writer = ThreadId();
			context->UpdateSubresource(reinterpret_cast<REX::W32::ID3D11Resource*>(tri->vertexBuffer), 0, nullptr, a_verts.data(), 0, 0);
			g_writer = 0;
			++g_writeSerial;

			const double us = Micro(a_started);
			auto&        st = g_minute[a_mode];
			++st.writes;
			st.buildUs += a_buildUs;
			st.uploadUs += us;
			st.uploadMax = (std::max)(st.uploadMax, us);
			if (us > 300.0) {
				++st.slow;
			}
		}

		void LogLine(const char* a_label, std::uint32_t a_mode, const Stats& a_s)
		{
			if (!a_s.frames && !a_s.writes) {
				return;
			}
			const double n = static_cast<double>((std::max<std::uint64_t>)(1, a_s.writes));
			SKSE::log::info("{} [{}]: drawn {} frames, missed {}, changed mid-frame {}, overlap {} | {} writes, upload {:.0f} us average, {:.0f} us worst, {} over 300 us | build {:.0f} us average",
				a_label, kModeName[a_mode], a_s.frames, a_s.missed, a_s.midFrame, a_s.overlap,
				a_s.writes, a_s.uploadUs / n, a_s.uploadMax, a_s.slow, a_s.buildUs / n);
		}

		// Call with g_lock held.
		void MinuteLog()
		{
			const auto now = Clock::now();
			if (now - g_lastLog < std::chrono::seconds(60)) {
				return;
			}
			g_lastLog = now;
			for (std::uint32_t m = 0; m < 2; ++m) {
				LogLine("last minute", m, g_minute[m]);
				g_total[m].Add(g_minute[m]);
				g_minute[m] = {};
			}
			for (std::uint32_t m = 0; m < 2; ++m) {
				LogLine("TOTAL", m, g_total[m]);
			}
			SKSE::log::info("threads: update {}, draw {}{} | attached {} times",
				g_updateThread, g_drawThread, g_updateThread == g_drawThread ? " (same)" : " (DIFFERENT)", g_attaches.load());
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

		// Main thread, from an SKSE task.
		void Attach()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* root = player ? player->Get3D(false) : nullptr;
			auto* parent = root ? root->AsNode() : nullptr;
			if (!parent) {
				return;
			}

			RE::NiPointer<RE::NiNode>             model;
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

			g_parent = root;
			g_geom = geom;
			SKSE::log::info("test tube attached to the player (thread {}, time {})", ThreadId(), ++g_attaches);
		}

		void QueueAttach()
		{
			if (g_attaching.exchange(true)) {
				return;
			}
			SKSE::GetTaskInterface()->AddTask([] {
				Attach();
				g_attaching = false;
			});
		}

		void OnUpdate(RE::PlayerCharacter* a_player)
		{
			if (g_failed) {
				return;
			}
			auto* root = a_player->Get3D(false);
			if (!root) {
				g_geom = nullptr;
				g_parent = nullptr;
				return;
			}
			if (root != g_parent || !g_geom.load()) {
				g_geom = nullptr;
				QueueAttach();
				return;
			}

			{
				const std::scoped_lock lock(g_lock);
				g_updateThread = ThreadId();
				if (g_set.writeAt == 2) {
					const auto now = Clock::now();
					if (std::chrono::duration<float>(now - g_lastSwitch).count() > g_set.switchSeconds) {
						g_lastSwitch = now;
						g_mode = g_mode.load() == kUpdate ? kDraw : kUpdate;
						SKSE::log::info("now writing at: {}", kModeName[g_mode.load()]);
					}
				}
				MinuteLog();
			}

			auto* geom = g_geom.load();
			auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
			if (geom && renderer && g_mode.load() == kUpdate) {
				const double buildUs = Build(g_updateVerts, kUpdate);
				const auto   started = Clock::now();
				renderer->Lock();
				{
					const std::scoped_lock lock(g_lock);
					Upload(geom, g_updateVerts, kUpdate, buildUs, started);
				}
				renderer->Unlock();
			}
			++g_tick;  // after the write, so a frame that sees this tick can see its shape
		}

		void OnDraw(RE::BSGeometry* a_geom)
		{
			const auto me = ThreadId();
			const auto writer = g_writer.load();
			const bool overlap = writer != 0 && writer != me;

			const std::scoped_lock lock(g_lock);
			auto&                  st = g_minute[g_mode.load()];
			if (overlap) {
				++st.overlap;
			}
			g_drawThread = me;

			auto*      state = RE::BSGraphics::State::GetSingleton();
			const auto frame = state ? state->frameCount : 0;
			if (frame == g_lastFrame) {
				if (g_writeSerial.load() != g_lastDrawnWrite) {
					++st.midFrame;
					g_lastDrawnWrite = g_writeSerial.load();
				}
				return;
			}
			g_lastFrame = frame;
			++st.frames;

			const auto tick = g_tick.load();
			const bool moved = tick != g_drawTick;  // false while the game is paused
			g_drawTick = tick;
			if (g_mode.load() == kDraw && moved) {
				const double buildUs = Build(g_drawVerts, kDraw);
				Upload(a_geom, g_drawVerts, kDraw, buildUs, Clock::now());
			}
			if (moved && g_writeSerial.load() == g_lastDrawnWrite) {
				++st.missed;
			}
			g_lastDrawnWrite = g_writeSerial.load();
		}

		struct PlayerUpdate
		{
			static void thunk(RE::PlayerCharacter* a_this, float a_delta)
			{
				func(a_this, a_delta);
				OnUpdate(a_this);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		template <int N>
		struct SetupGeometry
		{
			static void thunk(RE::BSShader* a_this, RE::BSRenderPass* a_pass, std::uint32_t a_flags)
			{
				if (a_pass && a_pass->geometry && a_pass->geometry == g_geom.load(std::memory_order_relaxed)) {
					OnDraw(a_pass->geometry);
				}
				func(a_this, a_pass, a_flags);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Install()
	{
		ReadSettings();
		SKSE::log::info("drawing test: enabled {}, write at {}, switch every {:.0f} s", g_set.enable,
			g_set.writeAt == 2 ? "alternate" : kModeName[g_set.writeAt], g_set.switchSeconds);
		if (!g_set.enable) {
			return;
		}

		REL::Relocation<std::uintptr_t> lighting{ RE::VTABLE_BSLightingShader[0] };
		SetupGeometry<0>::func = lighting.write_vfunc(0x6, SetupGeometry<0>::thunk);
		REL::Relocation<std::uintptr_t> utility{ RE::VTABLE_BSUtilityShader[0] };  // shadows and depth
		SetupGeometry<1>::func = utility.write_vfunc(0x6, SetupGeometry<1>::thunk);
		REL::Relocation<std::uintptr_t> player{ RE::VTABLE_PlayerCharacter[0] };
		PlayerUpdate::func = player.write_vfunc(REL::Relocate(0xAD, 0xAD, 0xAF), PlayerUpdate::thunk);
		SKSE::log::info("drawing test: hooks in place");
	}

	void OnSaveLoad()
	{
		g_geom = nullptr;
		SKSE::log::info("save loaded: the tube will be attached again");
	}
}
