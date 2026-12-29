# Design notes

Values marked (start) are first guesses to tune in game, not measurements.

## Measured body meshes (25 Dec 2026, edge length)
| Area | HIMBO | 3BA |
|---|---|---|
| Whole body, middle value | 7.4 mm | 6.9 mm |
| Chest / upper back (Spine2) | 9.7 mm | 6.9 mm |
| Thigh | 10 mm | 18 mm |
| Calf | 16 mm | 23 mm |
| Forearm | 12 mm | 14 mm |
| Fingertip | 4-6 mm | 3 mm |

A thin trail is about 5 mm wide, so the film runs on a finer skin attached to
the body's triangles.
Seam copies (473 on HIMBO, 389 on 3BA) must be joined or film stops at seams.

## Clinging
The film is stored on the skin, so movement alone can never remove it. It can
only leave through one of two rules:

1. **Drain** - it creeps downhill, gathers at a low point, and feeds a strand
   once the bead is heavier than that place can hold.
2. **Fling** - only when all of these are true:
   - the film there is thicker than the region's fling thickness;
   - the skin's acceleration away from the body beats the region's hold;
   - it lasts longer than a short time, so jitter and single jolts are ignored.
   Only the part above the fling thickness leaves. A thin coat always stays.

Creep also has a start threshold: a smear sits still until its weight along the
skin beats its hold, then runs and leaves a thin coat behind it.

| Region | Fling | Hold (start) |
|---|---|---|
| Fingers | yes | low |
| Hands, feet | yes, thick only | medium |
| Forearms, upper arms | only dense parts | high |
| Legs | only very dense parts | high |
| Torso, hips, head | off by default | highest |

Regions come from bone weights and are blended, so there is no hard edge.

## What real liquid does on a face and neck
Seen in six reference clips of water (26 Dec 2026). The film has to show these:

1. **It joins.** Streams that meet become one wider stream, never two lines crossing.
2. **It keeps to a wet path.** New liquid follows the route already wet, so a few channels carry most
   of it. Wet skin must resist creep less than dry skin.
3. **The body picks the path.** Beside the nose, round the corner of the mouth, along the jaw, down the
   hollows of the neck. Thicker liquid collects in creases.
4. **It is flat with a rounded edge**, wide where it is slow and narrow where it is steep. Never a tube.
5. **Channels bend** gently instead of running dead straight.
6. **It leaves from edges:** jaw, chin, nose tip, the ends of a moustache. A string first, then drops.
7. **It leaves things behind:** a wet shine, and beads that stay where they are.

Thick liquid differs: slower, wider and thicker, hardly any spray, and much more is left behind.

## What honey does
Seen in eleven reference clips (26 Dec 2026), two of them honey on a face.

1. **A sheet, not lines.** It covers whole cheeks and stays smooth, with a thicker rounded rim at the front.
2. **Bare islands stay bare.** The nose tip and lips stick out, so it parts and goes round them.
3. **Creases fill first:** the corner of the eye, beside the nose, inside the ear.
4. **It leaves from a few low points** (earlobe, jaw) as two to four strings side by side, which can join.
5. **A string is wide where it starts** and tapers smoothly to an even thread.
6. **A drip:** the bead swells, sags, draws a neck, falls; then the thread thins, breaks and the stump is
   drawn back up into a new bead. The next one starts from the same place.
7. **It folds and coils where it lands** in a pile, which slowly sinks flat.
8. **See-through:** thin parts are pale, thick parts dark, with sharp bright highlights.

## Streaks (0.3.7, the first part of the film)
A running drop leaves a layer behind and shrinks by exactly that much. The layer is held by the skin's own
triangles, so it bends with him. Skin remembers that it is wet and which streak lies there: a later drop is
drawn to it, runs faster on it, and only tops it up, so it keeps more of itself. Streaks dry after a while.
A strand lays its streak with its tail. Not yet: streaks that run or widen by themselves.
When he puts something on or takes it off, liquid stays on skin that is still there, and falls if it lay
on what is gone: every triangle has a number that is the same each time that mesh is read.

A splash needs speed and distance: above a speed that rises for smaller drops, and after a minimum fall.
A drop splashes once, and what flew off never splashes again.

## The layer on the skin (0.4.0)
The body's skin is cut finer once, while it is read: every side longer than 4.5 mm is halved, so there is a
spot of skin about every 2.6 mm (some 300,000 on a body, 0.4 s on a helper thread). Only spots with liquid
cost anything. Each has a thickness; neighbours hand each other liquid directly, never more than they have, so
the total cannot change. The way of working follows *Dripping Thin Films for Real-time Digital Painting*
(Herson, Paris, Michel 2026), which does it on a flat canvas; moving it to a body's triangles is ours.

- **Flow** grows with the third power of the thickness: thick places run, a thin rest hardly moves.
- **Pressure** from the layer's weight and from surface tension: lower in a crease, so creases fill first.
- **Edge:** a dry spot is covered only once the layer beside it is thick enough. That keeps a rounded rim.
- **In:** a drop over 2.5 ml spreads; a drop that runs into a puddle joins it; a strand that has come to lie
  on the skin sinks into a layer.
- **Out:** where it is thicker than the skin can hold (least underneath, most on top), the liquid within a
  finger's breadth gathers into one drop, which runs, streaks, hangs and falls like any other.
- **Seams:** head, body, hands and feet are separate meshes; spots that meet there are linked.
- **Drawing:** up to 32,000 spots. Near that limit no new skin is covered, what has been there longest dries
  first, and the thinnest is thinned out evenly, so nothing is ever cut off. The thickness is evened out for the
  eye and goes into the texture as it is: the picture (`Layer.dds`) turns it into a crisp edge, pale where it is
  thin and solid where it is thick. Down that picture it goes from fresh to dry.
- A big layer is worked out every second to fourth frame; what is drawn is kept relative to the skin.

Not yet: flinging it off, streaks turning into it, pools on the ground.

## One physics, many liquids (0.5.0)
Every liquid is a small file with numbers (`SKSE/Plugins/HoneyedSkin/Liquids`). Joining, creeping, clinging and
drying work the same way for all of them. What they can set besides thickness and grip:

| Setting | What it does | How |
|---|---|---|
| Beading | domes instead of sheets | thin places are drawn into thick ones, and dry skin is only covered by a thick edge |
| Clinging coat | a thick layer stays behind | more of the layer may not leave, and drops leave a wider, thicker streak |
| Slow to start | lies still, then runs | the pull has to beat a limit; once it runs, or when he moves about, the limit is lower |
| Warming | runnier with time on the skin | divides the thickness by up to 5, over about 20 s |
| Drying | duller, yellower, then a mark | shows from a third of its drying time on; a mark stays as long again |

