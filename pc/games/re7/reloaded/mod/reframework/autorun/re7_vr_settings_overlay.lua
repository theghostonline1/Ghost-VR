-- RE7 VR Settings Overlay bridge
-- Requires re7_vr_settings_overlay.dll in reframework/plugins/
--
-- Opens an in-headset ImGui panel (OpenVR overlay / OpenXR quad) and draws
-- existing __vr_ui_callbacks (holster calibration, etc.) into it.
--
-- Point either controller at the panel and pull trigger to click.
-- Toggle: Script Generated UI checkbox / Show Overlay button.

if reframework.get_game_name and reframework:get_game_name() ~= "re7" then
    return {}
end

local LOG_TAG = "[re7_vr_settings_overlay]"

local function log_info(msg)
    if log and log.info then
        pcall(function() log.info(LOG_TAG .. " " .. tostring(msg)) end)
    end
end

local overlay = rawget(_G, "vr_settings_overlay")
if overlay == nil then
    log_info("plugin module not loaded yet (place re7_vr_settings_overlay.dll in reframework/plugins)")
end

local CFG = {
    enabled = true,
    auto_feed_poses = true,
    -- C++ MenuShell owns the Options template; keep Lua shell off to avoid double-draw.
    use_menu_shell = false,
    draw_holster_callbacks = false, -- debug dump of __vr_ui_callbacks (off by default)
    show_in_ref_menu = true,
    -- Soft-pause via scene TimeScale (no native PauseMenu).
    pause_while_open = true,
    --  hold left X (A) ~0.25s to toggle. Shoulder gesture off by default.
    gesture_open_enabled = false,
    longpress_x_enabled = true,
    longpress_x_seconds = 0.25,
    gesture_y_close_enabled = true,
    -- HMD-relative left-shoulder zone (optional; off unless gesture_open_enabled).
    gesture_off_right = -0.28,
    gesture_off_up = -0.18,
    gesture_off_forward = 0.06,
    gesture_trigger_dist = 0.18,
    gesture_release_dist = 0.28,
    gesture_cooldown = 0.7,
    -- Master pack toggle (persisted separately from per-module enables).
    master_enabled = true,
    overlay_json = "re7_vr/re7_vr_overlay.json",
    sync_bootstrapped = false,
}

local menu_shell = nil

CFG.load_master = function()
    local data = nil
    pcall(function() data = json.load_file(CFG.overlay_json) end)
    if type(data) == "table" and data.master_enabled ~= nil then
        CFG.master_enabled = data.master_enabled == true
    else
        CFG.master_enabled = true
    end
    rawset(_G, "__vr_reloaded_master_enabled", CFG.master_enabled ~= false)
end

CFG.save_master = function()
    pcall(function()
        json.dump_file(CFG.overlay_json, {
            master_enabled = CFG.master_enabled ~= false,
        })
    end)
    rawset(_G, "__vr_reloaded_master_enabled", CFG.master_enabled ~= false)
end

CFG.sync_settings = function(api)
    if api == nil then
        return
    end
    if not CFG.sync_bootstrapped then
        CFG.load_master()
        if api.set_bool then
            api.set_bool("master.enabled", CFG.master_enabled ~= false, false)
        end
        CFG.sync_bootstrapped = true
    end

    local binds = rawget(_G, "__re7_vr_overlay_bind")
    local dirty = false
    if api.consume_dirty then
        dirty = api.consume_dirty() == true
    end
    if dirty then
        if api.get_bool then
            local m = api.get_bool("master.enabled", CFG.master_enabled ~= false)
            if m ~= (CFG.master_enabled ~= false) then
                CFG.master_enabled = m == true
                CFG.save_master()
            end
        end
        if type(binds) == "table" then
            for _, b in pairs(binds) do
                if type(b) == "table" and type(b.pull) == "function" then
                    pcall(b.pull, api)
                end
            end
        end
    end

    if type(binds) == "table" then
        for _, b in pairs(binds) do
            if type(b) == "table" and type(b.push) == "function" then
                pcall(b.push, api)
            end
        end
    end
    if api.set_bool then
        api.set_bool("master.enabled", CFG.master_enabled ~= false, false)
    end
end

local function resolve_menu_shell()
    -- Prefer global set by autorun of re7_vr_menu_shell.lua (require may return true).
    if type(rawget(_G, "re7_vr_menu_shell")) == "table"
        and type(_G.re7_vr_menu_shell.draw) == "function" then
        return _G.re7_vr_menu_shell, "global"
    end

    local ok, mod = pcall(require, "re7_vr_menu_shell")
    if ok and type(mod) == "table" and type(mod.draw) == "function" then
        _G.re7_vr_menu_shell = mod
        return mod, "require"
    end
    return nil, "fail"
end

-- vrmod:get_rotation returns Matrix4x4f, not a quaternion.
local function mat_to_xyzw(m)
    if m == nil then
        return nil
    end
    local q = nil
    pcall(function()
        if m.to_quat then
            q = m:to_quat()
        end
    end)
    if q ~= nil and type(q.x) == "number" and type(q.w) == "number" then
        return q.x, q.y, q.z, q.w
    end
    -- Fallback: extract from matrix columns (glm style).
    local ok, x, y, z, w = pcall(function()
        local c0, c1, c2 = m[0], m[1], m[2]
        if not (c0 and c1 and c2) then
            return nil
        end
        local tr = c0.x + c1.y + c2.z
        if tr > 0 then
            local s = math.sqrt(tr + 1.0) * 2.0
            return (c1.z - c2.y) / s, (c2.x - c0.z) / s, (c0.y - c1.x) / s, 0.25 * s
        end
        return 0.0, 0.0, 0.0, 1.0
    end)
    if ok and x ~= nil then
        return x, y, z, w
    end
    return nil
end

local function controller_indices()
    local left, right = 1, 2
    if vrmod == nil then
        return left, right
    end
    pcall(function()
        if vrmod.get_controllers then
            local c = vrmod:get_controllers()
            if c ~= nil then
                if c[1] ~= nil then left = c[1] end
                if c[2] ~= nil then right = c[2] end
            end
        end
        if vrmod.get_left_controller_index then
            left = vrmod:get_left_controller_index() or left
        end
        if vrmod.get_right_controller_index then
            right = vrmod:get_right_controller_index() or right
        end
    end)
    return left, right
end

-- Shoulder reach + Y close (pattern from holster FLASH / HMD zone).
local GESTURE = {
    in_zone = false,
    last_dist = -1,
    last_toggle_t = -1,
    y_prev = false,
    status = "",
    --   long-press left X (A on left joystick).
    x_hold_t = 0,
    x_long_fired = false,
    x_prev = false,
}

local function vec3_len(v)
    if not v then return 0 end
    return math.sqrt((v.x or 0) ^ 2 + (v.y or 0) ^ 2 + (v.z or 0) ^ 2)
end

local function vec3_norm(v)
    local l = vec3_len(v)
    if l < 1e-6 then return nil end
    return { x = v.x / l, y = v.y / l, z = v.z / l }
end

local function vec3_dist(a, b)
    if not a or not b then return 999 end
    local dx = (a.x or 0) - (b.x or 0)
    local dy = (a.y or 0) - (b.y or 0)
    local dz = (a.z or 0) - (b.z or 0)
    return math.sqrt(dx * dx + dy * dy + dz * dz)
end

