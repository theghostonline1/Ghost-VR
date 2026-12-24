-- SPDX-License-Identifier: GPL-3.0-or-later
-- Copyright (C) 2026 theghostonline
-- Ace Combat 7 in first person under UEVR.
--
-- With a headset on, the game takes leftovers of its PSVR mode: missions start in third person, the view
-- button does nothing and the flight HUD isn't put on screen (praydog/UEVR issue 25). The views themselves are
-- all there: the aircraft's CameraView component has SwitchToCockpitView, SwitchToFirstPersonView and
-- SwitchToThirdPersonView, and nothing calls them. This script does:
--   * each mission starts in the cockpit;
--   * a short click of the right stick goes cockpit -> first person -> third person, as in the flat game;
--   * the flat game's flight HUD (speed, altitude, weapons, radar) is on screen;
--   * menus, the hangar and briefings are a flat screen, missions are VR;
--   * UEVR's log says which of the game's widgets carry subtitles, whether they are on screen and when they show.
--
-- With Kosnag's UEVR Compatibility Mod the cockpit has its own instruments and the mod holds the cockpit view
-- itself: then this script leaves the view alone and hides the flat HUD's panels in the cockpit, because the
-- glass shows the same. strayer's ThirdPerson.lua (ac7-uevr-fixes) does the views there; all scripts share one
-- Lua state, so its global third_person_check_click says it is loaded.
--
-- Rules: everything here is local (the Lua state is shared), engine calls only in the engine tick, nothing of a
-- mission is kept into the next one, every reference is checked with exists before use. A lookup by name that
-- finds nothing may search every object of the game, so those are few and far between.

local api = uevr.api
local params = uevr.params
local vr = params.vr

local HUD_CLASS = "WidgetBlueprintGeneratedClass /Game/Blueprint/UI/HUD/AceMainFlightHUD.AceMainFlightHUD_C"
local MOD_CLASS = "BlueprintGeneratedClass /Game/Mods/UEVR_Compatibility_Mod_P/ModActor.ModActor_C"
local MISSION_CLASS = "Class /Script/Nimbus.Mission"

-- What GetCurrentCameraViewType answers: 0 first person, 1 cockpit, 2 third person, 3 replay, 4 minigame,
-- 5 impact, 6 VR camera, 7 no camera.
local VIEWS = {
    cockpit = { type = 1, call = "SwitchToCockpitView", label = "Cockpit" },
    first = { type = 0, call = "SwitchToFirstPersonView", label = "First person (no cockpit)" },
    third = { type = 2, call = "SwitchToThirdPersonView", label = "Third person" },
}
local ORDER = { "cockpit", "first", "third" }
local REPLAY, MINIGAME = 3, 4

local CHECK = 0.25              -- seconds between looks at the level, the aircraft and the view
local OTHER_VIEW = 2.0          -- an impact, VR or missing camera this long outside a cutscene: back to the view asked for
local TRIES = 8                 -- a view not taken after this many calls isn't there on this aircraft
local TAKEN_BACK = 4            -- the game changed the view this often on its own: asked for on every tick from then on
local MOD_LOOKS = { 1.0, 4.0, 10.0 }    -- seconds into a mission when the cockpit mod is looked for
local CLICK_MAX, CLICK_QUIET, CLICK_AGAIN = 0.4, 0.12, 0.5
local R3, L3 = 0x0080, 0x0040

local clock = 0.0               -- seconds of engine ticks
local next_check = 0.0
local level_name = nil
local in_mission = false
local want = "cockpit"          -- the view asked for; a right stick click changes it, for the rest of the session
local said, said_count = {}, 0
local now_type = nil
local click = { down = false, left = false, since = nil, seen = 0.0, last = -10.0 }
local press_right, press_left = false, false
local started = false