Since 0.6.0 also: **Holds together** (strings pull into one rope with a heavy end, or stay apart and break
up), **Hanging** (what runs off a puddle: loose drops, or strings that stay attached and are fed by it) and
**Sticky** (strings between skin that touched and parts: fingers, thighs, lips).

Agreed, not built yet: lumps in a thinner liquid; mixing where two meet; smearing by a hand or a body; strings
between two bodies.

Menu: Liquids, Who has what (which race or creature has which liquid, with NPC support), Test bench.
Order: 1 done. 2 attached strings and stickiness done; next the mouth and bottom tests, reading the values Anatomica
already keeps. 3 lumps and mixing. 4 partners, smearing and strings between two bodies. Children are always left
out, and that check goes in before any support for others.

## Strings (0.6.0)
What made strings look like wire in 0.5.0, and what is done about each:

- **They never joined.** Strands that run side by side are zipped together from their ends, a little each
  step, quicker the more the liquid holds together. Volume and momentum go over to the other strand.
- **They were the same all along.** A jet surges, so more comes first and then in waves. Down a hanging string
  the liquid runs in its outer layer, thick places catch up with thin ones and slide down as lumps into the
  drop at its end. A string that hangs is firmer the thinner it is drawn, so it sags into a thread instead
  of dropping off at once.
- **Loose ends stayed where they were.** They draw back and swell (surface tension), and kinks smooth out.
- **A weak spurt was a thin fast string.** With little behind it, it oozes: a drop swells at the tip, sags on
  a string, falls, and the next one forms more slowly.
- **They were solid white.** How solid a strand looks comes from its thickness at each point, through the same
  kind of picture as the layer: fine strings are like glass, fat ones and drops solid, and all of it turns
  duller and yellower as it dries.

A string can hang from a spot of skin (`Thread::root`). The layer feeds it from the liquid around that spot and
moves the spot to where most of it is. A stump that gets nothing more goes back into the layer.

Skin that touches wet skin and parts again: pairs of spots that face each other within 6 mm are remembered;
when they are 10 mm apart a string is made from what lies around both. How many, by the liquid's stickiness.

Clothes taken off: the reader marks a mesh that has been missing for longer than the game's own swaps take
(120 ms); what lay on it goes at once, before the new body has been read.

## Strings let go (0.6.1)

In 0.6.0 a string never broke unless it thinned in one place, so an even thread hung from the tip to
the ground for seconds, and a string between two skins was fed from the layer for as long as it liked.

- **Reach** (per liquid, cm): the longest a string may get. A string hanging from one place longer than
  this breaks a little way below where it hangs; one between two skins breaks at its thinnest place.
  The layer feeds a string less the longer it is, so it thins out first.
- **Skin in the way**: once a frame each string between two skins is followed from end to end. If skin
  is in the way for 0.12 s it breaks there. Such strings are never drawn pressed flat either.
- **Tip** (per liquid, 0..1): the share that stays where the string hung from. It draws back into a
  bead. Only so much can hang there (0.05 to 0.4 ml): a bead heavier than that, and no longer sinking,
  drips.
- **Lumpy** (per liquid, 0..1): some drops are clots (bigger, several times stiffer), spurts come
  through in lumps, and patches of the layer a few millimetres across hardly let go of what runs in.
- **Dried colour**: every liquid with Drying above a third goes all the way to amber; the mark it leaves
  is 0.06 to 0.12 mm, thick enough to be drawn.
- The game no longer waits more than 1.5 ms for the liquid's own thread. A late frame shows the last
  one's liquid, at most three times in a row, and the time is made up.

## Strings stay threads, and skin presses (0.6.2)

- A string between two skins was fed by the layer at both ends. On a level string that liquid has
  nowhere to go, so the ends swelled into spikes. An end now takes no more once it is as thick as the
  rest. Such a string also gives way by itself after 2 to 8 s (stickier = later), and at once where it
  comes to lie against skin along its length.
- What hangs from skin lets go at 0.6 of Reach.
- A bead at the tip that has grown too heavy first draws out to a teardrop (about three times as long
  as a ball of it is wide), then drips.
- **Press**: each step up to 96 thick spots, in turn, are checked for other skin facing them. Where the
  gap is less than twice the layer, what does not fit goes 40% on to the other skin and the rest to the
  spots beside it. 0.15 mm stays, enough to pull strings when the skins part.
- **Joining**: a thin spot with thick ones on three sides or more lies in a notch between two patches
  (or in a dent of an edge) and fills. Levelling between any two wet spots was tried first and held
  back a puddle on its way down.
- **Look**: Layer.dds is now worked out in both directions. Under 0.13 mm only a wet sheen (clear, a
  little darker than dry skin); the liquid fades in from there to solid at about 1 mm, with no line at
  its edge. Dry, the sheen goes and what is left is a soft amber tint.

## Breaking off at the tip, tails, stumps (0.6.3)

- A string at the tip that lets go leaves only a stump of 6 mm at most, with its share of the liquid,
  and neither half draws itself up afterwards (`Thread::spent`): it breaks off and falls as it is.
  The bead that stays sinks at 1 to 10 cm/s once it is too heavy, then drips.
- The tail a drop leaves as it slides or falls from skin (stuck there at one end, in the air for the
  rest, not held) lets go like a hanging string. What hangs from skin may be as long as Reach times
  0.4 + 0.6 x Hanging squared, so a liquid made for long strands keeps them (Webbing.ini).
- A stump of up to 4 cm that the layer no longer feeds goes back into it (was 7 mm).
- A loose drop on skin with other skin facing it within twice its width goes into the layer.
- Layer.dds: the sheen and the dried tint fade in over a wider band.
- The log's "strings from skin" and "squashed" are now taken before the run starts over.

## The outline (0.6.4)

- The thickness of the layer jumps from one spot of skin to the next, so an outline taken from it is
  a saw-tooth however wide the fade. The texture is now read with "how covered": per spot 0..1 from
  its thickness (0.15 to 0.4 mm), blurred three times over its neighbours. Thin liquid (up to 0.1 mm,
  blurred once) counts for 0.3 of that: the sheen. Height and slope still come from the thickness.
- A spot is as dry as the freshest liquid touching it, so an edge beside wet liquid does not tint first.
- A strand stuck to skin at both ends and in the air between (`Thread::Spans`) lets go like one held
  between two skins: by length, by age, and where skin is in the way.
- Press lays what it moves across over a 6 mm patch of the other skin, and looks at 48 spots and 20
  drops a step (was 96 and 40).

## Loose strands, paler when dry (0.6.5)

- A strand held nowhere that touches skin in places (`LooseLetGo`): what hangs free past the last place
  it touches lets go at the hanging length of its liquid, and the widest gap it spans in the air
  between two places lets go by length or age like a string between skins.
