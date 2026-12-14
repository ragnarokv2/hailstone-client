-- The Pet window (pet.lua) as a library, so a plugin's window can be the pack's with its own part added
-- (hs.Plugin windows: dofile("lib/pet.lua") finds this one). pet.window(opts) draws the whole window; opts (all
-- optional):
--   extra = { height = function(s) ... end, draw = function(x, y, w, s) ... end }: drawn between the pets' health
--     and the command buttons; height is unscaled (the window's size), draw returns the y below it
--   width = the window's stock width (unscaled; 240); a Unit Frame Manager layout supplies its own width
--   fold = "<setting key>": the command buttons fold under a "Pet commands" header the player opens and closes
--     (kept in the UI settings under that key; folded at first)
-- On a server with several pets (NMS) the window lists them all (PetRow<N>_Gauge / _Target, in the server's order:
-- name, class, health, target for the focused pet) above opts.extra, whether it has one or not; Shift + click targets
-- one. Without opts.extra a plain click chooses a pet and the command buttons go to the chosen pet alone, or to all of
-- them ("All pets"), whichever pet is focused or targeted and whatever the player has targeted
-- (GameConnection::pet_command_to); with one, the plugin's part does the commanding. A toggle button's lit state is the focused
-- pet's, or what this window last sent the chosen one. Shift + click on a pet targets it.
-- Right-click a buff for Spell Info, Add to Blocked Pet Spells or Remove when the buff can be clicked off; Alt +
-- left click for Spell Info.
local API = hs.UI
local hud = dofile("lib/hud.lua")
local buffmenu = dofile("lib/buffmenu.lua")
local vitals = dofile("lib/vitals.lua")
local T = hud.T
local C = T.color
local M = {}
M.WINDOW = "PetInfoWindow"
local WINDOW = M.WINDOW
local MANAGED = "Pet"
local MENU = { block = "pet" } -- (the pet's buffs: the Blocked Pet Buffs window)
local BUTTONS, PER_ROW = 14, 4
local MAX_BUFFS = 85
local ICON, BUFF_COLUMNS, BUFF_GAP = 22, 9, 3
local BUTTON_H, BUTTON_GAP = 24, 4
local FOLD_H = 22
local HP_DISPLAY = "pet.hpDisplay"
local READOUT_H = 16
local HEADING_H = 22
local DRAG = "Drag onto an action bar to make a hot button"
local CHOOSE = "Right-click to choose its command"
local FOLD_OPEN, FOLD_CLOSED = "\xE2\x96\xBE Pet commands", "\xE2\x96\xB8 Pet commands"

-- The children's names, made once, and each one's hit box id.
local BUTTON_IDS, BUFF_IDS, HIT = {}, {}, {}
for i = 0, BUTTONS - 1 do BUTTON_IDS[i + 1] = "Pet" .. i .. "_Button" end
for i = 0, MAX_BUFFS - 1 do BUFF_IDS[i + 1] = "PetBuff" .. i end
local OTHER_IDS = { "Pet2HPGauge", "Pet3HPGauge" }
local ROW_IDS, ROW_TARGET_IDS = {}, {}
for i = 0, 2 do
  ROW_IDS[i + 1] = "PetRow" .. i .. "_Gauge"
  ROW_TARGET_IDS[i + 1] = "PetRow" .. i .. "_Target"
end
for _, list in ipairs({ BUTTON_IDS, BUFF_IDS, OTHER_IDS, ROW_IDS }) do
  for _, id in ipairs(list) do HIT[id] = "##" .. id end
end

-- The window's contents this frame (gather, run only while the window is drawn), in tables kept from frame to frame:
-- the first n of each list are this frame's.
local buttons, buffs, others = {}, {}, {}
local buffSlots = {} -- by native slot, including filtered effects, so Slot can reuse the saved name
local nButtons, nBuffs, nOthers = 0, 0, 0
local rows, nRows = {}, 0 -- the server's pets in its order (several-pets section)
local listed = false      -- the pets are listed (two or more)
local multi = false       -- ... and the command buttons go to the chosen pet or all (no opts.extra)
local choice, scopeAll = 0, false -- the chosen row (PetRow<choice>), and whether the buttons go to all pets
local known = {}          -- the toggles last sent to a pet that is not the focused one: known[name][word]
local ROW_H, SCOPE_H = 38, 26
local main = { id = "health", hpText = { font = T.font.tiny }, child = "PetHPGauge", hit = "##pethp", tint = C.pet }
local target = { id = "petTarget", tint = C.hp }
local bars = { main, target }
local otherPets = {}
for i, id in ipairs(OTHER_IDS) do
  local pet = { id = "health", child = id, hit = HIT[id], hpText = { font = T.font.tiny }, prefix = "pet.extra" .. i,
    tint = C.pet,
    stockBar = "pet." .. id }
  pet.entries = { pet }
  otherPets[i] = pet
end
local UF, cfg, opts
local NO_OPTS = {}
local mainRead = false
local othersHeight = 0

local function entry(list, n)
  local e = list[n]
  if not e then
    e = {}
    list[n] = e
  end
  return e
end

local function read_main()
  local raw
  main.fraction, main.name, raw = API.character.Gauge(16)
  main.present = raw ~= nil and raw ~= -1
  mainRead = true
end

local function read_exact(pet, index)
  local current, maximum
  if UF.Exact(cfg, "health") and type(API.character.GaugeValues) == "function" then
    current, maximum = API.character.GaugeValues(16, index)
  end
  pet.current, pet.maximum = current, maximum
end

local function read_target()
  local fraction, name, raw = API.character.Gauge(41)
  local hasTarget = raw ~= nil and raw >= 0
  target.fraction = hasTarget and fraction or nil
  if not hasTarget or name == "" then name = nil end
  if target.name ~= name then
    target.name = name
    target.caption = name and ("\xC2\xBB " .. name) or nil
  end
end

local function gather()
  nButtons, nBuffs, nOthers = 0, 0, 0
  othersHeight = 0
  if not mainRead then read_main() end
  local mode
  if cfg then
    if not main.present then main.fraction = nil end
    if main.present then read_exact(main, 1) else main.current, main.maximum = nil, nil end
    if cfg.showPetTarget then read_target() else target.fraction, target.name, target.caption = nil, nil, nil end
  else
    mode = vitals.Mode(HP_DISPLAY, "percent")
    main.hpText.text, main.hpText.right = nil, nil
    if main.present then main.hpText.text, main.hpText.right = vitals.Read(mode, 16, main.fraction) end
  end
  if not cfg or cfg.showPetCommands then
    for i = 1, BUTTONS do
      local id = BUTTON_IDS[i]
      local text = API.windows.Text(WINDOW, id)
      if text and text ~= "" and API.windows.ChildShown(WINDOW, id) ~= false then
        nButtons = nButtons + 1
        local b = entry(buttons, nButtons)
        b.id, b.text = id, text
      end
    end
  end
  if not cfg or (cfg.showAuras and (cfg.showBuffs or cfg.showDebuffs)) then
    for i = 1, MAX_BUFFS do
      local id = BUFF_IDS[i]
      local b = buffSlots[i]
      local spell, ms, name, good, _, pet, slot = API.buffs.Slot(WINDOW, id, false, true, nil, b and b.name)
      if spell then
        b = b or entry(buffSlots, i)
        b.id, b.spell, b.ms, b.name, b.good = id, spell, ms, name, good
        b.pet, b.slot = pet, slot
        if not cfg or (good and cfg.showBuffs) or (not good and cfg.showDebuffs) then
          nBuffs = nBuffs + 1
          buffs[nBuffs] = b
        end
      end
    end
  end
  nRows = 0
  for i, id in ipairs(ROW_IDS) do
    if API.windows.ChildShown(WINDOW, id) == true then
      local frac, name = API.windows.ChildGauge(WINDOW, id)
      if frac then
        nRows = nRows + 1
        local r = entry(rows, nRows)
        local _, focused, class = API.windows.ChildState(WINDOW, id)
        r.id, r.index, r.fraction, r.name, r.focused, r.class = id, i - 1, frac, name, focused == true, class
        r.target, r.targetFraction = nil, nil
        if API.windows.ChildShown(WINDOW, ROW_TARGET_IDS[i]) == true then
          local tf, tname = API.windows.ChildGauge(WINDOW, ROW_TARGET_IDS[i])
          if tname and tname ~= "" then r.target, r.targetFraction = tname, tf end
        end
      end
    end
  end
  listed = nRows >= 2 and (not cfg or cfg.showOtherPets)
  multi = listed and not opts.extra
  if listed then
    local found
    for n = 1, nRows do found = found or rows[n].index == choice end
    if not found then choice = rows[1].index end
  end
  if (not cfg or cfg.showOtherPets) and not listed then
    for i, id in ipairs(OTHER_IDS) do
      if API.windows.ChildShown(WINDOW, id) == true then
        local frac, name = API.windows.ChildGauge(WINDOW, id)
        if frac then
          nOthers = nOthers + 1
          local o = otherPets[i]
          others[nOthers] = o
          o.fraction, o.name = frac, name
          if cfg then
            read_exact(o, i + 1)
          else
            o.hpText.text, o.hpText.right = vitals.Read(mode, 16, frac, i + 1)
            othersHeight = othersHeight + 18 + (o.hpText.text and READOUT_H or 0)
          end
        end
      end
    end
  end
end

-- A command button's tool tip, by its words (made once for each).
local tooltips = {}
local function tooltip(text)
  local t = tooltips[text]
  if not t then
    t = text .. "\n" .. DRAG .. "\n" .. CHOOSE
    tooltips[text] = t
  end
  return t
end

-- The several-pets section's commands. A toggle word is sent as "<word> on" or "<word> off" (the state its button
-- is not showing), so one press leaves every pet it goes to the same; follow and guard have no such words.
local TOGGLE = { sit = true, stop = true, regroup = true, taunt = true, hold = true, ghold = true, focus = true,
  spellhold = true }

local function chosen_row()
  for n = 1, nRows do
    if rows[n].index == choice then return rows[n] end
  end
end

-- Whether a toggle button shows lit for what the commands now go to: the focused pet's state is the window's
-- (`stock`); another chosen pet's is what was last sent to it here.
local function scoped_lit(word, stock)
  if scopeAll then return stock == true end
  local r = chosen_row()
  if not r or r.focused then return stock == true end
  return known[r.name] ~= nil and known[r.name][word] == true
end

local function send_multi(b, stock)
  local word = string.lower(b.text)
  if word == "none" or word == "target" then return end
  if scopeAll and word == "get lost" then return end -- dismisses a pet: not for all of them at once
  local base = word
  if TOGGLE[word] then
    local on = not scoped_lit(word, stock)
    word = word .. (on and " on" or " off")
    for n = 1, nRows do
      local r = rows[n]
      if scopeAll or r.index == choice then
        local t = known[r.name] or {}
        known[r.name] = t
        t[base] = on
      end
    end
  end
  API.windows.ClickChild(WINDOW, scopeAll and "PetRows" or ROW_IDS[choice + 1], "cmd:" .. word)
end

local ICON_OPTS = { radius = 4 }
local buttonOpts = {} -- (T.Button's options, filled for each button: T.Button keeps nothing of them)

local function draw_buttons(x, by, w, pad, s, columns)
  local gap = BUTTON_GAP * s
  local bw = (w - 2 * pad - (columns - 1) * gap) / columns
  for k = 1, nButtons do
    local b = buttons[k]
    local col, row = (k - 1) % columns, (k - 1) // columns
    local bx = x + pad + col * (bw + gap)
    local byy = by + row * (BUTTON_H + BUTTON_GAP) * s
    local enabled, checked = API.windows.ChildState(WINDOW, b.id)
    if multi and TOGGLE[string.lower(b.text)] then checked = scoped_lit(string.lower(b.text), checked) end
    local on = enabled ~= false
    buttonOpts.primary, buttonOpts.enabled = checked == true, on
    buttonOpts.tooltip = on and tooltip(b.text) or CHOOSE
    local clicked = T.Button(HIT[b.id], bx, byy, bx + bw, byy + BUTTON_H * s, s, b.text, buttonOpts)
    -- the right button (a "none" button's too) picks the command the button holds: the game's menu of the
    -- commands the pet takes
    if ui.IsItemClicked(ui.Mouse.Right) then API.windows.ClickChild(WINDOW, b.id, "rightdown") end
    -- a drag makes the command's hot button ("Pet <command>"), as the stock window's does
    local dragged = on and T.DragFrom(WINDOW, b.id)
    if clicked and not dragged then
      if multi then send_multi(b, select(2, API.windows.ChildState(WINDOW, b.id)))
      else API.windows.ClickChild(WINDOW, b.id, "left") end
    end
  end
end

-- The command grid keeps its native indices while its columns and fold only change its layout.
local showCommands, open, commandColumns, commandsHeight
local function draw_commands(x, by, w, pad, s)
  if not showCommands then return by end
  if opts.fold then
    T.Text(x + pad, by + 2 * s, open and FOLD_OPEN or FOLD_CLOSED, C.muted, T.font.tiny)
    if T.Hit("##petfold", x + pad, by, x + w - pad, by + (FOLD_H - 4) * s) then
      open = not open
      ui.SetSetting(opts.fold, open)
    end
    by = by + FOLD_H * s
  end
  if open then
    draw_buttons(x, by, w, pad, s, commandColumns)
    by = by + commandsHeight * s
  end
  return by
end

local function draw_buffs(x, y, icon, gap, columns, s)
  local size, step = icon * s, (icon + gap) * s
  local tooltips = not cfg or cfg.showAuraTooltips
  local times = cfg and cfg.showAuraTimes
  local bottom = cfg and ui.GetIO().height
  for k = 1, nBuffs do
    local b = buffs[k]
    local ix = x + ((k - 1) % columns) * step
    local yy = y + ((k - 1) // columns) * step
    if bottom and yy >= bottom then break end
    local tex, u0, v0, u1, v1 = API.windows.ChildArt(WINDOW, b.id, "decal")
    if type(tex) ~= "userdata" then tex = nil end
    T.Icon(ix, yy, size, s, tex, u0, v0, u1, v1, b.good and C.good or C.bad, ICON_OPTS)
    T.Hit(HIT[b.id], ix, yy, ix + size, yy + size, false)
    if tooltips and ui.IsItemHovered() then
      ui.SetTooltip(b.name .. "\n" .. T.LongDuration(b.ms) .. "\n" .. buffmenu.Hint(MENU, b))
    end
    if ui.IsItemClicked(ui.Mouse.Left) and ui.GetIO().alt then
      buffmenu.Inspect(b)
    elseif ui.IsItemClicked(ui.Mouse.Right) and not ui.GetIO().alt then
      buffmenu.Open(WINDOW, b, MENU)
      T.TakeRightClick()
    end
    if times and b.ms and b.ms >= 0 and b.ms < 60000 then
      local seconds = math.floor(b.ms / 1000)
      if b.seconds ~= seconds then b.seconds, b.duration = seconds, T.Duration(b.ms) end
      T.Text(ix + size / 2, yy + size - 9 * s, b.duration, C.text, T.font.tiny, "center")
    end
  end
  buffmenu.Draw(WINDOW)
end

-- The several-pets section, drawn in place of the other pets' bars, and above a plugin's `extra` when it has one.
local SCOPE_TIP = "The command buttons go to the chosen pet alone, or to all of your pets"
local MULTI = {}
function MULTI.height() return 6 + nRows * ROW_H + (multi and SCOPE_H + 4 or 0) end
function MULTI.draw(x, y, w, s)
  local pad = 9 * s
  y = y + 6 * s
  local className = API.character.ClassName
  for n = 1, nRows do
    local r = rows[n]
    local top = y + (n - 1) * ROW_H * s
    local chosen = multi and not scopeAll and r.index == choice
    if chosen or (multi and scopeAll) then
      local a = chosen and 0.16 or 0.07
      ui.DrawRectFilled(x + pad - 3 * s, top, x + w - pad + 3 * s, top + (ROW_H - 2) * s, C.accent[1], C.accent[2],
        C.accent[3], a, 5 * s)
    end
    local tag = r.class and r.class > 0 and type(className) == "function" and className(r.class, true) or nil
    local right = string.format("%s%d%%", tag and (tag .. "  ") or "", math.floor((r.fraction or 0) * 100 + 0.5))
    T.Text(x + w - pad, top + 2 * s, right, C.muted, T.font.tiny, "right")
    T.Text(x + pad, top + 1 * s, T.Fit(r.name, w * 0.55, T.font.small), r.focused and C.text or C.muted, T.font.small)
    T.Bar("pet.row" .. n, x + pad, top + 17 * s, x + w - pad, top + 25 * s, s, r.fraction, C.pet)
    if r.target then
      T.Text(x + pad, top + 26 * s, "\xC2\xBB " .. T.Fit(r.target, w * 0.6, T.font.tiny), C.muted, T.font.tiny)
      if r.targetFraction then
        T.Bar("pet.rowt" .. n, x + w * 0.6, top + 29 * s, x + w - pad, top + 33 * s, s, r.targetFraction, C.hp)
      end
    end
    if T.Hit(HIT[r.id], x + pad, top, x + w - pad, top + (ROW_H - 2) * s) then
      if ui.GetIO().shift then API.windows.ClickChild(WINDOW, r.id, "left") -- targets it
      elseif multi then choice, scopeAll = r.index, false end
    end
    if ui.IsItemHovered() then
      ui.SetTooltip(r.name .. (multi and "\nClick: send the commands to this pet" or "") .. "\nShift + click: target it")
    end
  end
  y = y + nRows * ROW_H * s
  if not multi then return y end
  local half = (w - 2 * pad - 4 * s) / 2
  local chosen = chosen_row()
  local label = T.Fit("Chosen: " .. (chosen and chosen.name or "-"), half - 8 * s, T.font.small)
  if T.Button("##petscopeone", x + pad, y, x + pad + half, y + (SCOPE_H - 2) * s, s, label,
      { primary = not scopeAll, tooltip = SCOPE_TIP }) then scopeAll = false end
  if T.Button("##petscopeall", x + pad + half + 4 * s, y, x + w - pad, y + (SCOPE_H - 2) * s, s, "All pets",
      { primary = scopeAll, tooltip = SCOPE_TIP .. ". Get lost is not sent to all." }) then scopeAll = true end
  return y + (SCOPE_H + 4) * s
end
-- The section above a plugin's own part: one block of the two heights and drawings.
local WITH_EXTRA = {}
function WITH_EXTRA.height(s) return MULTI.height(s) + opts.extra.height(s) end
function WITH_EXTRA.draw(x, y, w, s) return opts.extra.draw(x, MULTI.draw(x, y, w, s), w, s) end
local function extra_part()
  if not listed then return opts.extra end
  return opts.extra and WITH_EXTRA or MULTI
end

local function layout_pet(pet, entries, width, secondary)
  pet.layout = UF.LiveLayout(cfg, entries, width, pet.layout)
  pet.displayName = pet.name and pet.name ~= "" and pet.name or "No pet"
  pet.headline = UF.NameText(cfg, pet.displayName, pet.layout.rects.health)
  local hp = pet.layout.rects.health and UF.HeaderText(cfg, pet)
  local other = secondary and pet.layout.rects[secondary.id] and UF.HeaderText(cfg, secondary)
  if hp ~= pet.hpCaption or other ~= pet.secondaryCaption then
    pet.hpCaption, pet.secondaryCaption = hp, other
    pet.caption = hp and other and (hp .. "  ·  " .. other) or hp or other
  end
  pet.heading = cfg.showHeader and (pet.headline or pet.caption) and HEADING_H or 0
  return pet.heading + pet.layout.height
end

local g = {}
local function custom_size()
  local innerWidth = math.max(1, cfg.width - 2 * cfg.padding)
  local dock = cfg.auraPlace
  local side = dock == "Left" or dock == "Right"
  local gap = cfg.gap
  local limit = side and math.max(1, innerWidth / 3) or innerWidth
  local icon = math.min(cfg.auraSize, limit)
  local step = icon + cfg.auraGap
  local columns = math.max(1, math.min(cfg.auraColumns, nBuffs, math.floor((limit + cfg.auraGap) / step)))
  local auraWidth = nBuffs > 0 and columns * step - cfg.auraGap or 0
  local auraHeight = nBuffs > 0 and math.ceil(nBuffs / columns) * step - cfg.auraGap or 0
  local auraSpace = auraHeight > 0 and gap or 0
  local statsWidth = math.max(1, innerWidth - (side and auraWidth + auraSpace or 0))
  local height = layout_pet(main, bars, statsWidth, target)
  g.targetLine = cfg.showPetTargetName and main.layout.rects.petTarget and target.caption or nil
  if g.targetLine then height = height + READOUT_H end
  for n = 1, nOthers do
    local pet = others[n]
    local petHeight = layout_pet(pet, pet.entries, statsWidth)
    if petHeight > 0 then
      if height > 0 then height = height + gap end
      pet.top = height
      height = height + petHeight
    else
      pet.top = nil
    end
  end
  g.auraSize, g.columns, g.statsWidth = icon, columns, statsWidth
  g.statsX, g.statsY, g.auraX, g.auraSpace = 0, 0, 0, auraSpace
  if dock == "Left" then g.statsX = auraWidth + auraSpace end
  if dock == "Right" then g.auraX = statsWidth + auraSpace end
  if dock == "Above" then g.statsY = auraHeight + auraSpace end
  if side then height = math.max(height, auraHeight)
  elseif dock == "Above" then height = height + g.statsY end
  g.extraY = height
  local part = extra_part()
  if part then height = height + part.height(1) end
  g.commandSpace = (open and commandsHeight > 0 or showCommands and opts.fold) and height > 0 and gap or 0
  height = height + g.commandSpace + (open and commandsHeight or 0) + (showCommands and opts.fold and FOLD_H or 0)
  if dock == "Below" then
    height = height + auraHeight + auraSpace
  end
  return cfg.width, math.max(32, height + 2 * cfg.padding)
end

-- (hud.Window asks for the size only while the window is drawn: the contents are read then)
local function size()
  gather()
  showCommands = not cfg or cfg.showPetCommands
  open = showCommands and (not opts.fold or ui.GetSetting(opts.fold, "0") == "1")
  commandColumns = cfg and cfg.petCommandColumns or PER_ROW
  commandsHeight = math.ceil(nButtons / commandColumns) * (BUTTON_H + BUTTON_GAP)
  if cfg then return custom_size() end
  local buffRows = math.ceil(nBuffs / BUFF_COLUMNS)
  local extra = extra_part()
  local hb = open and commandsHeight or 0
  if opts.fold then hb = hb + FOLD_H end
  local mainExtra = main.hpText.text and READOUT_H - 10 or 0
  return opts.width or 240, 70 + mainExtra + othersHeight + hb + (extra and extra.height(1) or 0)
    + (buffRows > 0 and buffRows * (ICON + BUFF_GAP) + 6 or 0)
end

local function stock_body(x, y, w, s)
  local extra = extra_part()
  local pad = 9 * s
  local _, th = T.TextSize("Ag", T.font.small)
  local percent = not main.hpText.text and main.hpText.right
  local pctWidth = percent and T.TextSize(percent, T.font.small) + 6 * s or 0
  local name = T.Fit(main.present and main.name or "No pet", w - 2 * pad - pctWidth, T.font.small)
  T.Text(x + pad, y + pad - 2 * s, name, main.present and C.text or C.muted, T.font.small)
  if percent then T.Text(x + w - pad, y + pad - 2 * s, percent, C.muted, T.font.small, "right") end
  local by = y + pad + th + 2 * s
  local hpHeight = (main.hpText.text and READOUT_H or 10) * s
  T.Bar("pet.hp", x + pad, by, x + w - pad, by + hpHeight, s, main.present and main.fraction or nil,
    C.pet, main.hpText.text and main.hpText or nil)
  if T.Hit(main.hit, x + pad, by, x + w - pad, by + hpHeight) then API.windows.ClickChild(WINDOW, main.child, "left") end
  by = by + hpHeight + 4 * s
  local tf, tname, traw = API.character.Gauge(41)
  local ttext = (traw ~= nil and traw ~= -1 and tname and tname ~= "") and tname or "No target"
  T.Text(x + pad, by, "\xC2\xBB " .. T.Fit(ttext, w * 0.55, T.font.tiny), C.muted, T.font.tiny)
  T.Bar("pet.target", x + w * 0.6, by + 4 * s, x + w - pad, by + 9 * s, s, (traw ~= -1) and tf or nil, C.hp)
  by = by + 18 * s
  -- the other pets
  for n = 1, nOthers do
    local o = others[n]
    local hasValue = o.hpText.text ~= nil
    local nameWidth = hasValue and w - 2 * pad or w * 0.45
    T.Text(x + pad, by, T.Fit(o.name, nameWidth, T.font.tiny), C.muted, T.font.tiny)
    if hasValue then
      local barY = by + 14 * s
      T.Bar(o.stockBar, x + pad, barY, x + w - pad, barY + READOUT_H * s, s, o.fraction, C.pet, o.hpText)
    else
      if o.hpText.right then T.Text(x + w * 0.6 - 3 * s, by, o.hpText.right, C.muted, T.font.tiny, "right") end
      T.Bar(o.stockBar, x + w * 0.6, by + 4 * s, x + w - pad, by + 9 * s, s, o.fraction, C.pet)
    end
    local addedHeight = hasValue and READOUT_H or 0
    if T.Hit(o.hit, x + pad, by, x + w - pad, by + (14 + addedHeight) * s) then
      API.windows.ClickChild(WINDOW, o.child, "left")
    end
    by = by + (18 + addedHeight) * s
  end
  if extra then by = extra.draw(x, by, w, s) end
  by = draw_commands(x, by, w, pad, s)
  draw_buffs(x + pad, by + 4 * s, ICON, BUFF_GAP, BUFF_COLUMNS, s)
end

local function draw_heading(pet, x, y, width, s)
  local font = cfg.textSize == "Large" and T.font.normal or cfg.textSize == "Small" and T.font.tiny or T.font.small
  local nameX, nameWidth, captionX, captionWidth = x, width, x, width
  if pet.headline and pet.caption then
    nameWidth, captionWidth = width * 0.52, width * 0.45
    if cfg.nameAnchor == "Right" then nameX = x + width - nameWidth
    else captionX = x + width - captionWidth end
  end
  if pet.headline then
    local nx, anchor = UF.TextAnchor(cfg.nameAnchor, nameX, nameWidth)
    local color = UF.NameColor(cfg, pet) or (pet == main and not main.present and C.muted or C.text)
    T.Text(nx, y, UF.Fit(pet, "name", pet.headline, nameWidth, font, s), color, font, anchor)
  end
  if pet.caption then
    local cx, anchor = UF.TextAnchor(cfg.statusAnchor, captionX, captionWidth)
    T.Text(cx, y, UF.Fit(pet, "readout", pet.caption, captionWidth, font, s), cfg.textColor, font, anchor)
  end
end

local function hit_bar(id, rect, x, y, s)
  local left, top = x + rect.x * s, y + rect.y * s
  return T.Hit(id, left, top, left + rect.w * s, top + rect.h * s)
end

local function draw_pet(pet, x, y, w, s, prefix)
  if pet.heading > 0 then
    draw_heading(pet, x, y, w, s)
    y = y + pet.heading * s
  end
  UF.Draw(cfg, pet.layout, x, y, s, prefix, pet)
  local bar = pet.layout.rects.health
  if bar and (cfg.petClick or cfg.tooltip) then
    local clicked = hit_bar(pet.hit, bar, x, y, s)
    if cfg.petClick and not hud.DragItem() and clicked and not ui.GetIO().alt then
      API.windows.ClickChild(WINDOW, pet.child, "left")
    end
    if cfg.tooltip and pet.name and pet.name ~= "" and ui.IsItemHovered() then ui.SetTooltip(pet.name) end
  end
  return y
end

local panel = {}
local function custom_body(x, y, w, h, s)
  local selected
  if cfg.selection and main.present then selected = select(2, API.windows.ChildState(WINDOW, main.child)) end
  panel.highlight = selected and cfg.selectionColor or UF.LowAlert(cfg, main.fraction)
  UF.Panel(cfg, x, y, w, h, s, panel)
  local pad = cfg.padding * s
  local ox, oy = x + pad, y + pad
  local sx, sy = ox + g.statsX * s, oy + g.statsY * s
  local sw = g.statsWidth * s

  local barsY = draw_pet(main, sx, sy, sw, s, "pet.managed")
  local targetBar = main.layout.rects.petTarget
  if cfg.tooltip and targetBar and target.name then
    hit_bar("##unitframe.pet.petTarget", targetBar, sx, barsY, s)
    if ui.IsItemHovered() then ui.SetTooltip(target.name) end
  end
  if g.targetLine then
    T.Text(sx, barsY + main.layout.height * s, UF.Fit(target, "caption", g.targetLine, sw, T.font.tiny, s),
      C.muted, T.font.tiny)
  end
  for n = 1, nOthers do
    local pet = others[n]
    if pet.top then draw_pet(pet, sx, sy + pet.top * s, sw, s, pet.prefix) end
  end

  local extraY = oy + g.extraY * s
  local part = extra_part()
  local commandY = part and part.draw(x, extraY, w, s) or extraY
  local footerEnd = draw_commands(x, commandY + g.commandSpace * s, w, pad, s)
  local auraY = cfg.auraPlace == "Below" and footerEnd + g.auraSpace * s or oy
  draw_buffs(ox + g.auraX * s, auraY, g.auraSize, cfg.auraGap, g.columns, s)
end

local function body(x, y, w, h, s)
  if cfg then custom_body(x, y, w, h, s) else stock_body(x, y, w, s) end
end

local HUD_OPTS = {
  managed = MANAGED,
  size = size,
  menu = function()
    if ui.MenuItem("Unit Frame Manager") then UF.Open(MANAGED) end
    if not cfg then
      vitals.Menu("Pet HP", HP_DISPLAY, "percent")
      ui.TextDisabled("Exact values require server support.")
    end
  end,
}

HUD_OPTS.showOverride = function(shown, layout)
  if not shown then return false end
  UF = UF or dofile("lib/unit_frames.lua")
  cfg = UF.Get(MANAGED)
  if cfg and not layout then
    if not UF.Allowed(cfg) then return false end
    if cfg.hideNoPet then
      read_main()
      if not main.present then return false end
    end
  end
  HUD_OPTS.panel = not cfg
  HUD_OPTS.inputs = not cfg or not cfg.clickThrough
  return true
end

function M.window(o)
  if not API.session.InGame() then return end
  opts, mainRead = o or NO_OPTS, false
  hud.Window(WINDOW, "Pet", HUD_OPTS, body)
end

return M