-- Everything that belongs to one mission.
local M
local function forget()
    M = { since = clock, mod = nil, looks = 0, pawn = nil, refused = {}, tries = 0, taken = false, lost = 0, hold = false,
        other_since = nil, cutscene = false, hud = nil, hud_next = 0.0, hud_looks = 0, adds = 0, parts_at = nil, hidden = false,
        sub = { owners = {}, watched = {}, lines = 0, next = 0.0, summary_at = clock + 60.0, changed = false } }
end
forget()

-- UEVR's log.txt, which a Ghost VR report carries. Each line once per mission, and never without an end.
local function say(text)
    if said[text] or said_count >= 400 then return end
    said[text] = true
    said_count = said_count + 1
    pcall(function() params.functions.log_info("[GhostVR AC7] " .. string.gsub(text, "%%", "%%%%")) end)
end

local function try(where, fn, ...)
    local ok, a = pcall(fn, ...)
    if not ok then say(where .. ": " .. tostring(a)); return nil end
    return a
end

local function alive(object) return object ~= nil and UEVR_UObjectHook.exists(object) end

local function class_named(name)
    local class = api:find_uobject(name)
    if class == nil then return nil end
    if not alive(class) then say("UEVR doesn't know the object " .. name); return nil end
    return class:get_full_name() == name and class or nil
end

local function set_mode(key, value)
    try("set " .. key, function() if vr.get_mod_value(vr, key) ~= value then vr.set_mod_value(key, value) end end)
end

-- Menus on a flat screen, missions in VR with the HUD fixed ahead of the aircraft.
local function screen_for_level()
    set_mode("VR_2DScreenMode", in_mission and "false" or "true")
    set_mode("UI_FollowView", "false")
end

local function read_level(engine)
    local viewport = engine.GameViewport
    local world = viewport and viewport.World
    local level = world and world.PersistentLevel
    return level and level:get_full_name() or nil
end

local function third_person_script() return third_person_check_click ~= nil end

-- The cockpit mod puts its actor in the level shortly after the mission starts.
local function look_for_mod()
    local at = MOD_LOOKS[M.looks + 1]
    if M.mod or at == nil or clock - M.since < at then return end
    M.looks = M.looks + 1
    if class_named(MOD_CLASS) then
        M.mod = true
        say("the cockpit mod is here: it holds the cockpit view")
    elseif M.looks == #MOD_LOOKS then
        say("no cockpit mod: the game's own views")
    end
end

-- A cutscene in the game's engine keeps its own camera (keton's plugin asks the same).
local function read_cutscene()
    if not alive(M.mission) then
        M.mission = nil
        local class = class_named(MISSION_CLASS)
        if class == nil then return false end
        M.mission = UEVR_UObjectHook.get_first_object_by_class(class, false)
    end
    return M.mission ~= nil and M.mission:IsInIGC() == true
end

local function camera_of(pawn)
    local view = pawn.CameraView
    return alive(view) and view or nil
end

local function ask(camera)
    local view = VIEWS[want]
    camera[view.call](camera)
    now_type = camera:GetCurrentCameraViewType()
    return now_type == view.type
end

