#pragma once

#include "core/Contact.h"
#include "core/Film.h"
#include "core/Ground.h"
#include "core/Runs.h"
#include "core/Scene.h"
#include "core/Strand.h"
#include "core/Trail.h"

#include <array>
#include <memory>
#include <vector>

// The test bench: the same tests, run over and over, with numbers to compare.
// No Skyrim code here. Units: metres and seconds, relative to an origin the caller picks.
namespace hs
{
	enum class TestKind
	{
		kPull,    // one end is pulled away from the other
		kHold,    // held between both points from the start
		kBlob,    // a blob hanging from a point above
		kDrop,    // one drop on a hand
		kFive,    // five in a row: head, and two on each shoulder
		kRain,    // many, at random
		kFace,    // thrown at the face
		kShaft,   // thrown from the shaft
		kStress,  // up to a hundred jets at once, from all sides
		kBottom,  // runs out of his bottom: an amount inside, an opening, clenches
		kMouth,   // runs out of his mouth the same way
		kInBottom,  // the same, but it starts inside him: in the passage behind the rim
		kInMouth,   // and behind his lips
		kStream,    // a steady stream from the shaft: so much a second, at such a speed, for as long as the run
		kBurst,     // strands thrown outward all ways at once from one point in front of him: at walls, posts, furniture
		kPour,      // a steady pour straight down from a point in front of him: on to tables, rims, slopes, rocks
		kStreamVagina,  // the stream, from the vagina. A body without one: from the shaft
		kStreamAnus,    // the stream, from the anus
		kStreamNipples, // the stream, from both nipples: slow it leaks and drips, fast it squirts
		kTotal
	};

	struct TestSettings
	{
		Fluid    fluid;
		TestKind kind = TestKind::kPull;
		float    amount = 6.0f;       // ml in the strand
		float    blob = 20.0f;        // ml in the blob
		float    pullSeconds = 4.0f;  // how long the second end takes to reach its place
		float    dropSize = 0.5f;     // ml in each drop
		float    handGap = 0.01f;     // m from the skin of the hand to the drop
		float    dropRate = 8.0f;     // drops a second in the rain; the row of five falls at a quarter of it
		float    rainWidth = 0.6f;    // m across
		float    strength = 3.5f;     // m/s at the start of a jet
		float    jetAmount = 3.0f;    // ml in the first spurt
		float    spurts = 6.0f;
		float    jetDistance = 0.5f;  // m from the face
		float    jetAngle = -15.0f;   // degrees: below 0 comes from underneath
		float    jets = 20.0f;        // for the stress test
		float    fade = 0.25f;        // 0..1: how quickly the spurts of one release get weaker
		float    releases = 1.0f;
		float    releaseGap = 4.0f;   // s between them
		float    tiring = 0.3f;       // 0..1: how much weaker each release is than the one before
		float    varied = 0.35f;      // 0..1: direction, strength, amount, timing and thickness differ each time
		float    dribble = 0.3f;      // 0..1: how much still runs out at the end of a release
		float    seep = 15.0f;        // ml inside, for the two tests where it runs out of him
		float    seepOpen = 0.4f;     // 0..1: how open he is. Sets how fast it runs
		float    streamRate = 3.0f;   // ml a second, for the steady stream
		float    burstAway = 0.9f;    // m in front of him, where the burst starts
		float    burstUp = 1.0f;      // m above the floor
		float    streamSpeed = 1.5f;  // m/s as it leaves him
		float    streamWidth = 3.0f;  // mm across as it is drawn in the air. Only a look: how much and how fast are their own
		float    puddleLift = 0.003f;  // m a puddle is drawn above what it lies on
		float    streamAngle = 0.5f;  // the streams from the vagina and the anus: 0 = straight down, 1 = straight out of the body
		float    stainMost = 400.0f;  // stains in cloth at once: one more, and the oldest goes
		float    dropStay = 30.0f;    // s a drop that has come to rest on a wall or a thing, and the streak behind one, stays before it has dried away
		float    puddleStay = 0.0f;   // s a puddle stays wet before it dries. 0: as long as the liquid stays wet on skin
		bool     keepAll = false;     // with quiet: what is there when the run starts is kept (a scene begins)
		bool     quiet = false;       // a run starts with nothing: liquid only comes when More() is called (a scene)
		std::uint32_t liquidId = 0;   // which liquid "fluid" is: another number for another liquid (its name, hashed). Strings and drops of the one before keep behaving as that one
		float    mixTime = 5.0f;      // s: liquids of different colours that lie together, on skin or in a puddle, blend in about this long. 0: only where one runs into the other
		float    liquidsMost = 4.0f;  // how many liquids strings and drops can behave as at once. One more than that behaves as the one nearest to it in colour (its own colour it keeps)
		float    keepFor = 1800.0f;   // s: the safety net. Nothing of the liquid stays longer than this, wherever it is and whatever went wrong (a liquid can have its own time: Fluid::lasts). 0: no such net
		float    seepPulses = 3.0f;   // clenches that push more out, each weaker than the one before (see fade)
		float    layerPieces = 1.0f;  // pieces of the mesh the layer may fill: each holds 32,000 spots
		bool     keepGoing = false;   // do not start over at the end
		// With what stands around him read from the game (StrandTest::scene), each part by itself:
		bool     realStrands = true;  // liquid in the air is stopped by the shapes themselves
		bool     realPuddles = true;  // puddles lie on them
		bool     realFaces = true;    // liquid stopped against a face runs down it
		float    roll = 0.0f;         // 0: another one each run. Otherwise this one again and again
	};

