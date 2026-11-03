-- RE7 VR IK Extension (Lua-only, no C++ changes)
--
-- Hand IK override via __re7_arm_ik_update_override:
--    - Below-waist loco + handgun: avoid false was_gripping hip snap
--    - Raise-forward block + short post-exit window: avoid false grip snap
-- 2) Block palm gate via __vr_suppress_block_gesture:
--    - Suppress native wants_block unless both palms face look-forward
-- 3) Two-hand aim dock blend: soften LH snap onto weapon grip on latch edges
--
-- Intentional two-hand grip (left grip held) and reload still use native IK.

if reframework:get_game_name() ~= "re7" then
    return {}
end

local M = {
    enabled = true,
    below_waist_y = 0.32,
    block_exit_hold_s = 0.65,
    show_panel = true,
    apply_n = 0,
    skip_n = 0,
    block_apply_n = 0,
    last_reason = "",
    free_ik_active = false,
    _prev_wants_block = false,
    _block_exit_until = 0,
}

--------------------------------------------------
-- Block palm gate (merged from re7_vr_block_palm_gate)
--------------------------------------------------

local CFG_PATH = "re7_vr/re7_vr_block_palm_gate.json"

local PALM_AXIS_LABELS = { "-Y", "+Y", "-Z", "+Z", "-X", "+X" }
local PALM_AXIS_DEFS = {
    { col = 1, sign = -1 },
    { col = 1, sign = 1 },
    { col = 2, sign = -1 },
    { col = 2, sign = 1 },
    { col = 0, sign = -1 },
    { col = 0, sign = 1 },
}

local CFG = {
    enabled = true,
    -- Tuned: forward shield pose = +X + mirrorL
    palm_forward_dot = 0.78,
    mirror_left = true,
    palm_axis = 6, -- +X
    require_best_match = true,
    flatten_look = true,
}

local runtime = {
    left_palm_dot = 0.0,
    right_palm_dot = 0.0,
    palms_forward = false,
    fail_reason = "",
    cleared = false,
    wants_before = false,
    suppress_set = false,
    wrapped = false,
    prev_fn = nil,
    our_fn = nil,
    axis_probe = "",
    best_axis = 1,
    best_mirror = true,
    best_score = -2.0,
}

local function save_cfg()
    pcall(function() json.dump_file(CFG_PATH, CFG) end)
end

local function clamp01(v)
    return math.max(0.0, math.min(1.0, tonumber(v) or 0.0))
end

local function sanitize_axis(m)
    m = math.floor(tonumber(m) or 1)
    if m < 1 then m = 1 end
    if m > #PALM_AXIS_LABELS then m = #PALM_AXIS_LABELS end
    return m
end

local function load_cfg()
    local ok, data = pcall(function() return json.load_file(CFG_PATH) end)
    if not ok or type(data) ~= "table" then
        save_cfg()
        return
    end
    if data.enabled ~= nil then CFG.enabled = data.enabled == true end
    if type(data.palm_forward_dot) == "number" then CFG.palm_forward_dot = clamp01(data.palm_forward_dot) end
    if data.mirror_left ~= nil then CFG.mirror_left = data.mirror_left == true end
    if type(data.palm_axis) == "number" then CFG.palm_axis = sanitize_axis(data.palm_axis) end
    if data.require_best_match ~= nil then CFG.require_best_match = data.require_best_match == true end
    if type(data.palm_axis_mode) == "number" and data.palm_axis == nil then
        local mode = math.floor(data.palm_axis_mode)
        if mode >= 2 and mode <= 7 then CFG.palm_axis = sanitize_axis(mode - 1) end
    end
    if data.flatten_look ~= nil then CFG.flatten_look = data.flatten_look == true end
    save_cfg()
end

local function col_xyz(col)
    if col == nil then return nil end
    local x, y, z = tonumber(col.x), tonumber(col.y), tonumber(col.z)
    if x == nil or y == nil or z == nil then return nil end
    return x, y, z
end

local function vdot(ax, ay, az, bx, by, bz)
    return ax * bx + ay * by + az * bz
end

local function vnorm(x, y, z)
    local len = math.sqrt(x * x + y * y + z * z)
    if len < 1e-6 then return nil end
    return x / len, y / len, z / len
end

