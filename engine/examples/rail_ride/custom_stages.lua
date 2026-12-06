-- The mod's stages (.claude/docs/engine/STAGES.md "A stage of its own"). Every mod's custom_stages.lua is read; a path here is
-- relative to this file, a `script` is a module on the scripts' path (this mod's directory first).
local set = require("stages.rail.set")

return {
	RAIL = {
		name = "RAIL RIDE",
		data = "stage.bdat",
		music = "@chart",   -- or a FLAC / WAV beside this file, its tempo and first beat in stage.bdat's [chart]
		geometry = function(bust) return set.geometry() end,
		camera = { { records = set.intro() } },
		behaviours = {
			{ script = "stages.rail.show", cart = set.CART, balls = set.BALLS, tracks = set.TRACKS, half = set.HALF },
		},
	},
}
