-- loadstate.lua: loadState(path) loads a raw save state made by make_state.lua. Call it from the first GPU::Vsync event
-- (the emulator must be running), never at -dofile time. Returns true when the state was handed to the core.
local ffi = require('ffi')
local M = {}
function M.loadState(path)
	local f = Support.File.open(path)
	local size = f:size()
	local buf = f:read(size)
	local slice = Support.File.createEmptySlice()
	slice.size = size
	ffi.copy(slice.mutable, buf.data, size)
	PCSX.loadSaveState(slice)
	return true
end
return M
