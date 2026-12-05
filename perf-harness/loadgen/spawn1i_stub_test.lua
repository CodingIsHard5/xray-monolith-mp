-- stub test: flag off -> nothing; flag on -> every class gets exactly one line
local function run(flag, have)
  local lines, created = {}, {}
  local env = setmetatable({}, {__index=_G})
  env.printf = function(f, s) lines[#lines+1] = s end
  env.command_line = function() return flag and "x -eperf_spawn1i y" or "x" end
  local ini = {}
  function ini:section_exist(s) return have[s] ~= nil end
  function ini:line_exist(s,k) return have[s] ~= nil and have[s][k] ~= nil end
  function ini:r_string_ex(s,k) return have[s][k] end
  function ini:section_for_each(f) for s,_ in pairs(have) do if f(s) == true then return end end end
  env.system_ini = function() return ini end
  env.vector = function() local v={} function v:set(x,y,z) self.x,self.y,self.z=x,y,z return self end return v end
  env.level = { vertex_in_direction=function(lv,d,dist) return 77 end, vertex_position=function(v) return {x=1,y=2,z=3} end }
  local nid=100
  env.alife = function() return { create=function(self,sec,pos,lv,gv) nid=nid+1 created[#created+1]=sec return {id=nid} end } end
  local ab = { update=function() return "r" end }
  env.bind_stalker = { actor_binder = ab }
  local f = assert(loadfile(arg[1])); setfenv(f, env); f(); env.on_game_start()
  local host = { object = { id=function() return 0 end, level_vertex_id=function() return 5 end, game_vertex_id=function() return 6 end, position=function() return {x=0,y=0,z=0} end } }
  local other = { object = { id=function() return 9 end } }
  for i=1,3000 do assert(ab.update(host, 1) == "r"); ab.update(other, 1) end
  return lines, created
end
local M={class="x", visual="v", species="s", rank="1"}
local function mk(c,k) local t={class=c, visual="v"} if k=="m" then t.species="s" t.rank="1" else t.inv_name="n" t.cost="1" t.inv_weight="1" end return t end
local have = { bloodsucker_weak=mk("SM_BLOOD","m"), burer_weak=mk("SM_BURER","m"), wpn_val=mk("WP_VAL","i"), wpn_svu=mk("WRONG","i"),
  some_food=mk("S_FOOD","i"), rat_found=mk("SM_RAT","m"), detector_elite={class="DET_ELIT"} }
local l0, c0 = run(false, have); assert(#l0 == 0 and #c0 == 0, "flag off must do nothing")
local l1, c1 = run(true, have)
local made, miss, done = {}, {}, 0
for _, l in ipairs(l1) do
  local c = l:match("^%* SPAWN1I: class=(%S+) section=") if c then made[c] = l end
  local m = l:match("^%* SPAWN1I_MISS: class=(%S+)") if m then miss[m] = l end
  if l:match("^%* SPAWN1I_DONE: made=4 missed=25$") then done = done + 1 end
end
assert(made.SM_BLOOD and made.SM_BURER and made.WP_VAL, "listed")
assert(made.S_FOOD and made.S_FOOD:find("section=some_food") and made.S_FOOD:find("how=found"), "found item")
assert(miss.SM_RAT, "monster must not be looked up"); assert(miss.WP_SVU, "wrong class refused"); assert(miss.DET_ELIT, "no visual refused")
assert(done == 1, "done line: "..table.concat(l1,"\n")); assert(#c1 == 4)
print("stub ok", #l1, "lines")