- The log gives the longest strand of each kind in a run: hanging (from skin or the tip), between two
  skins, loose on skin, and all in the air. In game some strands still grew far longer than any
  offline run shows; this is to find out which kind they are.
- Dried liquid is a paler, chalkier white (was amber), 30% more see-through. Colours per liquid, chosen
  in the menu, are still to come.
- The three "show" tick boxes of the test bench could not be changed: they were not reported as changed.

## Runs belong to the layer (0.6.6)

The 0.6.5 log named the kind: with 5 ml drops, loose strands touching skin reached 34 and 42 cm, where
hanging ones stayed under 10 cm. A strand only sank into the layer when every point of it lay on skin
and it had stopped sliding, so a long one on its way down the body stayed a rope lying on him. Now one
longer than 1.5 x Reach with seven tenths of it on skin goes in at 3 a second, sliding or not, and only
the parts that lie on him are laid. Not reproduced offline (longest there: 8 cm), so the log now splits
loose strands into "partly on skin" and "lying on skin".

## Streaks are torn where he comes apart (0.6.7)

The flat grey blades and triangles (hand to thigh, forearm to side) stayed on screen with strings,
layer and loose drops all switched off: they are streaks. A drop that slid from one part of him on to
another where they touched left one streak across both; when the parts moved apart the ribbon between
two of its marks was drawn all the way across. Every fourth frame each closed streak is now checked:
where two marks that follow each other are more than 2 cm apart (and three times what they were when
laid), it is torn into two streaks there. Its liquid is kept. The "show the layer" tick box now hides
the streaks as well.

## No corner far from the other two (0.6.8)

- Streaks: 0.6.7 only tore finished streaks. One that a drop is still laying is now torn too, every
  frame: between two marks, or between its last mark and the drop when the drop has gone on to another
  part of him. What lies before the tear becomes a finished streak; the drop keeps the rest.
- The layer: a triangle with any side longer than 2 cm is left out of the drawing (its spots lie a few
  millimetres apart at rest). The log says how many, if any.

## A pool of layer pieces (0.6.9)

One shape of a mesh holds at most 65,535 triangles, and the layer's shape was already full (32,000 spots,
65,000 triangles). The mesh now carries eight such shapes for the layer. `Film::Split` deals the triangles
to draw over as many of them as `use` allows; a spot on the border between two pieces is in both. Pieces
after the first are culled while empty, so one piece in use costs what it did before. Offline, the whole
of one body is about 100,000 spots: four pieces. Later uses of the pool: a partner's layer, a second
liquid at once, a clear wet sheen, puddles, liquid on clothes.

## Two people, colours, and frames the liquid is late for (0.7.0)

- **A partner is part of the same body.** `BodyReader` reads several people into one `Body`. Each one's
  skin is moved 10 m aside in its own space, and its bones with it, so it bends exactly as before but
  seams, hidden layers and face bones are never matched across two people. Everything else (strings
  between them, squashing, the layer, streaks) works unchanged, because to the core it is one body.
  Who counts is decided in one place, `game/ChildCheck`, and children never do.
- **Weight beats stickiness.** In `Film::Flow`, what lies above twice what the skin holds runs on to the
  spot below, a share each step; nothing stands higher than three times that, and with nowhere lower
  to go it runs off (`ranOff`, counted with what reached the ground).
- **Late frames.** `Film::shown` is a copy for drawing that the physics never touches (`Show` swaps it in
  while the physics is idle). When the physics is late, `DrawAgain` places that copy and the streaks on
  the body as it is now (`Bodies::Late`, `LatePlaced`, `Jobs::RunAside`). Strands wait one frame.
- **Pieces.** Each piece carries a mark of its triangles; only pieces whose mark changed are sent again.
  Every piece the layer may fill stays switched on.
- **Colours.** `core/Look` makes the three pictures from a liquid's fresh and dried colours; with the
  starting colours they equal the files on disk byte for byte (`tests/look_test.cpp`). `Recolour` writes
  them into the game's copies, and leaves those alone if they can't be written.

## After the first run of 0.7.0 (0.7.1)

- The weight rule skipped skin that faces down, so liquid funnelled there stood up to 40 cm deep in
  the log. It is now capped there too; what is over runs off.
- Skin moving faster than 6 m/s under liquid has jumped (a cloak on its own physics does): liquid no
  longer takes that speed. The run's log line counts the jumps.
