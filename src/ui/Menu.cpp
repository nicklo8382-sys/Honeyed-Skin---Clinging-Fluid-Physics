#include "pch.h"

#include "ui/Menu.h"

#include <atomic>
#include <chrono>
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
		std::atomic<bool>         g_restart{ false };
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
		};

		std::array<Slider, 5> Sliders(Settings& s)
		{
			return { {
				{ "Viscosity", "Thickness of the liquid (viscosity)", "%.0f Pa s", 5.0f, 5000.0f, 32, 1.0f, &s.test.fluid.viscosity },
				{ "BreakRadius", "Snaps when thinner than", "%.2f mm", 0.1f, 2.0f, 32, 1000.0f, &s.test.fluid.breakRadius },
				{ "SurfaceTension", "Surface tension (pulls it into beads)", "%.3f N/m", 0.0f, 0.5f, 0, 1.0f, &s.test.fluid.surfaceTension },
				{ "Amount", "Liquid in the strand", "%.1f ml", 0.5f, 20.0f, 32, 1.0f, &s.test.amount },
				{ "PullSeconds", "Time to pull it apart", "%.1f s", 0.5f, 20.0f, 32, 1.0f, &s.test.pullSeconds },
			} };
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
			out << "; Honeyed Skin 0.2.0 - one test strand. Read when the game starts and each time a save loads.\n"
				   "; The same settings are in the SKSE Menu Framework menu, under Honeyed Skin.\n"
				   "[Strand]\n; 1 = the test strand runs, 0 = the whole mod is off (needs a restart)\n"
				<< "Enable = " << s.enable << "\n; 1 = show it\nShow = " << s.show
				<< "\n; 1 = the second end pulls away from the first, over and over. 0 = held between both hands\nPull = " << s.test.pull << "\n";
			for (const auto& w : Sliders(s)) {
				out << "; " << w.label << ", " << w.low << " to " << w.high << "\n" << w.key << " = " << *w.value * w.scale << "\n";
			}
			const bool ok = static_cast<bool>(out.flush());
			SKSE::log::info("settings {}", ok ? "saved" : "could NOT be saved");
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
			Text("One strand, pulled from the right hand to the left. Changes apply at once.", nullptr);
			Separator();
			bool changed = Checkbox("Show the strand", &s.show);
			changed |= Checkbox("Pull it apart, over and over", &s.test.pull);
			for (const auto& w : Sliders(s)) {
				float shown = *w.value * w.scale;
				if (SliderFloat(w.label, &shown, w.low, w.high, w.format, w.flags)) {
					*w.value = std::clamp(shown, w.low, w.high) / w.scale;
					changed = true;
				}
			}
			if (Button("New strand", { 0, 0 })) {
				g_restart = true;
			}
			if (Button("Back to defaults", { 0, 0 })) {
				s.test = {};
				changed = true;
			}
			if (Button("Save", { 0, 0 })) {
				WriteIni(s);
			}
			if (!saved.empty()) {
				Text(saved.c_str(), nullptr);
			}
			Separator();
			Text(status.c_str(), nullptr);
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
			add("Honeyed Skin/Strand test", Page);
			SKSE::log::info("menu: page added");
		}
	}

	void ReadIni()
	{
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
			} else if (key == "Pull") {
				s.test.pull = val != 0;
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
	bool PageOpen() { return NowMs() - g_drawnMs.load() < 250; }

	void SetStatus(std::string a_line)
	{
		const std::scoped_lock lock(g_lock);
		g_status = std::move(a_line);
	}
}
