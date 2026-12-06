# Charts: writing a round

What a chart is, the two ways a stage's data states one, and what a stage script sees of it. The original's stream and its consumers: `mechanics/Timing.md`; the stage's other parts: `STAGES.md`; a worked example: `MODDING.md`.

## What a chart decides

A chart is the whole shape of a round. It gives:

- **the beat grid**: the tick of beat 0 and the ticks the song's N beats span; the beats are evenly spaced, so the tempo is one number for the song (`mechanics/Timing.md` "How the table is built");
- **the sections**: a list of (turn, beats). The turn is `free` (0: both players dance, each matched against the free-section moves), `p1` or `p2` (1 / 2: that player's turn, a solo: that player's input is matched and scored by the turn handler, the other player's is not handled; `mechanics/Timing.md` "The stream's level is whose turn it is");
- **the round's length**: the round ends at the confirm pulse at or after the last beat.

Nothing else is charted: the game has no per-note chart. Which move a player dances in a section comes from the pad, the move tables and the rules (`RULES.md`, `mechanics/Prompts.md`); the chart only says when the beats fall and whose turn it is.

The first section is always free: the lead-in, which starts with the intro (the dancers' ready clip, the banners) before beat 0. After the last section the rest of the song is a free section, the tail.

A section starts on the beat its predecessors' lengths add up to (0-based): with a lead-in of 16 beats the second section starts on beat 16, the first beat of the fifth bar. The disc's charts use lead-ins of 32, 64 and 128 beats and sections of 8, 16, 32, 64, 72 and 80; a section's length is one byte, 1 to 255 beats.

## The original's form

The generated `stages/<code>.bdat` state a chart as the executable holds it, in ticks of the edition's vblank:

```
[chart]
start_tick = 519        # the tick of beat 0
total_ticks = 6566      # the ticks the beats span
beats = 264
packed = 0x40           # the lead-in's beats (the first code is read on beat `packed`)
codes = 0x0110 0x0210 ...   # (turn << 8) | beats, in order
```

`[alt_chart]` is the same for the stage's alternate song. A stage's `data` layer may replace either.

## The authored form

A stage's `data` may state the same chart by tempo and by section (`script/content.c` `lay_chart`):

```
[chart]
bpm = 140               # beats a minute, a decimal (20 .. 400)
first_beat = 5.0        # the second of the song on which beat 0 falls (default 5.0)

[sections: turn beats name]
free 16 tunnel          # the first row is the free lead-in
p1   16 tunnel          # player 1's turn
p2   16 tunnel
free 32 open
p1    8 rush
p2    8 rush
free 32 -               # - : no name
```

- `bpm` and `first_beat` replace `start_tick` and `total_ticks`: the engine converts them at the running edition's tick rate (`start_tick` = `first_beat` x Hz, `total_ticks` = `beats` x 60 / `bpm` x Hz, both rounded), so one file is right on a PAL and an NTSC-U disc. A chart given in ticks is in the ticks of one edition only.
- `[sections]` replaces `packed` and `codes`: a row is a turn (`free`, `p1`, `p2`, or 0 / 1 / 2), a length of 1 to 255 beats and a name (a bare word of up to 15 letters, or `-`). Up to 65 rows.
- `beats` may be left out with `[sections]`: the song then has the rows' sum. A larger `beats` leaves a free tail after the last row.
- `[alt_chart]` with `[alt_sections]` states the alternate song's chart the same way. A stage of its own without an `[alt_chart]` plays its one chart under both songs.
- The two forms mix: `bpm` with `packed` / `codes`, or ticks with `[sections]`.

**The song.** A stage's `music` file starts at tick 0 of the round and `first_beat` is the time in that file of the beat the chart counts as beat 0. The lead-in has to hold the dancers' ready clip, which ends just before beat 0: when `first_beat` is too early for it the engine starts the song and the chart later by the difference and says so (`battle: the first beat waits N ticks`, `app/battle.c` `bust_battle_fit_intro`). FRIE's ready clip (400 PAL ticks) needs beat 0 at 8.5 s or later.

**Names are labels.** Several rows may share a name; a name means nothing to the engine. It is what the stage's scripts read to know which part of the round is playing.

## What a stage script sees

Every hook's `ctx` (`CONTENT.md` "Stage behaviours") carries the chart's state:

| field | value |
|---|---|
| `ctx.beat` | the beats passed (1 after beat 0's onset) |
| `ctx.turn` | the current section's turn: 0 free, 1 / 2 a player's |
| `ctx.section` | the current section's place in `bust.stage.chart().sections` (1 the lead-in) |
| `ctx.section_name` | its name, `""` without one |
| `ctx.section_beat` | the beat within it, from 0 |

`bust.stage.chart()` returns the round's chart as data: `beats`, `start_tick`, `total_ticks`, `ticks_per_beat`, `bpm`, and `sections`, a list of `{ name, turn, start, beats }` (`start` the section's first beat, 0-based; the tail last, when the rows end before the song). A disc stage's chart has the same sections, unnamed.

A stage with phases names its sections after them and switches on the name:

```lua
local SPEED = { tunnel = 14, open = 34, rush = 62 }

function M.tick(self, ctx)
	local want = SPEED[ctx.section_name] or SPEED.tunnel
	self.speed = self.speed + (want - self.speed) * 0.03   -- ease into the phase's speed
	if ctx.turn == 1 then ... end                          -- player 1's solo
end
```

`init` can look ahead (the beat a named section starts on, the song's length) through `bust.stage.chart()`.

`tests/test_mod_stage.c` checks an authored chart's ticks, codes, names and tail, the alternate chart's default, and at every tick of a round that the section, its name, its beat and its turn as a script sees them are the chart's own table's. The debug stage (`engine/scripts/stages/debug/stage.bdat`) and the example mod (`engine/examples/rail_ride/stage.bdat`) are authored charts.