- A drop shed by the layer is helped to run off (Nick's idea): twice the pull along the skin, never held
  still, and at least 2 cm/s wherever there is a slope. Only one still there after five seconds, on
  level skin, runs back in.

## The two sides of a cloak (0.7.2)

- A cloak's inside and outside lie on each other. `Bodies::Facing` took the one for skin facing the
  other, so the layer on a cloak was squashed and strung without end: thousands of strings a run, left
  lying as thin sticks. A triangle within 1 mm of the asking one as modelled, in the same mesh, no
  longer counts. Offline on a body with every mesh two-sided: strings 79 -> 15, squashes 4011 -> 416.
- The run's "thickest" is now taken after the layer has flowed and before new liquid lands. Before, it
  showed the spike of a drop that had only just landed.

## The ground, two more tests, a quicker body read (0.8.0)

- **The ground.** `core/Ground` is a square of 4 cm cells around him, each with a height. The game finds
  heights with one ray straight down through its own collision world (`LookDown` in DrawTest), only
  where liquid is about to land and beside puddles, at most 96 a frame. A ray that hits a body counts
  as level ground. What falls off him lands in a cell and makes a puddle, which stands as deep as the
  liquid holds itself up and runs on to where its top is lower. Puddles are drawn in the last piece of
  the layer's mesh, placed anew each frame because the mesh hangs on him.
- **Runs out of his bottom / his mouth.** An amount inside, how open he is (sets the rate) and clenches
  that each push a share out, the first the strongest. Half wets the skin around the opening
  (`Film::soak`), half hangs from it as the shaft's dribble does (`Ooze`). No other mod's data is read.
- **Body read.** The finer skin took most of the time; its two tables are now flat ones (549 -> 356 ms
  offline). The log gives the time of each part, to find what makes a clothed body take 4 s.

## Puddles that look like puddles (0.8.1)

- In game the rays worked (every one hit the world), but a puddle was a scatter of sharp shards: one
  wet cell among dry ones, and corners at the height of his feet where no ray had looked. Now a drop
  lands as a round splash over the cells around it, the mesh shows a smoothed cover with a rim two
  cells out, and a cell nobody has looked at takes the height of the wet cell beside it.
- "Thickest" leaves out slivers of skin under 1 mm2, where a hair of liquid reads as centimetres.
- Body read, from the log: a clothed body's 2.6 s is 2.25 s of finer skin. Armour has large triangles,
  and each is cut as fine as bare skin. Not changed yet.

## Strings lie on the ground first; the openings found on the skin (0.8.2)

- **The ground holds strings up.** A point of a strand that comes down on the ground stays there (it can
  still spread a little sideways). A drop runs into a puddle at once. A string lies as it fell for the
  liquid's `settle` seconds, then runs in from its ends a bit at a time; with less than `gathers` ml,
  alone on dry ground, it lies four times as long. When there is no room to draw many more pieces it
  goes sooner. Nick's idea: several strands of honey are not a puddle until they have settled.
- **Where it runs out of him.** The bones are taken from the body as read (lip bones are not in the
  skeleton): the middle of the lower lip and both corners, or the middle of the four bones around his
  bottom. From 5 cm in front of each, the core follows the way out back to the skin (`March`) and the
  liquid comes out there, so it never starts inside him or on skin some way off.

## Openings from the skin itself, puddles on rough ground, first person (0.8.3)

- **His bottom.** The four ring bones are hinges: at rest they sit about 5.5 cm above the opening and
  4 cm under the skin, so liquid that started at their middle started inside him and was thrown out
  upwards. The opening is now found on the body (`StrandTest::FindOpening`): the rim piece if it was
  read as part of him, else the open edge of his skin nearest to the bones (the outer edge of the rim).
  It is followed every frame through the triangles found, so it moves as he does.
- **Starting inside.** Two tests, `kInBottom` and `kInMouth`. For them the reader also takes what it
  otherwise leaves out (`BodyReader::Inner`): meshes named `anus` (with `rim`: the rim, without: the
  passage) and `maw` (the lining of the mouth). `BodySource::Mesh::inner` / `Body::Point::inner` mark
  them. The liquid starts 3 cm up the passage, or 1.5 cm behind the lips. These only read the pieces
  another mod put on his body; nothing of that mod is changed or needed.
- **His mouth.** In game the lip bones were not found (the same head file has them offline; the log
  now lists the head's bones to find out why). Without them the places are measured from the bone of
  the head, from his own head file: between the lips 9.9 forward and 1.5 down, the corners 8.65
  forward, 1.34 down and 1.77 to each side.
- **A leak.** Liquid for the skin around an opening waited in `film.soak`, and a big layer is not
  worked out every frame: the next frame's amount wrote over it. Now added to. (8.7% and 24% lost in
  the offline runs with the dense inner pieces; 0.0007% after.)
- **Puddles.** What went wrong in game: (1) a ray that found nothing, or hit a person, gave the height
  of his feet at that moment, kept for good: patches hanging in the air over gaps, and holes round his
  boots; (2) squares whose corners differed by more than 3 cm were left out: holes and stepped edges on
  cobbles and planks; (3) a splash only went on to cells already looked at, and a puddle only spread
  on to those, so both took the shape of what had been looked at. Now: nothing below = a pit, liquid
  there is gone; a person in the way = not known yet, asked again; squares are left out only above
  10 cm; a splash treats unseen cells as level with its own; rays go two cells out from every puddle,
  192 a frame. The log line of a run says how many squares were left out and how many corners borrowed
  a height. Puddles have their own reflection strength (`PuddleReflection`, 0.15): facing the sky, the
  layer's strength showed all of it.
- **First person.** The mesh hung on his third-person body, which the game does not draw in first
  person, so everything went: drops in the air and puddles too. With `FirstPerson = 1` it hangs on
  what his body hangs on, and is given his body's place every frame (`Follow`). Untested in game; the
  log says once what the game does to his body in first person. Liquid on first-person arms is later.
- **Clothing is cut coarser.** `Mesh::worn` (any material that is not skin, face or eye): sides up to
  8 mm instead of 4.5. The finer skin was 2.25 s of a 2.6 s read of a clothed body.
- **Strands on late frames.** Each tube remembers the skin its held ends hang from and where that was.
  On a late frame an end on skin goes with the skin, an end in the air stays where it was in the
  world, shared out along the strand (`WriteTubesAgain`).

## What 0.8.3 showed in game (0.8.4)

- **Crash.** The run report had a name for 11 tests and there were 13: the first finished run of a
  new test read past the list. Now 13, with a `static_assert` beside it.
- **Liquid in the air.** Rays down stopped on anything a line of sight stops on, and other mods hang
  shapes around people for hits. Strings came to lie on those and puddles formed on them. A ray now
  stops only on the fixed world (static, animated static, transparent, trees, terrain, ground) and
  goes on through anything else, up to four times. The run line lists what was hit by kind.
- **Lip bones.** A physics mod renames the bones of the face (`hdtSSEPhysics_AutoRename_Head_... Bottom
  Lip Center`). A bone is now also found when the name wanted is the end of a longer one.
- **Puddle edges.** With the heights right they still looked like shards: the outline ran straight
  from cell to cell, in 4 cm pieces. The mesh is now made at half cells, with the cover rounded off
  between cells (a four-point curve each way). Four times the corners; the limits are unchanged.
- First person: the game hides his body (flag bit 0) and leaves its fade at 1. Not yet seen in game.
- Clothed read: 955 ms in all, 663 of it the finer skin (was 2642 and 2250).

## Heaps that spread, puddles that dry, a bigger square (0.8.5)

- **Puddles.** Liquid lands three times as deep as it will end up and spreads from there at a rate
  set by the liquid (`12 * 20 / (20 + 3 * viscosity)` a second: thin is flat within a second or two,
  thick creeps for half a minute and stands higher, up to 6 mm at rest). The mesh stands as high as
  the liquid (to 3 cm) with a normal from its slope, three times steeper than it is so that
  millimetres show. They dry as the layer on skin does: wet for the liquid's `stay`, down to a 0.3 mm
  mark in 30 s, gone after as long again; each 50 cm patch of ground 25% sooner or later.
- **The square of ground** is `GroundSize` metres across, 6 to 30, 16 by default (`Ground::Wide`).
  The big lists are only touched where there is liquid and put back after (`ClearDrawn`), heights go
  to the test's ground one at a time, and a place a ray can't get down to is not asked again for a
  second: rays through something unknown (kind 57) were most of all rays cast. Beyond 30 m needs
  ground kept in tiles that only exist where there is liquid; not built.
- **First person.** The game hides his body; hung beside it the layer, streaks and strands on him
  showed as a ghost. In first person those are not drawn; drops in the air and puddles are.
- **His mouth.** All of it goes on to the skin at the lip and the corners: his chin stands out
  further than his lower lip, and a string hung from the lip fell through it. Liquid the skin can't
  take yet waits at the opening (`film.soak` is no longer dropped as run-off).
- **His bottom.** What starts inside is an amount that reaches the rim after the time 3 cm takes,
  not pieces in the passage: that lies shut, and liquid between its walls wriggled and caught. The
  passage and rim are no longer read for it. How fast it runs also goes by how he is turned
  (0.25 to 1.3, most with the opening downwards) and by how hard the opening is thrown about (up to
  three times as fast, fading in a third of a second). The last 3% only wets the skin at the rim, for
  about a minute. Strings between skin that parts and the dried trail were already there.

## A steady stream, and what 0.8.5 showed (0.8.6)

- **Stream from the shaft** (`kStream`): `StreamRate` ml a second at `StreamSpeed` m/s for a 60 s
  run. One short spurt after another (0.25 s) with no pause, no surge and no fade. Too slow to fly
  it swells at the tip as the shaft test's dribble does, and falls once it is as heavy as a drop of
  that liquid gets (0.08 to 0.58 ml by how well it holds together).
- **Square hole in a puddle.** A ray that went through something that is not the world began again
  2 cm lower; a foot on the floor is nearer to it than that, the next ray began under the floor and
  the cell was taken for a drop. Now 2 mm.
- **Puddles have their own drying time** (`PuddleStay`, 0 = the liquid's own).
- **Ground** 30 m by default; the square moves 2.5 m at a time, not 64 cm (each move copies it).
- **First person.** What is on him is hidden whenever his body is: the free camera started from
  first person leaves it hidden and is not first person itself.
- **Mouth.** The middle starts a third of the way from the bottom lip's bone to the upper lip's. What
  starts behind his lips is an amount that reaches them after the time 1.5 cm takes, as at his
  bottom; nothing inside him is read any more (`g_inner` is always false).
- Strings lie 6 s before they pool, not 2 (`settle`).
- Not found: why a bead of thick liquid sometimes runs a moment before its streak starts. Streaks
  are not at their limit when it happens (the oldest makes room).

## What lands stays put (0.8.7)

- **Strings on the ground are stuck where they fell**, as honey is: after 0.05 s on it a point keeps
  its place and has no speed. They are left out of `Zip` and `Combine`, both ways, so nothing joins
  them and they join nothing; they only flatten into a puddle, there. On a puddle deeper than half a
  millimetre a string melts in after `0.15 + 0.002 * viscosity` s. No creep on slopes yet.
- **Stream.** `StreamWidth` (mm) replaces the speed: speed = rate / area, at most 8 m/s
  (`StreamSpeed()`), shown on the page. A slow stream's drop falls at 0.05 to 0.2 ml and is made into
  one round drop then (`MakeDrop`): the short string it grew as had beads along it.
- **Mouth.** Five places: two more between the middle and the corners, 0.3 units inside the lips,
  given liquid from a second after the others.
- **Puddle drying** all goes by the one time: wet, shrinking to the mark, the mark, and the mark
  going each take that long.
- **Strand length varies**: `Reach()` in Strand.cpp, up to 28% more or less from a hash of the
  strand's volume, where a strand between skin or in the air parts. Not for how far it hangs from
  skin: that made the layer test "it runs down, and the other way" fail on one body. Webbing's
  reach is 28 cm (was 60).
- **Trail under a drop**: the streak starts from whichever of the drop's three points is on the
  skin, not only the middle one. A guess at why a bead ran a moment without one; not confirmed.

## Puddles end at what stands on the ground (0.8.8)

- **Walls between cells.** When a cell's height is found, two more rays go 3 cm up from it to the
  next cell each way; `Ground::wall` keeps bit 0 (+x) and bit 1 (+y). `Update` does not flow through
  (`Shut`), `Prepare` leaves out squares that cross one, and a cell beside one, or beside a step of
  more than 10 cm, shows at 15% so the puddle's edge ends before it and is rounded, not cut along
  the cells. Liquid in the air does not know walls yet.
- **Stream.** Rate and speed are their own again. `StreamWidth` is only a look: `Thread::wide`
  multiplies the drawn radius (1 to 12 times), so a wide stream holds and pools as a thin one.
- **Never drawn upwards.** In `Zip`, a piece that hangs wholly below another is not taken into it.
- **Tongue.** For the two mouth tests the reader takes meshes named `tongue` (`inner` 4); the two
  places that start late are on it, a third and two thirds along its triangles.
- **Why a drop has no streak**: `Trails::why[6]`, counted each frame a drop is on skin without one
  and written in the run's log line. 0 the liquid leaves none, 1 it hangs, 2 no part of it counted
  as on skin, 3 it moves but does not slide, 4 it jumped over 2 cm, 5 no way across.

## What 0.8.8 showed (0.8.9)

- **Why a drop has no streak** is still open. The 0.8.8 log blamed "it moves but the skin reports
  no sliding" (122,000 frames), but that count used the drop's speed in the world, which a drop
  riding on a breathing body has as well. Starting a streak on that sign turned streaks inside out
  in the trail test (11% of faces inward), so it is not in. The count now uses how far the drop has
  gone over its own bit of skin (`Thread::trailLocal`).
- **Edges at objects** were still on the squares: the cells beside a step showed at 15%, which the
  layer's picture still draws. Now 0.
- **Posts**: a ray that starts inside a post sees nothing, so only two of its sides were shut. The
  ray between two cells is now cast both ways.
- **Pulled up**: the rule was only in `Zip`. `Combine` (short pieces that touch) has it too.
- **Collar on a wide stream**: where two lengths meet, the bead at the end was drawn `wide` times as
  big. A wide strand draws no point thicker than 1.25 times its mean.

## Under things, not up them (0.9.0)

- **The puddle's mesh no longer has cut edges.** A corner whose own height is unknown or more than
  10 cm from the wet cell beside it takes that cell's height, so the mesh runs on about half a cell
  under whatever stands there and past a rim, flat, and its edge is hidden or rounded. No squares are
  left out and nothing is drawn up a side. The liquid itself still stops (`Shut`, and it does not
  flow uphill).
- **Small things are run under.** In `Update`, a neighbour 10 to 40 cm higher that is no wider than
  20 cm one way (`Small`) is given the height of the wet cell and marked (wall bit 4); `Set`, `Take`
  and `SetWall` leave marked cells alone.
- **A splash does not cross a wall**: `Land` walks from the middle to each cell and stops at `Shut`.
- **Into the side of something.** In the ground clamp, a point that was more than 3 cm below a
  surface before the step, over ground that is lower, did not land on it: it keeps its place, loses
  its speed and creeps down at 3 cm/s x 20/(20+viscosity). Lifting it to the top is what shot
  strings upwards beside walls.
- **Slopes.** A stuck point on ground steeper than 15% creeps downhill at up to 5 cm/s x
  20/(20+viscosity).
- **Hanging off an edge.** `Sinks` waits while any point of a string is more than 3 cm above the
  ground under it (at most 4 x settle): the part on the table is stuck, the part past the rim hangs,
  strings and drips by the liquid's own rules, as from an overhang on the body.
- **Trails**: a second attempt (start from the drop's travel over its bit of skin, aimed by
  `Placed(shape).ToWorld(local)`) still left 7% of faces inward in the trail test. Not in. Next: find
  out what `Touch::local` is measured in before using it for a direction.

## Levels, rims and gaps (0.9.1)

0.9.0 stopped cutting the puddle's mesh where heights differ. Corners are shared between squares, so a
wet cell on a table and a wet cell on the floor beside it were joined by a sheet (seen as liquid climbing
tables, posts and walls). The table's own puddle also ended on cell squares, because liquid ran straight
off the rim on to the floor cell and that square was then drawn at floor height.

- **Level by level** (`Ground::Prepare`). Each cell near liquid knows the lowest and highest wet cell
  within two cells (`lowBy`, `highBy`). A cell with two levels near it, or that is itself off the level of
  the liquid beside it, is marked; a square with a marked cell within its reach is drawn once for each
  level that has liquid in or beside it. For a level, what shows (`showsOn`) and how deep it stands are
  worked out from that level's cells only (others count neither as wet nor as dry), so the puddle is full
  up to where its surface ends. Such corners are not shared with other levels (`made`).
- **Trimmed to the end of the surface.** A corner past the last cell of its level is pulled back to
  where the surface ends between the two cells (`rim[side][cell]`, 0..1 from the lower-numbered cell's
  middle; found by DrawTest with four halving rays for each edge `Prepare` lists in `wants`). Past a drop:
  to the rim plus 2 mm. Under something higher: 1 cm under it. Past the end both ways: across the corner.
  Not found yet: half way.
- **Gaps.** A cell lower than the cells on both sides of it, which are level with each other, is the
  surface for liquid in the air (`Level`, used by `At`); where a puddle meets one it becomes part of the
  surface for good (wall bit 4).
- **Slopes.** `At` slopes between the middles of cells that are one surface.
- **Rays** start at least 25 cm above the piece that asks (and never lower than 1.4 m above his feet, so
  a cell has the same height whoever asks). Under a rock taller than that the old ray began inside it.
- **Over a rim** (`edge` in `Update`): only what the rim cell can't hold (half of `holds`) goes over. With
  `spilling` set it gathers per edge (`over`) and leaves as `Spill`s: when there is a drop's worth
  ((0.03 + 0.12 x together) ml) and no sooner than 0.10 + 0.004 x viscosity s after the last, all of it
  up to 4 ml. `StrandTest` makes each a short free strand just clear of the edge (1.2 to 5 cm long by
  volume, lower end 0.25 m/s faster), or lands it below at once when half the pieces are in use.
  Not anchored to the rim: a string that hangs from the rim and thins is not built.
- **Burst test** (`kBurst`): `Jets` strands at once from one point 0.9 m in front of him, 1 m up, evenly
  over all directions.

## After the 0.9.1 test (0.9.2)

- **Shards on walls and leaning posts.** A face that leans is, cell by cell, a flight of steps. Two
  faults made liquid lie on them: `Small` took each step for a small thing standing on the cell below
  (it only asked that the cells three along were "not higher") and levelled the face step by step; and
  each step held a film of its own (half of `holds`). `Small` now asks that the surface is there
  *again* on both sides. A cell with nothing level with it one way or the other (`narrow`: a step, the
  top of a rail) holds nothing: all of it goes over its lower side at once.
- **Liquid that waited at a rim stayed there once its puddle was gone**: `Update` returned early when
  no cell was wet. It now runs while anything waits in `over`.
- **Rims let go sooner**: a quarter of `holds` stays at the rim (was half) and it goes over three times
  as fast as it creeps along the flat.
- **A dry spot that moved with him**: rays down through an actor gave up after four things that are
  not the world. Ten now; and a cell right beside a puddle that can't be looked at three times running
  takes the puddle's height.
- **Gaps two cells wide** are bridged where a puddle meets them.
- **On the side of something** a point slides down at 0.5 m/s x 20/(20+viscosity) (was 0.03): the rest
  of the string fell while it all but hung there, and the string stretched as long as the wall is high.
- **Rim strands hang first.** A `Spill` becomes a strand whose first point is held at the rim
  (`Thread::pin`, `pinned` seconds: 0.25 + 0.006 x viscosity, at most 2.5). More over the same edge
  goes into the strand already hanging there, at its lower end, and holds it that much longer: it
  grows heavy, sags and draws out; what snaps off falls and the rest is fed again. Alone at a fixed
  point (viscosity 100, 0.3 ml every 0.3 s) it is a 27 cm string by 1.5 s. Very thick liquid fed slowly
  hangs as a short drop for many seconds first.
- **Burst test**: `BurstAway` and `BurstUp` set where it starts.
- Still open: a floor puddle stops at the outline of a table (one height per cell); liquid on the side
  of a wall is not drawn as a smear (walls are not surfaces yet); puddles under hay and rugs.
- The crash of 29 Dec 10:51 is not this mod's: Dragon's Eye Minimap drawing its map in the worldspace
  of Helgen-That-Was (null in SkyrimSE.exe+01657B7, called from DragonsEyeMinimap.dll).

## After the 0.9.2 test (0.9.3)

- **Squares left out of a very big puddle** (6.5 litres from the burst test): one piece of the mesh
  holds 30,000 corners, and at half-cell fineness that is about 12 m2. Now `Prepare` first sorts the
  squares (`kind`): where all four cells are fully covered a square is four triangles round its centre,
  with the middle of a side only where the square beyond has one (no slits: checked by counting open
  edges inside a puddle, 0). When even that would not fit, every square is two triangles between cell
  middles. 6.5 litres over 16 m2: 21,283 corners, none left out. Scattered drops over 19 m2 still
  overflow (counted in `cut`).
- **Narrow** is now measured along four lines through the cell (second shortest run under four cells),
  so a slanting rail counts too. Narrow cells are marked (`thin`) and never drawn: what is on them is
  on its way down.
- **Small things**: the surface must be there again within two to four cells on both sides (was at
  three exactly: a loaf beside the candle kept the candle a wall).
- **Under what stands higher** the puddle is drawn 2 cm in (was 1): notches along the foot of a rough wall.
- **Rim strands vary**: each holds on 0.6 to 1.4 times as long, and some of what comes over falls as a
  free drop (chance 0.55 - 0.0015 x viscosity, at least 0.1).

## Slopes, a pour, and what the blood pool mod showed (0.9.3, second part)

- **Slopes.** "One surface" was judged by absolute height (within 10 cm of the wet cells nearby), so a
  slope steeper than about thirty degrees counted as several levels and its puddle was cut up. Now a
  cell is marked only where a known neighbour is more than 10 cm off (a real step), and for a square
  near one, the cells of a level are those reached from its wet cell by steps of at most 7 cm
  (`reached`: a flood over the 8 x 8 cells round the square, one bit each). Corners take the height of
  the cells of their own level. Slopes of 10 to 50 degrees: every corner within 3.2 mm of the slope, no
  open edges. At 58 degrees nothing lies (`Narrow`).
- **Clinging.** Down a slope a cell keeps `holds x (1 - steepness / most)`, most = 0.15 + 0.004 x
  viscosity (at most 1.2), where it kept only a film.
- **Pour test** (`kPour`): one steady spout straight down from the burst's point, `StreamRate` a second.
- **Trails, third attempt, in.** A drop with no reported sliding gets its streak once it has gone 1.5 mm
  over one piece of skin since it was last still, aimed that way. Trail test passes (the first two
  attempts took the way from one frame's travel: noise). Offline it changes little (the mannequin
  does not breathe): its use shows only in game, as cause 3 in the log now meaning "started this way".
- **Dynamic Bloodpool Framework** (Seb263, GPL-3: read for how it works, nothing taken from it). A
  ready-made skinned decal mesh placed in the world, each node set on the ground by a ray straight
  down, limits of 5 units step, 8 degrees up, 55 down. Same family as the grid here; no walls, no
  rims, no joining. Three things learned: it casts with the collision layer for path picking, which
  ignores actors (now `PathRays`, on by default, a ray that finds nothing is cast again the old way);
  the hit's normal is there for the taking (for the surface step); it sits 1.5 units above the ground
  (now `PuddleLift`, 1 to 30 mm).
- **Decided 29 Dec:** the grid stays for floors and table tops. Walls, posts, rock faces: liquid stored
  on the surface it hit, as on skin, creeping down and joining a puddle at the foot. Next big step,
  with several heights per cell for under tables.

## After the 0.9.3 test (0.9.4)

- **Puddles in the air over a hillside** (burst at full strength, outdoors). Two causes. A place nobody
  had looked at counted as the height of his feet, and with a hundred pieces in the air the rays
  (nine cells for each piece in turn from the first, 192 a frame) never reached the later ones. And
  "nothing to land on" was stored as two metres below his feet and tested as "more than 1.5 m below
  his feet", so real ground further down a slope counted as a drop.
  Now: `Ground::kNone` marks a looked-at place with nothing there; `At` gives it too for a place not
  looked at yet (once any has been), so a piece falls on until its ground is known; a ray goes six
  metres down; each piece gets a ray under it and one where it will be in 0.05 s before any piece
  gets its eight neighbours, 384 rays a frame, starting with another piece each frame. A piece eight
  metres below his feet is gone.
- **Holes in a puddle beside a candle's feet.** `Narrow` ended a row at any cell off its level, so the
  table between the three feet counted as a rail. A row now ends at a drop, or at a rise that goes on
  rising (a face): not at something that stands on the surface. Slopes hold up to about 45 degrees.
- **Burst and pour** are placed from where he stands every frame (they kept the place of the run's start).
- Seen in the recordings of 29 Dec 13:32 to 13:45: path rays find the ground indoors and out (every
  path ray that found nothing found nothing the old way too: 51,286 of 51,286).

## Like an arrow, and a look at what is drawn (0.9.5)

Decided with Nick, 29 Dec: the ground found by rays straight down is the collision seen from above,
and most of the last builds patched what that cannot know. Two changes of base, started here.

- **Liquid in the air asks what an arrow would** (`Sweep`, on). Each frame, for the first, middle and
  last point of every piece, one ray from the point to where it will be in 0.06 s and 4 cm further
  (`LookAtGround`, 480 a frame, path-pick layer). A hit facing up (normal z over 0.7) gives the ground
  its height there, before the piece arrives. Anything steeper is a face: `Thread::walls[3]` gets where
  and which way, for half a second. In the step, a point within 15 cm of such a place that is behind
  the face is put back on it, loses its speed and slides down the face at 0.5 m/s x 20/(20+viscosity).
  A slow point that lies against a face asks again each frame whether it is still there.
  Offline (a face only these rays know): nothing past it for runny liquid, 18 mm for the thickest
  (a point between two that are asked for).
- **Inside something** (`Thread::sunk`): a point more than 5 cm under a surface that was there before
  the step is not lifted to the top (0.9.4: that threw the string into the air beside a table). The
  piece becomes a puddle on top.
- **Unlooked ground**: what comes down on a cell with no height yet waits (`Ground::waiting`, five
  seconds at most) and those places are looked at first.
- **Probe** (`Probe`): every shape the game draws within 3 m that has no bones, its kind, counts and
  whether `rendererData->rawVertexData` / `rawIndexData` are there; the nearest 10,000 triangles read
  are shown in place of the puddles, 5 mm off. To learn whether statics, old-format meshes, terrain,
  rugs and hay can be read. Changes nothing else.
- **Repeat key** (`RepeatKey`, a Windows key number, chosen with a button): starts the test again.
  `GetAsyncKeyState` and two more are looked up by name; no Windows header is used.
- Next, if the probe reads: liquid lies on the drawn triangles (flat ones carry the pooling grid,
  steep ones patches as on skin), and the ray-height grid goes.

## What the probe found, and 0.9.6

- **The probe reads everything** (29 Dec, The Stockade and outside it): 218 lists, every shape a
  `BSTriShape` (old-format meshes are that too once loaded), every one readable: floors and walls as
  quads of 2 triangles, tables, benches, rugs (`Rug11`), scattered hay (`HayScatter06`), blankets,
  pillows, shrubs, cliffs. 28 or 32 bytes a point, whole numbers. Not readable: three
  `NiParticleSystem`. Counts: clutter is dense (a loaf 10,000 triangles, a shrub 16,000), buildings
  are sparse. In the stills what was shown lay on the bench and the chest where they are drawn.
  It also listed lights and glow (`EnbParticleLight`, big bright planes by the candles), fire, markers
  and this mod's own three shapes (190,000 triangles): now left out by shader kind (effect, particle,
  sky, water) and by name.
- **Once more on top** (`StrandTest::More`): with "Keep going", the key sets the test off again
  without clearing: jets are made anew, what hung on the old ones is let go, the seed moves on.
- **Strings through a table top** (0.9.5): only the low end of each piece was looked under, and a
  point over a place not looked at fell on. `At(x, y, z)` lets it land on what is known within two
  cells at or under its height; each piece is looked under at both ends and its middle.
- The small six-cornered holes in table puddles are left as they are: the ground of rays goes.

## Releases
A release is a row of spurts, each weaker than the one before; there can be several, each weaker than the last.
Chance changes direction, strength, amount, timing and thickness of every spurt, and sometimes breaks one in two.
Each run logs its number; entering that number repeats it exactly.

## The world from its drawn shapes (0.9.7)

Until 0.9.6 everything the liquid knew of the world came from the game's rays: a grid of heights
(one for each 4 cm cell) and, for pieces in the air, three rays along their way. That grid cannot
hold a floor under a table, has no rugs or hay (they have no collision), and finds rims and the
feet of things only by halving. The probe showed that every shape the game draws can be read. From
0.9.7 that is what is used, in five parts that can each be switched off:

1. **Reading** (`Shapes`, game side, `ReadScenery` in DrawTest). Every third of a second the attached
   cells are walked, leaving out whole branches that are out of reach (`ShapesReach`, 10 m), hidden,
   skinned, drawn with an effect, water, sky or grass shader, or named Marker / FX. Each shape is read
   once (its points turned into metres) and kept until it is gone, hidden or stands elsewhere; shapes
   bigger than the reach are read in part and again when he has gone 2.5 m. Dense shapes (over 1500
   triangles) are thinned by putting corners on a lattice of 8 to 30 mm. At most 60,000 triangles are
   read in one go. What a shape belongs to is found from the reference it hangs on: none (the land),
   static, furniture, container, door, activator = fixed; tree, flora = plants; book, food, clutter,
   arms = loose things, each kind with its own switch. People and what they carry are never read.
   Whenever the set changes a `Scene` (core, no Skyrim code) is made from all of it on another
   thread and handed to the test between two updates.
2. **Scene** holds the triangles with a grid of 16 cm cells over them (only the cells a triangle's own
   plane goes through). Three questions: `Under` (the highest face to lie on at or under a height,
   straight down), `Through` (the first face on the way from one place to another) and `Beside` (the
   nearest place on any face). A face to lie on points up by 0.5 or more.
3. **Strands** (`ShapesStrands`): every point of every string is asked `Through` for the way it went in
   the step, plus its own thickness. Stopped at a face it keeps only its motion down the face, no
   faster than the liquid slides. What it comes down on is `Under` from where it was. The rays along
   the way of pieces are not cast then.
4. **Puddles** (`ShapesPuddles`): the cells of `Ground` get their heights from `Under`, asked from the
   height of the wet cell beside plus 7 cm, so a cell under a table edge is the floor for the floor's
   puddle and the table for the table's. There are two levels, each a `Ground`: `upper` for what has
   something else to lie on under it within 2 m (what is less than 12 cm under is the same thing, a rug
   on a floor), `ground` for the rest. A puddle of the upper level that runs on to what belongs to the
   lower is handed over cell by cell. What stands between two cells is `Through` between their
   middles, 3 cm up. Rims are halved with `Under` as they were with rays. Both levels and the runs
   share the one piece of mesh: 21,000 + 6,000 + 4,500 corners, the nearest squares first.
   Where the shapes have nothing under liquid that came down (ground that could not be read) it waits
   for one of the game's rays, as before.
5. **Faces** (`ShapesFaces`, core `Runs`): a string that has had most of its points against a steep face
   for a quarter of a second becomes runs on that face, one for each of its parts. A run slides down
   as fast as a stuck string does (bigger ones faster), follows the face with `Beside`, leaves a streak
   of its last 8 places, joins others it meets, goes into the puddle where it reaches something to
   lie on, and falls as a drop where the face ends over nothing or it gets under something.
6. **Loose things** (`ShapesLoose` and a switch for each kind): read like the rest. When something that
   was read is gone or stands elsewhere the Scene says so (`moved`), every wet cell is asked once
   whether what it lay on is still there, and what lay on something that is not comes down on what
   is under it now.

Not known until it has run in a real room: what it costs (the log line starting SHAPES gives the
triangles in use, the time to read and to make a Scene), whether the land outside can be read, and
how leaves and other thin, steep cards behave.

## What does not belong here
A general resource for other modders (spells, world objects, neutral names) will be a mod of its own. Its
features stay out of this one.

## Beside the game (0.3.9)
The physics has a thread of its own. Each frame: wait for it (it is nearly always done), find out where he
is now, place the liquid on him, draw, and start the next step with this pose. So the liquid is one frame
old, but what lies on skin is drawn where that skin is now: points and streaks are kept in the space of
their triangle, and what hangs from them goes along. Nothing may touch the test while the thread works:
`Jobs::Wait` first.

Also since 0.3.9: a loose end of a strand on skin draws in until it is a drop, drops on skin stop joining
at 8 ml, a single point does not hold up more than 4 ml, and a drop that hangs does not settle again.

## Papers for the next steps (only the ideas, never code)
- Film: *Dripping Thin Films for Real-time Digital Painting* (Herson, Paris, Michel, 2026). Pairwise flow
  that never goes negative, clamped instead of damped (damping stops drips forming), and separate controls
  for the width, speed and length of drips. Written for a flat canvas.
- When film falls: *Real-time High-fidelity Surface Flow Simulation* (Ren et al., 2017). Over a depth, the
  excess leaves as a drop and takes a little from its neighbours.
- Press and part: *Fingering instability of a viscous liquid bridge* (Brulin et al., 2020): how many strings.
- Hair: *Liquid-Hair Interactions* (Fei et al., 2017): how much a hair holds, how wet hairs pull together.
- Holding still until pushed: *Strands with Shear-Dependent Liquid* (Fei et al., 2019).

## One physics, many liquids
The code knows no particular liquid. A liquid is a small text file of numbers, so anyone can add one
without touching the code. No rule may ever test which liquid it is dealing with.

**The same for every liquid (rules):** nothing is lost; streams that meet join; it runs downhill along
the real skin; creases collect it; a wet path is easier than a dry one; it leaves from edges; a string
thins, then snaps; movement flings only what the region allows.

**Different for each liquid (numbers):** thickness, thinning when stretched, spring, stringiness (snap
width), surface tension, cling, creep, splatter, coat left behind, drying time and what it dries to
(gone, a stain, a crust); colour, see-through, shine, glow.

**Two liquids that meet** still join. Every number, colour included, blends by how much there is of
each, so no pair needs a rule of its own. Each film point and strand therefore carries its own mix.

**Who has which:** built-in default, then body type, then race, then a single actor. A file can name a
liquid for each use, so one race may differ from another in one liquid and share the rest. Liquids from
other mods are asked for by name.

## Settings (from stage 5)
Order of use: built-in defaults, then the body type, then a race override.

- Body types: `Human` and `Creature`, with an optional file per race.
- Speed: film viscosity (creep speed on skin), strand viscosity (how long
  strings hang), and one overall speed slider over both.
- Cling: coat thickness left behind, creep threshold, and per region
  hold / fling on-off / fling thickness.
- Drain: bead size before it drips, snap radius, floor pool size and lifetime.

Creatures differ in skeleton, so regions there come from a per-race bone list;
a creature without one uses `Creature` defaults with fling off.

Child actors are always excluded. This is not a setting.
