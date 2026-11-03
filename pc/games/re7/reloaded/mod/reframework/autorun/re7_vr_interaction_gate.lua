-- Centralized VR interaction gate: menus + cinematics.
-- Blocks new reload/holster gestures; callers abort mid-UX on rising edge.
-- Keep state in GATE table to stay under Lua's 200-local limit.

if reframework.get_game_name and reframework:get_game_name() ~= "re7" then
    return {}
end

local M = {}

local GATE = {
    blocked = false,
    prev_blocked = false,
    reason = "",
    menu_mgr = nil,
    mm_inv = false,
    mm_box = false,
    mm_freeze = false,
    mm_map = false,
    open_list_n = 0,
    last_sample_t = 0.0,
    sample_interval = 0.10,
    cine_since = 0.0,
    cine_hold_s = 0.12,
}

local function managed_alive(obj)
    if obj == nil then return false end
    local ok, alive = pcall(function()
        if obj.get_address then
            return obj:get_address() ~= 0
        end
        return true
    end)
    return ok and alive == true
end

local function re8()
    return rawget(_G, "re8vr")
end

local function sample_menu_manager(force)
    local now = os.clock()
    if force ~= true
        and (now - (tonumber(GATE.last_sample_t) or 0)) < (tonumber(GATE.sample_interval) or 0.10) then
        return
    end
    GATE.last_sample_t = now
    local mm = GATE.menu_mgr
    if not managed_alive(mm) then
        pcall(function()
            mm = sdk.get_managed_singleton("app.MenuManager")
        end)
        GATE.menu_mgr = mm
    end
    local inv, box, freeze, map = false, false, false, false
    local open_n = 0
    if managed_alive(mm) then
        pcall(function() inv = mm:call("isOpenInventoryMenu") == true end)
        pcall(function() box = mm:call("isOpenItemBoxMenu") == true end)
        pcall(function() freeze = mm:get_field("FreezeMenuOpen") == true end)
        -- Map uses MultiSubMenu / ui50xx; MapMaskGUI alone is not a sticky MenuManager flag.
        pcall(function()
            map = mm:call("isOpenMultiSubMenu") == true
                or mm:call("isOpenMultiSubMenuCH9") == true
        end)
        pcall(function()
            local list = mm:get_field("OpenList")
            if list then
                open_n = tonumber(list:call("get_Count")) or 0
            end
        end)
    end
    GATE.mm_inv = inv
    GATE.mm_box = box
    GATE.mm_freeze = freeze
    GATE.mm_map = map
    GATE.open_list_n = open_n
end

local function cinematic_raw()
    local fn = rawget(_G, "__vr_is_cinematic_blocking")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        if ok and v == true then return true, "cinematic_holster" end
    end
    local r = re8()
    if r == nil then return false, "" end
    if r.is_in_cutscene == true then return true, "cutscene" end
    if r.is_motion_play == true then return true, "motion_play" end
    if r.is_arm_jacked == true then return true, "arm_jacked" end
    return false, ""
end

-- Chris look-aside pulses is_in_cutscene for ~1 frame; that must not abort reload.
local function cinematic_blocked()
    local raw, why = cinematic_raw()
    if not raw then
        GATE.cine_since = 0.0
        return false, ""
    end
    local t = os.clock()
    if (tonumber(GATE.cine_since) or 0) <= 0 then
        GATE.cine_since = t
    end
    local hold = tonumber(GATE.cine_hold_s) or 0.12
    if (t - GATE.cine_since) < hold then
        return false, ""
    end
    return true, why
end

local function menu_blocked()
    local fn = rawget(_G, "__vr_is_menu_blocking")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        if ok and v == true then return true, "menu_holster" end
    end
    if rawget(_G, "__vr_settings_menu_open") == true then
        return true, "settings_overlay"
    end
    sample_menu_manager(false)
    -- Do not use sticky isOpenPauseMenu (ammo HUD: True after Continue).
    if GATE.mm_inv == true then return true, "inventory" end
    if GATE.mm_box == true then return true, "itembox" end
    if GATE.mm_map == true then return true, "map" end
    if GATE.mm_freeze == true then return true, "freeze" end
    if (tonumber(GATE.open_list_n) or 0) > 0 then return true, "open_list" end
    return false, ""
end

local function compute_blocked()
    local r = re8()
    if r == nil or r.status == nil then
        return true, "no_status"
    end
    if r.can_use_hands ~= true then
        return true, "no_hands"
    end
    local ok_c, why_c = cinematic_blocked()
    if ok_c then return true, why_c end
    local ok_m, why_m = menu_blocked()
    if ok_m then return true, why_m end
    return false, ""
end

function M.is_blocked()
    local blocked, reason = compute_blocked()
    GATE.blocked = blocked == true
    GATE.reason = blocked and tostring(reason or "") or ""
    return GATE.blocked
end

function M.reason()
    return tostring(GATE.reason or "")
end

function M.tick()
    sample_menu_manager(false)
    GATE.prev_blocked = GATE.blocked == true
    local blocked = M.is_blocked()
    return blocked
end

function M.rising_edge()
    return GATE.blocked == true and GATE.prev_blocked ~= true
end

function M.status()
    return {
        blocked = GATE.blocked == true,
        prev_blocked = GATE.prev_blocked == true,
        reason = GATE.reason,
        mm_inv = GATE.mm_inv == true,
        mm_box = GATE.mm_box == true,
        mm_map = GATE.mm_map == true,
        mm_freeze = GATE.mm_freeze == true,
        open_list_n = tonumber(GATE.open_list_n) or 0,
    }
end

local function is_interaction_blocked()
    return M.is_blocked() == true
end

rawset(_G, "__vr_is_interaction_blocked", is_interaction_blocked)
rawset(_G, "__vr_interaction_gate", M)

pcall(function()
    if log and log.info then
        log.info("[re7_vr_interaction_gate] loaded")
    end
end)

return M
