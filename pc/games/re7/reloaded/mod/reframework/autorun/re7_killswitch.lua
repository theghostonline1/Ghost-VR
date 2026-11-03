-- re7_killswitch: cut VR hand IK at death-animation start so arms follow
-- the death pose instead of controllers; restore after session restart.

if reframework.get_game_name and reframework:get_game_name() ~= "re7" then
    return {}
end

local M = {}

local KS = {
    enabled = true,
    active = false,
    prev_active = false,
    reason = "",
    player_addr = 0,
    was_loading = false,
    status = nil,
    game_mgr = nil,
    player_status_typeof = nil,
    prev_override = nil,
    our_override = nil,
}

--------------------------------------------------
-- OpenXR auto standing height (isolated from death IK)
--------------------------------------------------

local CFG_PATH = "re7_vr/re7_killswitch.json"

local CFG = {
    auto_standing_height_openxr = true,
    auto_standing_height_grace_s = 3.0,
    auto_standing_height_frame_delay = 60,
}

local auto_height = {
    vr_latched = false,
    grace_until = 0.0,
    frame_delay = 0,
    attempts = 0,
    done = false,
    last_log_t = 0.0,
    MAX_ATTEMPTS = 12,
}

local function save_cfg()
    pcall(function() json.dump_file(CFG_PATH, CFG) end)
end

local function load_cfg()
    local ok, data = pcall(function() return json.load_file(CFG_PATH) end)
    if not ok or type(data) ~= "table" then
        save_cfg()
        return
    end
    if data.auto_standing_height_openxr ~= nil then
        CFG.auto_standing_height_openxr = data.auto_standing_height_openxr == true
    end
    if type(data.auto_standing_height_grace_s) == "number" then
        CFG.auto_standing_height_grace_s = data.auto_standing_height_grace_s
    end
    if type(data.auto_standing_height_frame_delay) == "number" then
        CFG.auto_standing_height_frame_delay = data.auto_standing_height_frame_delay
    end
end

local function reset_auto_height_state()
    auto_height.vr_latched = false
    auto_height.grace_until = 0.0
    auto_height.frame_delay = 0
    auto_height.attempts = 0
    auto_height.done = false
    auto_height.last_log_t = 0.0
end

local function is_valid_hmd_position(pos)
    if pos == nil or pos.x == nil or pos.y == nil or pos.z == nil then
        return false
    end
    if math.abs(pos.x) < 1e-6 and math.abs(pos.y) < 1e-6 and math.abs(pos.z) < 1e-6 then
        return false
    end
    return true
end

local function auto_height_openxr_active()
    if not vrmod then
        return false
    end
    if type(vrmod.is_openxr_loaded) == "function" then
        local ok, loaded = pcall(vrmod.is_openxr_loaded, vrmod)
        if ok and loaded == true then
            return true
        end
    end
    return false
end

local function auto_height_hmd_active()
    if not vrmod or type(vrmod.is_hmd_active) ~= "function" then
        return false
    end
    local ok, active = pcall(vrmod.is_hmd_active, vrmod)
    return ok and active == true
end

local function auto_height_scene_loading()
    local loading = false
    pcall(function()
        local gm = sdk.get_managed_singleton("app.GameManager")
        if gm ~= nil then
            loading = gm:call("get_IsSceneLoading") == true
        end
    end)
    return loading == true
end

local function auto_height_log_throttled(msg)
    local now = os.clock()
    if (now - auto_height.last_log_t) < 2.0 then
        return
    end
    auto_height.last_log_t = now
    pcall(function()
        if log and log.info then
            log.info(msg)
        end
    end)
end

local function perform_auto_standing_height_reset()
    if not vrmod then
        return false
    end
    if type(vrmod.get_position) ~= "function"
        or type(vrmod.get_standing_origin) ~= "function"
        or type(vrmod.set_standing_origin) ~= "function" then
        return false
    end

    local hmd = nil
    pcall(function() hmd = vrmod:get_position(0) end)
    if not is_valid_hmd_position(hmd) then
        return false
    end

    local origin = nil
    pcall(function() origin = vrmod:get_standing_origin() end)
    if origin == nil or origin.x == nil or origin.y == nil or origin.z == nil then
        return false
    end

    if type(vrmod.recenter_view) == "function" then
        pcall(function() vrmod:recenter_view() end)
    end

    local old_y = origin.y
    local w = origin.w or 1.0
    pcall(function()
        vrmod:set_standing_origin(Vector4f.new(origin.x, hmd.y, origin.z, w))
    end)

    pcall(function()
        if log and log.info then
            log.info(string.format(
                "[re7_killswitch] Auto standing height (OpenXR): %.3f -> %.3f (attempt %d)",
                old_y, hmd.y, auto_height.attempts + 1))
        end
    end)
    return true