GESTURE.get_left_hand = function()
    local fn = rawget(_G, "__re7_holster_get_left_hand_world")
    if type(fn) == "function" then
        local ok, pos = pcall(fn)
        if ok and pos and type(pos.x) == "number" then
            return pos, "holster"
        end
    end
    local re8vr = rawget(_G, "re8vr")
    if re8vr and re8vr.last_left_hand_position
        and type(re8vr.last_left_hand_position.x) == "number" then
        return re8vr.last_left_hand_position, "re8vr"
    end
    if vrmod and vrmod.get_position then
        local left_idx = controller_indices()
        local p = nil
        pcall(function() p = vrmod:get_position(left_idx) end)
        if p and type(p.x) == "number" then
            return p, "vrmod"
        end
    end
    return nil, nil
end

GESTURE.get_left_joystick = function()
    local fn = rawget(_G, "__re7_holster_get_left_joystick")
    if type(fn) == "function" then
        local ok, lj = pcall(fn)
        if ok and lj ~= nil then
            return lj
        end
    end
    local lj = nil
    pcall(function()
        if vrmod and vrmod.get_left_joystick then
            lj = vrmod:get_left_joystick()
        end
    end)
    return lj
end

GESTURE.hmd_basis = function()
    if vrmod == nil or not vrmod.get_transform then
        return nil
    end
    local m = nil
    pcall(function() m = vrmod:get_transform(0) end)
    if not m then
        return nil
    end
    local pos, right, up, fwd = nil, nil, nil, nil
    pcall(function()
        pos = { x = m[3].x, y = m[3].y, z = m[3].z }
        right = vec3_norm({ x = m[0].x, y = m[0].y, z = m[0].z })
        up = vec3_norm({ x = m[1].x, y = m[1].y, z = m[1].z })
        fwd = vec3_norm({ x = m[2].x, y = m[2].y, z = m[2].z })
    end)
    if pos and right and up and fwd then
        return pos, right, up, fwd
    end
    return nil
end

GESTURE.zone_pos = function()
    -- HMD-relative left-shoulder zone only (avoid per-frame joint SDK calls).
    local hmd, right, up, fwd = GESTURE.hmd_basis()
    if not hmd then
        return nil, nil
    end
    local ox = tonumber(CFG.gesture_off_right) or -0.28
    local oy = tonumber(CFG.gesture_off_up) or -0.18
    local oz = tonumber(CFG.gesture_off_forward) or 0.06
    return {
        x = hmd.x + ox * right.x + oy * up.x + oz * fwd.x,
        y = hmd.y + ox * right.y + oy * up.y + oz * fwd.y,
        z = hmd.z + ox * right.z + oy * up.z + oz * fwd.z,
    }, "hmd"
end

GESTURE.left_y_down = function()
    -- Quest/Index left Y maps to B-button action on the left joystick.
    local lj = GESTURE.get_left_joystick()
    if vrmod == nil or lj == nil then
        return false
    end
    local down = false
    pcall(function()
        local b = vrmod:get_action_b_button()
        if b and vrmod:is_action_active(b, lj) then
            down = true
        end
    end)
    return down
end

GESTURE.feed_hmd_once = function()
    if overlay == nil or vrmod == nil then
        return
    end
    pcall(function()
        local hp = vrmod:get_position(0)
        local hr = vrmod:get_rotation(0)
        if hp and hr then
            local qx, qy, qz, qw = mat_to_xyzw(hr)
            if qx and overlay.set_hmd_pose then
                overlay.set_hmd_pose(hp.x, hp.y, hp.z, qx, qy, qz, qw)
            end
        end
    end)
end

-- Soft-pause: scene TimeScale 0 while overlay open (no native PauseMenu).
local PAUSE = {
    active = false,
    saved_scale = 1.0,
    saved_global = 1.0,
    last_vis = false,
}

PAUSE.get_scene = function()
    local scene = nil
    pcall(function()
        local sm = sdk.get_native_singleton("via.SceneManager")
        local td = sdk.find_type_definition("via.SceneManager")
        if sm == nil or td == nil then
            return
        end
        -- EMV uses get_CurrentScene() with parentheses for native method resolve.
        scene = sdk.call_native_func(sm, td, "get_CurrentScene()")
        if scene == nil then
            scene = sdk.call_native_func(sm, td, "get_CurrentScene")
        end
    end)
    return scene
end

PAUSE.get_timescale = function(scene)
    if scene == nil then
        return nil
    end
    local scale = nil
    pcall(function()
        scale = scene:call("get_TimeScale()")
    end)
    if type(scale) ~= "number" then
        pcall(function()
            scale = scene:call("get_TimeScale")
        end)
    end
    return tonumber(scale)
end

PAUSE.set_timescale = function(scene, value)
    if scene == nil or type(value) ~= "number" then
        return false
    end
    local ok = pcall(function()
        scene:call("set_TimeScale(System.Single)", value)
    end)
    if not ok then
        ok = pcall(function()
            scene:call("set_TimeScale", value)
        end)
    end
    return ok == true
end

PAUSE.set_global_speed = function(value)
    if type(value) ~= "number" then
        return false
    end
    local ok = pcall(function()
        local app = sdk.get_native_singleton("via.Application")
        local td = sdk.find_type_definition("via.Application")
        if app == nil or td == nil then
            error("no application")
        end
        sdk.call_native_func(app, td, "set_GlobalSpeed(System.Single)", value)
    end)
    if not ok then
        ok = pcall(function()
            local app = sdk.get_native_singleton("via.Application")
            local td = sdk.find_type_definition("via.Application")
            sdk.call_native_func(app, td, "set_GlobalSpeed", value)
        end)
    end
    return ok == true
end

PAUSE.get_global_speed = function()
    local speed = nil
    pcall(function()
        local app = sdk.get_native_singleton("via.Application")
        local td = sdk.find_type_definition("via.Application")
        if app == nil or td == nil then
            return
        end
        speed = sdk.call_native_func(app, td, "get_GlobalSpeed()")
        if type(speed) ~= "number" then
            speed = sdk.call_native_func(app, td, "get_GlobalSpeed")
        end
    end)
    return tonumber(speed)
end

PAUSE.apply = function()
    if CFG.pause_while_open == false then
        return
    end
    local scene = PAUSE.get_scene()
    if not PAUSE.active then
        local cur = PAUSE.get_timescale(scene)
        if cur ~= nil and cur > 0.0001 then
            PAUSE.saved_scale = cur
        else
            PAUSE.saved_scale = 1.0
        end
        local gs = PAUSE.get_global_speed()
        if gs ~= nil and gs > 0.0001 then
            PAUSE.saved_global = gs
        else
            PAUSE.saved_global = 1.0
        end
        PAUSE.active = true
    end
    if scene ~= nil then
        PAUSE.set_timescale(scene, 0.0)
    end
    PAUSE.set_global_speed(0.0)
    rawset(_G, "__vr_settings_menu_open", true)
end

PAUSE.restore = function()
    if not PAUSE.active then
        rawset(_G, "__vr_settings_menu_open", false)
        return
    end
    local scene = PAUSE.get_scene()
    local restore = tonumber(PAUSE.saved_scale) or 1.0
    if restore < 0.0001 then
        restore = 1.0
    end
    local grestore = tonumber(PAUSE.saved_global) or 1.0
    if grestore < 0.0001 then
        grestore = 1.0
    end
    if scene ~= nil then
        PAUSE.set_timescale(scene, restore)
    end
    PAUSE.set_global_speed(grestore)
    PAUSE.active = false
    rawset(_G, "__vr_settings_menu_open", false)
end