	// Where things are this frame.
	struct TestPlace
	{
		Vec3                right, left, above;
		Vec3                hand, handWay;      // a little way off the right hand, and the way to it
		std::array<Vec3, 5> row;                // over the head and shoulders
		Vec3                face, middle;       // middle: of the body
		Vec3                tip, tipDirection;  // of the shaft
		// Others the liquid can come from at the same time (those in a scene): see StrandTest::Shoot.
		struct Giver
		{
			int   id = 0;
			Vec3  tip, direction;
			float reach = 0;  // m the skin is looked for back from there (0: as for his own)
			float back = 0;   // m back from there the place is taken to be if no skin is found
			bool  fixed = false;  // the place is exactly there: nothing is looked for (a bone that lies on the skin)
			int   opening = 0;    // 1: an opening in the skin near there is looked for (as "Runs out of his bottom" finds his own), and that is the place. 2: a mouth: the edge of the lips all round
			float around = -1;    // a mouth: where on the lips, 0 the middle of the upper lip, 0.25 and 0.75 the corners, 0.5 the middle of the lower. Below 0: the middle of the opening
			Vec3  up{ 0, 0, 1 };  // which way counts as up round the opening (the way the top of the head points, or against what pulls the liquid)
			bool  faced = false;  // an opening: the way out of it is this, not "direction"
			Vec3  front;
			bool  aimed = false;  // what comes goes this way, not the way the place was looked for
			Vec3  aim;
		};
		std::vector<Giver>  givers;
		bool                hasTip = false;
		Vec3                tipAim2;       // and of the second place
		float               tipBack = 0;   // m from the tip back to where the place is taken to be if no skin is found
		float               tipForward = 0;  // m the stream starts in front of (+) or behind (-) the place found: the user's own
		Vec3                tipAim;        // the way a stream leaves with StreamAngle = 1, if that is not the way the skin is looked for
		bool                hasAim = false;
		Vec3                spot;          // about where on him that is: the skin round there is worked out, so that it can be looked for
		bool                hasSpot = false;
		float               tipReach = 0;  // m the skin is looked for back from the tip, if not the 8 cm of the shaft
		Vec3                tip2, tipDirection2;  // a second place the same stream leaves him: the other nipple
		bool                hasTip2 = false;
		Vec3                forward;     // away from the body
		float               floor = 0;   // height at which liquid is taken away
		// Where liquid runs out of him: up to three places that lie in or just under his skin (the middle
		// and corners of his mouth, or his bottom), and the way out of him there.
		std::array<Vec3, 5> seepAt;  // at his mouth: the middle, the two corners, and two between that start a second later
		Vec3                seepOut;
		int                 seeps = 0;
	};

