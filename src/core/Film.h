#pragma once

#include "core/Contact.h"

#include <array>
#include <cstdint>
#include <vector>

// Liquid lying on skin in a layer: how thick it is at each spot, and how it creeps, gathers in
// creases, thins out and drips off. No Skyrim code here. Units: metres and seconds.
//
// The method follows "Dripping Thin Films for Real-time Digital Painting" (Herson, Paris, Michel 2026):
// neighbouring spots hand each other liquid directly, so the total never changes, and thickness is kept
// above zero by limiting what a spot may give away. Theirs is for a flat canvas; carrying it over to
// the triangles of a moving body is ours.
namespace hs
{
	// The skin cut finer where the body's own points are too far apart to show an edge. Every spot lies
	// on a triangle of the body, so it goes wherever that goes.
	struct FineSkin
	{
		struct Tri
		{
			std::uint32_t p[3]{};
		};
		struct Side  // from one spot to the next
		{
			std::uint32_t to = 0;
			float         width = 0;  // of the border between them
		};
		std::vector<Anchor>        spots;    // those that lie together have numbers that lie together
		std::vector<std::uint32_t> corner;   // the spot at each of the body's points
		std::vector<float>         area;     // m2 around each
		std::vector<Tri>           tris;     // sorted by the body's triangle they lie on
		std::vector<std::uint32_t> trisAt;   // for each of the body's triangles, the first of them
		std::vector<Side>          sides;
		std::vector<std::uint32_t> sidesAt;  // for each spot, the first of them
		std::vector<std::uint32_t> around, aroundAt;  // the triangles at each spot
		// Two spots in one place on the rims of two meshes that meet there (hand and arm, head and neck):
		// the layer stands as deep on both, or it would end in a cut along the seam.
		std::vector<std::array<std::uint32_t, 2>> twins;
	};
	// a_standing: where each of the body's points is in the pose it was modelled in.
	FineSkin MakeFine(const Body& a_body, const std::vector<Vec3>& a_standing);

	struct Film
	{
		static constexpr std::uint32_t kSpots = 32000, kTriangles = 65000;  // as many as one piece of the mesh can draw
		static constexpr int           kPieces = 8;                         // pieces the mesh has for it

		struct Drawn  // a spot ready to draw, seen from the body's triangle under it
		{
			int   tri = 0;
			Vec3  at, out;
			float deep = 0;  // m, evened out
			float dry = 0;   // 0..1
			Hue   hue;       // its colour there
		};
		std::vector<Drawn>         drawn;
		struct Piece  // what one piece of the mesh draws
		{
			std::vector<std::uint32_t> spots;    // which of those above, in its own order
			std::vector<std::uint16_t> corners;  // three for each triangle, counted in its own spots
			std::uint64_t              mark = 0;  // changes when the corners do
			bool                       operator==(const Piece&) const = default;
		};
		std::vector<Piece> pieces;
		int                use = 1;         // pieces it may fill
		int                have = kPieces;  // pieces the mesh in use has
		std::uint32_t      serial = 0;      // goes up when the pieces change
		std::uint32_t      turns = 0;       // goes up each time they are worked out
		// What is drawn. Prepare may run beside the game; whoever draws calls Show while it does not, and
		// from then on reads this, which Prepare never touches.
		struct Shown
		{
			std::vector<Drawn> drawn;
			std::vector<Piece> pieces;
			int                use = 1;
			int                stretched = 0;
			std::uint32_t      turns = 0;
		} shown;
		void Show();
		float                      dried = 0;   // m3 that is gone
		struct Soak
		{
			int   tri = -1;
			Vec3  at;
			float volume = 0;  // m3
			Hue   hue;
		} soak;  // set before Update: laid on the skin there in it
		float                      ranOff = 0;  // m3 that lay too thick with nowhere lower to go: the caller takes it
		int                        shed = 0, taken = 0;  // drops that left it and that went into it

		void  Clear();
		void Undress(const Bodies& a_bodies);  // what lies on clothes he has just taken off goes with them
		void  Move(const Body& a_from, const Body& a_to);  // see Trails::Move
		bool  Empty() const { return wet.empty(); }
		float Volume() const;
		std::size_t Spots() const { return wet.size(); }
		float Thickest() const;
		float settled = 0;  // the same, as it was after it had flowed and before new liquid landed

		// Once a frame, after the strands have moved. Takes in what has come to lie on the skin, and adds
		// the drops that run or fall off it to a_liquid while there are fewer than a_most.
		// a_crowded: there are nearly too many drops, so those that lie about go into it as well.
		void Update(std::vector<Thread>& a_liquid, std::size_t a_most, bool a_crowded, const Fluid& a_f, const Bodies& a_bodies, const Vec3& a_gravity, float a_dt);
		// Marks the skin under it as wet.
		void Wet(std::vector<float>& a_until, std::vector<int>& a_by, float a_when) const;