PAUSE.tick = function(vis)
    if vis then
        if CFG.pause_while_open ~= false then
            PAUSE.apply()
        elseif PAUSE.active then
            PAUSE.restore()
        else
            rawset(_G, "__vr_settings_menu_open", true)
        end
    else
        if PAUSE.active or PAUSE.last_vis then
            PAUSE.restore()
        end
        rawset(_G, "__vr_settings_menu_open", false)
    end
    PAUSE.last_vis = vis == true
end

GESTURE.open_menu = function()
    if overlay == nil then
        return false
    end
    GESTURE.feed_hmd_once()
    if overlay.show then
        overlay.show()
    end
    PAUSE.apply()
    return true
end

GESTURE.close_menu = function()
    if overlay == nil then
        return false
    end
    if overlay.hide then
        overlay.hide()
    end
    PAUSE.restore()
    return true
end

GESTURE.toggle_menu = function()
    if overlay == nil then
        return false
    end
    local vis = overlay.is_visible and overlay.is_visible()
    if vis then
        return GESTURE.close_menu()
    end
    return GESTURE.open_menu()
end

GESTURE.interaction_blocked = function()
    local fn = rawget(_G, "__vr_is_interaction_blocked")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        return ok and v == true
    end
    local gate = rawget(_G, "__vr_interaction_gate")
    if type(gate) == "table" and type(gate.is_blocked) == "function" then
        local ok, v = pcall(function() return gate.is_blocked() end)
        return ok and v == true
    end
    return false
end

GESTURE.left_a_down = function()
    if vrmod == nil then
        return false
    end
    local lj = GESTURE.get_left_joystick()
    if not lj then
        return false
    end
    local down = false
    pcall(function()
        local a = vrmod:get_action_a_button()
        if a and vrmod:is_action_active(a, lj) then
            down = true
        end
    end)
    return down
end

GESTURE.tick_longpress_x = function(vis)
    if CFG.longpress_x_enabled == false then
        GESTURE.x_hold_t = 0
        GESTURE.x_long_fired = false
        GESTURE.x_prev = false
        return false
    end

    local down = GESTURE.left_a_down()
    local now = os.clock()
    local hold_need = tonumber(CFG.longpress_x_seconds) or 0.25

    if down then
        if not GESTURE.x_prev then
            GESTURE.x_hold_t = now
            GESTURE.x_long_fired = false
        end
        local held = now - (GESTURE.x_hold_t or now)
        if (not GESTURE.x_long_fired) and held >= hold_need then
            if (not vis) and GESTURE.interaction_blocked() then
                GESTURE.status = "blocked"
            else
                GESTURE.x_long_fired = true
                GESTURE.last_toggle_t = now
                local before = vis
                GESTURE.toggle_menu()
                GESTURE.status = before and "closed_long_x" or "opened_long_x"
                GESTURE.x_prev = down
                return true
            end
        end
    else
        GESTURE.x_hold_t = 0
        GESTURE.x_long_fired = false
    end
    GESTURE.x_prev = down
    return false
end

GESTURE.tick = function()
    if not CFG.enabled then
        return
    end
    overlay = rawget(_G, "vr_settings_overlay")
    if overlay == nil then
        return
    end

    local vis = overlay.is_visible and overlay.is_visible() == true

    --  : hold left X ~0.25s toggles (primary open/close).
    if GESTURE.tick_longpress_x(vis) then
        return
    end
    vis = overlay.is_visible and overlay.is_visible() == true

    -- Left Y closes while open (rising edge).
    if CFG.gesture_y_close_enabled ~= false then
        local y_now = GESTURE.left_y_down()
        local y_edge = y_now and not GESTURE.y_prev
        GESTURE.y_prev = y_now
        if y_edge and vis then
            GESTURE.close_menu()
            GESTURE.last_toggle_t = os.clock()
            GESTURE.status = "closed_y"
            return
        end
    else
        GESTURE.y_prev = false
    end

    if CFG.gesture_open_enabled == false then
        GESTURE.in_zone = false
        return
    end

    -- Don't open over game menus/cinematics; still allow close above.
    if (not vis) and GESTURE.interaction_blocked() then
        GESTURE.in_zone = false
        GESTURE.status = "blocked"
        return
    end

    local hand = GESTURE.get_left_hand()
    local zone, zsrc = GESTURE.zone_pos()
    if not hand or not zone then
        GESTURE.in_zone = false
        GESTURE.status = "no_pose"
        return
    end

    local d = vec3_dist(hand, zone)
    GESTURE.last_dist = d
    local was_in = GESTURE.in_zone == true
    local trig = tonumber(CFG.gesture_trigger_dist) or 0.18
    local rel = tonumber(CFG.gesture_release_dist) or 0.28
    if not GESTURE.in_zone then
        if d <= trig then
            GESTURE.in_zone = true
        end
    else
        if d > rel then
            GESTURE.in_zone = false
        end
    end

    local enter_edge = GESTURE.in_zone and not was_in
    if enter_edge then
        local now = os.clock()
        local cd = tonumber(CFG.gesture_cooldown) or 0.7
        if now - (GESTURE.last_toggle_t or -1) >= cd then
            GESTURE.last_toggle_t = now
            local before = vis
            GESTURE.toggle_menu()
            GESTURE.status = before and "closed_gesture" or "opened_gesture"
        else
            GESTURE.status = "cooldown"
        end
    end
end

local function feed_poses()
    overlay = rawget(_G, "vr_settings_overlay")
    vrmod = rawget(_G, "vrmod")
    if overlay == nil then
        return
    end
    local menu_vis = overlay.is_visible and overlay.is_visible() == true
    local toast_vis = overlay.is_toast_active and overlay.is_toast_active() == true
    if not menu_vis and not toast_vis then
        return
    end
    if not CFG.auto_feed_poses then
        return
    end
    if vrmod == nil then
        return
    end

    -- HMD only (gaze-follow). No hand poses / laser clicks.
    pcall(function()
        if vrmod.get_position and vrmod.get_rotation then
            local hp = vrmod:get_position(0)
            local hr = vrmod:get_rotation(0)
            if hp and hr then
                local qx, qy, qz, qw = mat_to_xyzw(hr)
                if qx then
                    overlay.set_hmd_pose(hp.x, hp.y, hp.z, qx, qy, qz, qw)
                end
            end
        end
    end)

    -- Nav input only while the Options menu is open (not toast).
    if not menu_vis or not overlay.set_nav_input then
        return
    end

    local lj, rj = nil, nil
    pcall(function()
        if vrmod.get_left_joystick then lj = vrmod:get_left_joystick() end
        if vrmod.get_right_joystick then rj = vrmod:get_right_joystick() end
    end)

    --  : left stick navigate; right A confirm; left Y / right B back.
    local sx, sy = 0.0, 0.0
    local a_down, b_down = false, false
    -- Prefer get_left_stick_axis (bound in REF). get_action_axis is NOT exposed.
    pcall(function()
        if vrmod.get_left_stick_axis then
            local ax = vrmod:get_left_stick_axis()
            if ax ~= nil then
                sx = tonumber(ax.x) or 0.0
                sy = tonumber(ax.y) or 0.0
            end
        end
    end)
    pcall(function()
        local function face(get_action, joy)
            if not joy or not get_action then
                return false
            end
            local act = get_action()
            if act and vrmod:is_action_active(act, joy) then
                return true
            end
            return false
        end
        a_down = face(function() return vrmod:get_action_a_button() end, rj)
        b_down = face(function() return vrmod:get_action_b_button() end, lj)
            or face(function() return vrmod:get_action_b_button() end, rj)
    end)
    pcall(function()
        overlay.set_nav_input(sx, sy, a_down, b_down)
    end)
end

