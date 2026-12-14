-- The Pet window (pet.lua) in pieces, so a plugin's window can be the pack's with its own part added (hs.Plugin
-- windows: dofile("lib/pet.lua") finds this one):
--   P.visible() -> shown, name    whether the window shows this frame (the stock PetInfoWindow and the Pet tile;
--                                 call it once a frame), and the pet's name (nil: no pet)
--   P.HINTS                       the pad hints for the stock parts
--   P.status(x0, width, name) -> y         the pet's HP, its target and the other pets, from the cursor down; on a
--                                 server with several pets (NMS), two or more, it lists them all instead (the
--                                 server's order: name, class, health, target for the focused pet); Y targets one.
--                                 Only P.window() (which sets `routing`) also lets A choose a pet (else A targets it) and adds a scope
--                                 row, so the command buttons go to the chosen pet alone or to all of them,
--                                 whichever pet is focused or targeted (GameConnection::pet_command_to); a plugin's
--                                 window calling these pieces gets the rows and the stock buttons, and does its own
--                                 commanding. A toggle button's ON is then the focused pet's, or what this window
--                                 last sent the chosen one.
--   P.commands(x0, y, width, name, settled) -> y   the stock command buttons under a "Commands" heading
--   P.buffs(rx0, y0, x1, y1)      the pet's buffs: icon, name, time left
--   P.window()                    the pack's window: status and commands on the left, buffs on the right; RB
--                                 opens the Buffs window (buffs.lua) on the pet's page, B there comes back here
local API = hs.UI
local T = dofile("lib/theme.lua")
local pad = dofile("lib/pad.lua")
local W = dofile("lib/window.lua")
local AS = dofile("lib/assign.lua")
local vitals = dofile("lib/vitals.lua")
local C = T.C

local P = {}
local PW = "PetInfoWindow"
P.WINDOW = PW
local BUTTONS = 14 -- Pet0_Button .. Pet13_Button
local BUFFS = 85   -- PetBuff0 .. PetBuff84
local BUFF_IDS = {}
for i = 0, BUFFS - 1 do BUFF_IDS[i] = "PetBuff" .. i end
P.HINTS = { { "a", "Command" }, { "x", "Assign" }, { "y", "Choose command" }, { "b", "Close" } }
-- The pack's own window adds RB: the Buffs window (buffs.lua) on the pet's page, to show, remove or block a buff.
local WINDOW_HINTS = { { "a", "Command" }, { "x", "Assign" }, { "y", "Choose command" }, { "rb", "Pet buffs" },
  { "b", "Close" } }

-- The main menu's Pet tile: shows the stock window if it is hidden (the pet window key's toggle), and opens this.
-- Set once, by the pack's own copy of this file: a plugin's Pet window that runs this file too would otherwise put its
-- own copy there, which runs as the plugin and stops working when it unloads (docs/plugins.md "Plugin windows").
GPSTATE.openPet = GPSTATE.openPet or function()
  if not API.windows.Shown(PW) then API.windows.Show(PW, true) end
  GPSTATE.petOpen = true
  return true
end

local was = { shown = false, pet = false }

