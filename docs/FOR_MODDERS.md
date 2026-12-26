# For modders

You are welcome to use this in your own mods: to build on it, take parts of it, or just read how
something was solved. It is MIT licensed, so closed and paid projects may use it too.

**What you must do:** keep the copyright and licence text of this mod, and of Stable Cosserat Rods if you
use `src/core/Strand.cpp`. Both are in `LICENSE` and `THIRD_PARTY.md`.

**Careful with the library:** CommonLibSSE-NG became GPL-3.0-or-later after v4.39.3. Build against a later
version and your DLL has to follow the GPL.

## What is ready
| | State |
|---|---|
| Strands: stretch, thin, bead, snap | works |
| Drops and strands on real skin: land, cling, run, let go, join | works, on the player |
| Clothes, BodySlide shapes, moving faces | works |
| Streaks and wet paths | works |
| Physics on a thread of its own | new in 0.3.9 |
| Asking for liquid from another mod (API, Papyrus) | **not yet** |
| NPCs, hair, a second body, a real film, pools | **not yet** |

Everything was tested on one setup: Skyrim SE 1.5.97 with an ENB. The build targets AE and VR as well, but
nobody has run it there. Names and functions may still change before 1.0.

## Three ways to use it
1. **As it is.** The test bench (menu or `HoneyedSkin.ini`) shows every setting live. Good for finding the
   numbers of a liquid.
2. **Take parts.** `src/core` contains no Skyrim code at all: plain C++20 and SSE, in metres, seconds and
   kilograms. It runs in any engine or a console program. Start with `examples/one_drop.cpp`.
3. **Ask this mod for liquid** from yours. Planned: a small C interface, and events for Papyrus. If you
   need something particular from it, please open an issue now, while it can still be shaped.

## What is where
| Part | Does | Needs |
|---|---|---|
| `core/Strand` | one thread of liquid: steps, draining, remeshing, snapping | nothing |
| `core/BodyShape` | meshes, bones and weights into a body that can be touched: joins seams, drops hidden layers, sorts skin into patches | nothing |
| `core/Contact` | the skin in this frame, and all rules for sticking, creeping, hanging, splashing | Strand, BodyShape, Jobs |
| `core/Trail` | streaks and wet skin | Contact, TubeMesh |
| `core/Film` | the layer on skin: puddles that creep, join and drip | Contact, BodyShape |
| `core/TubeMesh` | raw vertices for strands and streaks, in the game's 28-byte layout | Strand |
| `core/Jobs` | splits work over helper threads, and runs one job beside the caller | nothing |
| `core/StrandTest` | the test bench: a full example of how it all goes together | all of the above |
| `game/BodyReader` | reads a loaded actor's skin and follows it | CommonLib |
| `render/DrawTest` | loads, attaches and fills the mesh, and the order of work in a frame | CommonLib |
| `ui/Menu` | a menu page without including any of the menu framework | - |

`BodyReader` with `BodyShape` is useful without any liquid: it gives you the real, moving skin of an actor,
clothes included, with a fast answer to "what is the nearest skin to this point".

**One limit to know:** `Bodies` keeps some of its lists in one place for the whole program, so use only one
at a time. Several bodies at once is on the list.

## One frame
1. Fill `Figure`: where every bone was, and is. `rest` holds the points in mesh space; faces change theirs.
2. `Bodies::Begin` bends only the skin near liquid. `Cut` says how many steps the frame has.
3. For each thread `Look`, then for each step `Remesh`, `Carry`, `Step`, `Collide`, `Drain`, `Snap`.
4. `Trails::Follow` for each thread, then `Age` once.
5. Draw. If the physics ran beside the game, call `Repose` first and draw what `Shown` returns.

A liquid is just the numbers in `Fluid`. Please never write a rule that asks which liquid it is.

## What Skyrim does that you may not expect
Found the hard way, from logs, recordings and tests.

**Threads and timing**
- An SKSE task does not run on the main thread in every setup. With some menu and ENB combinations it never
  did here. Check the thread id instead of trusting it, and change the scene graph only between frames.
- The player's update stops during OStim scenes. The first `SetupGeometry` call of a frame keeps coming, so
  that is where the work of a frame starts here.
- Loading screens are drawn from another thread. Touch nothing while one is open.
- A save load usually keeps the player's skeleton and everything attached to it. Look for your own old node
  before attaching another, or they pile up.

**Bodies**
- RaceMenu and others replace body meshes many times a minute. Compare name and point count, not addresses.
- Face bones are renamed and replaced when the head is rebuilt (SMP), while the old ones stay behind where
  he was. Compare the bone pointers in the skin every frame.
- Do not skip small meshes to save time. A hood has 203 points, and leaving it out of the check kept an
  invisible hood on his shoulders.
- Pieces are modelled in different places. Before comparing bones of two meshes, line them up by a bone
  that both have.
- Bone numbers in a vertex can count within the partition or over the whole mesh. Try both, and keep the one
  that puts the points near their bones.
- Skinned positions can be full floats although the flag says otherwise. Go by the room before the next
  attribute.
- Faces keep their points in the dynamic shape, not in the vertex buffer.
- Leave out hidden shapes, overlays, hair, and helper shapes for physics, or liquid lands on nothing.

**Drawing**
- Dirt, blood and frost effects add their layer to anything attached to an actor. It has to come off just
  before the passes are listed (`GetRenderPasses`): later is too late to do safely.
- A mesh from a nif can be refilled every frame with `UpdateSubresource` if its buffer has default usage.
  Send only the part that changed. Points and triangles must both stay under 65,536 in a shape.
- See-through streaks: blending on, depth writing off, and the opacity in a small gradient texture without
  mipmaps, so no vertex colours are needed.
- Physics that ran one frame ago looks loose on a moving body. Keep what lies on skin in the space of its
  triangle and place it again when drawing. In a rough test, over half of it was off the skin without that,
  and about one in a thousand with it.

**Code**
- `near`, `far`, `small` and `interface` are macros on Windows. A name like that only fails in the real build.
- A `thread_local` list used inside a lambda that helpers run is each helper's own, empty one. Take a
  reference outside first.
- Positions far from the world's middle are too coarse for liquid. Count from a point near the actor.

## Checking your changes
The programs in `tests/` need no game. Run them after any change in `src/core`: they compare every point of
liquid with the real skin, worked out separately, and count what is lost. `docs/TESTS.md` says what each
one proves. Run them with an address and a thread sanitizer too: that has already caught a crash the game
would have had.

They use a doll made of simple shapes. If you test with a body from another mod, keep it out of your
repository unless its author allows that.

## What it costs
Up to 156 pieces and 240 streaks, on an i7-13700K, before the physics got its own thread:

| | per frame |
|---|---|
| One drop | 0.15 ms |
| Steady rain, 60 drops a second | 1.4 ms |
| 5 ml drops, 60 a second, thin liquid | 4 to 6 ms |

About four fifths of that is physics, which now runs beside the game.

## Please keep
- Child actors stay out of it, always, and that will never be a setting. So far only the player is used;
  if you add other actors before this mod does, please put that check in first.
- Names stay honest: call a changed version something else, so people know where to report a bug.

## Where the ideas come from
`docs/DESIGN.md` has the design, what real water and honey do, and the papers behind it.