local function draw_callback_dump()
    local list = rawget(_G, "__vr_ui_callbacks")
    if type(list) ~= "table" then
        imgui.text("No __vr_ui_callbacks registered yet.")
        return
    end

    local sorted = {}
    for i, cb in ipairs(list) do
        sorted[i] = cb
    end
    table.sort(sorted, function(a, b)
        local oa = (type(a) == "table" and a.order) or 1000
        local ob = (type(b) == "table" and b.order) or 1000
        return oa < ob
    end)

    for _, cb in ipairs(sorted) do
        local fn = cb
        if type(cb) == "table" then
            fn = cb.fn
        end
        if type(fn) == "function" then
            pcall(fn)
        end
    end
end

local function draw_into_overlay()
    -- C++ MenuShell draws the Options template. Do not draw Lua shell on top.
    if CFG.use_menu_shell then
        -- Alternate path kept for debugging only; leave off in CFG.
        if menu_shell == nil or type(menu_shell.draw) ~= "function" then
            menu_shell = resolve_menu_shell()
        end
        if menu_shell and type(menu_shell.draw) == "function" then
            pcall(menu_shell.draw)
            return
        end
        return
    end

    if CFG.draw_holster_callbacks then
        draw_callback_dump()
    end
end

local function try_bind()
    overlay = rawget(_G, "vr_settings_overlay")
    if overlay == nil then
        return false
    end
    if overlay._re7_bridge_bound then
        return true
    end
    overlay.clear_draw_callbacks()
    -- Still register callback for optional debug dump; C++ shell is primary UI.
    overlay.on_draw(draw_into_overlay)
    overlay._re7_bridge_bound = true
    log_info("bound overlay bridge (C++ MenuShell owns template UI)")
    return true
end

local TOAST = {
    shown = false,
    delay_s = 1.5,
    duration_s = 5.0,
    t0 = nil,
}

re.on_frame(function()
    if not CFG.enabled then
        if PAUSE.active then
            PAUSE.restore()
        end
        return
    end
    pcall(try_bind)
    overlay = rawget(_G, "vr_settings_overlay")
    local vis = overlay ~= nil and overlay.is_visible and overlay.is_visible() == true
    GESTURE.tick()
    overlay = rawget(_G, "vr_settings_overlay")
    vis = overlay ~= nil and overlay.is_visible and overlay.is_visible() == true
    PAUSE.tick(vis)
    feed_poses()
    if vis and overlay ~= nil then
        pcall(CFG.sync_settings, overlay)
    end

    if not TOAST.shown and overlay ~= nil and overlay.show_toast then
        if TOAST.t0 == nil then
            TOAST.t0 = os.clock()
        elseif (os.clock() - TOAST.t0) >= (tonumber(TOAST.delay_s) or 1.5) then
            TOAST.shown = true
            pcall(function()
                if overlay.recenter then overlay.recenter() end
                overlay.show_toast("", tonumber(TOAST.duration_s) or 5.0)
            end)
            log_info("startup toast shown")
        end
    end
end)

local function draw_ref_ui()
    if not CFG.show_in_ref_menu then
        return
    end
    if imgui.tree_node("Master Mod Toggle") then
        local c, v = imgui.checkbox("Master Mod Toggle##ovr_master", CFG.master_enabled ~= false)
        if c then
            CFG.master_enabled = v == true
            CFG.save_master()
            overlay = rawget(_G, "vr_settings_overlay")
            if overlay ~= nil and overlay.set_bool then
                pcall(function() overlay.set_bool("master.enabled", CFG.master_enabled ~= false, true) end)
            end
        end
        imgui.tree_pop()
    end
end

re.on_draw_ui(function()
    draw_ref_ui()
end)

_G.__vr_ui_callbacks = _G.__vr_ui_callbacks or {}

---------------------------------------------------------------------------
-- Display + upscaler settings (merged from re7_vr_fw_settings /
-- re7_vr_upscaler_settings). Nested bootstraps keep each function under
-- Lua's 200-local limit; shared fw_io owns re2_fw_config.txt I/O.
---------------------------------------------------------------------------

