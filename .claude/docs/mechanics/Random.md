# The game's rand()

The game's one pseudo-random stream and the order in which its consumers draw from it within a game frame.

## The stream

One `rand()` (`0x80050250`, the BIOS's PsyQ LCG: `s = s * 1103515245 + 12345`, result `(s >> 16) & 0x7fff`) with its state at RAM `0x9010`. Every random choice of a battle draws from it: the rules and the AI, the camera director, the spark effects (`fx_*`), the clip events' sound chances, the dancer overlays (the attacks, the eye blinks), and the stage overlays. It is never reseeded during a battle. The engine draws every consumer from one stream (`engine/src/game/scoring.h` `bust_rng`, `.claude/docs/engine/`).

## The order within a game frame

Inferred from the per-frame replays (`engine/tests/test_*_replay.c`, the seed read at each dump):

- The camera director makes no draw before its own in the frame (`.claude/docs/mechanics/Camera.md`: every changed frame replays with the dump's seed as is).
- The spark effects need up to about 100 draws made before theirs in a frame (the rules' and the other dancer's; `.claude/docs/mechanics/Effects.md`).
- The dancer overlays' attacks need up to 4 draws before theirs.
- The stage overlays come last: one stage's sparks took draw 120 of a frame.

- The rules' draws on a confirm pulse start up to 22 draws past the word captured at the vsync before (`engine/tests/test_play_oracle.c`: the skip that reproduces the CPU's decision, found for all 61 pulses of two rounds): the frame before's dancers and stage are still drawing when the vsync falls.

So the order is: the rules first, then the dancers (their effects, cues, attacks and blinks), then the stage. Each module's own sequence is replayed exactly; the exact interleaving across modules within a frame is not reproduced (a dump falls at a vsync, inside a game frame).