	struct TestResult
	{
		TestKind kind = TestKind::kPull;
		float    snapTime = -1;    // -1: it never snapped
		float    snapLength = 0;   // distance between the ends at that moment
		float    seconds = 0;
		int      snaps = 0;
		int      mostPieces = 0;
		float    biggestDrop = 0;  // share of all liquid in the biggest piece that came loose
		float    lost = 0;         // share of liquid that went missing: must stay 0
		float    poured = 0;       // ml
		float    onSkin = 0;       // share of it on skin at the end
		float    onFloor = 0;      // share that reached the ground
		float    removed = 0;      // share taken away because there were too many pieces
		int      offRims = 0;      // strands that left the rim of a table or a ledge, from a puddle on it
		int      onWalls = 0;      // times a point ran into the side of something and stuck there
		int      upward = 0;       // times a piece was not drawn up into one above it
		int      noTrail[6] = {};  // drops moving on skin with no streak, by what stopped it: see Trails::why
		float    shaken = 0;       // the most that moving added to what runs out of him (1 = twice as fast)
		int      merged = 0;
		float    streaks = 0;      // share left behind in streaks
		float    film = 0;         // share lying in a layer
		float    thickest = 0;     // mm: of that layer
		int      splashes = 0;
		int      letGo = 0;
		float    swapStreaks = 0, swapLayer = 0;  // m3 that went missing when the body was read again: must stay 0
		float    longest[5] = {};  // m: the longest strand seen hanging from skin or the tip, between two skins, loose and partly on skin, all in the air, and loose and lying on skin
		int      strung = 0, pressed = 0;  // strings begun from skin, and times skin squashed the layer
		int      parted = 0;       // strings that grew too long, or had skin come between their ends
		float    hardest = 0;      // m/s
		int      jumps = 0;        // times skin under liquid jumped
		int      roll = 0;         // which throw of the dice this was, see TestSettings
		float    reach = 0;        // m: furthest it got from where it was thrown, along the ground
	};

	bool  UsesBody(TestKind a_kind);
	inline bool Seeps(TestKind a_kind) { return a_kind == TestKind::kBottom || a_kind == TestKind::kMouth || a_kind == TestKind::kInBottom || a_kind == TestKind::kInMouth; }
	inline bool Steady(TestKind a_kind) { return a_kind == TestKind::kStream || a_kind == TestKind::kPour || a_kind == TestKind::kStreamVagina || a_kind == TestKind::kStreamAnus || a_kind == TestKind::kStreamNipples; }  // so much a second, for as long as the run
	// (The streams from the vagina and the anus are the stream from the shaft with another place to leave him.)
	inline bool FromShaft(TestKind a_kind) { return a_kind == TestKind::kShaft || a_kind == TestKind::kStream || a_kind == TestKind::kStreamVagina || a_kind == TestKind::kStreamAnus || a_kind == TestKind::kStreamNipples; }
	inline bool AtBottom(TestKind a_kind) { return a_kind == TestKind::kBottom || a_kind == TestKind::kInBottom; }
	float RunLength(const TestSettings& a_set);

	struct StrandTest
	{
		static constexpr std::size_t kMaxPieces = 156;  // as many as can be drawn

		std::vector<Thread> pieces;
		int                 tearTurn = 0;
		Trails              trails;  // what they left on the skin
		Film                film;    // what lies on it in a layer
		Ground              ground;  // what falls off him lands on this, and the puddles there
		// What stands around him, as the game draws it. Given between updates; none: the ground is only
		// what the game's rays find.
		std::shared_ptr<const Scene> scene;
		// With it, a second level of puddles: on what has something else to lie on under it within two
		// metres (a table, a shelf, a chest), so that the floor under a table can be wet as well.
		Ground upper;
		Runs   runs;  // what runs down the faces of things
		struct Shapes
		{
			int learned = 0, handed = 0, letGo = 0, toFaces = 0, none = 0;
			// The last places liquid came down where the shapes had nothing to lie on: where from him (m), who
			// asked (1 a string's end, 2 a string that was done, 3 a run, 4 off a rim, 5 a let-go puddle, 6 a
			// string that could not go on a face), and how far under it the shapes have anything at all, loose
			// things too (-1: nothing).
			struct None
			{
				Vec3  at;
				int   who = 0;
				float under = -1;
			};
			std::vector<None> nones;  // cells looked up, moved from the upper level to the lower, let go because what they lay on moved, strings that became runs
		} shapes;
		// Liquid that lies further off than anything is known about the world: puddles the square of ground
		// has left behind, and strings that lie or hang out there. It is kept as it was, costs nothing, is
		// not drawn, and comes back when he does. None of it for ever: see TestSettings::keepFor.
		struct Parked
		{
			Ground::Kept cell;
			float        since = 0;  // on farClock
		};
		std::vector<Parked>                   parked[2];  // of the ground, and of the upper level
		std::vector<std::pair<Thread, float>> asleep;     // and since when
		struct OutThere
		{
			int parked = 0, back = 0, slept = 0, woke = 0, expired = 0, over = 0, wiped = 0;  // so far, for the log
		} outThere;
		void ForgetFar()
		{
			parked[0].clear();
			parked[1].clear();
			asleep.clear();
			ground.left.clear();
			upper.left.clear();
		}
		Figure              figure;  // the body, filled in by the caller before each update
		float               time = 0;
		float               slowMotion = 1;  // how fast time runs for the liquid: his body does not slow down
		TestResult          run;      // the run going on now
		TestResult          last;     // the one before
		Vec3                ends[2];  // where the ends are now

