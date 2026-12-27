# Test bench

Every test repeats by itself, is measured, and writes one line per run to the log.

| Test | Shows | Needs | Build |
|---|---|---|---|
| Pull apart | stretching, thinning, snapping | - | 0.2.1 |
| Held between both hands | sagging, following movement | - | 0.2.1 |
| Blob from above | necking, dripping, big blobs that never break up | - | 0.2.1 |
| One drop on the right hand | one drop landing, clinging, letting go | contact | 0.3.0 |
| Five drops: head and shoulders | several sources meeting and joining | contact | 0.3.0 |
| Rain | many drops: size, rate, area; cost and reliability | contact | 0.3.0 |
| Shot at the face | hard hits, splatter; strength, angle, spurts | contact | 0.3.0 |
| Shot from the shaft | strength and reach | contact | 0.3.0 |
| Stress | 1 to 100 shots at once: cost for each amount | contact | 0.3.0 |
| Shake | what is flung off and what stays, by body part (move about during any test) | contact | 0.3.0 |
| Press and part | two surfaces pulled apart: how many strings form | two bodies | later in stage 2 |
| Ball above, splatter | one big mass hitting the body and splitting | film | stage 3 |
| Pour and runoff | rivers forming, splitting and joining down the body | film | stage 3 |
| Pose change | film running the other way after lying down | film | stage 3 |
| Soak | an hour of rain in scenes: leaks, stuck pieces, slowdowns | all | stage 4 |

Numbers logged per run: time and length at the first snap, breaks, most pieces at once,
biggest loose piece as a share of all liquid, liquid lost (must stay 0). On a body also: share on
skin and on the ground, pieces joined, splashed and let go, hardest hit, and what the run cost a frame.

## Offline check

`tests/body_test.cpp` runs the bench against a body in five stances (as modelled, arms down, arms up,
bent over, head turned) and compares every point of liquid with the real skin, worked out separately.
It fails if liquid sinks in (over 3 mm, 0.5% of points) or rests in the air (1% of points).
Run it with helper threads at least once: with a single core some faults can't show.

`tests/trail_test.cpp` runs small and big drops with every thickness and checks the streaks: always on the
skin, never folded over, nothing lost, never more of them than can be drawn.

`tests/beside_test.cpp` works like the game: physics on its own thread, drawn on the next pose of a body
that moves fast and roughly. At most 1% of what lies on skin may be drawn off it.

`tests/film_test.cpp` checks the layer on the skin: the finer skin covers the same area, nothing is lost, every
spot lies on the skin while he moves, it survives a change of clothes, and a puddle creeps the other way when he
is turned over.
It also checks that strings form between skin that touches and parts only when the liquid is sticky, and that
nothing stays behind where clothes were taken off.