end

local function tick_auto_standing_height()
    if auto_height.done or not CFG.auto_standing_height_openxr then
        return
    end

    if not auto_height_openxr_active() or not auto_height_hmd_active() then
        return
    end

    if auto_height_scene_loading() then
        return
    end

    if not auto_height.vr_latched then
        auto_height.vr_latched = true
        local grace = tonumber(CFG.auto_standing_height_grace_s) or 3.0
        if grace < 0.5 then grace = 0.5 end
        if grace > 15.0 then grace = 15.0 end
        auto_height.grace_until = os.clock() + grace
        auto_height.frame_delay = 0
        auto_height.attempts = 0
        pcall(function()
            if log and log.info then
                log.info(string.format(
                    "[re7_killswitch] OpenXR+HMD latched, auto height in %.1fs",
                    grace))
            end
        end)
        return
    end

    if os.clock() < auto_height.grace_until then
        return
    end

    local delay = math.floor(tonumber(CFG.auto_standing_height_frame_delay) or 60)
    if delay < 0 then delay = 0 end
    if delay > 600 then delay = 600 end
    if auto_height.frame_delay < delay then
        auto_height.frame_delay = auto_height.frame_delay + 1
        return
    end

    if perform_auto_standing_height_reset() then
        auto_height.done = true
        return
    end

    auto_height.attempts = auto_height.attempts + 1
    if auto_height.attempts >= auto_height.MAX_ATTEMPTS then
        pcall(function()
            if log and log.warn then
                log.warn("[re7_killswitch] Auto standing height gave up after max attempts")
            end
        end)
        auto_height.done = true
        return
    end

    auto_height_log_throttled("[re7_killswitch] Auto standing height retry pending valid HMD pose")
end

pcall(load_cfg)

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

local function player_addr_of(player)
    if not managed_alive(player) then return 0 end
    local addr = 0
    pcall(function()
        if player.get_address then
            addr = tonumber(player:get_address()) or 0
        end
    end)
    return addr
end

local function get_player()
    local om = nil
    pcall(function()
        om = sdk.get_managed_singleton("app.ObjectManager")
    end)
    if not managed_alive(om) then return nil end
    local player = nil
    pcall(function() player = om:get_field("PlayerObj") end)
    if managed_alive(player) then return player end
    return nil
end

local function get_game_manager()
    local gm = KS.game_mgr
    if not managed_alive(gm) then
        pcall(function()
            gm = sdk.get_managed_singleton("app.GameManager")
        end)
        KS.game_mgr = gm
    end
    if managed_alive(gm) then return gm end
    return nil
end

local function get_player_status(player)
    if not managed_alive(player) then
        KS.status = nil
        return nil
    end
    local st = KS.status
    if managed_alive(st) then
        local ok_go, go = pcall(function() return st:call("get_GameObject") end)
        if ok_go and go == player then
            return st
        end
    end
    if KS.player_status_typeof == nil then
        pcall(function() KS.player_status_typeof = sdk.typeof("app.PlayerStatus") end)
    end
    local t = KS.player_status_typeof
    if t == nil then return nil end
    st = nil
    pcall(function()
        st = player:call("getComponent(System.Type)", t)
    end)
    KS.status = st
    if managed_alive(st) then return st end
    return nil
end

local function call_bool(obj, method_name)
    if not managed_alive(obj) then return false end
    local ok, val = pcall(function() return obj:call(method_name) end)
    return ok and val == true
end

local function field_bool(obj, field_name)
    if not managed_alive(obj) then return false end
    local ok, val = pcall(function() return obj:get_field(field_name) end)
    return ok and val == true
end