local function look_xyz(hmd_m)
    local fx, fy, fz = col_xyz(hmd_m[2])
    if fx == nil then return nil end
    if CFG.flatten_look then
        return vnorm(fx, 0.0, fz)
    end
    return fx, fy, fz
end

local function axis_normal(hand_m, axis_idx, mirror)
    local def = PALM_AXIS_DEFS[sanitize_axis(axis_idx)]
    local x, y, z = col_xyz(hand_m[def.col])
    if x == nil then return nil end
    local s = def.sign
    if mirror then s = -s end
    return x * s, y * s, z * s
end

local function get_hand_mats()
    if not vrmod then return nil end
    local controllers = nil
    pcall(function() controllers = vrmod:get_controllers() end)
    if not controllers or controllers[1] == nil or controllers[2] == nil then
        return nil
    end
    local hmd_m, lh_m, rh_m = nil, nil, nil
    pcall(function()
        hmd_m = vrmod:get_transform(0)
        lh_m = vrmod:get_transform(controllers[1])
        rh_m = vrmod:get_transform(controllers[2])
    end)
    if not hmd_m or not lh_m or not rh_m then return nil end
    return hmd_m, lh_m, rh_m
end

local function score_pair(lx, ly, lz, lh_m, rh_m, axis_idx, mirror_left)
    local lpx, lpy, lpz = axis_normal(lh_m, axis_idx, mirror_left == true)
    local rpx, rpy, rpz = axis_normal(rh_m, axis_idx, false)
    if not lpx or not rpx then return -2.0, 0.0, 0.0 end
    local ld = vdot(lx, ly, lz, lpx, lpy, lpz)
    local rd = vdot(lx, ly, lz, rpx, rpy, rpz)
    return math.min(ld, rd), ld, rd
end

