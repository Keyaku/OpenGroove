-- Custom stages (src/script/custom_stage.h, .claude/docs/engine/CONTENT.md "Custom stages"): by stage code, a stage whose mesh and
-- textures come from a glTF binary instead of the disc, e.g.
--
--   FRIE = { mesh = "custom/mystage.glb", unit = 1000, data = "custom/mystage.bdat", behaviours = { { script = "stages.spinning_spots", ... } } },
--
-- `data` is a .bdat layered over the stage's generated stages/<code>.bdat (.claude/docs/engine/CONTENT.md), e.g. [floor] tim = -1.
--
-- Paths are relative to this file. $BUST_CUSTOM_STAGES names another definitions file instead of this one.
return {}
