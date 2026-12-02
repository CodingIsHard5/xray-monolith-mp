-- Desk test for zz_eperf_luaprof.script (EnginePerf). Run: lua5.1 luaprof_desk_stub.lua zz_eperf_luaprof.script
-- Emulates this build's printf (fills only %s, by position; 1d's real server log shows exactly that) and just enough of
-- the game's globals to run 2000 stalker binder updates over about 26 s of game time. Prints the overlay's lines.
-- Known counts built in: 1 squad update per binder update; a target scan every 10th squad update, where the first form
-- returns nil 2 times in 3, so c_scan2 == c_scan1_nil; db.actor.afterFirstUpdate is set at squad update 900.
local out = {}
function printf(fmt, ...)
	local a, i = {...}, 0
	local s = string.gsub(fmt, "%%s", function() i = i + 1 return tostring(a[i]) end)
	out[#out + 1] = s
end
function command_line() return "x.exe -coop_svprof -coop_luaprof" end
local now = 0
function time_global() return now end
function profile_timer()
	local t = { acc = 0, st = nil }
	function t:start() self.st = os.clock() end
	function t:stop() self.acc = self.acc + (os.clock() - self.st) * 1e6 self.st = nil end
	function t:time() return self.acc end
	return t
end
local function busy(n) local x = 0 for i = 1, n do x = x + i end return x end
xr_sound = { update = function(id) return busy(2000) end }
xr_meet = { process_npc_usability = function() return busy(500) end }
state_mgr = { state_manager = { update = function(self) return busy(4000) end } }
db = { actor = {} }
simulation_objects = { get_server_entity = function(id) return busy(800) end }
local scans = 0
sim_board = { simulation_board = { get_squad_target = function(self, squad, a, b)
	busy(3000)
	if b == true then return nil end
	scans = scans + 1
	if scans % 3 == 0 then return {} end
	return nil
end } }
local SQ = {}
SQ.refresh = function(self) return busy(200) end
SQ.check_online_status = function(self) return busy(100) end
SQ.generic_update = function(self)
	simulation_objects.get_server_entity(5)
	if self.n % 10 == 0 then
		local B = sim_board.simulation_board
		local t = B.get_squad_target(B, self) or B.get_squad_target(B, self, false, true)
	end
end
SQ.update = function(self)
	self.n = self.n + 1
	SQ.refresh(self) SQ.check_online_status(self) SendScriptCallback("squad_on_update", self) SQ.generic_update(self)
end
sim_squad_scripted = { sim_squad_scripted = SQ }
local sq = { n = 0 }
xr_motivator = { motivator_binder = { update = function(self, d)
	sq.__lock = (sq.n > 1500) or nil
	sim_squad_scripted.sim_squad_scripted.update(sq)
	if sq.n == 900 then db.actor.afterFirstUpdate = true end
	xr_sound.update(1) xr_meet.process_npc_usability() state_mgr.state_manager.update({})
	SendScriptCallback("npc_on_update", self) SendScriptCallback("other", self)
	return 42
end } }
function SendScriptCallback(name, ...) return busy(300) end
dofile(arg[1])
on_game_start()
simulation_objects.get_server_entity(1) -- outside any squad update: must not be timed or counted
local mb = xr_motivator.motivator_binder
for k = 1, 2000 do
	now = now + 13
	assert(mb.update({}, 13) == 42)
end
for _, l in ipairs(out) do print(l) end