local function probe_all(lx, ly, lz, lh_m, rh_m)
    local best_axis, best_mirror, best_score = 1, true, -2.0
    local parts = {}
    for axis = 1, #PALM_AXIS_DEFS do
        for _, mir in ipairs({ false, true }) do
            local score, ld, rd = score_pair(lx, ly, lz, lh_m, rh_m, axis, mir)
            local tag = PALM_AXIS_LABELS[axis] .. (mir and " mL" or "")
            parts[#parts + 1] = string.format("%s:%.2f/%.2f", tag, ld, rd)
            if ld > 0 and rd > 0 and score > best_score then
                best_score = score
                best_axis = axis
                best_mirror = mir
            end
        end
    end
    if best_score < 0 then
        for axis = 1, #PALM_AXIS_DEFS do
            for _, mir in ipairs({ false, true }) do
                local score = score_pair(lx, ly, lz, lh_m, rh_m, axis, mir)
                if score > best_score then
                    best_score = score
                    best_axis = axis
                    best_mirror = mir
                end
            end
        end
    end
    runtime.axis_probe = table.concat(parts, " ")
    runtime.best_axis = best_axis
    runtime.best_mirror = best_mirror
    runtime.best_score = best_score
end

local function evaluate()
    runtime.fail_reason = ""
    runtime.palms_forward = false
    runtime.left_palm_dot = 0.0
    runtime.right_palm_dot = 0.0
    runtime.axis_probe = ""

    local hmd_m, lh_m, rh_m = get_hand_mats()
    if not hmd_m then
        runtime.fail_reason = "no_transforms"
        return false, false
    end

    local lx, ly, lz = look_xyz(hmd_m)
    if not lx then
        runtime.fail_reason = "bad_look"
        return false, false
    end

    probe_all(lx, ly, lz, lh_m, rh_m)

    local _, ld, rd = score_pair(lx, ly, lz, lh_m, rh_m, CFG.palm_axis, CFG.mirror_left)
    runtime.left_palm_dot = ld
    runtime.right_palm_dot = rd

    local thr = CFG.palm_forward_dot or 0.78
    if ld < thr or rd < thr then
        runtime.fail_reason = "palms_not_forward"
        return true, false
    end

    if CFG.require_best_match ~= false then
        local axis_ok = sanitize_axis(runtime.best_axis) == sanitize_axis(CFG.palm_axis)
        local mir_ok = (runtime.best_mirror == true) == (CFG.mirror_left == true)
        if not axis_ok or not mir_ok then
            runtime.fail_reason = "best_axis_mismatch"
            return true, false
        end
    end

    runtime.fail_reason = "ok"
    runtime.palms_forward = true
    return true, true
end

local function calibrate_from_current_pose()
    local hmd_m, lh_m, rh_m = get_hand_mats()
    if not hmd_m then
        return false, "no_transforms"
    end
    local lx, ly, lz = look_xyz(hmd_m)
    if not lx then
        return false, "bad_look"
    end
    probe_all(lx, ly, lz, lh_m, rh_m)
    if (runtime.best_score or -2) < 0.15 then
        return false, "no_positive_palm_axis"
    end
    CFG.palm_axis = sanitize_axis(runtime.best_axis)
    CFG.mirror_left = runtime.best_mirror == true
    CFG.palm_forward_dot = clamp01(math.max(0.20, (runtime.best_score or 0.35) - 0.12))
    save_cfg()
    return true, "ok"
end

local function clear_suppress()
    rawset(_G, "__vr_suppress_block_gesture", false)
    runtime.suppress_set = false
end

local function set_suppress()
    rawset(_G, "__vr_suppress_block_gesture", true)
    runtime.suppress_set = true
end

local function apply_palm_gate()
    if re8vr == nil then return end
    runtime.cleared = false
    runtime.wants_before = re8vr.wants_block == true

    if CFG.enabled ~= true then
        clear_suppress()
        return
    end

    local ok, palms_forward = evaluate()

    if ok and palms_forward then
        clear_suppress()
        return
    end

    set_suppress()
    if re8vr.wants_block == true then
        re8vr.wants_block = false
        runtime.cleared = true
    end
end

local function install_wrap()
    if runtime.wrapped then return true end
    if not re8vr or type(re8vr.update_player_gestures) ~= "function" then return false end
    runtime.prev_fn = re8vr.update_player_gestures
    runtime.our_fn = function(self)
        if runtime.prev_fn ~= nil then runtime.prev_fn(self) end
        apply_palm_gate()
    end
    re8vr.update_player_gestures = runtime.our_fn
    runtime.wrapped = true
    pcall(function()
        if log and log.info then
            log.info("[re7_vr_ik_extension] palm gate wrapped")
        end
    end)
    return true
end

load_cfg()
set_suppress()

re.on_pre_application_entry("UpdateBehavior", function()
    if not runtime.wrapped then install_wrap() end
    if CFG.enabled == true then
        apply_palm_gate()
    end
end)

--------------------------------------------------
-- Hand IK free-path override
--------------------------------------------------

local function alive(o)
    if o == nil then return false end
    local ok = pcall(function()
        if o.get_address then o:get_address() end
    end)
    return ok
end

local function left_hand_below_waist()
    if not vrmod or not vrmod:is_hmd_active() or not vrmod:is_using_controllers() then
        return false, -1
    end
    local controllers = vrmod:get_controllers()
    if not controllers or not controllers[1] then return false, -1 end
    local hmd = vrmod:get_transform(0)
    local lh = vrmod:get_transform(controllers[1])
    if not hmd or not lh or not hmd[3] or not lh[3] then return false, -1 end
    local dy = (hmd[3].y or 0) - (lh[3].y or 0)
    return dy >= (tonumber(M.below_waist_y) or 0.32), dy
end

local function apply_ik(ik, tf, pos, rot)
    if not alive(ik) or not alive(tf) or not pos or not rot then return false end
    pcall(function()
        if re8vr and re8vr.set_hand_joints_to_tpose then
            re8vr:set_hand_joints_to_tpose(ik)
        end
    end)
    pcall(function()
        tf:call("set_Position", Vector3f.new(pos.x, pos.y, pos.z))
    end)
    pcall(function()
        tf:call("set_Rotation", rot)
    end)
    pcall(function() ik:set_field("Transition", 1.0) end)
    pcall(function() ik:call("calc") end)
    return true
end

local function apply_free_controller_hand_ik()
    if re8vr == nil or not vrmod then return false end
    if not vrmod:is_hmd_active() or not vrmod:is_using_controllers() then return false end
    if re8vr.can_use_hands ~= true then return false end

    local controllers = vrmod:get_controllers()
    if not controllers or not controllers[1] or not controllers[2] then return false end

    local left_m = vrmod:get_transform(controllers[1])
    local right_m = vrmod:get_transform(controllers[2])
    local hmd_m = vrmod:get_transform(0)
    local camera = sdk.get_primary_camera()
    if not left_m or not right_m or not hmd_m or not camera then return false end

    local cam_m = nil
    pcall(function() cam_m = camera:call("get_WorldMatrix") end)
    if not cam_m or not cam_m[3] then return false end

    local original_camera_rotation = cam_m:to_quat()
    local updated_camera_pos = Vector3f.new(cam_m[3].x, cam_m[3].y, cam_m[3].z)
    pcall(function()
        vrmod:apply_hmd_transform(original_camera_rotation, updated_camera_pos)
    end)

    local hmd_rotation = hmd_m:to_quat()
    original_camera_rotation = (original_camera_rotation * hmd_rotation:inverse()):normalized()

    local left_controller_rotation = left_m:to_quat()
    local right_controller_rotation = right_m:to_quat()
    local left_controller_offset = Vector3f.new(
        left_m[3].x - hmd_m[3].x,
        left_m[3].y - hmd_m[3].y,
        left_m[3].z - hmd_m[3].z)
    local right_controller_offset = Vector3f.new(
        right_m[3].x - hmd_m[3].x,
        right_m[3].y - hmd_m[3].y,
        right_m[3].z - hmd_m[3].z)

    local lh_roff = re8vr.left_hand_rotation_offset
    local rh_roff = re8vr.right_hand_rotation_offset
    local lh_poff = re8vr.left_hand_position_offset
    local rh_poff = re8vr.right_hand_position_offset
    if not lh_roff or not rh_roff or not lh_poff or not rh_poff then return false end

    local rh_rotation = (original_camera_rotation * right_controller_rotation * rh_roff):normalized()
    local rh_basis = (original_camera_rotation * right_controller_rotation):normalized()
    local rh_pos = updated_camera_pos
        + (original_camera_rotation * right_controller_offset)
        + (rh_basis * Vector3f.new(rh_poff.x, rh_poff.y, rh_poff.z))

    local lh_rotation = (original_camera_rotation * left_controller_rotation * lh_roff):normalized()
    local lh_basis = (original_camera_rotation * left_controller_rotation):normalized()
    local lh_pos = updated_camera_pos
        + (original_camera_rotation * left_controller_offset)
        + (lh_basis * Vector3f.new(lh_poff.x, lh_poff.y, lh_poff.z))

    local ok_l = apply_ik(re8vr.left_hand_ik, re8vr.left_hand_ik_transform, lh_pos, lh_rotation)
    local ok_r = apply_ik(re8vr.right_hand_ik, re8vr.right_hand_ik_transform, rh_pos, rh_rotation)
    if not (ok_l and ok_r) then return false end

    pcall(function() re8vr.was_gripping_weapon = false end)
    pcall(function()
        re8vr.last_left_hand_position = lh_pos
        re8vr.last_left_hand_rotation = lh_rotation
        re8vr.last_right_hand_position = rh_pos
        re8vr.last_right_hand_rotation = rh_rotation
    end)
    return true
end

local function track_block_exit()
    local wants = re8vr ~= nil and re8vr.wants_block == true
    if M._prev_wants_block == true and wants ~= true then
        M._block_exit_until = os.clock() + (tonumber(M.block_exit_hold_s) or 0.65)
    end
    M._prev_wants_block = wants
    return wants, os.clock() < (M._block_exit_until or 0)
end

local function try_free(reason)
    if apply_free_controller_hand_ik() then
        M.apply_n = M.apply_n + 1
        M.last_reason = reason
        M.free_ik_active = true
        if reason == "block_free_ik" or reason == "block_exit_free_ik" then
            M.block_apply_n = M.block_apply_n + 1
        end
        return true
    end
    M.last_reason = "free_ik_failed"
    return false
end

-- Filled after twohand_dock IIFE; runs native IK then optional LH dock blend.
local post_native_dock_tick = nil

local function override_update()
    M.free_ik_active = false
    if M.enabled ~= true then
        M.last_reason = "disabled"
        return false
    end
    if re8vr == nil then
        M.last_reason = "no_re8vr"
        return false
    end
    -- Detail-search inspect: native IK false-grips LH onto the right-hand
    -- weapon, so the left arm rides the right controller.
    if rawget(_G, "__vr_inspect_window_open") == true then
        pcall(function() re8vr.was_gripping_weapon = false end)
        if try_free("inspect_free_ik") then
            return true
        end
        pcall(function() re8vr.was_gripping_weapon = false end)
        M.last_reason = "inspect_clear_grip"
        M.free_ik_active = true
        return true
    end
    if re8vr.is_holding_left_grip == true then
        M.last_reason = "holding_lgrip"
        M.skip_n = M.skip_n + 1
        -- Intentional two-hand: native grip path + soften dock.
        pcall(function() re8vr:update_hand_ik() end)
        if post_native_dock_tick then pcall(post_native_dock_tick) end
        return true
    end
    if re8vr.is_reloading == true then
        M.last_reason = "reloading"
        return false
    end

    local wants_block, in_block_exit = track_block_exit()
    if wants_block then
        if try_free("block_free_ik") then return true end
    elseif in_block_exit then
        if try_free("block_exit_free_ik") then return true end
    end

    local below = left_hand_below_waist()
    if below then
        if try_free("below_waist_free_ik") then
            return true
        end
        -- Free path failed: still block native false-grip this frame.
        pcall(function() re8vr.was_gripping_weapon = false end)
        M.last_reason = "below_waist_clear_grip"
        M.free_ik_active = true
        return true
    end

    M.last_reason = "native_with_dock"
    M.skip_n = M.skip_n + 1
    pcall(function() re8vr:update_hand_ik() end)
    if post_native_dock_tick then pcall(post_native_dock_tick) end
    return true
end

--------------------------------------------------
-- Two-hand aim dock (merged from re7_vr_twohand_dock_probe)
-- Softens LH snap onto weapon grip. Yields to reload / slide / free-IK override.
-- Kept in an IIFE to stay under Lua's 200-local limit.
--------------------------------------------------

local twohand_dock = (function()
    local dock = {
        enabled = true,
        dock_blend_speed = 0.12,
        undock_blend_speed = 0.12,
        weight = 0.0,
        target_weight = 0.0,
        transitioning = false,
        smoothed_pos = nil,
        smoothed_rot = nil,
        prev_gripping = false,
        prev_desired_pos = nil,
        prev_desired_rot = nil,
        last_t = 0.0,
        last_yield = "",
        last_dist = -1.0,
        write_count = 0,
        skip_count = 0,
        blend_from_pos = nil,
        blend_from_rot = nil,
        _want_write = false,
        _write_pos = nil,
        _write_rot = nil,
    }

    local function frame_dt()
        local now = os.clock()
        local last = dock.last_t or now
        local dt = now - last
        dock.last_t = now
        if dt <= 0.0 then dt = 1.0 / 90.0 end
        if dt > 0.05 then dt = 0.05 end
        return dt
    end

    local function copy_pos(p)
        if not p or type(p.x) ~= "number" then return nil end
        return { x = p.x, y = p.y, z = p.z }
    end

    local function copy_rot(q)
        if not q then return nil end
        if type(q.w) ~= "number" and type(q.x) ~= "number" then return nil end
        return { w = q.w or 1.0, x = q.x or 0.0, y = q.y or 0.0, z = q.z or 0.0 }
    end

    local function vec3_dist(a, b)
        if not a or not b then return nil end
        local dx = (a.x or 0) - (b.x or 0)
        local dy = (a.y or 0) - (b.y or 0)
        local dz = (a.z or 0) - (b.z or 0)
        return math.sqrt(dx * dx + dy * dy + dz * dz)
    end

    local function vec3_lerp(a, b, t)
        if not a then return copy_pos(b) end
        if not b then return copy_pos(a) end
        if t <= 0.0 then return copy_pos(a) end
        if t >= 1.0 then return copy_pos(b) end
        return {
            x = a.x + (b.x - a.x) * t,
            y = a.y + (b.y - a.y) * t,
            z = a.z + (b.z - a.z) * t,
        }
    end

    local function should_yield()
        if dock.enabled ~= true then
            dock.last_yield = "disabled"
            return true
        end
        if not re8vr then
            dock.last_yield = "no_re8vr"
            return true
        end
        if re8vr.can_use_hands == false then
            dock.last_yield = "no_hands"
            return true
        end
        if re8vr.is_in_cutscene or re8vr.is_motion_play or re8vr.is_arm_jacked then
            dock.last_yield = "cinematic"
            return true
        end
        if re8vr.is_reloading == true then
            dock.last_yield = "reloading"
            return true
        end
        local pub = tostring(rawget(_G, "__re7_active_weapon_id") or "")
        if pub ~= "" and pub ~= "Hand" then
            local pl = string.lower(pub)
            if pl:find("knife", 1, true) then
                dock.last_yield = "knife"
                return true
            end
        end
        -- Do not fight free-controller override (below-waist / block exit).
        if M.free_ik_active == true then
            dock.last_yield = "free_ik_override"
            return true
        end
        local fr = M.last_reason
        if fr == "block_free_ik" or fr == "block_exit_free_ik"
            or fr == "below_waist_free_ik" or fr == "below_waist_clear_grip" then
            dock.last_yield = "free_ik_override"
            return true
        end
        if rawget(_G, "__vr_block_left_hand_ik") == true then
            dock.last_yield = "block_lh_ik"
            return true
        end
        if rawget(_G, "__vr_ammo_in_left_hand") == true then
            dock.last_yield = "ammo_in_hand"
            return true
        end
        if rawget(_G, "__vr_twohand_grip_suppress") == true then
            dock.last_yield = "twohand_suppress"
            return true
        end
        if rawget(_G, "__vr_inspect_window_open") == true then
            dock.last_yield = "inspect_window"
            return true
        end
        if rawget(_G, "__vr_chamber_extracted") == true then
            dock.last_yield = "chamber_extracted"
            return true
        end
        if rawget(_G, "__vr_ammo_insert_active") == true then
            dock.last_yield = "ammo_insert"
            return true
        end
        -- Pump: keep default weapon support grip until rearward pull starts.
        local pump_pass = rawget(_G, "__vr_pump_fp_passthrough") == true
        if rawget(_G, "__vr_slide_rack_active") == true and not pump_pass then
            dock.last_yield = "slide_rack"
            return true
        end
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        if blend > 0.001 and not pump_pass then
            dock.last_yield = "slide_dock"
            return true
        end
        local target = tonumber(rawget(_G, "__vr_slide_hand_dock_target")) or 0
        if target > 0.5 and not pump_pass then
            dock.last_yield = "slide_approach"
            return true
        end
        if rawget(_G, "__vr_left_hand_pose_ammo_active") == true then
            dock.last_yield = "lhp_ammo"
            return true
        end
        if rawget(_G, "__vr_left_hand_pose_slide_active") == true
            or rawget(_G, "__vr_left_hand_pose_slide_back_active") == true then
            dock.last_yield = "lhp_slide"
            return true
        end
        dock.last_yield = ""
        return false
    end

    local function read_desired_pose()
        local pos = nil
        local rot = nil
        if re8vr and re8vr.last_left_hand_position and type(re8vr.last_left_hand_position.x) == "number" then
            pos = copy_pos(re8vr.last_left_hand_position)
        end
        if re8vr and re8vr.left_hand_ik_transform then
            pcall(function()
                local q = re8vr.left_hand_ik_transform:call("get_Rotation")
                if q then rot = copy_rot(q) end
                if not pos then
                    local p = re8vr.left_hand_ik_transform:call("get_Position")
                    if p then pos = copy_pos(p) end
                end
            end)
        end
        return pos, rot
    end

    local function ramp_weight(dt, target)
        local b = dock.weight or 0.0
        local up = tonumber(dock.dock_blend_speed) or 0.12
        local down = tonumber(dock.undock_blend_speed) or up
        if up < 0.01 then up = 0.01 end
        if down < 0.01 then down = 0.01 end
        local rate = (target > b) and up or down
        local step = dt * rate * 90.0
        if b < target then
            b = math.min(b + step, target)
        elseif b > target then
            b = math.max(b - step, target)
        end
        dock.weight = b
        return b
    end

    local function reset_visual()
        dock.weight = 0.0
        dock.target_weight = 0.0
        dock.transitioning = false
        dock.smoothed_pos = nil
        dock.smoothed_rot = nil
        dock.prev_desired_pos = nil
        dock.prev_desired_rot = nil
        dock.blend_from_pos = nil
        dock.blend_from_rot = nil
        dock._want_write = false
        dock._write_pos = nil
        dock._write_rot = nil
    end

    local function write_left_ik(pos, rot, do_calc)
        if not pos then return false end
        local ik = re8vr and re8vr.left_hand_ik
        if not ik then return false end
        local target = nil
        pcall(function() target = ik:get_field("Target") end)
        if not target then
            target = re8vr and re8vr.left_hand_ik_transform
        end
        if not target then return false end

        pcall(function()
            target:call("set_Position", Vector3f.new(pos.x, pos.y, pos.z))
        end)
        if rot then
            pcall(function()
                target:call("set_Rotation",
                    Quaternion.new(rot.w or 1, rot.x or 0, rot.y or 0, rot.z or 0))
            end)
        end
        pcall(function() ik:set_field("Transition", 1.0) end)
        if do_calc then
            pcall(function() ik:call("calc") end)
        end
        dock.write_count = (dock.write_count or 0) + 1
        return true
    end

    local function update_blend_state()
        if should_yield() then
            if dock.transitioning or (dock.weight or 0) > 0.001 then
                reset_visual()
            end
            dock.skip_count = (dock.skip_count or 0) + 1
            if re8vr then
                dock.prev_gripping = re8vr.was_gripping_weapon == true
            end
            dock._want_write = false
            return
        end

        local desired_pos, desired_rot = read_desired_pose()
        if not desired_pos then
            dock.skip_count = (dock.skip_count or 0) + 1
            dock._want_write = false
            return
        end

        local gripping = re8vr.was_gripping_weapon == true
        local prev = dock.prev_gripping == true
        local dt = frame_dt()

        -- After shell IAF with LH grip held: snap to twohand dock, skip the
        -- one-hand return / undock blend that fights aiming grip.
        if rawget(_G, "__vr_iaf_snap_twohand") == true then
            rawset(_G, "__vr_iaf_snap_twohand", nil)
            gripping = true
            dock.prev_gripping = true
            dock.transitioning = false
            dock.weight = 1.0
            dock.target_weight = 1.0
            dock.blend_from_pos = nil
            dock.blend_from_rot = nil
            dock.smoothed_pos = copy_pos(desired_pos)
            dock.smoothed_rot = copy_rot(desired_rot)
            dock._want_write = false
            pcall(function() re8vr.was_gripping_weapon = true end)
            return
        end

        if gripping and not prev then
            dock.target_weight = 1.0
            if dock.transitioning then
                dock.blend_from_pos = copy_pos(dock.smoothed_pos) or copy_pos(desired_pos)
                dock.blend_from_rot = copy_rot(dock.smoothed_rot) or copy_rot(desired_rot)
                dock.weight = 0.0
            else
                dock.weight = 0.0
                dock.transitioning = true
                dock.blend_from_pos = copy_pos(dock.prev_desired_pos) or copy_pos(dock.smoothed_pos)
                dock.blend_from_rot = copy_rot(dock.prev_desired_rot) or copy_rot(dock.smoothed_rot)
                if not dock.blend_from_pos then
                    dock.blend_from_pos = copy_pos(desired_pos)
                    dock.blend_from_rot = copy_rot(desired_rot)
                end
                dock.smoothed_pos = copy_pos(dock.blend_from_pos)
                dock.smoothed_rot = copy_rot(dock.blend_from_rot)
            end
        elseif (not gripping) and prev then
            dock.target_weight = 0.0
            if dock.transitioning then
                dock.blend_from_pos = copy_pos(dock.smoothed_pos) or copy_pos(desired_pos)
                dock.blend_from_rot = copy_rot(dock.smoothed_rot) or copy_rot(desired_rot)
                dock.weight = 1.0
            else
                dock.weight = 1.0
                dock.transitioning = true
                dock.blend_from_pos = copy_pos(dock.smoothed_pos) or copy_pos(dock.prev_desired_pos)
                dock.blend_from_rot = copy_rot(dock.smoothed_rot) or copy_rot(dock.prev_desired_rot)
                if not dock.blend_from_pos then
                    dock.blend_from_pos = copy_pos(desired_pos)
                    dock.blend_from_rot = copy_rot(desired_rot)
                end
            end
        end

        if dock.smoothed_pos then
            dock.last_dist = vec3_dist(dock.smoothed_pos, desired_pos) or -1.0
        else
            dock.smoothed_pos = copy_pos(desired_pos)
            dock.smoothed_rot = copy_rot(desired_rot)
            dock.last_dist = 0.0
        end

        dock.prev_gripping = gripping
        dock.prev_desired_pos = copy_pos(desired_pos)
        dock.prev_desired_rot = copy_rot(desired_rot)

        if not dock.transitioning then
            dock.smoothed_pos = copy_pos(desired_pos)
            dock.smoothed_rot = copy_rot(desired_rot)
            dock.weight = gripping and 1.0 or 0.0
            dock.target_weight = dock.weight
            dock._want_write = false
            dock._write_pos = nil
            dock._write_rot = nil
            return
        end

        if not dock.blend_from_pos then
            dock.blend_from_pos = copy_pos(desired_pos)
            dock.blend_from_rot = copy_rot(desired_rot)
        end

        local w = ramp_weight(dt, dock.target_weight or 0.0)
        local eased = w * w * (3.0 - 2.0 * w)
        local t_along = eased
        if (dock.target_weight or 0) < 0.5 then
            t_along = 1.0 - eased
        end
        local write_pos = vec3_lerp(dock.blend_from_pos, desired_pos, t_along)
        local write_rot = copy_rot(desired_rot)
        dock.smoothed_pos = copy_pos(write_pos)
        dock.smoothed_rot = copy_rot(write_rot)
        dock.last_dist = vec3_dist(write_pos, desired_pos) or 999.0

        if math.abs(w - (dock.target_weight or 0)) < 0.001 then
            dock.transitioning = false
            dock.smoothed_pos = copy_pos(desired_pos)
            dock.smoothed_rot = copy_rot(desired_rot)
            dock.weight = dock.target_weight or 0.0
            dock.blend_from_pos = nil
            dock.blend_from_rot = nil
            dock._want_write = false
            dock._write_pos = nil
            dock._write_rot = nil
            return
        end

        dock._want_write = true
        dock._write_pos = write_pos
        dock._write_rot = write_rot
    end

    local function apply_write(do_calc)
        if dock._want_write ~= true then return false end
        if should_yield() then return false end
        return write_left_ik(dock._write_pos, dock._write_rot, do_calc)
    end

    local function tick()
        update_blend_state()
        apply_write(true)
    end

    local function draw_ui()
        if not imgui.tree_node("Two-Hand Aim Dock##re7_ik_ext_thd") then return end
        local c_en, v_en = imgui.checkbox("Enabled##re7_ik_thd_en", dock.enabled == true)
        if c_en then
            dock.enabled = v_en
            if not v_en then reset_visual() end
        end
        local dock_sp = tonumber(dock.dock_blend_speed) or 0.12
        local cds, nds = imgui.drag_float("Dock blend speed##re7_ik_thd_dbs", dock_sp, 0.01, 0.02, 1.0, "%.2f")
        if cds then dock.dock_blend_speed = nds end
        local undock_sp = tonumber(dock.undock_blend_speed) or dock_sp
        local cus, nus = imgui.drag_float("Undock blend speed##re7_ik_thd_ubs", undock_sp, 0.01, 0.02, 1.0, "%.2f")
        if cus then dock.undock_blend_speed = nus end
        imgui.separator()
        local gripping = re8vr and re8vr.was_gripping_weapon == true
        imgui.text(string.format(
            "was_gripping=%s | transitioning=%s | weight=%.2f -> %.2f",
            tostring(gripping),
            tostring(dock.transitioning == true),
            tonumber(dock.weight) or 0,
            tonumber(dock.target_weight) or 0))
        imgui.text(string.format(
            "desired<->smoothed=%.4f | yield=%s",
            tonumber(dock.last_dist) or -1,
            tostring(dock.last_yield ~= "" and dock.last_yield or "(none)")))
        imgui.text(string.format(
            "writes=%d | skips=%d",
            tonumber(dock.write_count) or 0,
            tonumber(dock.skip_count) or 0))
        if imgui.button("Reset blend state##re7_ik_thd_reset") then
            reset_visual()
        end
        imgui.text("Softens LH grip latch/release. Yields to reload/slide/free-IK.")
        imgui.tree_pop()
    end

    return {
        state = dock,
        tick = tick,
        draw_ui = draw_ui,
        reset = reset_visual,
    }
end)()

-- Dock runs only after native update_hand_ik (via override), never on a racing entry.
post_native_dock_tick = twohand_dock.tick
rawset(_G, "__re7_arm_ik_update_override", override_update)

--------------------------------------------------
-- UI
--------------------------------------------------

re.on_draw_ui(function()
end)

pcall(function()
    if log and log.info then
        log.info("[re7_vr_ik_extension] loaded (IK override + palm gate + two-hand dock)")
    end
end)

return { M = M, CFG = CFG, runtime = runtime, twohand_dock = twohand_dock }
