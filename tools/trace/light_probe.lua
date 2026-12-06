-- NOTE: a breakpoint callback returning false DELETES the breakpoint; return true to keep it (it does not pause).
-- light_probe.lua: log the GTE state before and after the light pass's cop2 ops (NCDT 0x8002e650 / 0x8002e6a4, NCDS 0x8002e6f8)
-- while a battle runs, to settle the lighting arithmetic against the real hardware model (.claude/docs/Rendering.md, "The light pass").
-- Boots the disc and taps Start through the menus (see select_probe.lua) until PROBE_START, then samples.
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/light_probe.lua
-- env: PROBE_START (frame to start sampling, 4600), PROBE_FRAMES (total, 5200), PROBE_OUT (/tmp/light_probe),
--      PROBE_MAX (samples per op, 4000), PROBE_TAP (240)
-- Output: <out>/light.csv, one line per op: op,pc,frame,D0..D31 before,C0..C31 before,D0..D31 after (hex).
local state = os.getenv('PROBE_STATE')   -- a state from make_state.lua: loaded on the first vsync, frames then count from 0
local limit = tonumber(os.getenv('PROBE_FRAMES')) or (state and 300 or 5200)
local startAt = tonumber(os.getenv('PROBE_START')) or (state and 5 or 4600)
local maxPer = tonumber(os.getenv('PROBE_MAX')) or 4000
local out = os.getenv('PROBE_OUT') or '/tmp/light_probe'
local tapEvery = tonumber(os.getenv('PROBE_TAP')) or 240
os.execute('mkdir -p ' .. out)
local csv = assert(io.open(out .. '/light.csv', 'w'))
local frames = 0
local pad = PCSX.SIO0.slots[1].pads[1]
local counts = {}
local pending = nil

local function dump(r)
	local t = {}
	for i = 0, 31 do t[#t + 1] = string.format('%08x', r.CP2D.r[i]) end
	return table.concat(t, ' ')
end
local function dumpC(r)
	local t = {}
	for i = 0, 31 do t[#t + 1] = string.format('%08x', r.CP2C.r[i]) end
	return table.concat(t, ' ')
end

package.path = package.path .. ';' .. (os.getenv('PROBE_LUADIR') or 'tools/trace') .. '/?.lua'
local ops = { [0x8002e650] = 'NCDT', [0x8002e6a4] = 'NCDT2', [0x8002e6f8] = 'NCDS' }
for addr, name in pairs(ops) do
	PCSX.addBreakpoint(addr, 'Exec', 4, name, function()
		if frames < startAt then return true end
		counts[name] = (counts[name] or 0) + 1
		if counts[name] > maxPer then return true end
		local r = PCSX.getRegisters()
		pending = string.format('%s,%08x,%d,%s,%s', name, addr, frames, dump(r), dumpC(r))
		return true
	end)
	PCSX.addBreakpoint(addr + 4, 'Exec', 4, name .. '-post', function()
		if pending then
			csv:write(pending, ',', dump(PCSX.getRegisters()), '\n')
			pending = nil
		end
		return true
	end)
end

local loaded = false
PCSX.Events.createEventListener('GPU::Vsync', function()
	if state and not loaded then
		loaded = true
		require('loadstate')
		PCSX.log('loading state ' .. state)
		package.loaded.loadstate.loadState(state)
		PCSX.log('state loaded')
		frames = 0
		return
	end
	frames = frames + 1
	if frames >= startAt - 5 and frames % 5 == 0 then PCSX.log(string.format('PROGRESS f=%d t=%d ncdt=%d ncds=%d', frames, os.time(), counts['NCDT'] or 0, counts['NCDS'] or 0)) end
	if frames == startAt - 5 and not state then pcall(function() PCSX.settings.emulator.Debug.Debug = true end) end   -- boot fast, debug later
	if state and frames % 20 == 0 then PCSX.log(string.format('probe frame %d pc=%08x', frames, PCSX.getRegisters().pc)) end
	if not state then
		if frames % tapEvery == 1 then pad.setOverride(3) end
		if frames % tapEvery == 6 then pad.clearOverride(3) end
	end
	if frames >= limit then
		csv:close()
		local f = io.open(out .. '/counts.txt', 'w')
		for k, v in pairs(counts) do f:write(k, ' ', v, '\n') end
		f:close()
		PCSX.quit(0)
	end
end)
