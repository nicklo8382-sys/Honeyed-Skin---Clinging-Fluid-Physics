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

A thin trail is about 5 mm wide, so the film runs on a finer patch attached to
the body's triangles, made only where the body is wet. Target spacing 3-4 mm.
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