-- The several pets (PetRow<N>_Gauge / _Target: the server's list of pets whose spawns are here, in its order).
local ROW_IDS, TARGET_IDS = { "PetRow0_Gauge", "PetRow1_Gauge", "PetRow2_Gauge" },
  { "PetRow0_Target", "PetRow1_Target", "PetRow2_Target" }
local TOGGLE = { sit = true, stop = true, regroup = true, taunt = true, hold = true, ghold = true, focus = true,
  spellhold = true }
local rows, nRows = {}, 0
local choice, scopeAll = 0, false -- the chosen row, and whether the buttons go to all pets
local routing = false -- P.window is drawing: the command buttons go to the chosen pet or all
local known = {} -- the toggles last sent to a pet that is not the focused one: known[name][word]

local function readRows()
  nRows = 0
  for i, id in ipairs(ROW_IDS) do
    if API.windows.ChildShown(PW, id) == true then
      local frac, name = API.windows.ChildGauge(PW, id)
      if frac then
        nRows = nRows + 1
        local _, focused, class = API.windows.ChildState(PW, id)
        local r = rows[nRows] or {}
        rows[nRows] = r
        r.id, r.index, r.fraction, r.name, r.focused, r.class = id, i - 1, frac, name, focused == true, class
        r.target = nil
        if API.windows.ChildShown(PW, TARGET_IDS[i]) == true then
          local _, tname = API.windows.ChildGauge(PW, TARGET_IDS[i])
          if tname and tname ~= "" then r.target = tname end
        end
      end
    end
  end
  local found = false
  for n = 1, nRows do found = found or rows[n].index == choice end
  if not found and nRows > 0 then choice = rows[1].index end
  return nRows >= 2
end

local function chosenRow()
  for n = 1, nRows do
    if rows[n].index == choice then return rows[n] end
  end
end

-- Whether a toggle shows ON for what the commands go to: the focused pet's (`stock`), or what was last sent here.
local function scopedLit(word, stock)
  if scopeAll then return stock == true end
  local r = chosenRow()
  if not r or r.focused then return stock == true end
  return known[r.name] ~= nil and known[r.name][word] == true
end

-- A command button's press with several pets. A toggle word goes as "<word> on" / "<word> off" (the state the button
-- is not showing), so every pet it goes to ends the same; follow and guard have no such words.
local function sendMulti(label, stock)
  local word = string.lower(label)
  if word == "none" or word == "target" then return end
  if scopeAll and word == "get lost" then return end -- dismisses a pet: not for all of them at once
  local base = word
  if TOGGLE[word] then
    local on = not scopedLit(word, stock)
    word = word .. (on and " on" or " off")
    for n = 1, nRows do
      local r = rows[n]
      if scopeAll or r.index == choice then
        known[r.name] = known[r.name] or {}
        known[r.name][base] = on
      end
    end
  end
  API.windows.ClickChild(PW, scopeAll and "PetRows" or ROW_IDS[choice + 1], "cmd:" .. word)
end

local function petName()
  local _, name, raw = API.character.Gauge(16)
  if raw == -1 or not name or name == "" then return nil end
  return name
end

function P.visible()
  local shown = W.shown(PW)
  local name = petName()
  -- the stock window shown again by its key or the EQ menu (not by a summon: the pet was there before)
  if shown and not was.shown and was.pet then GPSTATE.petOpen = true end
  was.shown, was.pet = shown, name ~= nil
  if not shown then
    GPSTATE.petOpen = false
    return false
  end
  return GPSTATE.petOpen == true, name
end

-- The several pets, from the cursor down, and the scope row.
local function pets(x0, leftW)
  local wx, wy = ui.GetWindowPos()
  local oy = select(2, ui.GetCursorScreenPos())
  local className = API.character.ClassName
  for n = 1, nRows do
    local r = rows[n]
    ui.SetCursorPos(x0 - wx, oy - wy)
    local clicked, focused, bx0, by0, bx1, by1 = T.button("##" .. r.id, "", leftW, T.px(62),
      { primary = routing and not scopeAll and r.index == choice }, pad)
    local tag = r.class and r.class > 0 and type(className) == "function" and className(r.class, true) or nil
    T.font(20)
    T.textIn(bx0 + T.px(18), by0 + T.px(4), bx0 + leftW * 0.45, by0 + T.px(32),
      T.fit(r.name .. (tag and ("  " .. tag) or ""), leftW * 0.4), r.focused and C.text or C.dim, 0)
    T.unfont()
    if r.target then
      T.font(16)
      T.draw(bx0 + T.px(18), by0 + T.px(36), T.fit("\xC2\xBB " .. r.target, leftW * 0.4), C.dim)
      T.unfont()
    end
    T.font(20)
    T.bar(bx0 + leftW * 0.47, by0 + T.px(16), bx1 - T.px(18), by0 + T.px(42), r.fraction, C.good, nil,
      string.format("%d%%", math.floor((r.fraction or 0) * 100 + 0.5)))
    T.unfont()
    if clicked then
      if routing then choice, scopeAll = r.index, false
      else API.windows.ClickChild(PW, r.id, "left") end -- (a plugin's window: as the other pets' gauges were)
    end
    if focused and W.pressed("y") then API.windows.ClickChild(PW, r.id, "left") end -- Y: target it
    oy = by1 + T.px(8)
  end
  if not routing then return oy end
  local gap = T.px(10)
  local half = (leftW - gap) / 2
  local chosen = chosenRow()
  ui.SetCursorPos(x0 - wx, oy - wy)
  local one = T.button("##petscopeone", T.fit("Chosen: " .. (chosen and chosen.name or "-"), half - T.px(30)), half,
    T.px(60), { primary = not scopeAll }, pad)
  ui.SameLine(0, gap)
  local all, _, _, _, _, ay1 = T.button("##petscopeall", "All pets", half, T.px(60), { primary = scopeAll }, pad)
  if one then scopeAll = false end
  if all then scopeAll = true end
  return ay1