		enum Event
		{
			kNothing,
			kFirstSnap,
			kRunEnded  // see last
		};
		Event Update(const TestSettings& a_set, const TestPlace& a_place, float a_dt);
		void  Restart()
		{
			pieces.clear();
			trails.Clear();
			film.Clear();
			ground.Clear();
			upper.Clear();
			runs.Clear();
			ForgetFar();
			bodies.Clear();  // the next body may be another one
			again = true;
		}
		// Once more, without clearing anything away: a second burst on top of the first.
		void More() { more = true; }
		// Someone else comes (a scene): a shot from that one's shaft, as that one's liquid, beside whatever
		// else is going on. a_giver: as in TestPlace::givers, given in every update from then on.
		// False: not now (the run is not one from a shaft yet, or there are too many at once): ask again.
		bool        Shoot(int a_giver, const Fluid& a_fluid, std::uint32_t a_liquid, float a_amount, float a_force = 1.0f);
		std::size_t Shooting() const;  // how many such are there now
		// Liquid that comes out of a place (a giver: an opening, a mouth's corner, a shaft's tip) by itself:
		// so many ml in all, at this speed (slow: it swells there and runs or drips), spread over so long.
		bool Leak(int a_giver, const Fluid& a_fluid, std::uint32_t a_liquid, float a_ml, float a_speed, float a_over);
		// A string from one giver's place to another's (a shaft's tip and the lips it has just left).
		bool Bridge(int a_from, int a_to, const Fluid& a_fluid, std::uint32_t a_liquid, float a_ml);
		// The body was read again: liquid stays where the same skin is still there.
		void NewBody(const Body& a_from, const Body& a_to);

		// The tests at his bottom: the body the opening was found on, and how. 0 nothing, 1 the edge of a
		// hole in his skin, 2 the rim itself, 3 and the passage behind it. For the log.
		const Body* seepBody = nullptr;
		int         seepFound = 0;

	private:
		struct Jet
		{
			bool             fresh = true;    // not placed yet
			bool             loose = false;   // what comes from it does not stay hanging on it afterwards (an opening, a lip)
			std::vector<int> rim;             // for a place that is an opening: the triangles of skin round it
			const Body*      rimOf = nullptr; // and the body they are of
			float delay = 0;
			int   spurt = -1;       // the one going on or last finished
			Vec3  pos, dir;         // now
			Vec3  posBefore, dirBefore;
			float speed = 0, flow = 0;  // of the spurt going on
			float started = 0;
			bool  on = false;
			float next = 0;       // s: when the next one is due
			float lasts = 0.18f;
			float aside[2]{};     // how far it goes off straight on
			float rest = 0;       // m3: a second part of the same spurt
			bool  oozes = false;  // too weak to fly: it swells at the tip
			int   drips = 0;      // how many of those at the end of the release are done
			float surge[2]{};     // when in the spurt it comes thickest
			float out = 0;        // m from the place given to the skin there
			Vec3  offset, aim;      // stress test: relative to the middle of the body
			int   giver = -1;       // whose shaft it comes from (TestPlace::givers). -1: his own
			Hue   hue;              // of one with a giver: its liquid's colour, and which liquid it behaves as
			float amount = 1;       // and times as much as the settings say
			float force = 1;        // and times as hard
			// One that does not follow the run's settings (Leak): so many spurts of so much each, at this speed.
			int   ownSpurts = 0;    // 0: as the settings say
			float ownEach = 0;      // m3
			float ownSpeed = 0;     // m/s
			float ownGap = 0;       // s from one to the next
		};
		std::vector<Jet> jets;
		bool             Sinks(const Thread& a_t, const Fluid& a_f, bool a_crowded) const;
		float            seepLeft = 0;  // m3 still inside
		Vec3             seepOn[5];     // where on his skin it comes out
		std::size_t      seepTurn = 0;
		std::vector<int> seepTongue;            // triangles of his tongue, when it was read
		std::vector<int> seepRim, seepPassage;  // triangles of his skin: around the opening, and of the passage behind it
		Vec3             seepWas, seepSpeed;    // the opening of his bottom a frame ago, and how fast it moved
		float            seepFrom = 0;          // when it began to come out
		float            seepShake = 0;         // how much more runs out because he moves
		float            seepSkin = 0;  // m3 that has come out and goes on to the skin around the opening
		void             Seep(const TestSettings& a_set, const TestPlace& a_place, float a_dt);
		void FindOpening(const Vec3& a_guess);
		std::vector<int> OpeningNear(const Vec3& a_guess, bool a_mouth);  // the same for anyone: the skin round the opening nearest to there
		TestPlace        placeBefore;  // of the last update
		Vec3             points[2];  // where the points were last time, to know how fast they move
		Vec3             handBefore, handSpeed, handStart;
		bool             known = false;
		bool             again = false;  // start over at the next update
		bool             more = false;   // the test is set off once more at the next update, on top of what is there
		float            poured = 0;   // m3 so far
		float            drained = 0;  // reached the ground
		float            removed = 0;
		std::vector<char> off;          // the clothes Undress has dealt with
		bool             told = false;  // how this run went
		float            nextDrop = 0;
		int              dropped = 0;
		std::uint32_t    seed = 1;
		int              rolled = 0;  // of the runs with chance in them
		Bodies           bodies;

