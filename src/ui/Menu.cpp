#include "pch.h"

#include "ui/Menu.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>

namespace hs::Menu
{
	namespace
	{
		constexpr auto kIni = "Data/SKSE/Plugins/HoneyedSkin.ini";
		constexpr auto kLiquids = "Data/SKSE/Plugins/HoneyedSkin/Liquids";

		std::mutex                g_lock;
		Settings                  g_set;
		std::string               g_status = "No strand yet.";
		std::string               g_saved;
		std::filesystem::file_time_type g_read{};  // when the file was changed that we last read or wrote
		std::atomic<bool>         g_restart{ false };
		bool                      g_choosing = false;   // the next key pressed becomes the key that starts the test again
		int                       g_chosenSince = 0;
		bool                      g_keyDown = false;

		// Three calls of Windows that the game library has no name for, looked up by name: no Windows
		// header is used anywhere here.
		template <class T>
		T Windows(const wchar_t* a_dll, const char* a_name)
		{
			auto* dll = REX::W32::GetModuleHandleW(a_dll);
			return dll ? reinterpret_cast<T>(REX::W32::GetProcAddress(dll, a_name)) : nullptr;
		}
		bool KeyIsDown(int a_key)
		{
			static const auto state = Windows<short(__stdcall*)(int)>(L"user32.dll", "GetAsyncKeyState");
			return state && (state(a_key) & 0x8000) != 0;
		}
		bool GameInFront()
		{
			static const auto front = Windows<void*(__stdcall*)()>(L"user32.dll", "GetForegroundWindow");
			static const auto owner = Windows<unsigned long(__stdcall*)(void*, unsigned long*)>(L"user32.dll", "GetWindowThreadProcessId");
			static const auto self = Windows<unsigned long(__stdcall*)()>(L"kernel32.dll", "GetCurrentProcessId");
			if (!front || !owner || !self) {
				return true;
			}
			unsigned long whose = 0;
			owner(front(), &whose);
			return whose == self();
		}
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

		bool (*ColorEdit3)(const char*, float*, int) = nullptr;  // looked up by name like the rest; the menu works without it

		constexpr unsigned Bit(TestKind a_k) { return 1u << static_cast<unsigned>(a_k); }
		constexpr unsigned kAll = (1u << static_cast<unsigned>(TestKind::kTotal)) - 1;
		constexpr unsigned kFree = Bit(TestKind::kPull) | Bit(TestKind::kHold) | Bit(TestKind::kBlob);
		constexpr unsigned kSkin = kAll & ~kFree;
		constexpr unsigned kSeeps = Bit(TestKind::kBottom) | Bit(TestKind::kMouth) | Bit(TestKind::kInBottom) | Bit(TestKind::kInMouth);
		constexpr unsigned kDrops = Bit(TestKind::kDrop) | Bit(TestKind::kFive) | Bit(TestKind::kRain);
		constexpr unsigned kJets = Bit(TestKind::kFace) | Bit(TestKind::kShaft) | Bit(TestKind::kStress) | Bit(TestKind::kBurst);