local function next_view(from)
    local at = 1
    for i, name in ipairs(ORDER) do if name == from then at = i end end
    for step = 1, #ORDER - 1 do
        local name = ORDER[(at + step - 1) % #ORDER + 1]
        if not M.refused[name] then return name end
    end
    return from
end

local function change_view(name)
    want = name
    M.tries, M.taken, M.lost, M.hold, M.parts_at = 0, false, 0, false, nil
end

-- The view is the one asked for, unless a cutscene, a replay or a minigame has the camera.
local function keep_view(camera)
    if M.cutscene or now_type == REPLAY or now_type == MINIGAME then
        M.other_since = nil
        return
    end
    local view = VIEWS[want]
    if now_type == view.type then
        if not M.taken then
            M.taken = true
            say("view: " .. want)
        end
        M.tries, M.other_since = 0, nil
        return
    end
    -- an impact or a fade has the camera for a moment; only one that stays is taken back
    if now_type ~= 0 and now_type ~= 1 and now_type ~= 2 then
        M.other_since = M.other_since or clock
        if clock - M.other_since < OTHER_VIEW then return end
    end
    if M.taken then
        M.taken = false
        M.lost = M.lost + 1
        say("the game went to view " .. tostring(now_type))
        if M.lost >= TAKEN_BACK and not M.hold then
            M.hold = true
            say("the game keeps changing the view: asked for on every tick")
        end
    end
    M.tries = M.tries + 1
    if ask(camera) then
        M.taken, M.tries, M.other_since = true, 0, nil
        say("view: " .. want)
    elseif M.tries >= TRIES then
        M.refused[want] = true
        local other = next_view(want)
        say(want .. " isn't there on this aircraft (view " .. tostring(now_type) .. ")" .. (other ~= want and (": " .. other) or ""))
        if other ~= want and not M.refused[other] then change_view(other) else M.gave_up = true end
    end
end

-- The flight HUD: 0 visible, 1 collapsed (Unreal's ESlateVisibility).
local BODY = { "PersistentWidget", "CombinedStatsWidget" }
local CORNER = { "MiniMapLayer", "OutlineWithCorner_S" }

local function show(hud, names, visibility)
    for _, name in ipairs(names) do
        try("HUD " .. name, function()
            local part = hud[name]
            if part ~= nil then part:SetVisibility(visibility) end
        end)
    end
end

local function find_hud()
    if alive(M.hud) then return M.hud end
    M.hud, M.adds, M.parts_at, M.hidden = nil, 0, nil, false
    if clock < M.hud_next then return nil end
    M.hud_looks = M.hud_looks + 1
    M.hud_next = clock + (M.hud_looks < 10 and 1.0 or 10.0)
    local class = class_named(HUD_CLASS)
    if class == nil then return nil end
    for _, widget in ipairs(UEVR_UObjectHook.get_objects_by_class(class, false) or {}) do
        if string.find(widget:get_full_name(), "GameInstance", 1, true) then M.hud = widget end
    end
    if M.hud then M.hud_looks = 0 end
    return M.hud
end

local function keep_hud()
    if M.cutscene then return end
    local hud = find_hud()
    if hud == nil then return end
    if M.adds < 6 and hud:IsInViewport() ~= true then
        M.adds = M.adds + 1
        -- the headset's HUD layer is paler than a TV: what the other VR scripts for this game set too
        try("HUD colour", function() hud.PersistentWidget.HUD.HUDColorMain.A = 2 end)
        hud:AddToViewport(1)
        say(hud:IsInViewport() == true and "flight HUD on screen" or "the flight HUD didn't go on screen")
    end
    if M.mod then
        -- the cockpit's glass has the same numbers; the rest of the HUD (arrows, warnings, messages) stays
        if now_type == VIEWS.cockpit.type then
            show(hud, BODY, 1)
            if not M.hidden then show(hud, CORNER, 1); M.hidden = true end
        elseif M.hidden then
            M.hidden = false
            -- ThirdPerson.lua shows them in the other views
            if not third_person_script() then show(hud, BODY, 0); show(hud, CORNER, 0) end
        end
        return
    end
    -- Shown once per view, not held: the radar's frame belongs to its small size only, and the game hides it itself.
    if M.parts_at == now_type or (now_type ~= 0 and now_type ~= 1 and now_type ~= 2) then return end
    M.parts_at = now_type
    show(hud, BODY, 0)
    show(hud, CORNER, 0)
end

-- Subtitles: which of the game's widgets carry them, whether each is on screen and when the game shows it. 725 (1.4.10,
-- "no subtitles", without the cockpit mod) had no line about them. With Kosnag's mod its cockpit widget shows the radio
-- lines and strayer's RadioSubtitles.lua copies them into the other views; strayer found the game's own subtitle widget
-- left empty in that setup. Without the mod, nothing is known yet. The names come from the game's classes (the fields of
-- the player controller, its HUD actor and the flight HUD), read the way UEVR's object explorer reads them, not guessed.
local SUB_WORDS = { "subtit", "radio", "talk", "caption", "telop", "speak", "voice", "convers", "portrait", "dialog" }
local SUB_EVERY = 0.5           -- seconds between looks at those widgets
local SUB_LINES = 8             -- lines a level on one being shown or hidden; after that they are counted
local SUB_SUMMARY = 60.0        -- seconds between the counts, when they changed (a game closed mid-mission has no level end)
local SUB_FIELDS = 4000         -- fields looked at in one class and the game's classes above it, at most
local SUB_VALUES = { ObjectProperty = true, BoolProperty = true, ByteProperty = true, IntProperty = true, FloatProperty = true,
    EnumProperty = true }