local function setup_fw_io()
    local CFG_NAME = "re2_fw_config.txt"
    local M = {}

    function M.overlay_api()
        return rawget(_G, "vr_settings_overlay")
    end

    function M.get_real_vrmod()
        local real = rawget(_G, "__re7_real_vrmod")
        if type(real) == "userdata" then
            return real
        end
        local v = rawget(_G, "vrmod")
        if type(v) == "userdata" then
            return v
        end
        return nil
    end

    function M.get_upscaler()
        return rawget(_G, "temporal_upscaler")
    end

    function M.fw_config_path()
        local path = nil
        pcall(function()
            if reframework.get_config_dir then
                path = reframework:get_config_dir()
            end
        end)
        if type(path) == "string" and path ~= "" then
            local sep = path:sub(-1)
            if sep ~= "\\" and sep ~= "/" then
                path = path .. "\\"
            end
            return path .. CFG_NAME
        end
        return CFG_NAME
    end

    -- pd-upscaler / REF load game-root re2_fw_config.txt. get_config_dir() often
    -- points at reframework\\data, so derive the install root without using "..".
    function M.game_root_fw_path()
        local dir = nil
        pcall(function()
            if reframework.get_config_dir then
                dir = reframework:get_config_dir()
            end
        end)
        if type(dir) ~= "string" or dir == "" then
            return CFG_NAME
        end
        local sep = dir:sub(-1)
        if sep == "\\" or sep == "/" then
            dir = dir:sub(1, -2)
        end
        local lower = string.lower(dir)
        local suffixes = {
            "\\reframework\\data",
            "/reframework/data",
            "\\reframework",
            "/reframework",
        }
        for i = 1, #suffixes do
            local suf = suffixes[i]
            if #lower >= #suf and lower:sub(-#suf) == suf then
                return dir:sub(1, #dir - #suf) .. "\\" .. CFG_NAME
            end
        end
        return dir .. "\\" .. CFG_NAME
    end

    function M.parse_bool(s, fallback)
        if s == nil then return fallback end
        local t = string.lower(tostring(s))
        if t == "true" or t == "1" or t == "yes" then return true end
        if t == "false" or t == "0" or t == "no" then return false end
        return fallback
    end

    function M.parse_int(s, fallback)
        if s == nil then return fallback end
        local n = tonumber(s)
        if n == nil then return fallback end
        return math.floor(n + 0.5)
    end

    function M.parse_float(s, fallback)
        if s == nil then return fallback end
        local n = tonumber(s)
        if n == nil then return fallback end
        return n
    end

    function M.parse_fw_map(text)
        local map = {}
        if type(text) ~= "string" then return map end
        for line in string.gmatch(text, "[^\r\n]+") do
            local k, v = string.match(line, "^%s*([%w_]+)%s*=%s*(.-)%s*$")
            if k then map[k] = v end
        end
        return map
    end

    function M.try_read_path(path)
        if type(path) ~= "string" or path == "" then
            return nil
        end
        if string.find(path, "..", 1, true) then
            return nil
        end
        local ok, f = pcall(io.open, path, "r")
        if not ok or f == nil then
            return nil
        end
        local ok2, text = pcall(function()
            return f:read("*a")
        end)
        pcall(function() f:close() end)
        if ok2 and type(text) == "string" and text ~= "" then
            return text
        end
        return nil
    end

    function M.read_fw_file()
        local primary = M.fw_config_path()
        local root = M.game_root_fw_path()
        local candidates = { root, primary, ".\\" .. CFG_NAME }
        local merged = {}
        local used_path = root
        local best_text = nil
        local best_len = -1
        for _, path in ipairs(candidates) do
            local text = M.try_read_path(path)
            if text then
                if #text > best_len then
                    best_len = #text
                    best_text = text
                    used_path = path
                end
                for k, v in pairs(M.parse_fw_map(text)) do
                    merged[k] = v
                end
            end
        end
        -- Overlay previously wrote TemporalUpscaler_* to config_dir/data. Prefer those
        -- values when present so menu/CACHE don't snap back to stale game-root state.
        local data_text = M.try_read_path(primary)
        if data_text and primary ~= root then
            for k, v in pairs(M.parse_fw_map(data_text)) do
                if string.find(k, "TemporalUpscaler_", 1, true) == 1 then
                    merged[k] = v
                end
            end
        end
        local root_text = M.try_read_path(root)
        if root_text then
            best_text = root_text
            used_path = root
        end
        if best_text == nil and next(merged) == nil then
            return nil, root, merged
        end
        if best_text == nil then
            local out = {}
            for k, v in pairs(merged) do
                out[#out + 1] = k .. "=" .. tostring(v)
            end
            return table.concat(out, "\n"), used_path, merged
        end
        return best_text, used_path, merged
    end

    local function write_fw_keys_to(path, text, map)
        local seen = {}
        local out_lines = {}
        for line in string.gmatch((text or "") .. "\n", "(.-)\r?\n") do
            local k = string.match(line, "^%s*([%w_]+)%s*=%s*(.-)%s*$")
            if k and map[k] ~= nil then
                out_lines[#out_lines + 1] = k .. "=" .. tostring(map[k])
                seen[k] = true
            else
                if line ~= "" or #out_lines > 0 then
                    out_lines[#out_lines + 1] = line
                end
            end
        end
        for k, v in pairs(map) do
            if not seen[k] then
                out_lines[#out_lines + 1] = k .. "=" .. tostring(v)
            end
        end
        local ok, f = pcall(io.open, path, "w")
        if not ok or f == nil then
            return false, 0
        end
        pcall(function()
            f:write(table.concat(out_lines, "\n"))
            if #out_lines > 0 then
                f:write("\n")
            end
            f:close()
        end)
        return true, #out_lines
    end

    function M.write_fw_keys(updates)
        local text, _, merged = M.read_fw_file()
        if type(text) ~= "string" then
            text = ""
        end
        local map = {}
        if type(merged) == "table" then
            for k, v in pairs(merged) do
                map[k] = v
            end
        else
            map = M.parse_fw_map(text)
        end
        for k, v in pairs(updates) do
            map[k] = v
        end

        local root = M.game_root_fw_path()
        local primary = M.fw_config_path()
        local root_text = M.try_read_path(root) or text
        local ok_root = write_fw_keys_to(root, root_text, map)
        local ok_native = false
        local api = M.overlay_api()
        if api ~= nil and api.fw_write_config_keys then
            local ok_call, res = pcall(function()
                return api.fw_write_config_keys(updates)
            end)
            ok_native = ok_call and res == true
            if ok_native then
                ok_root = true
            end
        end
        local ok_primary = true
        if primary ~= root then
            local primary_text = M.try_read_path(primary) or text
            ok_primary = write_fw_keys_to(primary, primary_text, map)
        end
        if log and log.info then
            pcall(function()
                log.info(string.format(
                    "[re7_vr_settings_overlay] write_fw root=%s ok=%s native=%s primary_ok=%s enabled=%s sharp=%s",
                    tostring(root), tostring(ok_root), tostring(ok_native), tostring(ok_primary),
                    tostring(updates["TemporalUpscaler_Enabled"] or map["TemporalUpscaler_Enabled"]),
                    tostring(updates["TemporalUpscaler_SharpnessAmount"] or map["TemporalUpscaler_SharpnessAmount"])))
            end)
        end
        return ok_root == true or ok_primary == true or ok_native == true
    end

    function M.patch_bool(key, value)
        local api = M.overlay_api()
        if api == nil or not api.fw_patch_bool then return false end
        local ok, res = pcall(function() return api.fw_patch_bool(key, value == true) end)
        return ok and res == true
    end

    function M.patch_int(key, value)
        local api = M.overlay_api()
        if api == nil or not api.fw_patch_int then return false end
        local ok, res = pcall(function() return api.fw_patch_int(key, value) end)
        return ok and res == true
    end

    function M.patch_float(key, value)
        local api = M.overlay_api()
        if api == nil or not api.fw_patch_float then return false end
        local ok, res = pcall(function() return api.fw_patch_float(key, value) end)
        return ok and res == true
    end

    function M.cfg_name()
        return CFG_NAME
    end

    return M
end

local function setup_display_settings(fw_io)
    local KEYS = {
        hide_upper = "RE8VR_HideUpperBody",
        hide_lower = "RE8VR_HideLowerBody",
        autohide_upper = "RE8VR_AutoHideUpperBodyCutscenes",
        autohide_lower = "RE8VR_AutoHideLowerBodyCutscenes",
        decoupled_pitch = "VR_DecoupledPitch",
        hmd_audio = "VR_HMDOrientedAudio",
    }

    local CACHE = {
        hide_upper = false,
        hide_lower = false,
        autohide_upper = true,
        autohide_lower = true,
        decoupled_pitch = false,
        hmd_audio = true,
        loaded = false,
    }

    local NEED_PATCH = false
    local SKIP_PUSH_REFRESH = false

    local function has_method(obj, name)
        if obj == nil or type(name) ~= "string" then return false end
        local ok, v = pcall(function() return obj[name] end)
        return ok and v ~= nil
    end

    local function sync_cache_from_map(map)
        CACHE.hide_upper = fw_io.parse_bool(map[KEYS.hide_upper], CACHE.hide_upper)
        CACHE.hide_lower = fw_io.parse_bool(map[KEYS.hide_lower], CACHE.hide_lower)
        CACHE.autohide_upper = fw_io.parse_bool(map[KEYS.autohide_upper], CACHE.autohide_upper)
        CACHE.autohide_lower = fw_io.parse_bool(map[KEYS.autohide_lower], CACHE.autohide_lower)
        CACHE.decoupled_pitch = fw_io.parse_bool(map[KEYS.decoupled_pitch], CACHE.decoupled_pitch)
        CACHE.hmd_audio = fw_io.parse_bool(map[KEYS.hmd_audio], CACHE.hmd_audio)
        CACHE.loaded = true
    end

    local function load_cache()
        local text = fw_io.read_fw_file()
        if text then
            sync_cache_from_map(fw_io.parse_fw_map(text))
        else
            CACHE.loaded = true
        end
    end

    local function persist_all_from_cache()
        fw_io.write_fw_keys({
            [KEYS.hide_upper] = CACHE.hide_upper and "true" or "false",
            [KEYS.hide_lower] = CACHE.hide_lower and "true" or "false",
            [KEYS.autohide_upper] = CACHE.autohide_upper and "true" or "false",
            [KEYS.autohide_lower] = CACHE.autohide_lower and "true" or "false",
            [KEYS.decoupled_pitch] = CACHE.decoupled_pitch and "true" or "false",
            [KEYS.hmd_audio] = CACHE.hmd_audio and "true" or "false",
        })
    end

    local function apply_body_live()
        local patch_u = fw_io.patch_bool(KEYS.hide_upper, CACHE.hide_upper == true)
        fw_io.patch_bool(KEYS.hide_lower, CACHE.hide_lower == true)
        fw_io.patch_bool(KEYS.autohide_upper, CACHE.autohide_upper == true)
        fw_io.patch_bool(KEYS.autohide_lower, CACHE.autohide_lower == true)
        local r = rawget(_G, "re8vr")
        local ok_u = false
        if r ~= nil then
            ok_u = pcall(function() r:set_hide_upper_body(CACHE.hide_upper == true) end)
            pcall(function() r:set_hide_lower_body(CACHE.hide_lower == true) end)
            pcall(function() r:set_autohide_upper_cutscenes(CACHE.autohide_upper == true) end)
            pcall(function() r:set_autohide_lower_cutscenes(CACHE.autohide_lower == true) end)
        end
        return patch_u or ok_u
    end

    local function apply_hmd_audio_live()
        local patched = fw_io.patch_bool(KEYS.hmd_audio, CACHE.hmd_audio == true)
        local vrmod = rawget(_G, "vrmod")
        local ok = false
        if vrmod ~= nil then
            local want = CACHE.hmd_audio == true
            if has_method(vrmod, "set_hmd_oriented_audio") then
                ok = pcall(function() vrmod:set_hmd_oriented_audio(want) end)
            elseif has_method(vrmod, "toggle_hmd_oriented_audio") and has_method(vrmod, "is_using_hmd_oriented_audio") then
                local cur = false
                pcall(function() cur = vrmod:is_using_hmd_oriented_audio() == true end)
                if cur ~= want then
                    ok = pcall(function() vrmod:toggle_hmd_oriented_audio() end)
                else
                    ok = true
                end
            end
        end
        return patched or ok
    end

    local function read_hmd_audio_live()
        local vrmod = rawget(_G, "vrmod")
        if vrmod == nil or not has_method(vrmod, "is_using_hmd_oriented_audio") then return false end
        return pcall(function() CACHE.hmd_audio = vrmod:is_using_hmd_oriented_audio() == true end)
    end

    local function apply_decoupled_live()
        local patched = fw_io.patch_bool(KEYS.decoupled_pitch, CACHE.decoupled_pitch == true)
        local vrmod = rawget(_G, "vrmod")
        local ok = false
        if vrmod ~= nil and has_method(vrmod, "set_decoupled_pitch") then
            ok = pcall(function() vrmod:set_decoupled_pitch(CACHE.decoupled_pitch == true) end)
        end
        return patched or ok
    end

    local function request_ref_save()
        pcall(function()
            if reframework and reframework.save_config then
                reframework:save_config()
            end
        end)
    end

    local function refresh_from_runtime()
        if not CACHE.loaded then load_cache() end
        read_hmd_audio_live()
    end

    local function apply_and_persist()
        local api = fw_io.overlay_api()
        local real_vr = fw_io.get_real_vrmod()
        if api ~= nil and api.fw_bind_roots then
            pcall(function()
                api.fw_bind_roots(rawget(_G, "re8vr"), real_vr)
            end)
        end
        apply_body_live()
        apply_hmd_audio_live()
        apply_decoupled_live()
        request_ref_save()
        NEED_PATCH = true
        SKIP_PUSH_REFRESH = true
    end

    if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
        rawset(_G, "__re7_vr_overlay_bind", {})
    end

    rawget(_G, "__re7_vr_overlay_bind").display = {
        push = function(api)
            if SKIP_PUSH_REFRESH then
                SKIP_PUSH_REFRESH = false
            else
                refresh_from_runtime()
            end
            api.set_bool("fw.hide_upper", CACHE.hide_upper == true, false)
            api.set_bool("fw.hide_lower", CACHE.hide_lower == true, false)
            api.set_bool("fw.autohide_upper", CACHE.autohide_upper == true, false)
            api.set_bool("fw.autohide_lower", CACHE.autohide_lower == true, false)
            api.set_bool("fw.decoupled_pitch", CACHE.decoupled_pitch == true, false)
            api.set_bool("fw.hmd_audio", CACHE.hmd_audio == true, false)
        end,
        pull = function(api)
            if not CACHE.loaded then load_cache() end
            CACHE.hide_upper = api.get_bool("fw.hide_upper", CACHE.hide_upper == true)
            CACHE.hide_lower = api.get_bool("fw.hide_lower", CACHE.hide_lower == true)
            CACHE.autohide_upper = api.get_bool("fw.autohide_upper", CACHE.autohide_upper == true)
            CACHE.autohide_lower = api.get_bool("fw.autohide_lower", CACHE.autohide_lower == true)
            CACHE.decoupled_pitch = api.get_bool("fw.decoupled_pitch", CACHE.decoupled_pitch == true)
            CACHE.hmd_audio = api.get_bool("fw.hmd_audio", CACHE.hmd_audio == true)
            apply_and_persist()
            log_info("applied native VR settings + scheduled " .. fw_io.cfg_name() .. " patch")
        end,
    }

    re.on_config_save(function()
        if CACHE.loaded then
            NEED_PATCH = true
        end
    end)

    re.on_frame(function()
        if not NEED_PATCH then return end
        NEED_PATCH = false
        persist_all_from_cache()
    end)

    load_cache()

    re.on_draw_ui(function()
        if not imgui.tree_node("VR Display") then return end
        if not CACHE.loaded then load_cache() end
        local dirty = false
        local c, v = imgui.checkbox("Hide Upper Body##fw_hu", CACHE.hide_upper == true)
        if c then CACHE.hide_upper = v; dirty = true end
        c, v = imgui.checkbox("Hide Lower Body##fw_hl", CACHE.hide_lower == true)
        if c then CACHE.hide_lower = v; dirty = true end
        c, v = imgui.checkbox("Autohide Upper Body (Cutscenes)##fw_au", CACHE.autohide_upper == true)
        if c then CACHE.autohide_upper = v; dirty = true end
        c, v = imgui.checkbox("Autohide Lower Body (Cutscenes)##fw_al", CACHE.autohide_lower == true)
        if c then CACHE.autohide_lower = v; dirty = true end
        c, v = imgui.checkbox("Decoupled Camera Pitch##fw_dp", CACHE.decoupled_pitch == true)
        if c then CACHE.decoupled_pitch = v; dirty = true end
        c, v = imgui.checkbox("Head Oriented Audio##fw_ha", CACHE.hmd_audio == true)
        if c then CACHE.hmd_audio = v; dirty = true end
        if dirty then
            apply_and_persist()
        end
        imgui.tree_pop()
    end)

    return {
        cache = CACHE,
        refresh = refresh_from_runtime,
        persist = persist_all_from_cache,
    }
end

local function setup_upscaler_settings(fw_io)
    local KEYS = {
        enabled = "TemporalUpscaler_Enabled",
        sharpness = "TemporalUpscaler_SharpnessEnable",
        sharpness_amount = "TemporalUpscaler_SharpnessAmount",
        native_res = "TemporalUpscaler_UseNativeResolution",
        quality = "TemporalUpscaler_UpscaleQuality",
        -- Overlay-owned: REF does not persist upscale type; we restore via Lua on boot.
        method_name = "TemporalUpscaler_UpscaleMethod",
        rendering_technique = "VR_RenderingTechnique_V2",
        openxr_scale = "VR_OpenXRResolutionScale",
    }

    local CACHE = {
        available = false,
        enabled = true,
        sharpness = true,
        sharpness_amount = 0.0,
        native_res = false,
        quality = 1,
        type_index = 0,
        type_label = "DLSS",
        method_count = 1,
        methods = { "DLSS" },
        method_ids = { 0 },
        method_name = "DLSS",
        method_pd_id = 0,
        rendering_technique = 2,
        openxr_scale = 1.0,
        loaded = false,
    }

    local SKIP_PUSH_REFRESH = false
    local PENDING_SAVE = false
    local PENDING_SAVE_T = 0
    local PENDING_TYPE_APPLY = false

    local function sync_cache_from_map(map)
        CACHE.enabled = fw_io.parse_bool(map[KEYS.enabled], CACHE.enabled)
        CACHE.sharpness = fw_io.parse_bool(map[KEYS.sharpness], CACHE.sharpness)
        CACHE.sharpness_amount = fw_io.parse_float(map[KEYS.sharpness_amount], CACHE.sharpness_amount)
        CACHE.native_res = fw_io.parse_bool(map[KEYS.native_res], CACHE.native_res)
        CACHE.quality = fw_io.parse_int(map[KEYS.quality], CACHE.quality)
        CACHE.rendering_technique = fw_io.parse_int(map[KEYS.rendering_technique], CACHE.rendering_technique)
        CACHE.openxr_scale = fw_io.parse_float(map[KEYS.openxr_scale], CACHE.openxr_scale)
        if type(map[KEYS.method_name]) == "string" and map[KEYS.method_name] ~= "" then
            CACHE.method_name = map[KEYS.method_name]
            CACHE.type_label = map[KEYS.method_name]
        end
        CACHE.loaded = true
    end

    local function clamp_type_index(idx, count)
        idx = tonumber(idx) or 0
        idx = math.floor(idx)
        if count < 1 then
            return 0
        end
        if idx < 0 then
            return 0
        end
        if idx >= count then
            return count - 1
        end
        return idx
    end

    local function apply_type_label_from_index()
        local methods = CACHE.methods
        if type(methods) ~= "table" or #methods < 1 then
            return
        end
        CACHE.type_index = clamp_type_index(CACHE.type_index, #methods)
        CACHE.type_label = methods[CACHE.type_index + 1] or methods[1] or CACHE.type_label
        CACHE.method_name = CACHE.type_label
        CACHE.method_count = #methods
        local ids = CACHE.method_ids
        if type(ids) == "table" and ids[CACHE.type_index + 1] ~= nil then
            CACHE.method_pd_id = tonumber(ids[CACHE.type_index + 1]) or CACHE.method_pd_id or 0
        end
    end

    local function find_method_index(name)
        if type(name) ~= "string" or name == "" then
            return nil
        end
        local lower = string.lower(name)
        local methods = CACHE.methods
        if type(methods) ~= "table" then
            return nil
        end
        for i = 1, #methods do
            if string.lower(tostring(methods[i])) == lower then
                return i - 1
            end
        end
        return nil
    end

    local function refresh_methods_from_runtime(opts)
        opts = opts or {}
        local ok = false

        local api = fw_io.overlay_api()
        if api ~= nil and api.fw_list_upscale_methods then
            local call_ok, rows = pcall(function()
                return api.fw_list_upscale_methods()
            end)
            if call_ok and type(rows) == "table" and #rows > 0 then
                local list = {}
                local ids = {}
                for i = 1, #rows do
                    local row = rows[i]
                    if type(row) == "table" then
                        list[i] = tostring(row.name or row[1] or ("Method" .. tostring(i)))
                        ids[i] = tonumber(row.id or row[2]) or (i - 1)
                    else
                        list[i] = tostring(row)
                        ids[i] = i - 1
                    end
                end
                CACHE.methods = list
                CACHE.method_ids = ids
                CACHE.method_count = #list
                ok = true
            end
        end

        if not ok then
            local upscaler = fw_io.get_upscaler()
            if type(upscaler) == "userdata" and upscaler.get_available_methods then
                pcall(function()
                    local methods = upscaler:get_available_methods()
                    if type(methods) ~= "table" or #methods < 1 then
                        return
                    end
                    local list = {}
                    local ids = {}
                    for i = 1, #methods do
                        list[i] = tostring(methods[i])
                        ids[i] = i - 1
                    end
                    CACHE.methods = list
                    CACHE.method_ids = ids
                    CACHE.method_count = #list
                    ok = true
                end)
            end
        end

        if ok then
            -- Without temporal_upscaler Lua API, runtime index is unknown — never snap back to 0.
            if opts.preserve_index == true then
                CACHE.type_index = clamp_type_index(CACHE.type_index, CACHE.method_count)
            else
                local upscaler = fw_io.get_upscaler()
                if type(upscaler) == "userdata" and upscaler.get_upscale_type_index then
                    local idx = upscaler:get_upscale_type_index() or 0
                    CACHE.type_index = clamp_type_index(idx, CACHE.method_count)
                else
                    local want = find_method_index(CACHE.method_name or CACHE.type_label)
                    if want ~= nil then
                        CACHE.type_index = want
                    else
                        CACHE.type_index = clamp_type_index(CACHE.type_index, CACHE.method_count)
                    end
                end
            end
            apply_type_label_from_index()
        end

        return ok
    end

    local function load_cache()
        local text, _, merged = fw_io.read_fw_file()
        if type(merged) == "table" and next(merged) ~= nil then
            sync_cache_from_map(merged)
        elseif text then
            sync_cache_from_map(fw_io.parse_fw_map(text))
        else
            CACHE.loaded = true
        end
    end

    local function persist_all_from_cache()
        return fw_io.write_fw_keys({
            [KEYS.enabled] = CACHE.enabled and "true" or "false",
            [KEYS.sharpness] = CACHE.sharpness and "true" or "false",
            [KEYS.sharpness_amount] = string.format("%.6f", CACHE.sharpness_amount or 0.0),
            [KEYS.native_res] = CACHE.native_res and "true" or "false",
            [KEYS.quality] = tostring(CACHE.quality or 1),
            [KEYS.method_name] = tostring(CACHE.method_name or CACHE.type_label or "DLSS"),
            [KEYS.rendering_technique] = tostring(CACHE.rendering_technique or 2),
            [KEYS.openxr_scale] = string.format("%.6f", CACHE.openxr_scale or 1.0),
        })
    end

    local function bind_roots()
        local api = fw_io.overlay_api()
        if api == nil or not api.fw_bind_roots then
            return
        end
        pcall(function()
            api.fw_bind_roots(rawget(_G, "re8vr"), fw_io.get_real_vrmod(), fw_io.get_upscaler())
        end)
    end

    local function detect_available(api)
        local upscaler = fw_io.get_upscaler()
        if type(upscaler) == "userdata" then
            return true
        end
        if api ~= nil and api.has_pd_upscaler then
            local ok, res = pcall(function() return api.has_pd_upscaler() end)
            if ok and res == true then
                return true
            end
        end
        return false
    end

    local function apply_upscaler_live(opts)
        opts = opts or {}
        local upscaler = fw_io.get_upscaler()
        local has_api = type(upscaler) == "userdata"

        fw_io.patch_bool(KEYS.enabled, CACHE.enabled == true)
        fw_io.patch_bool(KEYS.sharpness, CACHE.sharpness == true)
        fw_io.patch_float(KEYS.sharpness_amount, CACHE.sharpness_amount or 0.0)
        fw_io.patch_bool(KEYS.native_res, CACHE.native_res == true)
        fw_io.patch_int(KEYS.quality, CACHE.quality or 1)
        fw_io.patch_int(KEYS.rendering_technique, CACHE.rendering_technique or 2)
        fw_io.patch_float(KEYS.openxr_scale, CACHE.openxr_scale or 1.0)

        if opts.set_type then
            apply_type_label_from_index()
            local api = fw_io.overlay_api()
            if api ~= nil and api.fw_set_upscale_method then
                -- hard=true only for user-driven changes; soft arm otherwise (no Release during boot).
                local hard = opts.hard_type == true
                pcall(function()
                    return api.fw_set_upscale_method(CACHE.method_pd_id or 0, hard)
                end)
            end
            if has_api and upscaler.set_upscale_type_index then
                pcall(function()
                    return upscaler:set_upscale_type_index(CACHE.type_index or 0)
                end)
            end
        end
        if has_api and opts.reinit and upscaler.request_reinitialize then
            pcall(function() upscaler:request_reinitialize() end)
        end
    end

    local function apply_and_persist(opts)
        opts = opts or {}
        bind_roots()
        apply_upscaler_live(opts)

        if opts.save == true then
            persist_all_from_cache()
            PENDING_SAVE = false
        else
            PENDING_SAVE = true
            PENDING_SAVE_T = os.clock()
        end
        SKIP_PUSH_REFRESH = true
    end

    if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
        rawset(_G, "__re7_vr_overlay_bind", {})
    end

    rawget(_G, "__re7_vr_overlay_bind").upscaler = {
        push = function(api)
            CACHE.available = detect_available(api)
            api.set_bool("upscaler.available", CACHE.available == true, false)

            if SKIP_PUSH_REFRESH then
                SKIP_PUSH_REFRESH = false
            else
                if not CACHE.loaded then
                    load_cache()
                end
                if CACHE.available then
                    -- Always preserve menu/config selection; shipped REF has no temporal_upscaler Lua API.
                    refresh_methods_from_runtime({ preserve_index = true })
                    local want = find_method_index(CACHE.method_name)
                    if want ~= nil then
                        CACHE.type_index = want
                        apply_type_label_from_index()
                    end
                end
            end

            if CACHE.available then
                apply_type_label_from_index()
                api.set_bool("upscaler.enabled", CACHE.enabled == true, false)
                api.set_bool("upscaler.sharpness", CACHE.sharpness == true, false)
                api.set_float("upscaler.sharpness_amount", CACHE.sharpness_amount or 0.0, 0.0, 5.0, false)
                api.set_bool("upscaler.native_res", CACHE.native_res == true, false)
                api.set_int("upscaler.quality", CACHE.quality or 1, false)
                api.set_int("upscaler.type_index", CACHE.type_index or 0, false)
                api.set_int("upscaler.method_count", CACHE.method_count or 1, false)
                api.set_string("upscaler.type_label", CACHE.type_label or "DLSS", false)
                api.set_string("upscaler.methods", table.concat(CACHE.methods or {}, ","), false)
            end
            api.set_int("fw.rendering_technique", CACHE.rendering_technique or 2, false)
            api.set_float("fw.openxr_scale", CACHE.openxr_scale or 1.0, 0.1, 5.0, false)
        end,
        pull = function(api)
            if not CACHE.loaded then
                load_cache()
            end
            CACHE.available = detect_available(api)

            local prev_sharp = CACHE.sharpness_amount
            local prev_scale = CACHE.openxr_scale
            local prev_quality = CACHE.quality
            local prev_enabled = CACHE.enabled
            local prev_native = CACHE.native_res
            local prev_sharp_on = CACHE.sharpness
            local prev_type = CACHE.type_index
            local prev_label = CACHE.type_label
            local prev_tech = CACHE.rendering_technique

            local menu_type = prev_type
            if CACHE.available then
                CACHE.enabled = api.get_bool("upscaler.enabled", CACHE.enabled == true)
                CACHE.sharpness = api.get_bool("upscaler.sharpness", CACHE.sharpness == true)
                CACHE.sharpness_amount = api.get_float("upscaler.sharpness_amount", CACHE.sharpness_amount or 0.0)
                CACHE.native_res = api.get_bool("upscaler.native_res", CACHE.native_res == true)
                CACHE.quality = api.get_int("upscaler.quality", CACHE.quality or 1)
                menu_type = api.get_int("upscaler.type_index", CACHE.type_index or 0)
            end
            CACHE.rendering_technique = api.get_int("fw.rendering_technique", CACHE.rendering_technique or 2)
            CACHE.openxr_scale = api.get_float("fw.openxr_scale", CACHE.openxr_scale or 1.0)

            if CACHE.available then
                refresh_methods_from_runtime({ preserve_index = true })
                CACHE.type_index = clamp_type_index(menu_type, CACHE.method_count or 1)
                apply_type_label_from_index()
            end

            local type_changed = CACHE.available and (
                (CACHE.type_index ~= prev_type) or (CACHE.type_label ~= prev_label)
            )
            local structural = CACHE.available and (
                (CACHE.quality ~= prev_quality)
                or (CACHE.enabled ~= prev_enabled)
                or (CACHE.native_res ~= prev_native)
                or (CACHE.sharpness ~= prev_sharp_on)
                or type_changed
            )
            local slider_only = (not structural)
                and (
                    (CACHE.available and CACHE.sharpness_amount ~= prev_sharp)
                    or CACHE.openxr_scale ~= prev_scale
                )
                and (CACHE.rendering_technique == prev_tech)
            local changed = structural
                or (CACHE.rendering_technique ~= prev_tech)
                or (CACHE.openxr_scale ~= prev_scale)
                or (CACHE.available and CACHE.sharpness_amount ~= prev_sharp)

            if not changed then
                return
            end

            PENDING_TYPE_APPLY = type_changed == true
            apply_and_persist({
                reinit = false,
                -- Soft-arm only. Live ReleaseUpscaleFeature freezes the game on this REF build.
                set_type = type_changed == true,
                hard_type = false,
                save = not slider_only,
                reason = type_changed and "type" or (slider_only and "slider" or "toggle"),
            })
            PENDING_TYPE_APPLY = false
        end,
    }

    local PENDING_BOOT_ARM = false
    local PENDING_BOOT_ARM_T = 0

    re.on_config_save(function()
        if CACHE.loaded then
            PENDING_SAVE = true
            PENDING_SAVE_T = 0
        end
    end)

    re.on_frame(function()
        if PENDING_BOOT_ARM and (os.clock() - PENDING_BOOT_ARM_T) >= 2.0 then
            PENDING_BOOT_ARM = false
            pcall(function()
                refresh_methods_from_runtime({ preserve_index = true })
                local want = find_method_index(CACHE.method_name)
                if want ~= nil then
                    CACHE.type_index = want
                    apply_type_label_from_index()
                end
                -- Soft-arm only: override next InitUpscaler, do not Release during startup.
                apply_upscaler_live({ set_type = true, hard_type = false, reinit = false })
            end)
        end
        if not PENDING_SAVE then
            return
        end
        if (os.clock() - PENDING_SAVE_T) < 0.75 then
            return
        end
        PENDING_SAVE = false
        persist_all_from_cache()
    end)

    load_cache()
    bind_roots()
    if detect_available(fw_io.overlay_api()) then
        -- List methods only (no hooks / no Release). Arm override after the game settles.
        pcall(function()
            refresh_methods_from_runtime({ preserve_index = true })
            local want = find_method_index(CACHE.method_name)
            if want ~= nil then
                CACHE.type_index = want
                apply_type_label_from_index()
            end
        end)
        apply_upscaler_live({ set_type = false, reinit = false })
        PENDING_BOOT_ARM = true
        PENDING_BOOT_ARM_T = os.clock()
    end
    persist_all_from_cache()

    return {
        cache = CACHE,
        persist = persist_all_from_cache,
    }
end

do
    local fw_io = setup_fw_io()
    setup_display_settings(fw_io)
    setup_upscaler_settings(fw_io)
end

pcall(CFG.load_master)

log_info("autorun bridge loaded (display+upscaler merged)")
return {
    toggle = function()
        if try_bind() and overlay then overlay.toggle() end
    end,
}