		// What makes one liquid differ from another. Each liquid is a small file with these in it.
		std::vector<Slider> LiquidSliders(Settings& s)
		{
			auto& f = s.test.fluid;
			return {
				{ "Viscosity", "Thickness (resists stretching)", "%.0f Pa s", 5.0f, 5000.0f, 32, 1.0f, &f.viscosity, kAll },
				{ "Thinning", "Flows easier when stretched fast", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.thinning, kAll },
				{ "Spring", "Springs back after a small stretch", "%.0f Pa", 0.0f, 2000.0f, 0, 1.0f, &f.spring, kAll },
				{ "Runny", "Resists running down a strand (low = beads and drops)", "%.1f Pa s", 0.5f, 200.0f, 32, 1.0f, &f.runny, kAll },
				{ "Together", "Holds together: low = thin strings that break up, high = one heavy rope with a fat drop", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.together, kAll },
				{ "BreakRadius", "Snaps when thinner than", "%.2f mm", 0.1f, 2.0f, 32, 1000.0f, &f.breakRadius, kAll },
				{ "Wetting", "Wets the ground: low = it stands in small deep puddles, high = it spreads wide and thin (0.5 = as before)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.wetting, kAll },
				{ "SurfaceTension", "Surface tension (pulls it round and straight)", "%.3f N/m", 0.0f, 0.5f, 0, 1.0f, &f.surfaceTension, kAll },
				{ "Skin", "Resists sliding over skin", "%.1f Pa s", 0.5f, 200.0f, 32, 1.0f, &f.skin, kSkin },
				{ "Grip", "How hard it clings", "%.0f Pa", 5.0f, 500.0f, 32, 1.0f, &f.grip, kSkin },
				{ "Coat", "Layer a running drop leaves behind (0 = no streaks)", "%.2f mm", 0.0f, 1.0f, 0, 1000.0f, &f.coat, kSkin },
				{ "Puddle", "How thick puddles get before they run (0 = no puddles)", "%.2f x", 0.0f, 2.5f, 0, 1.0f, &f.puddle, kSkin },
				{ "Beading", "Beading: draws together into domes instead of spreading", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.beading, kSkin },
				{ "Coating", "Clinging coat: a thick layer stays wherever it has been", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.coating, kSkin },
				{ "Hanging", "What runs off a puddle: 0 = drops, 1 = strings that hang on", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.hanging, kSkin },
				{ "Sticky", "Stickiness: strings between skin that touched and parts (0 = none)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.sticky, kSkin },
				{ "Reach", "Longest string: past this length it lets go", "%.0f cm", 2.0f, 60.0f, 0, 100.0f, &f.reach, kSkin },
				{ "Tip", "How much stays where a string hung from when it lets go (0 = a trace, 1 = a fat bead)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.tip, kSkin },
				{ "Lumpy", "Lumpy: clots that lag behind and stand out (0 = smooth)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.lumpy, kSkin },
				{ "Hold", "Slow to start: lies still until pulled harder than this, or shaken", "%.0f Pa", 0.0f, 100.0f, 0, 1.0f, &f.hold, kSkin },
				{ "Warming", "Gets runnier as it warms up on the skin", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.warming, kSkin },
				{ "Stay", "Dries after", "%.0f s", 5.0f, 600.0f, 32, 1.0f, &f.stay, kSkin },
				{ "Lasts", "This liquid's own longest time before all of it is cleared away (0: as the safety net for all liquids says)", "%.0f min", 0.0f, 600.0f, 0, 1.0f / 60.0f, &f.lasts, kAll },
				{ "Drying", "Drying: how much it dulls, slows and leaves a mark. Any value above 0.33 turns fully pale (0 = it just fades)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.drying, kSkin },
				{ "Splatter", "Splatter on a hard hit", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.splatter, kSkin },
				{ "Fling", "Thrown off by a hard swing of an arm or a leg (0: never, it always rides along)", "%.2f", 0.0f, 2.0f, 0, 1.0f, &f.fling, kSkin },
				{ "Jerk", "A string on skin comes apart into drops when the skin is jerked harder than this (0: never; lower: sooner)", "%.0f m/s2", 0.0f, 100.0f, 0, 1.0f, &f.jerk, kSkin },
				{ "SplashSpeed", "Speed needed to splash: higher = fewer splashes", "%.1f m/s", 0.5f, 12.0f, 0, 1.0f, &f.splashSpeed, kSkin },
				{ "SplashFlight", "Fall needed to splash: higher = fewer splashes", "%.0f cm", 0.0f, 200.0f, 0, 100.0f, &f.splashFlight, kSkin },
				{ "Drag", "Air drag", "%.2f", 0.0f, 2.0f, 0, 1.0f, &f.drag, kAll },
				// Its colours. With a colour picker in the menu these six are set there and not shown as sliders.
				{ "ColourR", "Colour when fresh: red", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.colour[0], ColorEdit3 ? 0u : kAll },
				{ "ColourG", "Colour when fresh: green", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.colour[1], ColorEdit3 ? 0u : kAll },
				{ "ColourB", "Colour when fresh: blue", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.colour[2], ColorEdit3 ? 0u : kAll },
				{ "DriedR", "Colour when dried: red", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.dried[0], ColorEdit3 ? 0u : kAll },
				{ "DriedG", "Colour when dried: green", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.dried[1], ColorEdit3 ? 0u : kAll },
				{ "DriedB", "Colour when dried: blue", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.dried[2], ColorEdit3 ? 0u : kAll },
				{ "PuddleAfter", "Seconds a string lies on the ground before it runs into a puddle", "%.1f s", 0.0f, 20.0f, 0, 1.0f, &f.settle, kAll },
				{ "PuddleFrom", "A string with less than this, alone on dry ground, lies there four times as long", "%.2f ml", 0.0f, 5.0f, 0, 1.0f, &f.gathers, kAll },
				{ "StainOwn", "Stains in cloth: 0 = the dried colour, duller. 1 = the colour below", "%.0f", 0.0f, 1.0f, 0, 1.0f, &f.stainOwn, kAll },
				{ "StainR", "Colour of stains in cloth: red", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.stain[0], ColorEdit3 ? 0u : kAll },
				{ "StainG", "Colour of stains in cloth: green", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.stain[1], ColorEdit3 ? 0u : kAll },
				{ "StainB", "Colour of stains in cloth: blue", "%.0f", 0.0f, 255.0f, 0, 1.0f, &f.stain[2], ColorEdit3 ? 0u : kAll },
				{ "ColourChange", "How far the colour goes from fresh to dried as it dries (0 = it keeps its fresh colour)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &f.changes, kAll },
			};
		}

		// The rest: what the test bench does with it, and how it is lit.
		std::vector<Slider> BenchSliders(Settings& s)
		{
			auto&              t = s.test;
			constexpr unsigned spurts = Bit(TestKind::kFace) | Bit(TestKind::kShaft);
			return {
				{ "Jets", "How many shots at once", "%.0f", 1.0f, 100.0f, 0, 1.0f, &t.jets, Bit(TestKind::kStress) | Bit(TestKind::kBurst) },
				{ "Strength", "Strength of a shot", "%.1f m/s", 0.5f, 10.0f, 0, 1.0f, &t.strength, kJets },
				{ "JetAmount", "Liquid in the first spurt", "%.1f ml", 0.2f, 50.0f, 32, 1.0f, &t.jetAmount, kJets },
				{ "Spurts", "Spurts in one release", "%.0f", 1.0f, 30.0f, 0, 1.0f, &t.spurts, spurts },
				{ "Fade", "How quickly the spurts get weaker (0 = all the same)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.fade, spurts | kSeeps },
				{ "Releases", "Releases", "%.0f", 1.0f, 10.0f, 0, 1.0f, &t.releases, spurts },
				{ "ReleaseGap", "Time between releases", "%.1f s", 1.0f, 20.0f, 0, 1.0f, &t.releaseGap, spurts },
				{ "Tiring", "Each release weaker than the last (0 = all the same)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.tiring, spurts },
				{ "Dribble", "Dribble at the end of a release", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.dribble, Bit(TestKind::kShaft) },
				{ "Varied", "How varied (0 = the same every time)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.varied, spurts },
				{ "Roll", "Repeat one shot: its number from the log (0 = a new one each time)", "%.0f", 0.0f, 999.0f, 0, 1.0f, &t.roll, spurts },
				{ "JetDistance", "Distance from the face", "%.0f cm", 10.0f, 150.0f, 0, 100.0f, &t.jetDistance, Bit(TestKind::kFace) },
				{ "JetAngle", "Angle (below 0 comes from underneath)", "%.0f degrees", -80.0f, 80.0f, 0, 1.0f, &t.jetAngle, Bit(TestKind::kFace) },
				{ "DropSize", "Size of a drop", "%.2f ml", 0.05f, 5.0f, 32, 1.0f, &t.dropSize, kDrops },
				{ "HandGap", "Distance from the hand (0 touches the skin)", "%.1f cm", 0.0f, 15.0f, 0, 100.0f, &t.handGap, Bit(TestKind::kDrop) },
				{ "DropRate", "Drops a second (the row of five falls at a quarter of this)", "%.1f", 0.4f, 60.0f, 32, 1.0f, &t.dropRate, Bit(TestKind::kFive) | Bit(TestKind::kRain) },
				{ "RainWidth", "Width of the rain", "%.0f cm", 10.0f, 200.0f, 0, 100.0f, &t.rainWidth, Bit(TestKind::kRain) },
				{ "Amount", "Liquid in the strand", "%.1f ml", 0.5f, 50.0f, 32, 1.0f, &t.amount, Bit(TestKind::kPull) | Bit(TestKind::kHold) },
				{ "PullSeconds", "Time to pull it apart", "%.1f s", 0.5f, 20.0f, 32, 1.0f, &t.pullSeconds, Bit(TestKind::kPull) },
				{ "Blob", "Liquid in the blob", "%.0f ml", 1.0f, 200.0f, 32, 1.0f, &t.blob, Bit(TestKind::kBlob) },
				{ "StreamRate", "Stream: how much a second", "%.1f ml/s", 0.2f, 30.0f, 32, 1.0f, &t.streamRate, Bit(TestKind::kStream) | Bit(TestKind::kStreamVagina) | Bit(TestKind::kStreamAnus) | Bit(TestKind::kStreamNipples) | Bit(TestKind::kPour) },
				{ "StreamSpeed", "Stream: how fast it leaves him (slow: it hangs and drips)", "%.1f m/s", 0.0f, 6.0f, 0, 1.0f, &t.streamSpeed, Bit(TestKind::kStream) | Bit(TestKind::kStreamVagina) | Bit(TestKind::kStreamAnus) | Bit(TestKind::kStreamNipples) | Bit(TestKind::kPour) },
				{ "StreamWidth", "Stream: how wide it looks in the air (only a look: it holds and pools the same)", "%.1f mm", 1.0f, 20.0f, 0, 1.0f, &t.streamWidth, Bit(TestKind::kStream) | Bit(TestKind::kStreamVagina) | Bit(TestKind::kStreamAnus) | Bit(TestKind::kStreamNipples) | Bit(TestKind::kPour) },
				{ "BurstAway", "Burst and pour: how far in front of him it starts", "%.0f cm", 30.0f, 300.0f, 0, 100.0f, &t.burstAway, Bit(TestKind::kBurst) | Bit(TestKind::kPour) },
				{ "BurstUp", "Burst and pour: how high above the floor it starts", "%.0f cm", 10.0f, 250.0f, 0, 100.0f, &t.burstUp, Bit(TestKind::kBurst) | Bit(TestKind::kPour) },
				{ "PuddleLift", "Puddles are drawn this far above what they lie on (higher covers hay and rugs, and floats on a bare floor)", "%.0f mm", 1.0f, 30.0f, 0, 1000.0f, &t.puddleLift, kAll },
				{ "StreamAngle", "Stream from the vagina or the anus: 0 = straight down, 1 = straight out of the body", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.streamAngle, Bit(TestKind::kStreamVagina) | Bit(TestKind::kStreamAnus) },
				{ "StreamUses", "Stream from the vagina leaves from: 0 = by sex (a woman's vagina, a man's shaft), 1 = the vagina, 2 = the shaft (for a body with both)", "%.0f", 0.0f, 2.0f, 0, 1.0f, &s.streamUses, Bit(TestKind::kStreamVagina) },
				{ "NippleSide", "Nipples: moved outward (+) or inward (-)", "%.1f cm", -8.0f, 8.0f, 0, 1.0f, &s.nippleSide, Bit(TestKind::kStreamNipples) },
				{ "NippleUp", "Nipples: moved up (+) or down (-)", "%.1f cm", -8.0f, 8.0f, 0, 1.0f, &s.nippleUp, Bit(TestKind::kStreamNipples) },
				{ "NippleForward", "Nipples: moved forward (+) or back (-) from the skin found there (or from the bones, if none is found)", "%.1f cm", -10.0f, 15.0f, 0, 1.0f, &s.nippleForward, Bit(TestKind::kStreamNipples) },
				{ "NippleAngleOut", "Nipples: the streams leave outward (+) or inward (-) by", "%.0f deg", -40.0f, 80.0f, 0, 1.0f, &s.nippleAngleOut, Bit(TestKind::kStreamNipples) },
				{ "NippleAngleUp", "Nipples: the streams leave upward (+) or downward (-) by", "%.0f deg", -85.0f, 85.0f, 0, 1.0f, &s.nippleAngleUp, Bit(TestKind::kStreamNipples) },
				{ "StainMost", "Stains in cloth at once (one more, and the oldest goes). More costs puddles their room when there are very many", "%.0f", 50.0f, 800.0f, 0, 1.0f, &t.stainMost, kAll },
				{ "DropStay", "Drops that have come to rest on walls and things, and their streaks, stay for", "%.0f s", 5.0f, 300.0f, 32, 1.0f, &t.dropStay, kAll },
				{ "KeepFor", "Safety net: nothing of the liquid stays longer than this, wherever it is and whatever went wrong (0: no such net)", "%.0f min", 0.0f, 120.0f, 0, 1.0f / 60.0f, &t.keepFor, kAll },
				{ "PuddleStay", "Puddles stay wet for (0 = as long as the liquid stays wet on skin)", "%.0f s", 0.0f, 600.0f, 32, 1.0f, &t.puddleStay, kAll },
				{ "Seep", "Amount inside him", "%.0f ml", 1.0f, 300.0f, 32, 1.0f, &t.seep, kSeeps },
				{ "SeepOpen", "How open he is (sets how fast it runs out)", "%.2f", 0.0f, 1.0f, 0, 1.0f, &t.seepOpen, kSeeps },
				{ "SeepPulses", "Clenches that push more out, each weaker than the last", "%.0f", 0.0f, 8.0f, 0, 1.0f, &t.seepPulses, kSeeps },
				{ "LayerPieces", "Test only - pieces the layer may fill (each holds 32,000 spots and costs time when full)", "%.0f", 1.0f, static_cast<float>(Film::kPieces), 0, 1.0f, &t.layerPieces, kSkin },
				{ "Height", "Height above the head", "%.0f cm", 0.0f, 100.0f, 0, 100.0f, &s.height, Bit(TestKind::kBlob) | Bit(TestKind::kFive) | Bit(TestKind::kRain) },
				{ "Distance", "Distance in front of the body", "%.0f cm", 0.0f, 80.0f, 0, 100.0f, &s.distance, kFree },
				{ "Speed", "Speed of the liquid (below 1 is slow motion)", "%.2f x", 0.1f, 1.0f, 0, 1.0f, &s.speed, kAll },
				{ "Shine", "Highlight strength", "%.1f", 0.0f, 15.0f, 0, 1.0f, &s.shine, kAll },
				{ "Sharpness", "Highlight sharpness (higher looks wetter)", "%.0f", 10.0f, 600.0f, 32, 1.0f, &s.sharpness, kAll },
				{ "Reflection", "Reflection strength", "%.2f", 0.0f, 4.0f, 0, 1.0f, &s.reflection, kAll },
				{ "GroundSize", "Ground the puddles can lie on, across (what leaves it is gone; changing it clears the puddles)", "%.0f m", 6.0f, 30.0f, 0, 1.0f, &s.groundSize, kAll },
				{ "PathRays", "Looking for the ground: 1 = what he could walk on, 0 = the older way", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.pathRays, kAll },
				{ "Sweep", "Liquid in the air is stopped by walls, posts and the sides of things, like an arrow: 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.sweep, kAll },
				{ "Shapes", "Step 1 - read what stands around him from the shapes the game draws: 1 = on, 0 = off (the steps below need it)", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapes, kAll },
				{ "ShapesStrands", "Step 2 - liquid in the air is stopped by those shapes: 1 = on, 0 = by the rays, as before", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesStrands, kAll },
				{ "ShapesPuddles", "Step 3 - puddles lie on those shapes: 1 = on, 0 = on the heights the rays find, as before (changing it clears the puddles)", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesPuddles, kAll },
				{ "ShapesFaces", "Step 4 - liquid stopped against a wall or a side runs down it (needs step 2): 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesFaces, kAll },
				{ "ShapesLoose", "Step 5 - loose things count: 1 = on, 0 = liquid goes through all of them", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesLoose, kAll },
				{ "LooseBooks", "    books, notes and scrolls: 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.looseBooks, kAll },
				{ "LooseFood", "    food, drink and ingredients: 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.looseFood, kAll },
				{ "LooseClutter", "    cups, plates, tools and other clutter: 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.looseClutter, kAll },
				{ "LooseArms", "    weapons, arrows and armour: 1 = on, 0 = off", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.looseArms, kAll },
				{ "ShapesSoft", "Soft things (bedding, bedrolls, pillows, rugs, hangings, hay, sacks) take liquid up as stains: 1 = on, 0 = puddles lie on them", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesSoft, kAll },
				{ "ShapesPlants", "Trees, bushes and plants count: 1 = on, 0 = liquid goes through them", "%.0f", 0.0f, 1.0f, 0, 1.0f, &s.shapesPlants, kAll },
				{ "ShapesReach", "How far around him the shapes are read", "%.0f m", 4.0f, 16.0f, 0, 1.0f, &s.shapesReach, kAll },
				{ "Probe", "Probe: outline what was read around him (1 = on; puddles are not drawn meanwhile). 2 = also write it to HoneyedSkin_scene.bin beside the log, once", "%.0f", 0.0f, 2.0f, 0, 1.0f, &s.probe, kAll },
				{ "RepeatKey", "Key that starts the test again, as a number (or use the button below; 0 = none)", "%.0f", 0.0f, 254.0f, 0, 1.0f, &s.repeatKey, kAll },
				{ "PuddleReflection", "Reflection strength of puddles on the ground", "%.2f", 0.0f, 4.0f, 0, 1.0f, &s.puddleReflection, kAll },
			};
		}

		constexpr const char* kTests[] = { "Pull apart", "Held between both hands", "Blob from above", "One drop on the right hand", "Five drops: head and shoulders",
			"Rain", "Shot at the face", "Shot from the shaft", "Stress: many shots at once", "Runs out of his bottom", "Runs out of his mouth", "Starts inside his bottom", "Starts inside his mouth", "Stream from the shaft", "Burst: strands thrown outward from one point", "Pour: a steady pour from a point in front of him", "Stream from the vagina (from the shaft, on a body without one)", "Stream from the anus", "Stream from both nipples (slow: leaks. Fast: squirts)" };
		static_assert(std::size(kTests) == static_cast<std::size_t>(TestKind::kTotal));

		// Lines of the form "Name = value". Anything else is left alone.
		void ReadValues(const std::filesystem::path& a_file, const std::function<void(const std::string&, const std::string&)>& a_use)
		{
			std::ifstream in(a_file);
			std::string   line;
			const auto    trim = [](std::string t) {
				const auto a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
				return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
			};
			while (std::getline(in, line)) {
				line = trim(line);
				const auto eq = line.find('=');
				if (line.empty() || line[0] == ';' || line[0] == '[' || eq == std::string::npos) {
					continue;
				}
				a_use(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
			}
		}

		void Put(const std::vector<Slider>& a_sliders, const std::string& a_key, const std::string& a_value)
		{
			for (const auto& w : a_sliders) {
				if (a_key == w.key) {
					*w.value = std::clamp(std::strtof(a_value.c_str(), nullptr), w.low, w.high) / w.scale;
				}
			}
		}

		std::filesystem::path FileOf(const std::string& a_liquid) { return std::filesystem::path(kLiquids) / (a_liquid + ".ini"); }

		// The names of the liquids there are files for.
		std::vector<std::string> Liquids()
		{
			std::vector<std::string> names;
			std::error_code          failed;
			for (std::filesystem::directory_iterator it(kLiquids, failed), end; !failed && it != end; it.increment(failed)) {
				if (it->path().extension() == ".ini") {
					// A name we can't write in plain letters is skipped rather than shown wrong.
					const auto wide = it->path().stem().wstring();
					if (std::all_of(wide.begin(), wide.end(), [](wchar_t c) { return c >= 32 && c < 127; })) {
						std::string name;
						for (const auto c : wide) {
							name += static_cast<char>(c);
						}
						names.push_back(std::move(name));
					}
				}
			}
			std::sort(names.begin(), names.end());
			return names;
		}

		bool LoadLiquid(Settings& a_s, const std::string& a_name)
		{
			std::error_code failed;
			if (!std::filesystem::exists(FileOf(a_name), failed)) {
				return false;
			}
			a_s.test.fluid = {};
			a_s.liquid = a_name;
			const auto sliders = LiquidSliders(a_s);
			ReadValues(FileOf(a_name), [&](const std::string& k, const std::string& v) { Put(sliders, k, v); });
			return true;
		}

		bool SaveLiquid(Settings a_s, const std::string& a_name)
		{
			std::ofstream out(FileOf(a_name), std::ios::trunc);
			out << "; A liquid for Honeyed Skin. Copy this file and give it another name to make one of your own.\n[Liquid]\n";
			for (const auto& w : LiquidSliders(a_s)) {
				out << "; " << w.label << ", " << w.low << " to " << w.high << "\n" << w.key << " = " << *w.value * w.scale << "\n";
			}
			const bool ok = static_cast<bool>(out.flush());
			SKSE::log::info("liquid \"{}\" {}", a_name, ok ? "saved" : "could NOT be saved");
			return ok;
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
			out << "; Honeyed Skin 0.9.47 - test bench. Read when the game starts, and when a save loads if this file has changed.\n"
				   "; The same settings are in the SKSE Menu Framework menu, under Honeyed Skin.\n"
				   "[Strand]\n; 1 = the test strand runs, 0 = the whole mod is off (needs a restart)\n"
				<< "Enable = " << s.enable << "\n; 1 = show it\nShow = " << s.show
				<< "\n; 1 = does not start over at the end, to watch it dry\nKeepGoing = " << s.test.keepGoing
				<< "\n; 1 = the liquid also lands on the people near him. Children are always left out\nPartner = " << s.partner
				<< "\n; how many people besides him at most (1 to 8), and within how many metres (1 to 8)\nPeopleMost = " << s.peopleMost << "\nPeopleReach = " << s.peopleReach
				<< "\n; 1 = someone with liquid on them keeps it when they walk away\nPeopleKeep = " << s.peopleKeep
				<< "\n; 1 = a safety net: all liquid is dropped when he has gone 28 m from where it began. 0 = not before 500 m\nDropFar = " << s.dropFar
				<< "\n; 1 = the liquid is worked out and drawn in first person / in third person. 0 for a view never played in: it costs nothing there\nInFirstPerson = " << s.inFirst << "\nInThirdPerson = " << s.inThird
				<< "\n; 1 = drops, strings and puddles stay drawn in first person\nFirstPerson = " << s.firstPerson
				<< "\n; 1 = in first person the layer and the streaks on his forearms and hands show on his arms\nFirstArms = " << s.firstArms
				<< "\n; mm: how far off the skin the liquid on his first-person arms is drawn\nFirstLift = " << s.firstLift
				<< "\n; 1 = in first person strings on his hands and fingers are drawn as well (those on his forearms always are)\nFirstHands = " << s.firstHands
				<< "\n; drops and strings drawn on his first-person arms at once, 10 to 200\nFirstMost = " << s.firstMost
				<< "\n; seconds, 0 to 1: how slowly his arms follow his body's sway for the liquid in first person\nFirstFollow = " << s.firstFollow
				<< "\n; 0 pull apart, 1 held between both hands, 2 blob from above, 3 one drop on the hand, 4 five drops,\n; 5 rain, 6 shot at the face, 7 shot from the shaft, 8 stress, 9 runs out of his bottom, 10 of his mouth,\n; 11 starts inside his bottom, 12 inside his mouth, 13 stream from the shaft\nTest = " << static_cast<int>(s.test.kind) << "\n; One of the files in HoneyedSkin\\Liquids. What is set below goes before what is in that file.\nLiquid = " << s.liquid << "\n";
			for (const auto& all : { LiquidSliders(s), BenchSliders(s) }) {
				for (const auto& w : all) {
					out << "; " << w.label << ", " << w.low << " to " << w.high << "\n" << w.key << " = " << *w.value * w.scale << "\n";
				}
			}
			const bool ok = static_cast<bool>(out.flush());
			SKSE::log::info("settings {}", ok ? "saved" : "could NOT be saved");
			std::error_code failed;
			out.close();
			g_read = std::filesystem::last_write_time(kIni, failed);
			const std::scoped_lock lock(g_lock);
			g_saved = ok ? "Saved." : "Could not write the ini file.";
		}

		bool Show(const std::vector<Slider>& a_sliders, unsigned a_tests)
		{
			bool        changed = false;
			static bool open = false;  // the switches for what stands around him: folded away until asked for
			bool        headed = false;
			for (const auto& w : a_sliders) {
				if (!(w.tests & a_tests)) {
					continue;
				}
				const std::string_view key(w.key);
				if (key.starts_with("Shapes") || key.starts_with("Loose") || key == "Sweep" || key == "PathRays") {
					if (!headed) {
						headed = true;
						Checkbox("Show the settings for what stands around him (walls, tables, loose things, soft things)", &open);
					}
					if (!open) {
						continue;
					}
				}
				float shown = *w.value * w.scale;
				Text(w.label, nullptr);
				if (SliderFloat((std::string("##") + w.key).c_str(), &shown, w.low, w.high, w.format, w.flags)) {
					*w.value = std::clamp(shown, w.low, w.high) / w.scale;
					changed = true;
				}
			}
			return changed;
		}

		// Starts a page: the settings as they are now, and what there is to say.
		Settings Open(std::string& a_status, std::string& a_saved)
		{
			g_drawnMs = NowMs();
			const std::scoped_lock lock(g_lock);
			a_status = g_status;
			a_saved = g_saved;
			return g_set;
		}

		void Close(const Settings& a_s, bool a_changed)
		{
			if (a_changed) {
				const std::scoped_lock lock(g_lock);
				g_set = a_s;
				g_saved.clear();
			}
		}

		void Say(const char* a_line)
		{
			const std::scoped_lock lock(g_lock);
			g_saved = a_line;
		}

		void __stdcall LiquidPage()
		{
			std::string status, saved;
			Settings    s = Open(status, saved);
			bool        changed = false;
			static std::vector<std::string> names;  // looked up when the page is opened, not for every frame
			static std::int64_t             seen = -10000;
			if (NowMs() - seen > 500) {
				names = Liquids();
			}
			seen = NowMs();
			Text("Which liquid. Each one is a file you can copy, change or share.", nullptr);
			for (const auto& name : names) {
				bool on = s.liquid == name;
				if (Checkbox(name.c_str(), &on) && on) {
					changed = LoadLiquid(s, name) || changed;
				}
			}
			if (names.empty()) {
				Text("There are no files in SKSE/Plugins/HoneyedSkin/Liquids.", nullptr);
			}
			Separator();
			changed = Show(LiquidSliders(s), kAll) || changed;
			if (ColorEdit3) {
				const auto pick = [&](const char* a_label, float* a_rgb) {
					float c[3] = { a_rgb[0] / 255.0f, a_rgb[1] / 255.0f, a_rgb[2] / 255.0f };
					if (ColorEdit3(a_label, c, 0)) {
						for (int k = 0; k < 3; ++k) {
							a_rgb[k] = std::clamp(c[k], 0.0f, 1.0f) * 255.0f;
						}
						changed = true;
					}
				};
				pick("Colour when fresh", s.test.fluid.colour);
				pick("Colour when dried", s.test.fluid.dried);
				pick("Colour of stains in cloth (with StainOwn = 1)", s.test.fluid.stain);
			}
			Separator();
			if (Button("Back to what is in its file", { 0, 0 })) {
				changed = LoadLiquid(s, s.liquid) || changed;
			}
			std::string said;
			if (Button("Save this liquid", { 0, 0 })) {
				said = SaveLiquid(s, s.liquid) ? "Saved this liquid." : "Could not write its file.";
			}
			if (Button("Save as a new liquid", { 0, 0 })) {
				for (int i = 1; i < 100; ++i) {
					const auto      name = "My liquid " + std::to_string(i);
					std::error_code failed;
					if (!std::filesystem::exists(FileOf(name), failed)) {
						s.liquid = name;
						said = SaveLiquid(s, name) ? "Saved as " + name + ". Rename its file to call it something else." : "Could not write its file.";
						names = Liquids();
						changed = true;
						break;
					}
				}
			}
			if (!saved.empty()) {
				Text(saved.c_str(), nullptr);
			}
			Close(s, changed);
			if (!said.empty()) {
				Say(said.c_str());
			}
		}

		void __stdcall BenchPage()
		{
			std::string status, saved;
			Settings    s = Open(status, saved);
			// For someone who only ever plays in one view: the other costs nothing then.
			bool        changed = Checkbox("Liquid in first person", &s.inFirst);
			changed = Checkbox("Liquid in third person", &s.inThird) || changed;
			changed = Checkbox("Show the test", &s.show) || changed;
			changed = Checkbox("Safety net: all liquid is dropped when he has gone 28 m from where it began (off: not before 500 m)", &s.dropFar) || changed;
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
			Text(("Liquid: " + s.liquid + " (see the Liquids page)").c_str(), nullptr);
			if (UsesBody(s.test.kind)) {
				changed = Checkbox("Keep going: does not start over at the end or clear anything (the key adds another go on top)", &s.test.keepGoing) || changed;
				// To find out which part draws something odd. They go back on when the game restarts.
				changed = Checkbox("Show strings", &s.showStrings) || changed;
				changed = Checkbox("Show the layer and the streaks on the skin", &s.showLayer) || changed;
				changed = Checkbox("Show loose drops", &s.showDrops) || changed;
				changed = Checkbox("The liquid also lands on the people near him. Children are always left out", &s.partner) || changed;
				if (s.partner) {
					changed = SliderFloat("People besides him, at most (the nearest first; each one costs)", &s.peopleMost, 1.0f, 8.0f, "%.0f", 0) || changed;
					changed = SliderFloat("How near they must be", &s.peopleReach, 1.0f, 8.0f, "%.1f m", 0) || changed;
					changed = Checkbox("Someone with liquid on them keeps it when they walk away (off: it goes when they are out of reach)", &s.peopleKeep) || changed;
				}
			}
			static bool firstOpen = false;  // folded away until asked for
			Checkbox("Show the settings for first person", &firstOpen);
			if (firstOpen) {
				changed = Checkbox("Drops, strings and puddles stay drawn", &s.firstPerson) || changed;
				changed = Checkbox("The liquid on his forearms and hands shows on his arms", &s.firstArms) || changed;
				changed = SliderFloat("Liquid on his arms drawn this far off the skin", &s.firstLift, 0.0f, 5.0f, "%.1f mm", 0) || changed;
				changed = Checkbox("Strings on his hands and fingers are drawn as well (they can shake: the fist he sees is shaped unlike his body's hand)", &s.firstHands) || changed;
				changed = SliderFloat("Drops and strings drawn on his arms at once (more than this are left out)", &s.firstMost, 10.0f, 200.0f, "%.0f", 0) || changed;
				changed = SliderFloat("His arms follow his body's sway this slowly (more: calmer strings on his arms)", &s.firstFollow, 0.0f, 1.0f, "%.2f s", 0) || changed;
			}
			changed = Show(BenchSliders(s), Bit(s.test.kind)) || changed;
			if (Button("Start again", { 0, 0 })) {
				g_restart = true;
			}
			// A key to press while playing. With "Keep going" ticked it sets the test off once more on top of
			// what is there (a second burst, a third); without, it starts the test again from nothing.
			if (Button(g_choosing ? "Press the key now (Escape: none)" : "Choose the key that sets the test off again (with Keep going: on top of what is there)", { 0, 0 })) {
				g_choosing = !g_choosing;
				g_chosenSince = 0;
			}
			if (g_choosing) {
				// Not the first quarter of a second: the click or Enter that pressed the button is still down.
				if (++g_chosenSince > 15) {
					for (int key = 8; key < 255; ++key) {
						if (key != 0x0D && KeyIsDown(key)) {  // Enter left out: it presses buttons here
							s.repeatKey = key == 0x1B ? 0.0f : static_cast<float>(key);
							g_choosing = false;
							changed = true;
							break;
						}
					}
				}
			}
			if (Button("Read his body again", { 0, 0 })) {
				g_reread = true;
				g_restart = true;
			}
			if (Button("Back to defaults", { 0, 0 })) {
				s = {};
				LoadLiquid(s, s.liquid);
				changed = true;
			}
			if (Button("Save", { 0, 0 })) {
				WriteIni(s);
			}
			if (!saved.empty()) {
				Text(saved.c_str(), nullptr);
			}
			Close(s, changed);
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
			get(ColorEdit3, "igColorEdit3");  // if it is not there, the colours are six sliders
			add("Honeyed Skin/Liquids", LiquidPage);
			add("Honeyed Skin/Test bench", BenchPage);
			SKSE::log::info("menu: pages added");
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
		if (!std::filesystem::exists(kIni, failed)) {
			return;
		}
		Settings s = Get();
		// First the liquid's own file, then whatever else is in here.
		ReadValues(kIni, [&](const std::string& k, const std::string& v) {
			if (k == "Liquid") {
				LoadLiquid(s, v);
			}
		});
		const auto liquid = LiquidSliders(s), bench = BenchSliders(s);
		ReadValues(kIni, [&](const std::string& k, const std::string& v) {
			const float val = std::strtof(v.c_str(), nullptr);
			if (k == "Enable") {
				s.enable = val != 0;
			} else if (k == "Show") {
				s.show = val != 0;
			} else if (k == "Partner") {
				s.partner = val != 0;
			} else if (k == "PeopleMost") {
				s.peopleMost = std::clamp(std::round(val), 1.0f, 8.0f);
			} else if (k == "PeopleKeep") {
				s.peopleKeep = val != 0;
			} else if (k == "DropFar") {
				s.dropFar = val != 0;
			} else if (k == "PeopleReach") {
				s.peopleReach = std::clamp(val, 1.0f, 8.0f);
			} else if (k == "FirstPerson") {
				s.firstPerson = val != 0;
			} else if (k == "InFirstPerson") {
				s.inFirst = val != 0;
			} else if (k == "InThirdPerson") {
				s.inThird = val != 0;
			} else if (k == "FirstArms") {
				s.firstArms = val != 0;
			} else if (k == "FirstHands") {
				s.firstHands = val != 0;
			} else if (k == "FirstFollow") {
				s.firstFollow = std::clamp(static_cast<float>(val), 0.0f, 1.0f);
			} else if (k == "FirstMost") {
				s.firstMost = std::clamp(static_cast<float>(val), 10.0f, 200.0f);
			} else if (k == "FirstLift") {
				s.firstLift = std::clamp(static_cast<float>(val), 0.0f, 5.0f);
			} else if (k == "KeepGoing") {
				s.test.keepGoing = val != 0;
			} else if (k == "Test") {
				s.test.kind = static_cast<TestKind>(std::clamp(static_cast<int>(val), 0, static_cast<int>(TestKind::kTotal) - 1));
			}
			Put(liquid, k, v);
			Put(bench, k, v);
		});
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
		Settings s = g_set;
		s.test.realStrands = s.shapesStrands >= 0.5f;
		s.test.realPuddles = s.shapesPuddles >= 0.5f;
		s.test.realFaces = s.shapesFaces >= 0.5f;
		return s;
	}

	bool RestartWanted() { return g_restart.exchange(false); }

	bool KeyPressed()
	{
		// The key, while the game is the window in front and the page is not waiting for a key to be chosen.
		const int key = static_cast<int>(Get().repeatKey + 0.5f);
		bool      pressed = false;
		if (key > 0 && key < 255 && !g_choosing) {
			const bool down = KeyIsDown(key) && GameInFront();
			pressed = down && !g_keyDown;
			g_keyDown = down;
		}
		return pressed;
	}
	bool RereadWanted() { return g_reread.exchange(false); }
	bool PageOpen() { return NowMs() - g_drawnMs.load() < 250; }

	void SetStatus(std::string a_line)
	{
		const std::scoped_lock lock(g_lock);
		g_status = std::move(a_line);
	}
}