end

function P.status(x0, leftW, name)
  local wx, wy = ui.GetWindowPos()
  if readRows() then return pets(x0, leftW) end
  local frac = API.character.Gauge(16)
  local mode = vitals.petMode()
  local readout = name and vitals.text(mode, 16) or ""
  local clicked, _, bx0, by0, bx1, by1 = T.button("##pethp", "", leftW, T.px(92), { disabled = name == nil }, pad)
  T.font(24)
  local readoutW = ui.CalcTextSize(readout)
  local label = T.fit(name or "No Pet", bx1 - bx0 - T.px(44) - readoutW)
  T.textIn(bx0 + T.px(18), by0 + T.px(6), bx1 - T.px(18), by0 + T.px(46), label, C.text, 0)
  T.textIn(bx0 + T.px(18), by0 + T.px(6), bx1 - T.px(18), by0 + T.px(46), readout, C.dim, 1)
  T.unfont()
  if name then T.bar(bx0 + T.px(18), by1 - T.px(34), bx1 - T.px(18), by1 - T.px(16), frac, C.good) end
  if clicked then API.windows.ClickChild(PW, "PetHPGauge", "left") end -- targets the pet
  local tfrac, tname, traw = API.character.Gauge(41)
  local ty = by1 + T.px(14)
  T.rect(x0, ty, x0 + leftW, ty + T.px(80), C.sunken, 1, T.px(12))
  T.font(18)
  T.draw(x0 + T.px(18), ty + T.px(8), "PET'S TARGET", C.dim)
  T.unfont()
  T.font(22)
  local hasTarget = name and traw ~= -1 and traw ~= -2 and tname and tname ~= ""
  T.draw(x0 + T.px(18), ty + T.px(32), hasTarget and T.fit(tname, leftW * 0.45) or "No Target", hasTarget and C.text or C.faint)
  T.unfont()
  if hasTarget and tfrac then T.bar(x0 + leftW * 0.5, ty + T.px(40), x0 + leftW - T.px(18), ty + T.px(58), tfrac, C.hp) end
  -- the other pets (Pet2HPGauge / Pet3HPGauge: shown only while the server has such a pet)
  local oy = ty + T.px(80)
  for i, id in ipairs({ "Pet2HPGauge", "Pet3HPGauge" }) do
    if API.windows.ChildShown(PW, id) == true then
      local ofrac, oname = API.windows.ChildGauge(PW, id)
      if ofrac then
        ui.SetCursorPos(x0 - wx, oy + T.px(10) - wy)
        local oc, _, ox0, oy0, ox1, oy1 = T.button("##" .. id, "", leftW, T.px(56), {}, pad)
        T.font(20)
        T.textIn(ox0 + T.px(18), oy0, ox0 + leftW * 0.45, oy1, T.fit(oname or "", leftW * 0.4), C.text, 0)
        T.bar(ox0 + leftW * 0.45, oy0 + T.px(17), ox1 - T.px(18), oy0 + T.px(39), ofrac, C.good,
          nil, vitals.text(mode, 16, i + 1))
        T.unfont()
        if oc then API.windows.ClickChild(PW, id, "left") end -- targets that pet
        oy = oy1
      end
    end
  end
  return oy
end

