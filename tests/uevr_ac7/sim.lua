-- SPDX-License-Identifier: GPL-3.0-or-later
-- Copyright (C) 2026 theghostonline
-- A stand-in for UEVR and Ace Combat 7 under a headset, for pc/uevr/ac7/GhostVR_AC7.lua: the game starts each
-- mission in third person, ignores its own view button and keeps its flight HUD off the screen. Engine objects
-- die with their level, and touching a dead one is a failure here, as it is a crash in the game.
-- Usage: lua sim.lua GhostVR_AC7.lua [folder with strayer's ac7-uevr-fixes scripts]
local SCRIPT, FIXES = arg[1], arg[2]
local HUD = "WidgetBlueprintGeneratedClass /Game/Blueprint/UI/HUD/AceMainFlightHUD.AceMainFlightHUD_C"
local MOD = "BlueprintGeneratedClass /Game/Mods/UEVR_Compatibility_Mod_P/ModActor.ModActor_C"
local MISSION = "Class /Script/Nimbus.Mission"
local failed = 0
local function expect(name, ok)
    if not ok then failed = failed + 1 end
    print((ok and "ok   " or "FAIL ") .. name)
end

local function world()
    local W = { live = {}, named = {}, by_class = {}, callbacks = {}, log = {}, mods = {}, dead_touched = 0, misses = 0, switches = 0,
        frame_us = 0, sets = 0 }

    -- An engine object: reads and calls only while it lives.
    local function object(full_name, fields)
        local self = setmetatable({}, {
            __index = function(me, key)
                if not W.live[me] then W.dead_touched = W.dead_touched + 1; error("touched a dead object: " .. full_name) end
                if key == "get_full_name" then return function() return full_name end end
                if key == "get_fname" then return function() return { to_string = function() return full_name end } end end
                return fields[key]
            end,
            __newindex = function(me, key, value)
                if not W.live[me] then W.dead_touched = W.dead_touched + 1; error("wrote a dead object: " .. full_name) end
                fields[key] = value
            end,
        })
        W.live[self] = true
        return self
    end
    W.object = object

    local function widget(name)
        local f = { visibility = 1 }
        f.SetVisibility = function(_, v) f.visibility = v; W.sets = W.sets + 1 end
        f.GetVisibility = function() return f.visibility end
        return object(name, f), f
    end

    W.native = {}
    local function native(name) local c = object(name, {}); W.named[name] = c; W.native[c] = true; return c end
    local mission_class = native(MISSION)
    native("Class /Script/UMG.WidgetComponent")

    -- options: mod = Kosnag's actor present, refuses = {third=true..}, flips = the game takes the view back every tick,
    -- cutscene = seconds of it at the start
    function W.load(level, options)
        options = options or {}
        -- everything of the old level dies, the native classes stay
        for o in pairs(W.live) do if not W.native[o] then W.live[o] = nil end end
        W.named = { [MISSION] = mission_class, ["Class /Script/UMG.WidgetComponent"] = W.named["Class /Script/UMG.WidgetComponent"] }
        W.by_class = {}
        W.options, W.level_time = options, 0
        local persistent = object("Level " .. level, {})
        W.engine = { GameViewport = { World = { PersistentLevel = persistent } } }
        W.pawn, W.hud, W.camera = nil, nil, nil
        if not (level:find("Mission") or level:find("FreeFlight")) then return end
        W.spawn()
        local hud_class = object(HUD, {})
        W.named[HUD] = hud_class
        local h = { on_screen = false, added = 0 }
        local parts = {}
        for _, name in ipairs({ "PersistentWidget", "CombinedStatsWidget", "MiniMapLayer", "OutlineWithCorner_S", "Image_14" }) do
            h[name], parts[name] = widget(name)
        end
        parts.PersistentWidget.HUD = { HUDColorMain = { A = 1 } }
        parts.PersistentWidget.PitchBarLeft = widget("PitchBarLeft")
        parts.PersistentWidget.PitchBarRight = widget("PitchBarRight")
        parts.MiniMapLayer.UpdateMiniMapRadarVisibility = function() end
        h.IsInViewport = function() return h.on_screen end
        h.AddToViewport = function() h.added = h.added + 1; h.on_screen = true end
        W.hud, W.parts = h, parts
        W.by_class[hud_class] = { object(HUD:gsub("^%S+ ", "AceMainFlightHUD_C ") .. " archetype", {}),
            object("AceMainFlightHUD_C /Engine/Transient.Ace7Engine_1.Ace7GameInstance_1.AceMainFlightHUD_C_1", h) }
        W.by_class[mission_class] = { object("Mission_C PersistentLevel.Mission_1", { IsInIGC = function()
            return W.level_time < (W.options.cutscene or 0) or W.cutscene == true end }) }
        if options.mod then
            local class = object(MOD, {})
            W.named[MOD] = class
            W.actor = { CurrentRadarMode = 0, CameraView = W.camera_object }
            W.actor.VRTickActor = { ["Request MFD Visibility"] = function(_, on) W.screens = on end }
            W.by_class[class] = { object("ModActor_C PersistentLevel.ModActor_C_1", W.actor) }
        end
    end

    function W.spawn()
        if W.pawn then W.live[W.pawn] = nil; W.live[W.camera_object] = nil end
        local c = { type = 2 }
        W.camera = c
        local function switch(name, to)
            return function() W.switches = W.switches + 1; if not (W.options.refuses or {})[name] then c.type = to end end
        end
        c.SwitchToCockpitView = switch("cockpit", 1)
        c.SwitchToFirstPersonView = switch("first", 0)
        c.SwitchToThirdPersonView = switch("third", 2)
        c.GetCurrentCameraViewType = function() return c.type end
        W.camera_object = object("CameraViewComponent CameraView", c)
        W.pawn = object("AcePlayerPawn_F22A_s00_C PersistentLevel.Pawn", { CameraView = W.camera_object, GetComponentsByClass = function() return {} end })
        if W.actor and W.options.mod then W.actor.CameraView = W.camera_object end
    end

    local function on(name) return function(fn) W.callbacks[name] = W.callbacks[name] or {}; table.insert(W.callbacks[name], fn) end end
    local callbacks = setmetatable({}, { __index = function(_, name) return on(name) end })
    local env = setmetatable({}, { __index = _G })
    env._G = env
    local vr = {}
    vr.get_mod_value = function(_, key) return W.mods[key] or "" end
    vr.set_mod_value = function(key, value) assert(type(key) == "string" and type(value) == "string"); W.mods[key] = value end
    env.uevr = { sdk = { callbacks = callbacks }, params = { vr = vr, functions = { log_info = function(text)
        assert(not text:gsub("%%%%", ""):find("%%"), "a bare % in a format string"); W.log[#W.log + 1] = text end } } }
    env.uevr.api = {
        find_uobject = function(_, name) local o = W.named[name]; if o == nil then W.misses = W.misses + 1 end; return o end,
        get_local_pawn = function() return W.pawn end,
        get_player_controller = function() return nil end,
    }
    env.UEVR_UObjectHook = {
        activate = function() end,
        exists = function(o) return W.live[o] == true end,
        get_objects_by_class = function(class) return W.by_class[class] or {} end,
        get_first_object_by_class = function(class) return (W.by_class[class] or {})[1] end,
    }
    env.json = { dump_file = function() return true end, load_file = function() return nil end }
    env.imgui = setmetatable({}, { __index = function() return function() return false, nil end end })
    env.StructObject = { new = function() return {} end }
    W.env = env

    function W.script(path) assert(loadfile(path, "t", env))() end
    local function fire(name, ...) for _, fn in ipairs(W.callbacks[name] or {}) do fn(...) end end

    local R3, L3 = 0x80, 0x40
    -- seconds of the game at 60 frames a second; buttons held on the way
    function W.run(seconds, buttons)
        local real = os.clock
        for _ = 1, math.floor(seconds * 60 + 0.5) do
            W.level_time = W.level_time + 1 / 60
            W.now = (W.now or 0) + 1 / 60
            env.os = setmetatable({ clock = function() return W.now end }, { __index = os })
            local state = { Gamepad = { wButtons = buttons or 0 } }
            for slot = 0, 3 do fire("on_xinput_get_state", {}, slot, slot == 0 and state or { Gamepad = { wButtons = 0 } }) end
            if W.options.flips and W.camera then W.camera.type = 2 end
            -- the compat mod's own tick: back to the cockpit unless its reference is empty
            if W.options.mod and W.actor and W.actor.CameraView and W.camera and not W.cutscene then W.camera.type = 1 end
            fire("on_pre_engine_tick", W.engine, 1 / 60)
            W.drawn = W.camera and W.camera.type
            fire("on_post_engine_tick", W.engine, 1 / 60)
            fire("on_draw_ui")
        end
        os.clock = real
    end
    function W.click() W.run(0.1, R3); W.run(1.0) end
    W.R3, W.L3 = R3, L3
    function W.said(text) for _, line in ipairs(W.log) do if line:find(text, 1, true) then return true end end return false end
    return W
end

local function errors(W)
    local out = {}
    for _, line in ipairs(W.log) do if line:find("attempt to") or line:find("dead object") or line:find(".lua:") then out[#out + 1] = line end end
    return out
end
local function clean(name, W)
    local e = errors(W)
    expect(name .. ": no script error, no dead object touched", #e == 0 and W.dead_touched == 0)
    for _, line in ipairs(e) do print("       " .. line) end
end

-- 1. The plain game: what the player reported (third person only, R3 does nothing).
do
    local W = world()
    W.load("/Game/Level/Title")
    W.script(SCRIPT)
    W.run(1)
    expect("menus are a flat screen", W.mods.VR_2DScreenMode == "true" and W.mods.UI_FollowView == "false")
    W.load("/Game/Level/Mission/Mission_01", { cutscene = 3 })
    W.run(2)
    expect("the mission is VR", W.mods.VR_2DScreenMode == "false")
    expect("the intro keeps its camera", W.camera.type == 2 and W.switches == 0)
    W.run(2)
    expect("after the intro: the cockpit", W.camera.type == 1)
    expect("the flight HUD is on screen, added once", W.hud.on_screen and W.hud.added == 1)
    expect("speed, altitude, weapons and radar shown", W.parts.PersistentWidget.visibility == 0 and W.parts.CombinedStatsWidget.visibility == 0
        and W.parts.MiniMapLayer.visibility == 0 and W.parts.OutlineWithCorner_S.visibility == 0)
    local before = W.switches
    W.run(20)
    expect("the view is asked for once, not every frame", W.switches == before and before == 1)
    expect("the missing cockpit mod is looked for three times only", W.misses <= 3)
    W.parts.OutlineWithCorner_S.visibility = 1
    W.run(3)
    expect("a frame the game hides for a larger radar stays hidden", W.parts.OutlineWithCorner_S.visibility == 1)
    W.click(); expect("R3: first person without the cockpit", W.camera.type == 0)
    W.click(); expect("R3: third person", W.camera.type == 2)
    W.run(5); expect("third person stays when asked for", W.camera.type == 2)
    W.click(); expect("R3: back in the cockpit", W.camera.type == 1)
    W.run(0.9, W.R3); W.run(1); expect("a long press changes nothing", W.camera.type == 1)
    W.run(0.2, W.R3 | W.L3); W.run(1); expect("both sticks (UEVR's menu) change nothing", W.camera.type == 1)
    W.camera.type = 3; W.run(6); expect("a replay keeps its camera", W.camera.type == 3)
    W.camera.type = 1; W.run(1)
    W.camera.type = 5; W.run(1); expect("an impact camera has its moment", W.camera.type == 5)
    W.run(3); expect("and the cockpit comes back if it stays", W.camera.type == 1)
    W.cutscene = true; W.camera.type = 2; W.run(5); expect("a cutscene in the mission keeps its camera", W.camera.type == 2)
    W.cutscene = nil; W.run(1); expect("the cockpit after it", W.camera.type == 1)
    W.spawn(); W.run(1); expect("a new aircraft (checkpoint): the cockpit again", W.camera.type == 1)
    W.load("/Game/Level/Hangar"); W.run(1); expect("the hangar is a flat screen", W.mods.VR_2DScreenMode == "true")
    W.load("/Game/Level/Mission/Mission_02"); W.run(2)
    expect("a second mission of the session: cockpit and HUD", W.camera.type == 1 and W.hud.on_screen)
    W.click(); W.click()
    W.load("/Game/Level/Hangar"); W.run(1); W.load("/Game/Level/FreeFlight_01"); W.run(2)
    expect("the player's third person is kept for the next mission", W.camera.type == 2)
    clean("plain game", W)
end

-- 2. An aircraft without a cockpit view, and one where nothing can be changed.
do
    local W = world()
    W.load("/Game/Level/Mission/Mission_01", { refuses = { cockpit = true } })
    W.script(SCRIPT)
    W.run(6)
    expect("no cockpit on this aircraft: first person", W.camera.type == 0 and W.said("cockpit isn't there"))
    W.click(); expect("R3 skips the missing view", W.camera.type == 2)
    W.click(); expect("and comes back to first person", W.camera.type == 0)
    W.load("/Game/Level/Mission/Mission_02", { refuses = { cockpit = true, first = true, third = true } })
    W.run(12)
    local tried = W.switches
    W.run(30)
    expect("nothing can be changed: it stops asking", W.switches == tried)
    clean("refused views", W)
end

-- 3. A game that takes the view back on every tick, as the cockpit mod does the other way round.
do
    local W = world()
    W.load("/Game/Level/Mission/Mission_01", { flips = true })
    W.script(SCRIPT)
    W.run(10)
    local steady = true
    for _ = 1, 120 do W.run(1 / 60); if W.drawn ~= 1 then steady = false end end
    expect("the cockpit on every frame all the same", steady)
    clean("view taken back", W)
end

-- 4. With Kosnag's cockpit mod, and strayer's scripts when they are here.
if FIXES then
    for _, order in ipairs({ "ours first", "ours last" }) do
        local W = world()
        W.load("/Game/Level/Title")
        if order == "ours first" then W.script(SCRIPT) end
        for _, name in ipairs({ "IntroBanner", "OpaqueMenusPanel", "RadioSubtitles", "ThirdPerson" }) do W.script(FIXES .. "/" .. name .. ".lua") end
        if order == "ours last" then W.script(SCRIPT) end
        W.run(1)
        for mission = 1, 2 do
            W.load("/Game/Level/Mission/Mission_0" .. mission, { mod = true })
            W.run(12)
            expect(order .. ", mission " .. mission .. ": the mod's cockpit, flat HUD on screen without its panels",
                W.camera.type == 1 and W.hud.on_screen and W.parts.PersistentWidget.visibility == 1 and W.parts.CombinedStatsWidget.visibility == 1
                and W.parts.MiniMapLayer.visibility == 1)
            W.click()
            expect(order .. ": R3 goes one view on, not two (ThirdPerson.lua does it)", W.camera.type == 0)
            W.run(1)
            expect(order .. ": the whole flat HUD in first person", W.parts.PersistentWidget.visibility == 0 and W.parts.MiniMapLayer.visibility == 0)
            W.click()
            expect(order .. ": third person with the HUD", W.camera.type == 2 and W.parts.CombinedStatsWidget.visibility == 0)
            W.click(); W.run(1)
            expect(order .. ": the cockpit again, panels away", W.camera.type == 1 and W.parts.PersistentWidget.visibility == 1
                and W.parts.MiniMapLayer.visibility == 1)
            W.load("/Game/Level/Hangar"); W.run(1)
        end
        clean("with the cockpit mod, " .. order, W)
    end
end
do
    local W = world()
    W.load("/Game/Level/Mission/Mission_01", { mod = true })
    W.script(SCRIPT)
    W.run(12)
    local before = W.switches
    W.click()
    expect("the cockpit mod alone: its cockpit is left alone", W.camera.type == 1 and W.switches == before)
    clean("the cockpit mod alone", W)
end

print(failed == 0 and "uevr_ac7: all passed" or ("uevr_ac7: " .. failed .. " FAILED"))
os.exit(failed == 0 and 0 or 1)