	public:
		const Bodies& Skin() const { return bodies; }

		// For drawing a strand worked out in the last update, now that he has moved on. First Repose,
		// with the figure as it is now, then Shown for each. a_press: as BuildTube takes it.
		void Repose() { bodies.Repose(figure); }
		void Shown(const Thread& a_t, const TestPlace& a_now, std::vector<Vec3>& a_points, std::vector<Vec3>& a_press) const;

	private:

		float Random();  // 0..1
		void  Begin(const TestSettings& a_set, const TestPlace& a_place, const Vec3& a_a, const Vec3& a_b, const Vec3& a_va, const Vec3& a_vb);
		void  Pour(const TestSettings& a_set, const TestPlace& a_place, float a_dt);
		void  Ooze(float a_dt);
		void  Undress();  // lets go of what is on clothes he has just taken off
		void  AimJets(const TestSettings& a_set, const TestPlace& a_place, float a_dt);
		void  Combine();
		void  Zip(const Fluid& a_f, float a_dt);
		void  Add(Thread a_t);
		// With the scene:
		bool          useHeights = false, usePuddles = false, useStrands = false, useFaces = false;
		std::uint64_t sceneMoved = 0;
		std::size_t   recheck[2] = {}, surveyTurn[2] = {}, handTurn = 0;
		float   Floor(const Vec3& a_at) const;  // what a point there comes down on
		float   Depth(const Vec3& a_at) const;  // m of liquid lying there
		bool    Void(const Thread& a_t, float a_floor) const;
		void    Put(const Vec3& a_at, float a_volume, int a_who = 0);  // liquid that has come down
		bool    Rests(const Vec3& a_at, float a_radius) const;  // on something a puddle can lie on
		Ground& Ruled(float a_x, float a_y, float a_surface);
		void    Know(Ground& a_g, float a_x, float a_y, float a_from);
		float   Lies(float a_x, float a_y, float a_from) const;
		bool    Level(float a_x, float a_y, float a_on) const;  // enough of it around for a puddle: not the top of one stone in a wall
		float   Solid(float a_x, float a_y, float a_from, float a_down = 8.0f, float a_least = Scene::kFlat) const;
		void    Survey(Ground& a_g, int a_which);
		void    FarAway(const TestSettings& a_set, float a_dt);  // see parked
		// Several liquids at once. "fluid" in the settings is the one liquid comes as now (kind 0); those
		// that came before it and are still about are kept here, so that their strings and drops go on
		// behaving as what they are. Colour is not kept here: every bit of liquid carries its own (Hue).
		struct Other
		{
			std::uint32_t id = 0;
			Fluid         fluid;
		};
		std::vector<Other> others;       // kind 1 is the first of them
		std::uint32_t      liquidNow = 0;
		Fluid              liquidWas;    // "fluid" as it was in the last update
		Hue                giver;        // the colour new liquid comes with
		Hue                putHue;       // the colour of what Put brings down next
		void               Liquids(const TestSettings& a_set);
		int                KindOf(std::uint32_t a_liquid, const Fluid& a_fluid, float a_most);
		float              liquidsMost = 4;
		const Fluid&       Of(const TestSettings& a_set, const Hue& a_hue) const { return a_hue.kind == 0 || a_hue.kind > others.size() ? a_set.fluid : others[a_hue.kind - 1u].fluid; }
		void               Adding(const TestSettings& a_set, const Hue& a_hue);  // the next drop for a face has this colour
		float   farClock = 0, farLook = 0, sinceFresh = 0, pouredSeen = 0;
		void    HandOver();
	};
}
