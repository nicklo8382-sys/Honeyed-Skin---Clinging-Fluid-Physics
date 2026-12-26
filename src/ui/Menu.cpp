#include "pch.h"

#include "ui/Menu.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace hs::Menu
{
	namespace
	{
		constexpr auto kIni = "Data/SKSE/Plugins/HoneyedSkin.ini";

		std::mutex                g_lock;
		Settings                  g_set;
		std::string               g_status = "No strand yet.";
		std::string               g_saved;
		std::filesystem::file_time_type g_read{};  // when the file was changed that we last read or wrote
		std::atomic<bool>         g_restart{ false };
		std::atomic<bool>         g_reread{ false };
		std::atomic<std::int64_t> g_drawnMs{ -10000 };

		std::int64_t NowMs()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
		}

		struct Slider
		{
			const char* key;
			const char* label;
			const char* format;
			float       low, high;
			int         flags;  // 32 = logarithmic
			float       scale;  // shown value = stored value x scale
			float*      value;
			unsigned    tests;  // the tests it matters to, one bit each
		};

		constexpr unsigned Bit(TestKind a_k) { return 1u << static_cast<unsigned>(a_k); }
		constexpr unsigned kAll = (1u << static_cast<unsigned>(TestKind::kTotal)) - 1;
		constexpr unsigned kFree = Bit(TestKind::kPull) | Bit(TestKind::kHold) | Bit(TestKind::kBlob);
		constexpr unsigned kSkin = kAll & ~kFree;
		constexpr unsigned kDrops = Bit(TestKind::kDrop) | Bit(TestKind::kFive) | Bit(TestKind::kRain);
		constexpr unsigned kJets = Bit(TestKind::kFace) | Bit(TestKind::kShaft) | Bit(TestKind::kStress);

		std::array<Slider, 34> Sliders(Settings& s)
		{
			auto& t = s.test;
			auto& f = t.fluid;
			return { {
				{ "Jets", "How many shots at once", "%.0f", 1.0f, 100.0f, 0, 1.0f, &t.jets, Bit(TestKind::kStress) },
				{ "Strength", "Strength of a shot", "%.1f m/s", 0.5f, 10.0f, 0, 1.0f, &t.strength, kJets },
				{ "JetAmount", "Liquid in the first spurt", "%.1f ml", 0.2f, 10.0f, 32, 1.0f, &t.jetAmount, kJets },
				{ "Spurts", "Spurts", "%.0f", 1.0f, 12.0f, 0, 1.0f, &t.spurts, Bit(TestKind::kFace) | Bit(TestKind::kShaft) },
				{ "JetDistance", "Distance from the face", "%.0f cm", 10.0f, 150.0f, 0, 100.0f, &t.jetDistance, Bit(TestKind::kFace) },
				{ "JetAngle", "Angle (below 0 comes from underneath)", "%.0f degrees", -80.0f, 80.0f, 0, 1.0f, &t.jetAngle, Bit(TestKind::kFace) },
				{ "DropSize", "Size of a drop", "%.2f ml", 0.05f, 5.0f, 32, 1.0f, &t.dropSize, kDrops },
				{ "HandGap", "Distance from the hand (0 touches the skin)", "%.1f cm", 0.0f, 15.0f, 0, 100.0f, &t.handGap, Bit(TestKind::kDrop) },
				{ "DropRate", "Drops a second (the row of five falls at a quarter of this)", "%.1f", 0.4f, 60.0f, 32, 1.0f, &t.dropRate, Bit(TestKind::kFive) | Bit(TestKind::kRain) },
				{ "RainWidth", "Width of the rain", "%.0f cm", 10.0f, 200.0f, 0, 100.0f, &t.rainWidth, Bit(TestKind::kRain) },
				{ "Amount", "Liquid in the strand", "%.1f ml", 0.5f, 50.0f, 32, 1.0f, &t.amount, Bit(TestKind::kPull) | Bit(TestKind::kHold) },
				{ "PullSeconds", "Time to pull it apart", "%.1f s", 0.5f, 20.0f, 32, 1.0f, &t.pullSeconds, Bit(TestKind::kPull) },
				{ "Blob", "Liquid in the blob", "%.0f ml", 1.0f, 200.0f, 32, 1.0f, &t.blob, Bit(TestKind::kBlob) },
				{ "Height", "Height above the head", "%.0f cm", 0.0f, 100.0f, 0, 100.0f, &s.height, Bit(TestKind::kBlob) | Bit(TestKind::kFive) | Bit(TestKind::kRain) },
				{ "Distance", "Distance in front of the body", "%.0f cm", 0.0f, 80.0f, 0, 100.0f, &s.distance, kFree },
				{ "Speed", "Speed of the liquid (below 1 is slow motion)", "%.2f x", 0.1f, 1.0f, 0, 1.0f, &s.speed, kAll },
				{ "Viscosity", "Thickness (resists stretching)", "%.0f Pa s", 5.0f, 5000.0f, 32, 1.0f, &f.viscosity, kAll },
				{ "Thinning", "Flows easier when stretched fast", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.thinning, kAll },
				{ "Spring", "Springs back after a small stretch", "%.0f Pa", 0.0f, 2000.0f, 0, 1.0f, &f.spring, kAll },
				{ "Runny", "Resists running down a strand (low = beads and drops)", "%.1f Pa s", 0.5f, 200.0f, 32, 1.0f, &f.runny, kAll },
				{ "BreakRadius", "Snaps when thinner than", "%.2f mm", 0.1f, 2.0f, 32, 1000.0f, &f.breakRadius, kAll },
				{ "SurfaceTension", "Surface tension (pulls it round and straight)", "%.3f N/m", 0.0f, 0.5f, 0, 1.0f, &f.surfaceTension, kAll },
				{ "Skin", "Resists sliding over skin", "%.1f Pa s", 0.5f, 200.0f, 32, 1.0f, &f.skin, kSkin },
				{ "Grip", "How hard it clings", "%.0f Pa", 5.0f, 500.0f, 32, 1.0f, &f.grip, kSkin },
				{ "Splatter", "Splatter on a hard hit", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.splatter, kSkin },
				{ "SplashSpeed", "Speed needed to splash: higher = fewer splashes", "%.1f m/s", 0.5f, 12.0f, 0, 1.0f, &f.splashSpeed, kSkin },
				{ "SplashFlight", "Fall needed to splash: higher = fewer splashes", "%.0f cm", 0.0f, 200.0f, 0, 100.0f, &f.splashFlight, kSkin },
				{ "Coat", "Layer a running drop leaves behind (0 = no streaks)", "%.2f mm", 0.0f, 1.0f, 0, 1000.0f, &f.coat, kSkin },
				{ "Stay", "Streaks and puddles dry after", "%.0f s", 5.0f, 600.0f, 32, 1.0f, &f.stay, kSkin },
				{ "Puddle", "How thick puddles get before they run (0 = no puddles)", "%.2f x", 0.0f, 2.5f, 0, 1.0f, &f.puddle, kSkin },
				{ "Shine", "Highlight strength", "%.1f", 0.0f, 15.0f, 0, 1.0f, &s.shine, kAll },
				{ "Sharpness", "Highlight sharpness (higher looks wetter)", "%.0f", 10.0f, 600.0f, 32, 1.0f, &s.sharpness, kAll },
				{ "Reflection", "Reflection strength", "%.2f", 0.0f, 4.0f, 0, 1.0f, &s.reflection, kAll },
				{ "Drag", "Air drag", "%.2f", 0.0f, 2.0f, 0, 1.0f, &f.drag, kAll },
			} };
		}

		constexpr const char* kTests[] = { "Pull apart", "Held between both hands", "Blob from above", "One drop on the right hand", "Five drops: head and shoulders",
			"Rain", "Shot at the face", "Shot from the shaft", "Stress: many shots at once" };
		static_assert(std::size(kTests) == static_cast<std::size_t>(TestKind::kTotal));

		struct Preset
		{
			const char* name;
			Fluid       fluid;
		};
		const std::array<Preset, 3>& Presets()
		{
			static const std::array<Preset, 3> presets = [] {
				Fluid thin, medium, honey;
				thin.viscosity = 15;
				thin.runny = 2;
				thin.thinning = 0.6f;
				thin.spring = 50;
				thin.skin = 3;
				thin.grip = 25;
				thin.splatter = 0.8f;
				thin.surfaceTension = 0.05f;
				thin.coat = 0.00008f;
				honey.viscosity = 1500;
				honey.runny = 40;
				honey.thinning = 0.2f;
				honey.spring = 0;
				honey.skin = 60;
				honey.grip = 150;
				honey.splatter = 0.1f;
				honey.surfaceTension = 0.05f;
				honey.coat = 0.0005f;
				return std::array<Preset, 3>{ { { "Thin", thin }, { "Medium", medium }, { "Honey-thick", honey } } };
			}();
			return presets;
		}

		// The few functions we use, looked up by name in the player's own copy of the framework.
		// Nothing of the framework itself is included here.
		struct ImVec2
		{
			float x, y;
		};
		void (*Text)(const char*, const char*) = nullptr;
		void (*Separator)() = nullptr;
		bool (*Button)(const char*, ImVec2) = nullptr;
		bool (*Checkbox)(const char*, bool*) = nullptr;
		bool (*SliderFloat)(const char*, float*, float, float, const char*, int) = nullptr;

		void WriteIni(Settings s)
		{
			std::ofstream out(kIni, std::ios::trunc);
			out << "; Honeyed Skin 0.4.0 - test bench. Read when the game starts, and when a save loads if this file has changed.\n"
				   "; The same settings are in the SKSE Menu Framework menu, under Honeyed Skin.\n"
				   "[Strand]\n; 1 = the test strand runs, 0 = the whole mod is off (needs a restart)\n"
				<< "Enable = " << s.enable << "\n; 1 = show it\nShow = " << s.show
				<< "\n; 0 pull apart, 1 held between both hands, 2 blob from above, 3 one drop on the hand, 4 five drops,\n; 5 rain, 6 shot at the face, 7 shot from the shaft, 8 stress\nTest = " << static_cast<int>(s.test.kind) << "\n";
			for (const auto& w : Sliders(s)) {
				out << "; " << w.label << ", " << w.low << " to " << w.high << "\n" << w.key << " = " << *w.value * w.scale << "\n";
			}
			const bool ok = static_cast<bool>(out.flush());
			SKSE::log::info("settings {}", ok ? "saved" : "could NOT be saved");
			std::error_code failed;
			out.close();
			g_read = std::filesystem::last_write_time(kIni, failed);
			const std::scoped_lock lock(g_lock);
			g_saved = ok ? "Saved." : "Could not write the ini file.";
		}

		void __stdcall Page()
		{
			g_drawnMs = NowMs();
			Settings    s;
			std::string status, saved;
			{
				const std::scoped_lock lock(g_lock);
				s = g_set;
				status = g_status;
				saved = g_saved;
			}
			bool changed = Checkbox("Show the test", &s.show);
			for (int i = 0; i < static_cast<int>(TestKind::kTotal); ++i) {
				const auto kind = static_cast<TestKind>(i);
				bool       on = s.test.kind == kind;
				if (Checkbox(kTests[i], &on) && on) {
					s.test.kind = kind;
					changed = true;
				}
			}
			Separator();
			Text(status.c_str(), nullptr);
			Separator();
			Text("Thickness:", nullptr);
			for (const auto& p : Presets()) {
				if (Button(p.name, { 0, 0 })) {
					s.test.fluid = p.fluid;
					changed = true;
				}
			}
			for (const auto& w : Sliders(s)) {
				if (!(w.tests & Bit(s.test.kind))) {
					continue;
				}
				float shown = *w.value * w.scale;
				Text(w.label, nullptr);
				if (SliderFloat((std::string("##") + w.key).c_str(), &shown, w.low, w.high, w.format, w.flags)) {
					*w.value = std::clamp(shown, w.low, w.high) / w.scale;
					changed = true;
				}
			}
			if (Button("Start again", { 0, 0 })) {
				g_restart = true;
			}
			if (Button("Read his body again", { 0, 0 })) {
				g_reread = true;
				g_restart = true;
			}
			if (Button("Back to defaults", { 0, 0 })) {
				s = {};
				changed = true;
			}
			if (Button("Save", { 0, 0 })) {
				WriteIni(s);
			}
			if (!saved.empty()) {
				Text(saved.c_str(), nullptr);
			}
			if (changed) {
				const std::scoped_lock lock(g_lock);
				g_set = s;
				g_saved.clear();
			}
		}

		void AddPage()
		{
			auto* dll = REX::W32::GetModuleHandleW(L"SKSEMenuFramework");
			if (!dll) {
				SKSE::log::info("menu: SKSE Menu Framework is not installed, using the ini only");
				return;
			}
			void (*add)(const char*, void(__stdcall*)()) = nullptr;
			const auto get = [&](auto& a_out, const char* a_name) {
				a_out = reinterpret_cast<std::remove_reference_t<decltype(a_out)>>(REX::W32::GetProcAddress(dll, a_name));
				return a_out != nullptr;
			};
			if (!get(add, "AddSectionItem") || !get(Text, "igTextUnformatted") || !get(Separator, "igSeparator") ||
				!get(Button, "igButton") || !get(Checkbox, "igCheckbox") || !get(SliderFloat, "igSliderFloat")) {
				SKSE::log::error("menu: this version of SKSE Menu Framework lacks a function we need, using the ini only");
				return;
			}
			add("Honeyed Skin/Test bench", Page);
			SKSE::log::info("menu: page added");
		}
	}

	void ReadIniIfChanged()
	{
		std::error_code failed;
		const auto      when = std::filesystem::last_write_time(kIni, failed);
		if (!failed && when != g_read) {
			ReadIni();
		}
	}

	void ReadIni()
	{
		std::error_code failed;
		g_read = std::filesystem::last_write_time(kIni, failed);
		std::ifstream in(kIni);
		if (!in) {
			return;
		}
		Settings    s = Get();
		const auto  sliders = Sliders(s);
		std::string line;
		while (std::getline(in, line)) {
			std::erase_if(line, [](unsigned char a_c) { return std::isspace(a_c); });
			const auto eq = line.find('=');
			if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) {
				continue;
			}
			const auto  key = line.substr(0, eq);
			const float val = std::strtof(line.c_str() + eq + 1, nullptr);
			if (key == "Enable") {
				s.enable = val != 0;
			} else if (key == "Show") {
				s.show = val != 0;
			} else if (key == "Test") {
				s.test.kind = static_cast<TestKind>(std::clamp(static_cast<int>(val), 0, static_cast<int>(TestKind::kTotal) - 1));
			}
			for (const auto& w : sliders) {
				if (key == w.key) {
					*w.value = std::clamp(val, w.low, w.high) / w.scale;
				}
			}
		}
		const std::scoped_lock lock(g_lock);
		g_set = s;
	}

	void Install()
	{
		ReadIni();
		if (Get().enable) {
			AddPage();
		}
	}

	Settings Get()
	{
		const std::scoped_lock lock(g_lock);
		return g_set;
	}

	bool RestartWanted() { return g_restart.exchange(false); }
	bool RereadWanted() { return g_reread.exchange(false); }
	bool PageOpen() { return NowMs() - g_drawnMs.load() < 250; }

	void SetStatus(std::string a_line)
	{
		const std::scoped_lock lock(g_lock);
		g_status = std::move(a_line);
	}
}