-- Returns active, reason. Death-anim flags first; GameOver is fallback only.
local function sample_death_state()
    local reasons = {}
    local status = get_player_status(get_player())
    local health_zero = call_bool(status, "get_isHealthZero")
    local dead_internal = call_bool(status, "get_IsDeadInternal")
    local dead_action = call_bool(status, "get_IsDeadAction")
    local is_dead = call_bool(status, "get_IsDead")

    if health_zero then reasons[#reasons + 1] = "isHealthZero" end
    if dead_internal then reasons[#reasons + 1] = "IsDeadInternal" end
    if dead_action then reasons[#reasons + 1] = "IsDeadAction" end
    if is_dead then reasons[#reasons + 1] = "IsDead" end

    local death_anim = health_zero or dead_internal or dead_action or is_dead

    local gm = get_game_manager()
    local game_over = call_bool(gm, "isGameOver") or field_bool(gm, "IsGameOver")
    if game_over then reasons[#reasons + 1] = "IsGameOver" end

    local active = death_anim or game_over
    local reason = ""
    if active then
        reason = table.concat(reasons, "+")
        if reason == "" then reason = "unknown" end
    end
    return active, reason
end

local function force_hand_ik_transition_zero()
    local r = re8()
    if r == nil then return end
    local function zero_one(ik)
        if not managed_alive(ik) then return end
        pcall(function() ik:set_field("Transition", 0.0) end)
    end
    zero_one(r.left_hand_ik)
    zero_one(r.right_hand_ik)
end

local function killswitch_override()
    if KS.enabled == true and KS.active == true then
        force_hand_ik_transition_zero()
        return true
    end
    local prev = KS.prev_override
    if type(prev) == "function" then
        local ok, handled = pcall(prev)
        if ok and handled == true then
            return true
        end
    end
    return false
end

-- Rising edge: capture current override once and become outermost.
local function install_on_activate()
    if KS.our_override == nil then
        KS.our_override = killswitch_override
    end
    local cur = rawget(_G, "__re7_arm_ik_update_override")
    if cur ~= KS.our_override then
        KS.prev_override = cur
    end
    rawset(_G, "__re7_arm_ik_update_override", KS.our_override)
end

-- While active: if displaced, reinstall without changing prev (avoids cycles).
local function reassert_while_active()
    if KS.our_override == nil then
        KS.our_override = killswitch_override
    end
    local cur = rawget(_G, "__re7_arm_ik_update_override")
    if cur ~= KS.our_override then
        rawset(_G, "__re7_arm_ik_update_override", KS.our_override)
    end
end

-- Falling edge: restore captured prev if we still own the slot.
local function uninstall_on_deactivate()
    if KS.our_override == nil then return end
    local cur = rawget(_G, "__re7_arm_ik_update_override")
    if cur == KS.our_override then
        rawset(_G, "__re7_arm_ik_update_override", KS.prev_override)
    end
end

local function set_active(active, reason)
    local was = KS.active == true
    KS.prev_active = was
    KS.active = active == true
    KS.reason = reason or ""
    rawset(_G, "__vr_ik_killswitch_active", KS.active)

    if KS.active and not was then
        install_on_activate()
        pcall(function()
            log.info("[re7_killswitch] IK off: " .. tostring(KS.reason))
        end)
    elseif (not KS.active) and was then
        uninstall_on_deactivate()
        pcall(function()
            log.info("[re7_killswitch] IK restored")
        end)
        KS.reason = ""
    end
end

local function tick()
    if KS.enabled ~= true then
        if KS.active then
            set_active(false, "")
        end
        return
    end

    local player = get_player()
    local addr = player_addr_of(player)

    local loading = false
    pcall(function()
        local gm = get_game_manager()
        if gm then
            loading = gm:call("get_IsSceneLoading") == true
        end
    end)

    -- Session restart edges: force clear so IK can return after continue/load.
    if KS.player_addr ~= 0 and addr ~= 0 and addr ~= KS.player_addr then
        set_active(false, "")
    end
    if KS.was_loading and not loading then
        set_active(false, "")
    end
    KS.player_addr = addr
    KS.was_loading = loading

    local active, reason = sample_death_state()
    set_active(active, reason)

    if KS.active then
        force_hand_ik_transition_zero()
        reassert_while_active()
    end
end

re.on_pre_application_entry("UpdateBehavior", function()
    tick_auto_standing_height()
    tick()
end)

re.on_draw_ui(function()
end)

re.on_script_reset(function()
    uninstall_on_deactivate()
    KS.active = false
    KS.reason = ""
    rawset(_G, "__vr_ik_killswitch_active", false)
    reset_auto_height_state()
end)

KS.our_override = killswitch_override
rawset(_G, "__vr_ik_killswitch_active", false)
rawset(_G, "__re7_killswitch", M)

pcall(function()
    if log and log.info then
        log.info("[re7_killswitch] loaded")
    end
end)

function M.is_active()
    return KS.active == true
end

function M.reason()
    return KS.reason
end

function M.status()
    return {
        enabled = KS.enabled == true,
        active = KS.active == true,
        reason = KS.reason,
    }
end

return M
