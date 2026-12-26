# Test bench

Every test repeats by itself, is measured, and writes one line per run to the log.

| Test | Shows | Needs | Build |
|---|---|---|---|
| Pull apart | stretching, thinning, snapping | - | 0.2.1 |
| Held between both hands | sagging, following movement | - | 0.2.1 |
| Blob from above | necking, dripping, big blobs that never break up | - | 0.2.1 |
| Drop on a hand | one drop landing, clinging, letting go | contact | stage 2 |
| Rain | many drops: size, rate, area; cost and reliability under load | contact | stage 2 |
| Shake | what is flung off and what stays, by body part | contact | stage 2 |
| Press and part | two surfaces pulled apart: how many strings form | contact | stage 2 |
| Ball above, splatter | one big mass hitting the body and splitting | film | stage 3 |
| Pour and runoff | rivers forming, splitting and joining down the body | film | stage 3 |
| Pose change | film running the other way after lying down | film | stage 3 |
| Soak | an hour of rain in scenes: leaks, stuck pieces, slowdowns | all | stage 4 |

Numbers logged per run: time and length at the first snap, breaks, most pieces at once,
biggest loose piece as a share of all liquid, liquid lost (must stay 0).