function P.commands(x0, y, leftW, name, settled, cols)
  local wx, wy = ui.GetWindowPos()
  local multi = readRows() and routing
  ui.SetCursorPos(x0 - wx, y - wy)
  T.heading("Commands", leftW)
  cols = cols or 3
  local gap = T.px(10)
  local bw = (leftW - (cols - 1) * gap) / cols
  local n = 0
  local bottom = y
  for i = 0, BUTTONS - 1 do
    local id = "Pet" .. i .. "_Button"
    local label = API.windows.Text(PW, id) or ""
    if label ~= "" and API.windows.ChildShown(PW, id) ~= false then
      if n % cols ~= 0 then ui.SameLine(0, gap) end
      n = n + 1
      local enabled, checked = API.windows.ChildState(PW, id)
      local stock = checked
      if multi and TOGGLE[string.lower(label)] then checked = scopedLit(string.lower(label), stock) end
      local none = label == "none"
      local text = none and "(none)" or (label:sub(1, 1):upper() .. label:sub(2))
      local c2, focused, cx0, cy0, cx1, cy1 = T.button("##" .. id, text, bw, T.px(76),
        { disabled = enabled == false or name == nil, primary = checked == true }, pad)
      bottom = cy1
      if checked then -- a state that is on (sit, follow, guard, taunt, ...)
        T.font(15)
        T.textIn(cx0, cy0 + T.px(4), cx1 - T.px(10), cy0 + T.px(24), "ON", C.onAccent, 1)
        T.unfont()
      end
      if c2 and settled then
        if multi then sendMulti(label, stock) else API.windows.ClickChild(PW, id, "left") end
      end
      -- X: the hot button the stock button's drag makes (it needs no pet, as the drag does not)
      if focused and enabled ~= false and W.pressed("x") then
        AS.start("Pet " .. label, function() return API.cursor.PickUp(PW, id) end, "Pet")
      end
      -- Y: the command the button holds (the stock button's right button: the game's menu of the commands the pet
      -- takes, then "none"), a "none" button's too
      if focused and W.pressed("y") then API.windows.ClickChild(PW, id, "rightdown") end
    end
  end
  return bottom
end

function P.buffs(rx0, y0, x1, y1)
  local wx, wy = ui.GetWindowPos()
  ui.SetCursorPos(rx0 - wx, y0 - wy)
  T.heading("Buffs", x1 - rx0)
  local _, by = ui.GetCursorScreenPos()
  local size = T.px(44)
  local rowH = size + T.px(10)
  local count = 0
  T.font(19)
  local _, th = ui.CalcTextSize("Ag")
  for i = 0, BUFFS - 1 do
    local spell, ms, bname = API.buffs.Slot(PW, BUFF_IDS[i])
    if spell then
      if by + rowH > y1 then break end
      count = count + 1
      local tex, u0, v0, u1, v1 = API.windows.ChildArt(PW, BUFF_IDS[i], "decal")
      T.rect(rx0 - 2, by - 2, rx0 + size + 2, by + size + 2, C.raised, 1, T.px(6))
      T.icon(tex, u0, v0, u1, v1, rx0, by, rx0 + size, by + size)
      local tx = rx0 + size + T.px(14)
      local time = (ms and ms > 0) and T.duration(ms / 1000) or ""
      local tw = ui.CalcTextSize(time)
      T.draw(tx, by + (size - th) / 2, T.fit(bname or "", x1 - tx - tw - T.px(20)))
      T.draw(x1 - tw, by + (size - th) / 2, time, (ms and ms > 0 and ms < 30000) and C.endurance or C.dim)
      by = by + rowH
    end
  end
  if count == 0 then T.draw(rx0, by, "No buffs.", C.faint) end
  T.unfont()
end

function P.window()
  local open, name = P.visible()
  if not open then return end
  if W.begin("Pet", { w = 1240, h = 860, title = "Pet", subtitle = name or "You have no pet.",
        hints = GPSTATE.openBuffs and WINDOW_HINTS or P.HINTS }) then
    local settled = AS.settled("Pet") -- (no A press just after the slot picker closed)
    local x0, y0, x1, y1 = W.area()
    local leftW = T.px(720)
    routing = true
    local oy = P.status(x0, leftW, name)
    P.commands(x0, oy + T.px(24), leftW, name, settled)
    routing = false
    P.buffs(x0 + leftW + T.px(40), y0, x1, y1)
    if W.pressed("rb") and GPSTATE.openBuffs then
      GPSTATE.petOpen = false -- (folded to the HUD bar while the Buffs window has the pad; its B reopens this)
      GPSTATE.openBuffs("pet", "pet")
    end
  end
  if W.finish() then GPSTATE.petOpen = false end
end

return P