		int strung = 0;  // strings begun, from its underside and between skin
		int pressed = 0;  // times skin has squashed a thick spot
		int stretched = 0;  // triangles left out of the last drawing: a corner too far from the others
		float mixTime = 5;  // s: see TestSettings::mixTime

	private:
		const Body*                body = nullptr;
		std::vector<float>         deep;   // m, for each spot
		std::vector<float>         age;    // s since it came, for each spot
		std::vector<Hue>           hue;    // its colour, for each spot
		float                      mixWait = 0;
		void                       Blend(float a_dt);  // liquids of different colours on neighbouring spots blend
		Hue                        pouring;   // the colour of what Pour adds next
		Hue                        gathered;  // the colour of what Gather last took
		std::vector<std::uint32_t> wet;    // spots with liquid
		std::vector<std::uint32_t> known;  // the step in which a spot was last placed
		std::vector<Vec3>          at, out;
		std::vector<float>         runs;   // s that a spot goes on running after something set it off
		std::vector<float>         push;   // pressure
		std::vector<float>         gives;  // m3 in this step
		std::vector<float>         cover, cover2, sheen;  // how covered each spot looks, for the outline
		std::vector<std::uint32_t> near_;  // wet ones and those beside them
		std::vector<std::uint32_t> mark;
		std::vector<std::uint32_t> listed;  // the step in which it was in list
		std::vector<std::uint32_t> number;  // of a spot in the drawing
		struct Handed
		{
			std::uint32_t from, to;
			float         volume;
		};
		std::vector<std::vector<Handed>> moves;  // of one step, in parts worked out side by side
		std::vector<float>         depths;       // for Prepare
		std::vector<std::uint64_t> bits;         // for Prepare: which spots are in list
		std::vector<std::vector<std::uint32_t>> seen;  // and the triangles that can be seen, in parts
		struct Pair  // two wet spots that touch
		{
			std::uint32_t a, b;
			float         age = 0;  // s since they last did
		};
		std::vector<Pair>          pairs;
		float                      look = 0;  // s until the next search for those
		std::size_t                looked = 0, pressedAt = 0;
		std::vector<std::uint32_t> some;        // for Gather
		std::uint32_t              step = 0, turn = 0;  // turn: the last mark used
		float                      wait = 0;  // s until the next drop may leave
		float                      crowd = 0;   // how much of what can be drawn is in use, 1 = all
		float                      shake = 0;   // m/s: how quickly he moves
		float                      frame = 0;   // s that this frame lasts
		float                      waited = 0;  // s since the last step
		int                        rest = 0;    // frames until the next
		std::vector<std::uint32_t> list, sorted;  // for Prepare
		std::vector<std::uint32_t> made, inPiece;
		std::vector<std::uint16_t> own;
		std::vector<Piece>         built, spare;
		void                       Keep(std::size_t a_pieces);  // of built; the rest is put by
		std::size_t                Split();  // made into built; returns how many pieces it takes

		void Prepare(const Fluid& a_f, const Bodies& a_bodies);  // the shape to draw
		void Use(const Body& a_body);
		void Place(std::uint32_t a_spot, const Bodies& a_bodies);
		void Pour(std::uint32_t a_spot, float a_volume, float a_age);
		// Spreads liquid over the skin along a line. Returns how much found room.
		float Lay(int a_tri, const Vec3& a_from, const Vec3& a_to, float a_radius, float a_volume, float a_deepest, const Bodies& a_bodies);
		float Under(int a_tri) const;  // how deep it is on a triangle of the body
		void TakeIn(std::vector<Thread>& a_liquid, bool a_crowded, const Fluid& a_f, const Bodies& a_bodies, float a_dt);
		const Bodies* turned = nullptr;  // during Update: asked which way is down on a spot
		void Flow(const Fluid& a_f, const Vec3& a_gravity, float a_dt);
		// Strings that hang from skin: takes them along with the thick part they hang from, feeds them,
		// and takes in what is left of them.
		void Feed(std::vector<Thread>& a_liquid, const Fluid& a_f, const Bodies& a_bodies, const Vec3& a_gravity, float a_dt);
		// Skin that touches skin and parts again: strings form in between.
		void Press(std::vector<Thread>& a_liquid, const Fluid& a_f, const Bodies& a_bodies);
		void Bridge(std::vector<Thread>& a_liquid, std::size_t a_most, const Fluid& a_f, const Bodies& a_bodies, float a_dt);
		// Takes a part of what is around a spot and above a thickness. Nothing if there is less than a_least. Returns how much, m3.
		float Gather(std::uint32_t a_spot, float a_reach, float a_low, float a_part, float a_most, float a_least = 0);
		void Drip(std::vector<Thread>& a_liquid, std::size_t a_most, const Fluid& a_f, const Bodies& a_bodies, const Vec3& a_gravity, float a_dt);
	};
}