local ENGINE_CLASSES = { " /Script/Engine.", " /Script/UMG.", " /Script/CoreUObject.", " /Script/Slate" }
local sub_classes = {}          -- a class's full name -> its fields about subtitles (names only, so kept for the session)

local function short_name(object)
    local name = object:get_full_name()
    return string.match(name, "([^%.:]+)$") or name
end

local function about_subtitles(name)
    local low = string.lower(name)
    for _, word in ipairs(SUB_WORDS) do if string.find(low, word, 1, true) then return true end end
    return false
end

local function engine_class(class)
    local name = class:get_full_name()
    for _, part in ipairs(ENGINE_CLASSES) do if string.find(name, part, 1, true) then return true end end
    return false
end

-- An object's fields about subtitles and their kind, from its class and the game's classes above it (Unreal's own end
-- the walk). Each class is read once a session.
local function subtitle_fields(object)
    local class = object:get_class()
    if class == nil then return {}, 0 end
    local key = class:get_full_name()
    local known = sub_classes[key]
    if known then return known.fields, known.looked end
    local fields, seen, looked = {}, {}, 0
    while class ~= nil and looked < SUB_FIELDS and not engine_class(class) do
        local field = class:get_child_properties()
        while field ~= nil and looked < SUB_FIELDS do
            looked = looked + 1
            local name, kind = field:get_fname():to_string(), field:get_class():get_fname():to_string()
            if kind ~= "Function" and not seen[name] and #fields < 24 and about_subtitles(name) then
                seen[name] = true
                fields[#fields + 1] = { name = name, kind = kind }
            end
            field = field:get_next()
        end
        class = class:get_super_struct()
    end
    sub_classes[key] = { fields = fields, looked = looked }
    return fields, looked
end

-- 0 visible, 3 and 4 visible without clicks; 1 collapsed, 2 hidden (Unreal's ESlateVisibility).
local function visible(widget)
    local v = widget:GetVisibility()
    return v == 0 or v == 3 or v == 4
end

-- Whether a widget is on screen: up its panels to the top of its tree, out to the widget that owns the tree, and on
-- until the top one, which has to be in the viewport (a widget inside another never is itself). The answer says why not.
local function on_screen(widget)
    local top = widget
    for _ = 1, 12 do
        if not visible(top) then return false, short_name(top) .. " is hidden" end
        local parent = top:GetParent()
        if alive(parent) then
            top = parent
        else
            local tree = top:get_outer()
            if not alive(tree) or tree:get_class():get_full_name() ~= "Class /Script/UMG.WidgetTree" then break end
            local owner = tree:get_outer()
            if not alive(owner) then break end
            top = owner
        end
    end
    local shown = false
    pcall(function() shown = top:IsInViewport() == true end)
    if shown then return true, "in " .. short_name(top) end
    return false, (top == widget and "it isn't" or short_name(top) .. " isn't") .. " in the viewport"
end

-- "on screen (in X)", "not on screen: X isn't in the viewport", or why it couldn't be told
local function screen_text(widget)
    local ok, there, why = pcall(on_screen, widget)
    if not ok then return "on screen unknown: " .. tostring(there) end
    return there and ("on screen (" .. why .. ")") or ("not on screen: " .. why)
end

local function nth(n) return n .. ((n % 100 >= 11 and n % 100 <= 13) and "th" or ({ "st", "nd", "rd" })[n % 10] or "th") end

local function subtitle_counts(when)
    local S = M.sub
    if not S.changed then return end
    S.changed = false
    local parts = {}
    for _, w in ipairs(S.watched) do
        local count = " never shown"
        if w.shows == 1 then count = w.seen == 1 and " shown once, on screen" or " shown once, not on screen"
        elseif w.shows > 1 then count = " shown " .. w.shows .. " times, " .. w.seen .. " of them on screen" end
        parts[#parts + 1] = w.label .. count
    end
    if #parts > 0 then say("subtitles " .. when .. ": " .. table.concat(parts, "; ")) end
end

-- A new owner: its fields about subtitles once, with what each holds now; its widgets are watched from then on.
local function look_at_owner(S, owner)
    local fields, looked = subtitle_fields(owner)
    local owner_name = short_name(owner)
    local known = sub_classes[owner:get_class():get_full_name()] or {}
    local function tell(text)
        -- each level has its own objects; the same class in the same state again is not said again
        local same = string.gsub(text, string.gsub(owner_name, "%p", "%%%0"), "", 1)
        if known.told == same then return end
        known.told = same
        say(text)
    end
    if #fields == 0 then
        tell("subtitles: " .. owner_name .. " has no field about subtitles, radio or talk (" .. looked .. " looked at)")
        return
    end
    local parts = {}
    for _, field in ipairs(fields) do
        local text = field.name .. " (" .. field.kind
        if SUB_VALUES[field.kind] then
            local ok, value = pcall(function() return owner[field.name] end)
            if not ok then
                text = text .. ": unread"
            elseif field.kind ~= "ObjectProperty" then
                text = text .. ": " .. tostring(value)
            elseif not alive(value) then
                text = text .. ": none"
            else
                local w = { object = value, label = field.name .. " of " .. owner_name, shows = 0, seen = 0 }
                local ok_v, now = pcall(visible, value)
                text = text .. ": " .. short_name(value) .. ", "
                if not ok_v then
                    text = text .. "no visibility"
                elseif not now then
                    text = text .. "hidden"
                else
                    -- shown at the first look counts as its first time
                    local where = screen_text(value)
                    text = text .. "shown, " .. where
                    w.shows, w.seen = 1, string.sub(where, 1, 10) == "on screen " and 1 or 0
                    S.changed = true
                end
                if ok_v and #S.watched < 12 then
                    w.shown = now
                    S.watched[#S.watched + 1] = w
                end
            end
        end
        parts[#parts + 1] = text .. ")"
    end
    tell("subtitles: " .. owner_name .. " has " .. table.concat(parts, ", "))
end

local function watch_subtitles()
    local S = M.sub
    if clock < S.next then return end
    S.next = clock + SUB_EVERY
    local pc = api:get_player_controller(0)
    local owners = { pc }
    if alive(pc) then owners[#owners + 1] = try("HUD actor", function() return pc:GetHUD() end) end
    if alive(M.hud) then owners[#owners + 1] = M.hud end
    for _, owner in ipairs(owners) do
        local key = alive(owner) and owner:get_full_name()
        if key and not S.owners[key] then
            S.owners[key] = true
            try("subtitle fields", look_at_owner, S, owner)
        end
    end
    local at = clock - M.since
    for _, w in ipairs(S.watched) do
        if alive(w.object) then
            local ok, now = pcall(visible, w.object)
            if ok and now ~= w.shown then
                w.shown = now
                S.changed = true
                local where = ""
                if now then
                    w.shows = w.shows + 1
                    where = screen_text(w.object)
                    if string.sub(where, 1, 10) == "on screen " then w.seen = w.seen + 1 end
                end
                S.lines = S.lines + 1
                if S.lines <= SUB_LINES then
                    say(string.format("subtitles: %s %s %.1f s into the level%s", w.label, now and "shown" or "hidden", at,
                        now and (" (" .. nth(w.shows) .. " time), " .. where) or ""))
                    if S.lines == SUB_LINES then say("subtitles: more changes this level only counted") end
                end
            end
        end
    end
    if clock >= S.summary_at then
        S.summary_at = clock + SUB_SUMMARY
        subtitle_counts(string.format("%.0f s into the level", at))
    end
end

local function check(engine)
    local name = try("level", read_level, engine)
    if name ~= nil and name ~= level_name then
        if level_name ~= nil then try("subtitle counts", subtitle_counts, "at the end of the level") end
        level_name = name
        in_mission = (string.find(name, "Mission", 1, true) or string.find(name, "FreeFlight", 1, true)) ~= nil
        now_type, said = nil, {}
        forget()
        say((in_mission and "mission: " or "menus: ") .. name)
        screen_for_level()
    end
    try("subtitles", watch_subtitles)
    if not in_mission then return end
    local pawn = api:get_local_pawn(0)
    if pawn == nil then M.pawn = nil; return end
    if pawn ~= M.pawn then
        -- a new aircraft (a checkpoint, a restart): the views are tried on it from the start
        M.pawn = pawn
        M.refused, M.gave_up = {}, nil
        change_view(want)
    end
    look_for_mod()
    M.cutscene = try("cutscene", read_cutscene) or false
    local camera = try("camera", camera_of, pawn)
    if camera == nil then return end
    now_type = try("view type", function() return camera:GetCurrentCameraViewType() end)
    if now_type == nil then return end
    if not M.mod and not third_person_script() and not M.gave_up then try("view", keep_view, camera) end
    try("HUD", keep_hud)
end

-- The game changes the view back on its own: asked for before every frame, as the cockpit mod does.
local function hold_view()
    local pawn = api:get_local_pawn(0)
    if pawn == nil or pawn ~= M.pawn then return end
    local camera = camera_of(pawn)
    if camera == nil then return end
    now_type = camera:GetCurrentCameraViewType()
    if now_type == 0 or now_type == 1 or now_type == 2 then
        if now_type ~= VIEWS[want].type then ask(camera) end
    end
end

-- A short click of the right stick on its own. Both sticks together open UEVR's menu, a long press is left alone.
local function count_click()
    local right, left = press_right, press_left
    press_right, press_left = false, false
    if right then
        if not click.down then click.down, click.since, click.left = true, clock, false end
        click.seen = clock
        click.left = click.left or left
        return false
    end
    if not click.down or clock - click.seen < CLICK_QUIET then return false end
    click.down = false
    if click.seen - click.since > CLICK_MAX or click.left or clock - click.last < CLICK_AGAIN then return false end
    click.last = clock
    return true
end

uevr.sdk.callbacks.on_xinput_get_state(function(retval, user_index, state)
    if not in_mission then return end
    pcall(function()
        local buttons = state.Gamepad.wButtons
        if (buttons & R3) ~= 0 then press_right = true end
        if (buttons & L3) ~= 0 then press_left = true end
    end)
end)

uevr.sdk.callbacks.on_pre_engine_tick(function(engine, delta)
    clock = clock + delta
    if not started then
        -- UEVR lists every object of the game once, at the first use of its object list: in the menu, not in flight
        started = true
        try("object list", function() UEVR_UObjectHook.activate() end)
    end
    if count_click() and in_mission and not M.mod and not third_person_script() and not M.cutscene then
        change_view(next_view(want))
        M.gave_up = nil
        next_check = clock
    end
    if clock >= next_check then
        next_check = clock + CHECK
        try("check", check, engine)
    elseif M.hold and in_mission and not M.cutscene and not M.mod then
        try("hold", hold_view)
    end
end)

uevr.sdk.callbacks.on_draw_ui(function()
    imgui.text("Ghost VR: Ace Combat 7")
    if not in_mission then
        imgui.text("In a mission you sit in the cockpit. A click of the right stick changes the view.")
    elseif M.mod then
        imgui.text("UEVR Compatibility Mod: cockpit with its own instruments.")
    else
        imgui.text("View: " .. VIEWS[want].label .. ". A click of the right stick changes it.")
    end
end)

say("loaded")
