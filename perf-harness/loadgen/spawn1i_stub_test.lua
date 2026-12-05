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
  local hostobj = { id=function() return 0 end, level_vertex_id=function() return 5 end, game_vertex_id=function() return 6 end, position=function() return {x=0,y=0,z=0} end }
  local now, calls, present = 0, {}, false
  env.time_global = function() return now end
  env.level.object_by_id = function(id) if present and id == 0 then return hostobj end return nil end
  env.db = { actor = { id=function() return 9 end } }   -- a joined player's actor: must never be used
  env.AddUniqueCall = function(f) calls[#calls+1] = f end
  local ab = { update=function() return "r" end }
  env.bind_stalker = { actor_binder = ab }
  local f = assert(loadfile(arg[1])); setfenv(f, env); f(); env.on_game_start()
  assert(ab.update(nil, 1) == "r", "the actor update must be left alone")
  if not flag then assert(#calls == 0, "flag off registers nothing") return lines, created end
  assert(#calls == 1)
  for i=1,200 do now = now + 16; assert(calls[1]() == false) end   -- no host actor yet: nothing happens
  assert(#lines == 1 and #created == 0, "must wait for the host actor")
  present = true
  local removed, first_at = false, nil
  for i=1,4000 do
    now = now + 16
    local r = calls[1]()
    if #created > 0 and not first_at then first_at = now end
    if r == true then removed = true break end
  end
  assert(removed, "call must remove itself after DONE")
  assert(first_at and first_at - (200*16) >= 10000, "first spawn at least 10 s after the host actor is seen")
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
  if l:match("^%* SPAWN1I_DONE: made=2 missed=17$") then done = done + 1 end
end
assert(made.WP_VAL, "listed")
for c,_ in pairs(made) do assert(c:sub(1,3) ~= "SM_", "v3 must never spawn a monster") end
for c,_ in pairs(miss) do assert(c:sub(1,3) ~= "SM_", "v3 must not even try a monster") end
assert(made.S_FOOD and made.S_FOOD:find("section=some_food") and made.S_FOOD:find("how=found"), "found item")
assert(miss.WP_SVU, "wrong class refused"); assert(miss.DET_ELIT, "no visual refused")
assert(done == 1, "done line: "..table.concat(l1,"\n")); assert(#c1 == 2)
print("stub ok", #l1, "lines")
