-- RE7 VR manual reload extensions: slide/pump, chamber/shell/vis, audio, wp_copy, LHP.
-- One require for the hub (local-count). Each former module stays in its own loader; do not interleave.
-- ========== slide ==========
local function _load_slide()
-- RE7 VR manual reload — slide dock Phase A + Phase B rack pull/push.

local M = {}

local LOG_TAG = "[re7_vr_reload_slide]"

local COMMON_SLIDE_NODES = { "", "_01", "_02", "_03", "_04", "_05", "_06", "Slide", "slide" }

local PUMP = {}
M.pump = PUMP

function M.init(deps)
    local CFG = deps.CFG
    local sc = deps.sc
    local get_weapon_go = deps.get_weapon_go
    local get_weapon_go_name = deps.get_weapon_go_name
    local mark_tuning_dirty = deps.mark_tuning_dirty or function() end
    local is_left_grip_down = deps.is_left_grip_down
    local get_player_transform = deps.get_player_transform
    local set_weapon_load_num = deps.set_weapon_load_num
    local haptic_event = deps.haptic_event
    local play_reload_sfx = deps.play_reload_sfx

    CFG.slide_dock = CFG.slide_dock or {
        enabled = true,
        dock_dist_default = 0.18,
        dock_dist_by_wp = {},
        dock_blend_speed = 0.12,
        undock_blend_speed = 0.12,
        preview_sec = 6.0,
        slide_node_by_wp = {},
        slide_dock_default = {
            dock_off_x = 0.0, dock_off_y = 0.0, dock_off_z = 0.0,
            hand_pos_x = 0.0, hand_pos_y = 0.0, hand_pos_z = 0.0,
            hand_rot_pitch = 0.0, hand_rot_yaw = 0.0, hand_rot_roll = 0.0,
        },
        slide_dock_by_wp = {},
        back_dock_enabled_default = false,
        back_dock_enabled_by_wp = {},
        slide_dock_back_default = {
            dock_off_x = 0.0, dock_off_y = 0.0, dock_off_z = 0.0,
            hand_pos_x = 0.0, hand_pos_y = 0.0, hand_pos_z = 0.0,
            hand_rot_pitch = 0.0, hand_rot_yaw = 0.0, hand_rot_roll = 0.0,
        },
        slide_dock_back_by_wp = {},
        slide_ik_twist_default = {
            forearm_pitch = 0.0, forearm_yaw = 0.0, forearm_roll = 0.0,
            upper_pitch = 0.0, upper_yaw = 0.0, upper_roll = 0.0,
            target_pitch = 0.0, target_yaw = 0.0, target_roll = 0.0,
        },
        slide_ik_twist_by_wp = {},
        requires_rack_default = true,
        requires_rack_by_wp = {},
        slide_bind_default = {
            x = 0.0, y = 0.0,
            rest_z = 0.06, parked_z = 0.04, back_z = 0.015,
            travel_axis = "z",
        },
        slide_bind_by_wp = {},
        pull_dist_default = 0.12,
        pull_dist_by_wp = {},
        push_dist_default = 0.10,
        push_dist_by_wp = {},
        pull_axis_sign = 1.0,
        -- World-space release radius from clamped dock while racking.
        undock_dist_default = 0.18,
        undock_dist_by_wp = {},
        -- Pull-release / undock-release: seconds for ease-out back to rest_z.
        slide_return_dur = 0.14,
        -- Pump gesture config (borrows pull/push dist, bind pose from slide engine).
        pump_dock_default = {
            dock_off_x = 0.0, dock_off_y = 0.0, dock_off_z = 0.0,
            hand_pos_x = 0.0, hand_pos_y = 0.0, hand_pos_z = 0.0,
            hand_rot_pitch = 0.0, hand_rot_yaw = 0.0, hand_rot_roll = 0.0,
        },
        pump_dock_by_wp = {},
        pump_joint_by_wp = {},
    }
    do
        local s = CFG.slide_dock
        if s.dock_blend_speed == nil then s.dock_blend_speed = 0.12 end
        if s.undock_blend_speed == nil then s.undock_blend_speed = s.dock_blend_speed end
        if s.back_dock_enabled_default == nil then s.back_dock_enabled_default = false end
        s.back_dock_enabled_by_wp = s.back_dock_enabled_by_wp or {}
        s.slide_dock_back_default = s.slide_dock_back_default or {
            dock_off_x = 0.0, dock_off_y = 0.0, dock_off_z = 0.0,
            hand_pos_x = 0.0, hand_pos_y = 0.0, hand_pos_z = 0.0,
            hand_rot_pitch = 0.0, hand_rot_yaw = 0.0, hand_rot_roll = 0.0,
        }
        s.slide_dock_back_by_wp = s.slide_dock_back_by_wp or {}
        if s.requires_rack_default == nil then s.requires_rack_default = true end
        s.requires_rack_by_wp = s.requires_rack_by_wp or {}
        s.slide_bind_default = s.slide_bind_default or {
            x = 0.0, y = 0.0,
            rest_z = 0.06, parked_z = 0.04, back_z = 0.015,
            travel_axis = "z",
        }
        s.slide_bind_by_wp = s.slide_bind_by_wp or {}
        if s.pull_dist_default == nil then s.pull_dist_default = 0.12 end
        s.pull_dist_by_wp = s.pull_dist_by_wp or {}
        if s.push_dist_default == nil then s.push_dist_default = 0.10 end
        s.push_dist_by_wp = s.push_dist_by_wp or {}
        if s.pull_axis_sign == nil then s.pull_axis_sign = 1.0 end
        if s.undock_dist_default == nil then s.undock_dist_default = 0.18 end
        s.undock_dist_by_wp = s.undock_dist_by_wp or {}
        local rd = tonumber(s.slide_return_dur)
        if type(rd) ~= "number" or rd < 0.04 then
            s.slide_return_dur = 0.14
        elseif rd > 0.80 then
            s.slide_return_dur = 0.80
        end
        s.pump_dock_default = s.pump_dock_default or {
            dock_off_x = 0.0, dock_off_y = 0.0, dock_off_z = 0.0,
            hand_pos_x = 0.0, hand_pos_y = 0.0, hand_pos_z = 0.0,
            hand_rot_pitch = 0.0, hand_rot_yaw = 0.0, hand_rot_roll = 0.0,
        }
        s.pump_dock_by_wp = s.pump_dock_by_wp or {}
        s.pump_joint_by_wp = s.pump_joint_by_wp or {}
    end

    local SIDE_HYSTERESIS = 0.025

    local rack = {
        needs_rack = false,
        mode = "slide",            -- "slide" | "pump"
        in_range = false,
        hand_dock_blend = 0.0,
        hand_dock_target = 0.0,
        last_dock_dist = -1.0,
        active_side = nil,
        anchor = nil,
        weapon_go = nil,
        weapon_name = "",
        preview_until = 0.0,
        force_needs_rack = false,
        -- Phase B rack gesture
        active = false,
        pull_done = false,
        pull_sfx_played = false,
        push_sfx_played = false,
        pull_signed = 0.0,
        pull_max = 0.0,
        grab_slide_z = nil,
        grab_hand = nil,
        grab_weapon = nil,
        -- Pump: LH controller travel along live weapon barrel (weapon-local).
        pump_start_local = nil,
        pull_ax = nil,
        pull_ay = nil,
        pull_az = nil,
        pull_axis_set = false,
        cur_slide_z = nil,
        _grip_was = false,
        -- After rack complete: keep forcing rest_z so anim cannot leave slide open.
        slide_hold_rest = false,
        slide_hold_rest_until = 0.0,
        -- Brief ease-out return from pulled z → rest_z on pull-release / undock.
        slide_return_active = false,
        slide_return_from = nil,
        slide_return_to = nil,
        slide_return_t0 = 0.0,
        slide_return_dur = 0.14,
        -- Latch: keep rest_z applied while chambered until needs_rack again.
        latch_slide_closed = false,
        latch_slide_wp = nil,
        -- Per-weapon ammo / chamber / needs_rack persistence (swap-safe).
        weapon_ammo = {},
    }

    -- Phase B helpers live on one table to keep M.init local count down.
    local motion = {}

    -- Ammo state machine helpers (table methods = fewer M.init locals).
    local ammo = {}
    function ammo.state(wp)
        if type(wp) ~= "string" or wp == "" then return nil end
        rack.weapon_ammo = rack.weapon_ammo or {}
        local e = rack.weapon_ammo[wp]
        if type(e) ~= "table" then
            e = {
                needs_rack = false,
                -- Default false: empty-session / first touch must not look chambered
                -- (was true → dry insert could mis-classify after wrong-wp early outs).
                chamber_has_round = false,
                magazine_ammo = 0,
                reserve_owed = false,
                -- Tactical reload: rounds in the mag when it was dropped.
                cached_dropped_ammo = 0,
            }
            rack.weapon_ammo[wp] = e
        end
        if e.reserve_owed == nil then e.reserve_owed = false end
        if e.cached_dropped_ammo == nil then e.cached_dropped_ammo = 0 end
        return e
    end
    function ammo.save_live(wp)
        local e = ammo.state(wp)
        if not e then return end
        e.needs_rack = rack.needs_rack == true or rack.force_needs_rack == true
        if e.needs_rack then
            e.chamber_has_round = false
        end
    end
    function ammo.restore(wp)
        local e = ammo.state(wp)
        if not e then
            rack.needs_rack = false
            return
        end
        -- Manual Reload off: never write LocalPosition (anchor may be weapon root).
        if not manual_on(wp) then
            rack.needs_rack = false
            rack.force_needs_rack = false
            return
        end
        -- Open-chamber-only: do not apply slide/pump joint poses on swap.
        do
            local c = CFG.weapon_cfg and CFG.weapon_cfg[wp]
            if type(c) == "table" and c.open_chamber == true
                and c.needs_pump ~= true and c.needs_rack ~= true then
                rack.needs_rack = false
                rack.force_needs_rack = false
                return
            end
        end
        rack.needs_rack = e.needs_rack == true
        if rack.needs_rack then
            -- apply_slide_park is assigned later on motion; safe at call-time.
            if motion.apply_slide_park then
                motion.apply_slide_park()
            end
        elseif motion.get_slide_bind_pose and motion.set_slide_joint_local_z then
            local bp = motion.get_slide_bind_pose(wp)
            if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
        end
    end
    function ammo.commit_load(wp)
        local e = ammo.state(wp)
        local n = 0
        if e then
            n = math.max(0, math.floor(tonumber(e.magazine_ammo) or 0))
            e.magazine_ammo = n
            e.chamber_has_round = n > 0
            e.needs_rack = false
            -- reserve_owed cleared inside set_weapon_load_num after consume
        end
        if type(set_weapon_load_num) == "function" then
            pcall(set_weapon_load_num, n, wp)
        elseif e then
            e.reserve_owed = false
        end
        return n
    end

    local ui = {
        follow_equipped = true,
        edit_wp = nil,
        status = nil,
        joint_labels = nil,
        joint_names = nil,
        joint_scan_wp = nil,
    }

    local function deep_copy(v, depth)
        depth = depth or 0
        if depth > 12 or type(v) ~= "table" then return v end
        local out = {}
        for k, val in pairs(v) do
            out[k] = deep_copy(val, depth + 1)
        end
        return out
    end

    local function sd()
        return CFG.slide_dock
    end

    -- Master per-weapon gate: never move joints / dock / rack when Manual Reload is off.
    local function manual_on(wp)
        if CFG.enabled ~= true then return false end
        if type(wp) ~= "string" or wp == "" then return false end
        local e = CFG.weapon_cfg and CFG.weapon_cfg[wp]
        return type(e) == "table" and e.manual_reload == true
    end

    local function slide_dock_enabled()
        local s = sd()
        return s and s.enabled ~= false
    end

    local function default_dock_entry()
        local def = sd().slide_dock_default or {}
        return {
            dock_off_x = tonumber(def.dock_off_x) or 0.0,
            dock_off_y = tonumber(def.dock_off_y) or 0.0,
            dock_off_z = tonumber(def.dock_off_z) or 0.0,
            hand_pos_x = tonumber(def.hand_pos_x) or 0.0,
            hand_pos_y = tonumber(def.hand_pos_y) or 0.0,
            hand_pos_z = tonumber(def.hand_pos_z) or 0.0,
            hand_rot_pitch = tonumber(def.hand_rot_pitch) or 0.0,
            hand_rot_yaw = tonumber(def.hand_rot_yaw) or 0.0,
            hand_rot_roll = tonumber(def.hand_rot_roll) or 0.0,
        }
    end

    local function default_back_dock_entry()
        local def = sd().slide_dock_back_default or {}
        return {
            dock_off_x = tonumber(def.dock_off_x) or 0.0,
            dock_off_y = tonumber(def.dock_off_y) or 0.0,
            dock_off_z = tonumber(def.dock_off_z) or 0.0,
            hand_pos_x = tonumber(def.hand_pos_x) or 0.0,
            hand_pos_y = tonumber(def.hand_pos_y) or 0.0,
            hand_pos_z = tonumber(def.hand_pos_z) or 0.0,
            hand_rot_pitch = tonumber(def.hand_rot_pitch) or 0.0,
            hand_rot_yaw = tonumber(def.hand_rot_yaw) or 0.0,
            hand_rot_roll = tonumber(def.hand_rot_roll) or 0.0,
        }
    end

    local function back_dock_enabled(wp)
        local s = sd()
        if wp and type(s.back_dock_enabled_by_wp) == "table" and s.back_dock_enabled_by_wp[wp] ~= nil then
            return s.back_dock_enabled_by_wp[wp] == true
        end
        return s.back_dock_enabled_default == true
    end

    local function get_slide_dock_entry(wp, side)
        local s = sd()
        -- Pump mode: use pump dock config instead of slide dock.
        if rack.mode == "pump" and wp then
            s.pump_dock_by_wp = s.pump_dock_by_wp or {}
            if type(s.pump_dock_by_wp[wp]) ~= "table" then
                local def = s.pump_dock_default or {}
                s.pump_dock_by_wp[wp] = {
                    dock_off_x = tonumber(def.dock_off_x) or 0.0,
                    dock_off_y = tonumber(def.dock_off_y) or 0.0,
                    dock_off_z = tonumber(def.dock_off_z) or 0.0,
                    hand_pos_x = tonumber(def.hand_pos_x) or 0.0,
                    hand_pos_y = tonumber(def.hand_pos_y) or 0.0,
                    hand_pos_z = tonumber(def.hand_pos_z) or 0.0,
                    hand_rot_pitch = tonumber(def.hand_rot_pitch) or 0.0,
                    hand_rot_yaw = tonumber(def.hand_rot_yaw) or 0.0,
                    hand_rot_roll = tonumber(def.hand_rot_roll) or 0.0,
                }
            end
            return s.pump_dock_by_wp[wp]
        end
        if side == "back" then
            s.slide_dock_back_by_wp = s.slide_dock_back_by_wp or {}
            if wp then
                if type(s.slide_dock_back_by_wp[wp]) ~= "table" then
                    s.slide_dock_back_by_wp[wp] = default_back_dock_entry()
                end
                return s.slide_dock_back_by_wp[wp]
            end
            return default_back_dock_entry()
        end
        s.slide_dock_by_wp = s.slide_dock_by_wp or {}
        if wp then
            if type(s.slide_dock_by_wp[wp]) ~= "table" then
                s.slide_dock_by_wp[wp] = default_dock_entry()
            end
            return s.slide_dock_by_wp[wp]
        end
        return default_dock_entry()
    end

    local function default_twist_entry()
        local def = sd().slide_ik_twist_default or {}
        return {
            forearm_pitch = tonumber(def.forearm_pitch) or 0.0,
            forearm_yaw = tonumber(def.forearm_yaw) or 0.0,
            forearm_roll = tonumber(def.forearm_roll) or 0.0,
            upper_pitch = tonumber(def.upper_pitch) or 0.0,
            upper_yaw = tonumber(def.upper_yaw) or 0.0,
            upper_roll = tonumber(def.upper_roll) or 0.0,
            target_pitch = tonumber(def.target_pitch) or 0.0,
            target_yaw = tonumber(def.target_yaw) or 0.0,
            target_roll = tonumber(def.target_roll) or 0.0,
        }
    end

    local function get_twist_entry(wp)
        local s = sd()
        s.slide_ik_twist_by_wp = s.slide_ik_twist_by_wp or {}
        if wp then
            if type(s.slide_ik_twist_by_wp[wp]) ~= "table" then
                s.slide_ik_twist_by_wp[wp] = default_twist_entry()
            end
            return s.slide_ik_twist_by_wp[wp]
        end
        return default_twist_entry()
    end

    local function get_dock_dist(wp)
        local s = sd()
        if wp and type(s.dock_dist_by_wp) == "table" and type(s.dock_dist_by_wp[wp]) == "number" then
            return tonumber(s.dock_dist_by_wp[wp]) or 0.18
        end
        return tonumber(s.dock_dist_default) or 0.18
    end

    local function get_slide_node_name(wp)
        local s = sd()
        if wp and type(s.slide_node_by_wp) == "table" then
            local n = s.slide_node_by_wp[wp]
            if type(n) == "string" and n ~= "" then return n end
        end
        return nil
    end

    local function quat_from_euler_deg(pitch, yaw, roll)
        local hp = math.rad(tonumber(pitch) or 0.0) * 0.5
        local hy = math.rad(tonumber(yaw) or 0.0) * 0.5
        local hr = math.rad(tonumber(roll) or 0.0) * 0.5
        local out = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
        pcall(function()
            local qz = Quaternion.new(math.cos(hy), 0, 0, math.sin(hy))
            local qy = Quaternion.new(math.cos(hp), 0, math.sin(hp), 0)
            local qx = Quaternion.new(math.cos(hr), math.sin(hr), 0, 0)
            local t = qz * qy * qx
            out = { w = t.w, x = t.x, y = t.y, z = t.z }
        end)
        return out
    end

    local function quat_mul(a, b)
        if not a or not b then return a or b end
        local out = a
        pcall(function()
            local qa = Quaternion.new(a.w or 1, a.x or 0, a.y or 0, a.z or 0)
            local qb = Quaternion.new(b.w or 1, b.x or 0, b.y or 0, b.z or 0)
            local t = qa * qb
            out = { w = t.w, x = t.x, y = t.y, z = t.z }
        end)
        return out
    end

    local function quat_inverse(q)
        if not q then return nil end
        return { w = q.w or 1, x = -(q.x or 0), y = -(q.y or 0), z = -(q.z or 0) }
    end

    local function quat_rotate_vec(q, x, y, z)
        local ox, oy, oz = x, y, z
        pcall(function()
            local qq = Quaternion.new(q.w or 1, q.x or 0, q.y or 0, q.z or 0)
            local v = qq * Vector3f.new(x, y, z)
            ox, oy, oz = v.x, v.y, v.z
        end)
        return ox, oy, oz
    end

    local function quat_nlerp(a, b, t)
        if not a then return b end
        if not b then return a end
        if t <= 0 then return a end
        if t >= 1 then return b end
        local aw, ax, ay, az = a.w or 1, a.x or 0, a.y or 0, a.z or 0
        local bw, bx, by, bz = b.w or 1, b.x or 0, b.y or 0, b.z or 0
        if aw * bw + ax * bx + ay * by + az * bz < 0 then
            bw, bx, by, bz = -bw, -bx, -by, -bz
        end
        local w = aw + (bw - aw) * t
        local x = ax + (bx - ax) * t
        local y = ay + (by - ay) * t
        local z = az + (bz - az) * t
        local len = math.sqrt(w * w + x * x + y * y + z * z)
        if len < 1e-8 then return a end
        return { w = w / len, x = x / len, y = y / len, z = z / len }
    end

    local function vec3_dist(a, b)
        if not a or not b then return nil end
        local dx = (a.x or 0) - (b.x or 0)
        local dy = (a.y or 0) - (b.y or 0)
        local dz = (a.z or 0) - (b.z or 0)
        return math.sqrt(dx * dx + dy * dy + dz * dz)
    end

    local function read_joint_world_pose(joint)
        if not joint then return nil, nil end
        local pos, rot = nil, nil
        pcall(function() pos = joint:call("get_Position") end)
        pcall(function()
            local q = joint:call("get_Rotation")
            if q then rot = { w = q.w, x = q.x, y = q.y, z = q.z } end
        end)
        if pos then
            pos = { x = pos.x, y = pos.y, z = pos.z }
        end
        return pos, rot
    end

    local function resolve_weapon()
        local go = get_weapon_go and get_weapon_go() or nil
        local name = get_weapon_go_name and get_weapon_go_name() or nil
        return go, name
    end

    local function resolve_slide_anchor(wp, go)
        if not go then return nil end
        local tf = sc(go, "get_Transform")
        if not tf then return nil end

        local wcfg = nil
        if wp and type(CFG.weapon_cfg) == "table" then
            wcfg = CFG.weapon_cfg[wp]
        end
        local open_chamber = type(wcfg) == "table" and wcfg.open_chamber == true
        local needs_pump = type(wcfg) == "table" and wcfg.needs_pump == true
        local needs_rack = type(wcfg) == "table" and wcfg.needs_rack == true
        -- Open-chamber-only weapons: never own slide/pump joint writes.
        if open_chamber and not needs_pump and not needs_rack then
            return nil
        end

        local pump_mode = (rack.mode == "pump") or needs_pump

        -- Pump mode: pump_joint → slide_node → "_01" → weapon Transform (pump only).
        -- Root fallback restores pre-chamber pump behavior; open-chamber-only never reaches here.
        if pump_mode and wp then
            local s = sd()
            if type(s.pump_joint_by_wp) == "table" then
                local pj = s.pump_joint_by_wp[wp]
                if type(pj) == "string" and pj ~= "" then
                    local joint = sc(tf, "getJointByName", pj)
                    if joint then return joint end
                end
            end
            local node = get_slide_node_name(wp)
            if node then
                local joint = sc(tf, "getJointByName", node)
                if joint then return joint end
            end
            local joint01 = sc(tf, "getJointByName", "_01")
            if joint01 then return joint01 end
            -- Last resort for needs_pump guns that historically used weapon root.
            return tf
        end

        local node = get_slide_node_name(wp)
        if node then
            local joint = sc(tf, "getJointByName", node)
            if joint then return joint end
        end
        -- Slide / open-chamber: never fall back to weapon root Transform.
        return nil
    end

    local function scan_weapon_joints(go)
        local names = {}
        if not go then return names end
        local tf = sc(go, "get_Transform")
        if not tf then return names end
        local joints = nil
        pcall(function() joints = tf:call("get_Joints") end)
        if joints then
            local n = 0
            pcall(function() n = joints:call("get_Count") or 0 end)
            if type(n) ~= "number" then n = 0 end
            local max_n = math.min(n, 80)
            for i = 0, max_n - 1 do
                local j = nil
                pcall(function() j = joints:call("get_Item", i) end)
                if j then
                    local nm = sc(j, "get_Name") or sc(j, "get_JointName")
                    if type(nm) == "string" and nm ~= "" then
                        names[#names + 1] = nm
                    end
                end
            end
        end
        table.sort(names)
        return names
    end

    local function get_hand_dock_pose(wp, side)
        local pos, rot = read_joint_world_pose(rack.anchor)
        if not pos then return nil, nil end

        -- Pump: position follows the sliding joint. Do NOT override rotation —
        -- relative and frozen-source quats both flipped the wrist. Leave Target
        -- rotation as the live default grip (write_left_ik_dock skips set_Rotation).
        if rack.mode == "pump" and rack.pump_grip_latched == true
            and type(rack.pump_grip_lx) == "number" then
            if rot then
                local wx, wy, wz = quat_rotate_vec(rot,
                    rack.pump_grip_lx, rack.pump_grip_ly, rack.pump_grip_lz)
                pos = { x = pos.x + wx, y = pos.y + wy, z = pos.z + wz }
            end
            return pos, nil
        end

        local entry = get_slide_dock_entry(wp, side or "left")
        local twist = get_twist_entry(wp)
        if rot then
            local ox = tonumber(entry.dock_off_x) or 0.0
            local oy = tonumber(entry.dock_off_y) or 0.0
            local oz = tonumber(entry.dock_off_z) or 0.0
            local hx = tonumber(entry.hand_pos_x) or 0.0
            local hy = tonumber(entry.hand_pos_y) or 0.0
            local hz = tonumber(entry.hand_pos_z) or 0.0
            local wx, wy, wz = quat_rotate_vec(rot, ox + hx, oy + hy, oz + hz)
            pos = { x = pos.x + wx, y = pos.y + wy, z = pos.z + wz }
            local hp = (tonumber(entry.hand_rot_pitch) or 0.0) + (tonumber(twist.target_pitch) or 0.0)
            local hyaw = (tonumber(entry.hand_rot_yaw) or 0.0) + (tonumber(twist.target_yaw) or 0.0)
            local hr = (tonumber(entry.hand_rot_roll) or 0.0) + (tonumber(twist.target_roll) or 0.0)
            if hp ~= 0.0 or hyaw ~= 0.0 or hr ~= 0.0 then
                rot = quat_mul(rot, quat_from_euler_deg(hp, hyaw, hr))
            end
        end
        return pos, rot
    end

    -- Latch default LH grip once per pump cycle.
    -- Store weapon-local hand + joint world so each frame we can do:
    --   hand = weapon*(hand_local) + (joint_now - joint_latch)
    -- i.e. exact default grip translated by forend travel (stays glued).
    local function latch_pump_default_grip()
        if rack.mode ~= "pump" then return false end
        if rack.pump_grip_latched == true then return true end
        local jpos, jrot = read_joint_world_pose(rack.anchor)
        if not jpos or not jrot then return false end
        local hpos = nil
        if re8vr and re8vr.last_left_hand_position
            and type(re8vr.last_left_hand_position.x) == "number" then
            local p = re8vr.last_left_hand_position
            hpos = { x = p.x, y = p.y, z = p.z }
        end
        if not hpos then
            pcall(function()
                local ik = re8vr and re8vr.left_hand_ik
                local tgt = ik and ik:get_field("Target")
                local tp = tgt and tgt:call("get_Position")
                if tp then hpos = { x = tp.x, y = tp.y, z = tp.z } end
            end)
        end
        if not hpos then return false end

        -- Joint-local offset (primary follow).
        local inv_j = quat_inverse(jrot)
        local lx, ly, lz = quat_rotate_vec(inv_j,
            hpos.x - jpos.x, hpos.y - jpos.y, hpos.z - jpos.z)
        rack.pump_grip_lx, rack.pump_grip_ly, rack.pump_grip_lz = lx, ly, lz

        -- Also store latch joint world + weapon-local hand for delta follow.
        rack.pump_grip_jpx = jpos.x
        rack.pump_grip_jpy = jpos.y
        rack.pump_grip_jpz = jpos.z
        local wm = motion.get_weapon_world_matrix and motion.get_weapon_world_matrix() or nil
        local hlx, hly, hlz = nil, nil, nil
        if wm then
            hlx, hly, hlz = motion.world_to_matrix_local(wm, hpos)
        end
        rack.pump_grip_hlx, rack.pump_grip_hly, rack.pump_grip_hlz = hlx, hly, hlz

        rack.pump_grip_rw, rack.pump_grip_rx, rack.pump_grip_ry, rack.pump_grip_rz = nil, nil, nil, nil
        rack.pump_grip_lw, rack.pump_grip_lxr, rack.pump_grip_lyr, rack.pump_grip_lzr = nil, nil, nil, nil
        rack.pump_grip_latched = true
        return true
    end

    local function clear_pump_grip_latch()
        rack.pump_grip_latched = false
        rack.pump_grip_lx, rack.pump_grip_ly, rack.pump_grip_lz = nil, nil, nil
        rack.pump_grip_lw, rack.pump_grip_lxr, rack.pump_grip_lyr, rack.pump_grip_lzr = nil, nil, nil, nil
        rack.pump_grip_rw, rack.pump_grip_rx, rack.pump_grip_ry, rack.pump_grip_rz = nil, nil, nil, nil
        rack.pump_grip_jpx, rack.pump_grip_jpy, rack.pump_grip_jpz = nil, nil, nil
        rack.pump_grip_hlx, rack.pump_grip_hly, rack.pump_grip_hlz = nil, nil, nil
    end

    local function pick_dock_side(wp, hand)
        if not back_dock_enabled(wp) then
            return "left", nil, nil
        end
        local latched = rack.active_side
        if (latched == "left" or latched == "back")
            and ((rack.hand_dock_blend or 0) > 0.001 or (rack.hand_dock_target or 0) > 0.5) then
            return latched, nil, nil
        end
        local left_pos = select(1, get_hand_dock_pose(wp, "left"))
        local back_pos = select(1, get_hand_dock_pose(wp, "back"))
        local d_left = vec3_dist(hand, left_pos)
        local d_back = vec3_dist(hand, back_pos)
        local side = "left"
        if d_left ~= nil and d_back ~= nil then
            if latched == "back" then
                if (d_left + SIDE_HYSTERESIS) < d_back then
                    side = "left"
                else
                    side = "back"
                end
            elseif latched == "left" then
                if (d_back + SIDE_HYSTERESIS) < d_left then
                    side = "back"
                else
                    side = "left"
                end
            else
                side = (d_back < d_left) and "back" or "left"
            end
        elseif d_back ~= nil and d_left == nil then
            side = "back"
        end
        return side, d_left, d_back
    end

    local function clear_hand_globals()
        _G.__vr_slide_hand_world_pos = nil
        _G.__vr_slide_hand_world_rot = nil
        _G.__vr_slide_dock_blend_factor = 0
        _G.__vr_slide_hand_dock_target = 0
        _G.__vr_slide_dock_ik_twist = nil
        _G.__vr_slide_dock_side = "left"
    end

    -- Forward decl: used by publish_rack_globals before full definition below.
    local pump_support_ik_wanted

    local function publish_rack_globals()
        _G.__vr_needs_rack = rack.needs_rack == true or rack.force_needs_rack == true
        _G.__vr_slide_rack_active = rack.active == true
        _G.__vr_slide_rack_mode = rack.mode or "slide"
        _G.__vr_slide_dock_in_range = rack.in_range == true
        _G.__vr_slide_dock_side = rack.active_side or "left"
        -- While needs_pump but before pull motion, leave LH on default grip.
        local support = pump_support_ik_wanted and pump_support_ik_wanted() == true
        local pump_pass = rack.mode == "pump"
            and (rack.needs_rack == true or rack.active == true)
            and not support
        _G.__vr_pump_fp_passthrough = pump_pass == true
        local blend = rack.hand_dock_blend or 0
        local block_lh = blend > 0.001
        if rack.mode == "pump" then
            if support and (blend > 0.001 or rack.active == true) then
                block_lh = true
            else
                block_lh = false
            end
        elseif rack.active == true then
            block_lh = true
        end
        if block_lh then
            _G.__vr_block_left_hand_ik = true
            _G.__vr_slide_dock_owned_block = true
        elseif rawget(_G, "__vr_slide_dock_owned_block") == true then
            _G.__vr_block_left_hand_ik = false
            _G.__vr_slide_dock_owned_block = false
        end
        local needs_rack = rack.needs_rack == true or rack.force_needs_rack == true
        local block_inv = rack.active == true
            or block_lh
            or blend > 0.001
            or (rack.hand_dock_target or 0) > 0.5
            or (needs_rack and rack.in_range == true)
            or (rawget(_G, "__vr_needs_pump") == true and rack.in_range == true)
        do
            local lg = re8vr and re8vr.is_holding_left_grip == true
            if lg and (needs_rack or rawget(_G, "__vr_needs_pump") == true) then
                block_inv = true
            end
        end
        _G.__vr_slide_dock_blocks_inventory = block_inv == true
    end

    local function publish_hand_dock(wp, side)
        local hand_pos, hand_rot = get_hand_dock_pose(wp, side or "left")
        if not hand_pos then return false end
        _G.__vr_slide_hand_world_pos = hand_pos
        if hand_rot then
            _G.__vr_slide_hand_world_rot = hand_rot
        end
        -- Pump latched grip: do not publish slide twist or a dock rotation.
        if rack.mode == "pump" and rack.pump_grip_latched == true then
            _G.__vr_slide_dock_ik_twist = nil
            _G.__vr_slide_hand_world_rot = nil
        else
            local twist = get_twist_entry(wp)
            _G.__vr_slide_dock_ik_twist = twist
        end
        return true
    end

    -- Must be declared before update_hand_dock_blend (Lua local visibility).
    local function capture_dock_blend_origin()
        local pos = nil
        if re8vr and re8vr.last_left_hand_position and type(re8vr.last_left_hand_position.x) == "number" then
            local p = re8vr.last_left_hand_position
            pos = { x = p.x, y = p.y, z = p.z }
        end
        if not pos then
            pcall(function()
                local ik = re8vr and re8vr.left_hand_ik
                local tgt = ik and ik:get_field("Target")
                local tp = tgt and tgt:call("get_Position")
                if tp then pos = { x = tp.x, y = tp.y, z = tp.z } end
            end)
        end
        if pos then
            _G.__vr_slide_dock_blend_from_pos = pos
            rack.blend_from_pos = pos
        end
        local rot = nil
        if re8vr and re8vr.last_left_hand_rotation then
            local q = re8vr.last_left_hand_rotation
            if type(q.w) == "number" or type(q.x) == "number" then
                rot = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
            end
        end
        if rot then
            _G.__vr_slide_dock_blend_from_rot = rot
            rack.blend_from_rot = rot
        end
    end

    -- Real elapsed seconds per on_frame tick (frame-rate independent). os.clock
    -- is wall-ish; clamp large stalls so a hitch cannot pop the blend weight.
    local function ik_frame_dt()
        local now = os.clock()
        local last = rack._ik_last_t or now
        local dt = now - last
        rack._ik_last_t = now
        if dt <= 0.0 then dt = 1.0 / 90.0 end
        if dt > 0.05 then dt = 0.05 end
        return dt
    end

    -- Shared IK blend driver for ALL dock phases. Ramps rack.hand_dock_blend
    -- (the unified ik_blend_weight: 0 = full controller tracking, 1 = fully
    -- docked on the slide joint) toward target using delta_time * blend_speed,
    -- so dock-in (target 1) and release/post-rack (target 0) ease identically at
    -- any frame rate. Publishes the smoothstep-eased factor other systems read.
    local function update_ik_blending(dt, target)
        target = (target and target >= 0.5) and 1.0 or 0.0
        local b = rack.hand_dock_blend or 0.0
        local s = sd()
        local up = tonumber(s.dock_blend_speed) or 0.12
        local down = tonumber(s.undock_blend_speed) or up
        if up < 0.01 then up = 0.01 end
        if down < 0.01 then down = 0.01 end
        -- Old tuning was a fixed per-frame step assumed at ~90 Hz; scale by
        -- that so existing dock_blend_speed values keep their feel frame-safe.
        local rate = (target > b) and up or down
        local step = dt * rate * 90.0
        if b < target then
            b = math.min(b + step, target)
        elseif b > target then
            b = math.max(b - step, target)
        end
        rack.hand_dock_blend = b
        local eased = b * b * (3.0 - 2.0 * b)
        _G.__vr_slide_dock_blend_factor = eased
        return b
    end

    local function update_hand_dock_blend(target)
        target = (target and target >= 0.5) and 1.0 or 0.0
        local prev_t = rack.hand_dock_target or 0
        if target >= 0.5 and prev_t < 0.5 then
            capture_dock_blend_origin()
            -- Pump: latch default twohand grip onto the joint, then snap dock on
            -- (sets support blend to 1) so there is no visible pose jump.
            if rack.mode == "pump" then
                if latch_pump_default_grip() then
                    rack.hand_dock_blend = 1.0
                    rack.hand_dock_target = 1.0
                    _G.__vr_slide_hand_dock_target = 1.0
                    _G.__vr_slide_dock_blend_factor = 1.0
                    return 1.0
                end
            end
        end
        if target < 0.5 and prev_t >= 0.5 then
            rack.blend_from_pos = nil
            rack.blend_from_rot = nil
            _G.__vr_slide_dock_blend_from_pos = nil
            _G.__vr_slide_dock_blend_from_rot = nil
            -- Pump: keep grip latch for the whole needs_pump cycle. Clearing on
            -- support flicker re-latched a bad/flipped hand (logs: many latch hits).
        end
        rack.hand_dock_target = target
        _G.__vr_slide_hand_dock_target = target
        -- Phase 1 (dock-in) and Phases 2/3 (release) share one delta-time ramp.
        update_ik_blending(ik_frame_dt(), target)
    end

    local function snap_hand_dock_off(from_undock)
        rack.hand_dock_target = 0
        rack.hand_dock_blend = 0
        rack.active_side = nil
        rack.blend_from_pos = nil
        rack.blend_from_rot = nil
        clear_pump_grip_latch()
        _G.__vr_slide_dock_blend_from_pos = nil
        _G.__vr_slide_dock_blend_from_rot = nil
        _G.__vr_slide_hand_dock_target = 0
        _G.__vr_slide_dock_blend_factor = 0
        clear_hand_globals()
        if rawget(_G, "__vr_slide_dock_owned_block") == true then
            _G.__vr_block_left_hand_ik = false
            _G.__vr_slide_dock_owned_block = false
        end
        -- After distance-undock, ignore re-dock until grip is released so a
        -- far-back hand does not immediately latch onto the secondary (back) dock.
        if from_undock == true then
            rack._undock_wait_grip_up = true
        end
    end

    -- Phase 2/3 smooth release: ramp ik_blend_weight → 0 instead of snapping.
    -- Leaves hand_dock_blend / active_side / dock globals intact so on_frame's
    -- update_hand_dock_blend(0) can ramp the weight down while the IK write lerps
    -- the hand from the slide dock back to the live controller. Once the weight
    -- reaches ~0, on_frame nils the side and clears the dock globals.
    local function begin_graceful_undock(from_undock)
        rack.hand_dock_target = 0
        _G.__vr_slide_hand_dock_target = 0
        if from_undock == true then
            rack._undock_wait_grip_up = true
        end
    end

    local function mag_busy()
        return rawget(_G, "__vr_ammo_in_left_hand") == true
            or rawget(_G, "__vr_ammo_insert_active") == true
    end

    local function needs_rack_active()
        return rack.needs_rack == true or rack.force_needs_rack == true
    end


    -- Hand dock / rack gesture only when a round can actually be chambered.
    -- Empty gun with mag_ammo=0 and no deferred stash must not steal left hand
    -- for slide dock (two-hand aim owns it).
    local function rack_can_chamber(wp)
        local st = ammo.state(wp)
        if not st then return false end
        if (tonumber(st.magazine_ammo) or 0) > 0 then return true end
        if (tonumber(st.cached_dropped_ammo) or 0) > 0 then return true end
        if st.reserve_owed == true then return true end
        return false
    end

    local function context_ok(wp)
        if not slide_dock_enabled() then return false end
        if mag_busy() then return false end
        -- Pump gesture must run even near the ammo holster (shells pump shotguns).
        if rawget(_G, "__vr_in_ammo_holster_zone") == true
            and not (rack.mode == "pump" and needs_rack_active()) then
            return false
        end
        if not needs_rack_active() and os.clock() >= (rack.preview_until or 0) then
            return false
        end
        if not wp and not rack.anchor then return false end
        return true
    end

    local function read_left_hand_world()
        -- IK hand position (for docking decisions).
        if re8vr and re8vr.last_left_hand_position then
            local p = re8vr.last_left_hand_position
            if p and type(p.x) == "number" then
                return { x = p.x, y = p.y, z = p.z }
            end
        end
        local tf = get_player_transform and get_player_transform() or nil
        if tf then
            local j = sc(tf, "getJointByName", "L_Hand")
            if j then
                local pos = select(1, read_joint_world_pose(j))
                if pos then return pos end
            end
        end
        if re8vr and re8vr.left_hand_ik_transform then
            local pos = nil
            pcall(function() pos = re8vr.left_hand_ik_transform:call("get_Position") end)
            if pos then return { x = pos.x, y = pos.y, z = pos.z } end
        end
        return nil
    end

    local function grip_down()
        if type(is_left_grip_down) == "function" then
            local ok, v = pcall(is_left_grip_down)
            if ok and v == true then return true end
        end
        if re8vr and re8vr.is_holding_left_grip == true then return true end
        return false
    end

    -- Pump must start from two-hand weapon support + LH near forend.
    -- Raw controller (not docked IK) — otherwise air-pull while sticky twohand
    -- still looked "in range" via IK and started pump in empty space.
    local function pump_forend_near(wp)
        local thr = get_dock_dist(wp)
        if type(thr) ~= "number" or thr <= 0 then thr = 0.18 end
        local track = rawget(_G, "__vr_raw_lh_pos")
        if not (track and type(track.x) == "number") then
            track = read_left_hand_world()
        end
        if not (track and type(track.x) == "number") then return false end
        local side = rack.active_side
        if side ~= "left" and side ~= "back" then side = "left" end
        local dock_pos = select(1, get_hand_dock_pose(wp, side))
        if not dock_pos then
            dock_pos = select(1, get_hand_dock_pose(wp, "left"))
        end
        local dist = vec3_dist(track, dock_pos)
        return dist ~= nil and dist <= thr
    end

    local function pump_twohand_ready(wp)
        if not grip_down() then
            -- Do not clear pump_keep_twohand here — brief grip flicker (logs:
            -- dock grip 1→0→1 for ~0.5s) was wiping keep_th and leaving the
            -- player stuck on raw near=0 after in_range recovered.
            return false
        end
        -- Shot while already LH-gripping: allow pump for as long as grip is held.
        -- Logs: keep_th=1 but in_range=0 and near=0 for seconds after recoil —
        -- requiring dock proximity still blocked the gesture.
        if rack.pump_keep_twohand == true then
            return true
        end
        if not (re8vr and re8vr.was_gripping_weapon == true) then
            return false
        end
        -- Normal start (no post-shot keep): raw forend only — IK in_range alone
        -- reintroduced air-pull while sticky twohand kept the docked hand near.
        return pump_forend_near(wp)
    end

    -- LH forend dock after rearward motion.
    -- Once the pump gesture is active, keep support ON so the hand stays glued
    -- to the forend (logs: want/pub=0 mid-pump → hand stayed on default while
    -- forend slid away).
    pump_support_ik_wanted = function()
        if rack.mode ~= "pump" then return false end
        if not needs_rack_active() and rack.active ~= true then return false end
        if rack.active == true then
            rack.pump_support_latched = true
            return true
        end
        if rack.pull_done == true then
            rack.pump_support_latched = true
            return true
        end
        local pull_d = motion.get_effective_pull_dist(rack.weapon_name)
        local dz_on = math.max(0.022, (tonumber(pull_d) or 0.08) * 0.28)
        local dz_off = dz_on * 0.55
        local signed = math.abs(tonumber(rack.pump_smooth) or tonumber(rack.pull_signed) or 0.0)
        if rack.pump_support_latched == true then
            if signed < dz_off then
                rack.pump_support_latched = false
                return false
            end
            return true
        end
        if signed > dz_on then
            rack.pump_support_latched = true
            return true
        end
        return false
    end

    local function should_hand_dock(grip)
        do
            local fn = rawget(_G, "__vr_is_interaction_blocked")
            if type(fn) == "function" then
                local ok_b, v_b = pcall(fn)
                if ok_b and v_b == true and rack.active ~= true then
                    return false
                end
            end
        end
        if rack._undock_wait_grip_up == true then
            if not grip then
                rack._undock_wait_grip_up = false
            else
                return false
            end
        end
        -- Pump: keep default weapon grip until back motion is detected.
        -- Contact / needs_pump alone must NOT snap LH onto the forend.
        if rack.mode == "pump" then
            if not grip then return false end
            if mag_busy() then return false end
            return pump_support_ik_wanted()
        end
        if not grip then return false end
        if mag_busy() then return false end
        -- While racking, keep IK docked even if the controller leaves the
        -- proximity sphere (over-pull past back_z). Release is undock-radius.
        if rack.active == true then return true end
        if not rack.in_range then return false end
        if not needs_rack_active() and os.clock() >= (rack.preview_until or 0) then
            return false
        end
        -- Dry empty: keep needs_rack for later insert, but do not dock the hand.
        if needs_rack_active() and not rack_can_chamber(rack.weapon_name) then
            if os.clock() < (rack.preview_until or 0) then
                return true
            end
            return false
        end
        return true
    end

    local function get_undock_dist(wp)
        local s = sd()
        if wp and type(s.undock_dist_by_wp) == "table" then
            local v = tonumber(s.undock_dist_by_wp[wp])
            if v and v > 0 then return v end
        end
        local d = tonumber(s.undock_dist_default)
        if d and d > 0 then return d end
        return 0.18
    end

    local function get_slide_return_dur()
        local d = tonumber(sd().slide_return_dur)
        if type(d) ~= "number" then d = 0.14 end
        if d < 0.04 then d = 0.04 end
        if d > 0.80 then d = 0.80 end
        return d
    end

    ---------------------------------------------------------------------------
    -- Phase B: local-axis slide rack motion (orientation-independent)
    ---------------------------------------------------------------------------
    function motion.requires_rack(wp)
        if not manual_on(wp) then return false end
        -- Weapon cfg Needs pump wins: never require slide rack for pump guns.
        if wp and type(CFG.weapon_cfg) == "table" and type(CFG.weapon_cfg[wp]) == "table" then
            local cfg = CFG.weapon_cfg[wp]
            if cfg.needs_pump == true then return false end
            if cfg.needs_rack ~= nil then return cfg.needs_rack == true end
        end
        local s = sd()
        if wp and type(s.requires_rack_by_wp) == "table" and s.requires_rack_by_wp[wp] ~= nil then
            return s.requires_rack_by_wp[wp] == true
        end
        return s.requires_rack_default ~= false
    end

    function motion.bind_travel_axis(entry)
        if type(entry) ~= "table" then return "z" end
        local ax = entry.travel_axis or entry.bind_travel_axis
        if type(ax) == "string" and ax:lower() == "y" then return "y" end
        return "z"
    end

    function motion.default_bind_entry()
        local def = sd().slide_bind_default or {}
        return {
            x = tonumber(def.x) or 0.0,
            y = tonumber(def.y) or 0.0,
            rest_z = tonumber(def.rest_z) or 0.06,
            parked_z = tonumber(def.parked_z) or 0.04,
            back_z = tonumber(def.back_z) or 0.015,
            travel_axis = motion.bind_travel_axis(def),
        }
    end

    function motion.get_slide_bind_pose(wp)
        local s = sd()
        s.slide_bind_by_wp = s.slide_bind_by_wp or {}
        local def = motion.default_bind_entry()
        if not wp then return def end
        local entry = s.slide_bind_by_wp[wp]
        if type(entry) ~= "table" then
            entry = {
                x = def.x, y = def.y,
                rest_z = def.rest_z, parked_z = def.parked_z, back_z = def.back_z,
                travel_axis = def.travel_axis,
            }
            s.slide_bind_by_wp[wp] = entry
        end
        entry.x = tonumber(entry.x) or def.x
        entry.y = tonumber(entry.y) or def.y
        entry.rest_z = tonumber(entry.rest_z) or def.rest_z
        entry.parked_z = tonumber(entry.parked_z) or def.parked_z
        entry.back_z = tonumber(entry.back_z) or def.back_z
        entry.travel_axis = motion.bind_travel_axis(entry)
        return entry
    end

    function motion.get_pull_dist(wp)
        local s = sd()
        if wp and type(s.pull_dist_by_wp) == "table" and type(s.pull_dist_by_wp[wp]) == "number" then
            return math.max(0.02, tonumber(s.pull_dist_by_wp[wp]) or 0.12)
        end
        return math.max(0.02, tonumber(s.pull_dist_default) or 0.12)
    end

    function motion.get_push_dist(wp)
        local s = sd()
        if wp and type(s.push_dist_by_wp) == "table" and type(s.push_dist_by_wp[wp]) == "number" then
            return math.max(0.02, tonumber(s.push_dist_by_wp[wp]) or 0.10)
        end
        return math.max(0.02, tonumber(s.push_dist_default) or 0.10)
    end

    -- World-space meters + unit direction between two bind travel values.
    -- Direction z0→z1 is the positive pull axis (toward back when z0=parked, z1=back).
    function motion.measure_travel_span_m(wp, z0, z1)
        local bp = motion.get_slide_bind_pose(wp)
        local sj = motion.get_slide_joint()
        if not sj or not bp then return nil end
        if type(z0) ~= "number" or type(z1) ~= "number" then return nil end
        local saved = sc(sj, "get_LocalPosition")
        if not saved or type(saved.x) ~= "number" then return nil end
        local sx, sy, sz = saved.x, saved.y, saved.z
        local axis = bp.travel_axis or "z"
        local function world_at(travel)
            motion.joint_local_with_bind_travel(sj, travel, bp, axis)
            local p = nil
            pcall(function() p = sj:call("get_Position") end)
            if p and type(p.x) == "number" then return p end
            return nil
        end
        local p0 = world_at(z0)
        local p1 = world_at(z1)
        pcall(function()
            sj:call("set_LocalPosition", Vector3f.new(sx, sy, sz))
        end)
        if not p0 or not p1 then return nil end
        local dx = p1.x - p0.x
        local dy = p1.y - p0.y
        local dz = p1.z - p0.z
        local span = math.sqrt(dx * dx + dy * dy + dz * dz)
        if span < 1e-4 then return nil end
        return span, dx / span, dy / span, dz / span
    end

    function motion.refresh_pull_spans(wp)
        local bp = motion.get_slide_bind_pose(wp)
        if not bp then
            rack.pull_span_m = nil
            rack.push_span_m = nil
            return
        end
        -- Freeze pull axis as parked→back world direction (orientation-independent,
        -- positive hand motion along this axis drives toward back_z).
        local span, ax, ay, az = motion.measure_travel_span_m(wp, bp.parked_z, bp.back_z)
        rack.pull_span_m = span
        if ax then
            rack.pull_ax, rack.pull_ay, rack.pull_az = ax, ay, az
            rack.pull_axis_set = true
        end
        local push_span = motion.measure_travel_span_m(wp, bp.back_z, bp.rest_z)
        rack.push_span_m = push_span
    end

    function motion.get_effective_pull_dist(wp)
        -- Pump: honor UI Pull dist, but never require far more hand travel than
        -- the forend joint itself (logs: pull_d=0.235 vs span≈0.08 → long/dead feel).
        if rack.mode == "pump" then
            local cfg = motion.get_pull_dist(wp)
            local span = tonumber(rack.push_span_m) or tonumber(rack.pull_span_m)
            if type(span) ~= "number" or span < 1e-4 then
                local bp = motion.get_slide_bind_pose(wp)
                if bp then
                    span = select(1, motion.measure_travel_span_m(wp, bp.rest_z, bp.back_z))
                end
            end
            if type(span) == "number" and span > 1e-4 and cfg > span * 1.35 then
                return span * 1.35
            end
            return cfg
        end
        if type(rack.pull_span_m) == "number" and rack.pull_span_m > 1e-4 then
            return rack.pull_span_m
        end
        return motion.get_pull_dist(wp)
    end

    function motion.get_effective_push_dist(wp)
        if rack.mode == "pump" then
            local cfg = motion.get_push_dist(wp)
            local span = tonumber(rack.push_span_m) or tonumber(rack.pull_span_m)
            if type(span) ~= "number" or span < 1e-4 then
                local bp = motion.get_slide_bind_pose(wp)
                if bp then
                    span = select(1, motion.measure_travel_span_m(wp, bp.back_z, bp.rest_z))
                end
            end
            -- Keep push travel near joint span. Tiny UI push_d raced the forend
            -- closed; oversized UI push_d (logs: 0.105 vs span≈0.08, pull_max≈0.089)
            -- made push_delta never reach 0.9*push_d while joint already looked closed.
            if type(span) == "number" and span > 1e-4 then
                local v = cfg
                if v < span * 0.90 then v = span * 0.90 end
                if v > span * 1.05 then v = span * 1.05 end
                return v
            end
            return cfg
        end
        if type(rack.push_span_m) == "number" and rack.push_span_m > 1e-4 then
            return rack.push_span_m
        end
        return motion.get_push_dist(wp)
    end

    function motion.pull_axis_sign()
        local s = tonumber(sd().pull_axis_sign) or 1.0
        if s >= 0 then return 1.0 end
        return -1.0
    end

    function motion.get_slide_joint()
        return rack.anchor
    end

    function motion.joint_local_with_bind_travel(joint, travel, bp, axis)
        if not joint or not bp then return false end
        local saved = sc(joint, "get_LocalPosition")
        local x = (saved and type(saved.x) == "number" and saved.x) or (bp.x or 0.0)
        local y = (saved and type(saved.y) == "number" and saved.y) or (bp.y or 0.0)
        local z = (saved and type(saved.z) == "number" and saved.z) or 0.0
        if axis == "y" then
            y = travel
        else
            z = travel
        end
        pcall(function()
            joint:call("set_LocalPosition", Vector3f.new(x, y, z))
        end)
        rack.cur_slide_z = travel
        return true
    end

    function motion.set_slide_joint_local_z(travel, bp)
        local wp = rack.weapon_name
        if not manual_on(wp) then return false end
        -- Open-chamber-only weapons never receive slide/pump joint writes.
        do
            local c = CFG.weapon_cfg and CFG.weapon_cfg[wp]
            if type(c) == "table" and c.open_chamber == true
                and c.needs_pump ~= true and c.needs_rack ~= true then
                return false
            end
        end
        local sj = motion.get_slide_joint()
        if not sj or not bp then return false end
        local ok = motion.joint_local_with_bind_travel(sj, travel, bp, bp.travel_axis or "z")
        return ok
    end

    function motion.read_slide_local_travel(bp)
        local sj = motion.get_slide_joint()
        if not sj or not bp then return bp and bp.parked_z or 0.0 end
        local lp = sc(sj, "get_LocalPosition")
        if not lp then return bp.parked_z end
        if (bp.travel_axis or "z") == "y" then
            return tonumber(lp.y) or bp.parked_z
        end
        return tonumber(lp.z) or bp.parked_z
    end

    function motion.read_slide_axis_z()
        local sj = motion.get_slide_joint()
        if not sj then return nil end
        local ax, ay, az = nil, nil, nil
        pcall(function()
            local a = sj:call("get_AxisZ")
            if a and type(a.x) == "number" then
                ax, ay, az = a.x, a.y, a.z
            end
        end)
        if not ax then
            pcall(function()
                local wm = sj:call("get_WorldMatrix")
                if wm and wm[2] and type(wm[2].x) == "number" then
                    ax, ay, az = wm[2].x, wm[2].y, wm[2].z
                end
            end)
        end
        if not ax then return nil end
        local len = math.sqrt(ax * ax + ay * ay + az * az)
        if len < 1e-6 then return nil end
        return ax / len, ay / len, az / len
    end

    function motion.capture_pull_axis()
        -- Prefer measured parked→back direction already set by refresh_pull_spans.
        if rack.pull_axis_set and rack.pull_ax ~= nil then
            return true
        end
        local ax, ay, az = motion.read_slide_axis_z()
        if not ax then
            rack.pull_axis_set = false
            return false
        end
        rack.pull_ax, rack.pull_ay, rack.pull_az = ax, ay, az
        rack.pull_axis_set = true
        return true
    end

    function motion.clear_gesture()
        rack.active = false
        rack.pull_done = false
        rack.pull_sfx_played = false
        rack.push_sfx_played = false
        rack.pull_signed = 0.0
        rack.pull_max = 0.0
        rack.grab_slide_z = nil
        rack.grab_hand = nil
        rack.grab_weapon = nil
        rack.pump_start_local = nil
        rack.pump_smooth = nil
        rack.pump_hold_frames = 0
        rack.pump_support_latched = false
        rack.pump_watch_local = nil
        rack.pump_arm_grace_until = 0
        rack.pump_wait_grip_up = false
        -- Keep post-shot twohand latch while needs_pump is still armed.
        -- clear_gesture runs from abort/dock clears and was wiping keep_th
        -- mid-block (logs: arm keep_th=1 → later block keep_th=0, no abort).
        if not needs_rack_active() then
            rack.pump_keep_twohand = false
            rack.pump_post_shot_boost_dz = false
            rack.pump_rearm_keep = false
        end
        clear_pump_grip_latch()
        rack.pull_ax, rack.pull_ay, rack.pull_az = nil, nil, nil
        rack.pull_axis_set = false
        _G.__vr_slide_rack_pull_signed = 0.0
    end

    -- Weapon root world matrix (not the sliding pump joint — avoids feedback).
    function motion.get_weapon_world_matrix()
        local go = rack.weapon_go
        if not go then return nil end
        local tf = sc(go, "get_Transform")
        if not tf then return nil end
        local wm = nil
        pcall(function() wm = tf:call("get_WorldMatrix") end)
        return wm
    end

    -- Parent of pump/slide joint — local travel matches bind parked_z/back_z axis.
    function motion.get_joint_parent_world_matrix()
        local sj = motion.get_slide_joint()
        if not sj then return motion.get_weapon_world_matrix() end
        local wm = nil
        pcall(function()
            local parent = sj:call("get_Parent")
            if parent then wm = parent:call("get_WorldMatrix") end
        end)
        if wm then return wm end
        pcall(function() wm = sj:call("get_WorldMatrix") end)
        if wm then return wm end
        return motion.get_weapon_world_matrix()
    end

    -- Manual world→local (RE7 Matrix4 often lacks usable inverse/transform_point).
    function motion.world_to_matrix_local(wm, hand_position)
        if not wm or not hand_position then return nil, nil, nil end
        local ox, oy, oz = nil, nil, nil
        pcall(function()
            if wm[3] and type(wm[3].x) == "number" then
                ox, oy, oz = wm[3].x, wm[3].y, wm[3].z
            end
        end)
        if type(ox) ~= "number" then return nil, nil, nil end
        local xx, xy, xz = nil, nil, nil
        local yx, yy, yz = nil, nil, nil
        local zx, zy, zz = nil, nil, nil
        pcall(function()
            if wm[0] then xx, xy, xz = wm[0].x, wm[0].y, wm[0].z end
            if wm[1] then yx, yy, yz = wm[1].x, wm[1].y, wm[1].z end
            if wm[2] then zx, zy, zz = wm[2].x, wm[2].y, wm[2].z end
        end)
        if type(xx) ~= "number" or type(zx) ~= "number" then return nil, nil, nil end
        local dx = hand_position.x - ox
        local dy = hand_position.y - oy
        local dz = hand_position.z - oz
        local lx = dx * xx + dy * xy + dz * xz
        local ly = dx * yx + dy * yy + dz * yz
        local lz = dx * zx + dy * zy + dz * zz
        return lx, ly, lz
    end

    -- World hand → joint-parent local travel scalar (bind travel_axis z/y).
    function motion.hand_to_joint_local_travel(hand_position, wp)
        if not hand_position or type(hand_position.x) ~= "number" then return nil end
        local wm = motion.get_joint_parent_world_matrix()
        if not wm then
            return nil
        end
        local lx, ly, lz = motion.world_to_matrix_local(wm, hand_position)
        if type(lx) ~= "number" then
            local inv, lp = nil, nil
            pcall(function() inv = wm:inverse() end)
            pcall(function()
                if inv then
                    lp = inv:transform_point(Vector3f.new(
                        hand_position.x, hand_position.y, hand_position.z))
                end
            end)
            if lp and type(lp.x) == "number" then
                lx, ly, lz = lp.x, lp.y, lp.z
            else
                return nil
            end
        end
        local bp = motion.get_slide_bind_pose(wp or rack.weapon_name)
        local axis = (bp and bp.travel_axis) or "z"
        if axis == "y" then
            return tonumber(ly)
        end
        return tonumber(lz)
    end

    -- Signed pull meters from rest→back bind travel (positive = toward back_z).
    function motion.pump_signed_from_bind_travel(cur_local, start_local, wp)
        if type(cur_local) ~= "number" or type(start_local) ~= "number" then return nil end
        local bp = motion.get_slide_bind_pose(wp or rack.weapon_name)
        if not bp then return nil end
        -- Pump starts at rest_z (user bind); span is rest→back.
        local forward = tonumber(bp.rest_z) or tonumber(bp.parked_z) or 0.0
        local back = tonumber(bp.back_z) or 0.0
        local bind_span = math.abs(forward - back)
        if bind_span < 1e-6 then return 0.0 end
        local delta = start_local - cur_local
        if forward < back then
            delta = cur_local - start_local
        end
        local pull_d = motion.get_effective_pull_dist(wp or rack.weapon_name)
        return (delta / bind_span) * pull_d * motion.pull_axis_sign()
    end

    -- Hand in weapon-root local space (not sliding joint — avoids feedback snap).
    function motion.hand_to_weapon_local_travel(hand_position, wp)
        if not hand_position or type(hand_position.x) ~= "number" then return nil end
        local wm = motion.get_weapon_world_matrix()
        if not wm then
            return nil
        end
        local lx, ly, lz = motion.world_to_matrix_local(wm, hand_position)
        if type(lx) ~= "number" then
            return nil
        end
        local bp = motion.get_slide_bind_pose(wp or rack.weapon_name)
        local axis = (bp and bp.travel_axis) or "z"
        if axis == "y" then return tonumber(ly) end
        return tonumber(lz)
    end

    -- Hand world → signed meters along pull axis (positive = rearward).
    -- Pump: weapon-root local so yaw is stable and joint motion cannot feedback.
    -- Slide: frozen parked→back world axis (unchanged).
    function motion.get_local_slide_offset(_weapon_matrix, hand_position)
        if not hand_position or type(hand_position.x) ~= "number" then return 0.0 end

        if rack.mode == "pump" then
            local cur = motion.hand_to_weapon_local_travel(hand_position, rack.weapon_name)
            local start = rack.pump_start_local
            local signed_local = motion.pump_signed_from_bind_travel(cur, start, rack.weapon_name)
            if signed_local ~= nil then
                return signed_local
            end
            -- Fallback: world delta along live joint AxisZ.
            local gx = rack.grab_hand and rack.grab_hand.x
            local gy = rack.grab_hand and rack.grab_hand.y
            local gz = rack.grab_hand and rack.grab_hand.z
            local ax, ay, az = motion.read_slide_axis_z()
            if type(gx) == "number" and ax ~= nil then
                local dx = hand_position.x - gx
                local dy = hand_position.y - gy
                local dz = hand_position.z - gz
                local signed = (dx * ax + dy * ay + dz * az) * motion.pull_axis_sign()
                return signed
            end
            return 0.0
        end

        local gx = rack.grab_hand and rack.grab_hand.x
        local gy = rack.grab_hand and rack.grab_hand.y
        local gz = rack.grab_hand and rack.grab_hand.z
        if type(gx) ~= "number" then return 0.0 end
        local dx = hand_position.x - gx
        local dy = hand_position.y - gy
        local dz = hand_position.z - gz
        -- Cancel weapon/body translation so walking does not fake pull.
        local gw = rack.grab_weapon
        if gw and type(gw.x) == "number" then
            local go = get_weapon_go and get_weapon_go() or rack.weapon_go
            local wpos = nil
            if go then
                local tf = sc(go, "get_Transform")
                if tf then wpos = sc(tf, "get_Position") end
            end
            if wpos and type(wpos.x) == "number" then
                dx = dx - (wpos.x - gw.x)
                dy = dy - (wpos.y - gw.y)
                dz = dz - (wpos.z - gw.z)
            end
        end
        local ax, ay, az = rack.pull_ax, rack.pull_ay, rack.pull_az
        if not rack.pull_axis_set or ax == nil then
            ax, ay, az = motion.read_slide_axis_z()
        end
        if not ax then return 0.0 end
        -- Dot along parked→back: positive when hand moves toward back_z.
        return (dx * ax + dy * ay + dz * az) * motion.pull_axis_sign()
    end

    function motion.apply_slide_park()
        if not slide_dock_enabled() then return end
        local wp = rack.weapon_name
        if not wp or wp == "" then return end
        if not manual_on(wp) then return end
        local bp = motion.get_slide_bind_pose(wp)
        if not bp then return end
        if not motion.get_slide_joint() then return end

        -- UI live preview of rest/parked/back while dragging bind sliders.
        if type(rack.ui_slide_preview_z) == "number"
            and os.clock() < (rack.ui_slide_preview_until or 0) then
            motion.set_slide_joint_local_z(rack.ui_slide_preview_z, bp)
            return
        end

        local now = os.clock()

        -- Pull-release / undock-release: ease slide from pulled z back to rest.
        if rack.slide_return_active == true then
            local dur = tonumber(rack.slide_return_dur) or get_slide_return_dur()
            if dur < 0.04 then dur = 0.04 end
            local t0 = tonumber(rack.slide_return_t0) or now
            local u = (now - t0) / dur
            if u < 0.0 then u = 0.0 end
            local from_z = tonumber(rack.slide_return_from)
            local to_z = tonumber(rack.slide_return_to) or bp.rest_z
            if type(from_z) ~= "number" then from_z = bp.back_z end
            if u >= 1.0 then
                rack.slide_return_active = false
                motion.set_slide_joint_local_z(to_z, bp)
            else
                -- Ease-out cubic: fast leave from back, soft settle into rest.
                local e = 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u)
                local z = from_z + (to_z - from_z) * e
                motion.set_slide_joint_local_z(z, bp)
            end
            return
        end

        local hold_rest = rack.slide_hold_rest == true
            and now < (tonumber(rack.slide_hold_rest_until) or 0)

        -- Latch: after successful rack (pull-release OR pull-push), keep closed.
        local latch = false
        if rack.latch_slide_closed == true
            and not rack.needs_rack and not rack.force_needs_rack and not rack.active then
            if (not rack.latch_slide_wp) or rack.latch_slide_wp == wp then
                local st = ammo.state(wp)
                local mag = st and tonumber(st.magazine_ammo) or 0
                local chambered = (st and st.chamber_has_round == true) or mag > 0
                latch = chambered == true
            end
        end
        if latch then
            motion.set_slide_joint_local_z(bp.rest_z, bp)
            return
        end

        -- A: hand racking  B: empty lock  C: brief return-to-rest after chamber
        if not rack.active and not rack.needs_rack and not rack.force_needs_rack
            and not hold_rest then
            return
        end

        local pull_d = motion.get_effective_pull_dist(wp)
        local push_d = motion.get_effective_push_dist(wp)
        -- Pump: travel starts at rest_z (closed forend after shot).
        local grab_z = rack.grab_slide_z
        if rack.mode == "pump" then
            if type(grab_z) ~= "number" then grab_z = bp.rest_z end
        else
            if type(grab_z) ~= "number" then grab_z = bp.parked_z end
        end
        local slide_travel = bp.back_z - grab_z
        if rack.mode == "pump" then
            slide_travel = bp.back_z - bp.rest_z
            grab_z = bp.rest_z
        else
            slide_travel = bp.back_z - bp.parked_z
        end
        local push_travel = bp.rest_z - bp.back_z
        local z = grab_z
        local signed = tonumber(rack.pull_signed) or 0.0

        if rack.active and pull_d > 1e-5 then
            if rack.pull_done and push_d > 1e-5 then
                local push_delta = math.max(0.0, (rack.pull_max or 0) - math.max(0.0, signed))
                local frac = math.min(push_delta / push_d, 1.0)
                z = bp.back_z + frac * push_travel
            else
                local hand_m = math.max(0.0, signed)
                local frac = math.min(hand_m / pull_d, 1.0)
                z = grab_z + frac * slide_travel
            end
        elseif rack.needs_rack or rack.force_needs_rack then
            -- Pump: hold closed rest_z until the player actually pulls.
            -- Slide: open lock at parked_z.
            if rack.mode == "pump" then
                z = bp.rest_z
            else
                z = bp.parked_z
            end
        elseif hold_rest then
            z = bp.rest_z
        end
        motion.set_slide_joint_local_z(z, bp)
    end

    function motion.try_start_rack_gesture(wp, hand)
        do
            local fn = rawget(_G, "__vr_is_interaction_blocked")
            if type(fn) == "function" then
                local ok_b, v_b = pcall(fn)
                if ok_b and v_b == true then
                    return false
                end
            end
        end
        local deny = nil
        if mag_busy() then deny = "mag_busy"
        elseif not needs_rack_active() then deny = "not_needs_rack"
        elseif rack.mode ~= "pump" and not rack_can_chamber(wp) then deny = "no_chamber"
        elseif rack.mode == "pump" and not pump_twohand_ready(wp) then deny = "pump_twohand"
        elseif rack.mode ~= "pump" and not rack.in_range then deny = "not_in_range"
        elseif not grip_down() then deny = "no_grip"
        end
        if deny then
            return false
        end
        if rack.active then return true end

        local bp = motion.get_slide_bind_pose(wp)
        rack.active = true
        rack.pull_done = false
        rack.pull_sfx_played = false
        rack.push_sfx_played = false
        rack.pull_signed = 0.0
        rack.pull_max = 0.0
        rack.pump_support_latched = false
        rack.ui_slide_preview_z = nil
        rack.grab_slide_z = motion.read_slide_local_travel(bp)
        if rack.mode == "pump" then
            rack.grab_slide_z = bp.rest_z
            motion.set_slide_joint_local_z(bp.rest_z, bp)
            rack.pull_signed = 0.0
            rack.pull_max = 0.0
            rack.pump_smooth = 0.0
        elseif type(rack.grab_slide_z) ~= "number" then
            rack.grab_slide_z = bp.parked_z
        end
        if hand and type(hand.x) == "number" then
            rack.grab_hand = { x = hand.x, y = hand.y, z = hand.z }
        else
            rack.grab_hand = nil
        end
        rack.grab_weapon = nil
        do
            local go = get_weapon_go and get_weapon_go() or rack.weapon_go
            local wpos = nil
            if go then
                local tf = sc(go, "get_Transform")
                if tf then wpos = sc(tf, "get_Position") end
            end
            if wpos and type(wpos.x) == "number" then
                rack.grab_weapon = { x = wpos.x, y = wpos.y, z = wpos.z }
            end
        end
        -- Pump mode: capture grab from true left controller (not docked IK hand).
        rack.pump_start_local = nil
        if rack.mode ~= "pump" then
            rack.pump_smooth = nil
        end
        if rack.mode == "pump" then
            local raw = rawget(_G, "__vr_raw_lh_pos")
            if raw and type(raw.x) == "number" then
                rack.grab_hand = { x = raw.x, y = raw.y, z = raw.z }
            end
            if rack.grab_hand then
                rack.pump_start_local = motion.hand_to_weapon_local_travel(
                    rack.grab_hand, wp)
            end
            -- Always begin at rest; first frames must not inherit approach peek.
            rack.pump_watch_local = rack.pump_start_local
        end
        motion.refresh_pull_spans(wp)
        -- refresh_pull_spans freezes parked→back axis; AxisZ is fallback only.
        -- Pump uses live axis each frame — still seed for span / debug.
        if not rack.pull_axis_set then
            motion.capture_pull_axis()
        end
        motion.apply_slide_park()
        return true
    end

    function motion.should_finish_on_release(wp)
        -- Pump: never finish on release/undock (completes only pull→push).
        if rack.mode == "pump" then return false end
        if rack.pull_done == true then return true end
        local pull_d = motion.get_effective_pull_dist(wp)
        if pull_d <= 1e-5 then return false end
        local peak = math.abs(rack.pull_max or 0)
        return (peak / pull_d) >= 0.55
    end

    function motion.complete_rack_cycle(wp, via)
        local is_pump = rack.mode == "pump"
        local via_s = tostring(via or "unknown")
        -- Pump: only a real push-complete clears needs_pump.
        if is_pump and via_s ~= "push" then
            motion.abort_rack_gesture(wp)
            return
        end
        local st = ammo.state(wp)
        local pre_mag = st and tonumber(st.magazine_ammo) or -1
        local chamber_open = rawget(_G, "__vr_chamber_open") == true
        -- Full empty reload on open-chamber + shells: rack only finishes when
        -- the chamber is closed. Open-chamber rack must not commit / clear.
        local keep_open = false
        if not is_pump and chamber_open and st then
            local c = type(CFG.weapon_cfg) == "table" and CFG.weapon_cfg[wp]
            if type(c) == "table"
                and c.open_chamber == true
                and c.needs_rack == true
                and c.shells_insertion == true
                and (rack.slide_from_empty_insert == true
                    or st.require_closed_rack == true) then
                keep_open = true
            end
        end
        if keep_open then
            motion.clear_gesture()
            begin_graceful_undock()
            rack.needs_rack = true
            rack.force_needs_rack = false
            rack.latch_slide_closed = false
            rack.latch_slide_wp = nil
            rack.slide_hold_rest = false
            rack.slide_return_active = false
            if st then
                st.needs_rack = true
                st.chamber_has_round = false
                st.require_closed_rack = true
            end
            motion.apply_slide_park()
            publish_rack_globals()
            if type(haptic_event) == "function" then
                pcall(haptic_event, "slide_complete", "right")
            end
            if type(play_reload_sfx) == "function" then
                pcall(play_reload_sfx, "slide_rack_release", { wp = wp })
            end
            return
        end
        if st then st.require_closed_rack = false end
        -- Pump mode: skip ammo commit, just clear needs_rack/needs_pump.
        local committed = 0
        if not is_pump then
            committed = ammo.commit_load(wp)
        end
        local bp = motion.get_slide_bind_pose(wp)
        local from_z = tonumber(rack.cur_slide_z)
        if type(from_z) ~= "number" and bp then
            from_z = tonumber(bp.back_z)
        end
        rack.needs_rack = false
        rack.force_needs_rack = false
        local do_push_sfx = rack.push_sfx_played ~= true
        local push_pos = rawget(_G, "__vr_slide_hand_world_pos")
        motion.clear_gesture()
        -- Phase 3 smooth undock: ramp the weight back to 0 instead of snapping, so
        -- the hand eases from the slide release point to the live controller.
        begin_graceful_undock()
        -- Latch closed for both pull-release and pull-push completions.
        rack.latch_slide_closed = true
        rack.latch_slide_wp = wp
        rack.slide_hold_rest = true
        -- Pull-release / distance-undock: animate slide forward to rest.
        -- Pump push-complete: ease to rest_z (instant snap felt wrong on slow pumps).
        if bp and (via_s == "release" or via_s == "undock_release"
            or (is_pump and via_s == "push")) then
            local to_z = tonumber(bp.rest_z) or 0.0
            if type(from_z) ~= "number" then from_z = to_z end
            rack.slide_return_active = true
            rack.slide_return_from = from_z
            rack.slide_return_to = to_z
            rack.slide_return_t0 = os.clock()
            rack.slide_return_dur = get_slide_return_dur()
            motion.set_slide_joint_local_z(from_z, bp)
        elseif bp then
            rack.slide_return_active = false
            rack.slide_return_dur = get_slide_return_dur()
            motion.set_slide_joint_local_z(bp.rest_z, bp)
        end
        -- Hold long enough to cover the return ease + a short settle.
        do
            local ret = tonumber(rack.slide_return_dur) or get_slide_return_dur()
            rack.slide_hold_rest_until = os.clock() + ret + 0.30
        end
        publish_rack_globals()
        if type(haptic_event) == "function" then
            -- Pump forend is LH — pulse left; slide rack stays on right.
            pcall(haptic_event, "slide_complete", is_pump and "left" or "right")
        end
        if do_push_sfx and type(play_reload_sfx) == "function" then
            rack.push_sfx_played = true
            pcall(play_reload_sfx, "slide_rack_release", {
                wp = wp,
                pos = push_pos,
            })
        end
        -- Pump mode: native casing spawn was skipped on fire; emit it now.
        if is_pump then
            if CFG._pump and CFG._pump.eject_spent then
                pcall(function() CFG._pump.eject_spent() end)
            end
            _G.__vr_needs_pump = false
            _G.__vr_pump_active = nil
            _G.__vr_pump_complete = true
            rack.mode = "slide"
            rack.pump_from_empty_insert = false
            -- Clear stale needs_rack on the weapon's ammo state (set by M.set_needs_rack).
            local stp = ammo.state(wp)
            if stp then stp.needs_rack = false end
        else
            rack.slide_from_empty_insert = false
        end
        -- Distance-undock at full pull looks like release: block immediate re-dock.
        if via_s == "undock_release" then
            rack._undock_wait_grip_up = true
        end
        if type(M.twohand_grip_release) == "function" then
            pcall(M.twohand_grip_release, wp, "rack_done")
        end
    end

    function motion.abort_rack_gesture(wp)
        -- Interruption: no ammo commit; keep needs_rack / empty chamber.
        motion.clear_gesture()
        local bp = motion.get_slide_bind_pose(wp)
        if bp and (rack.needs_rack or rack.force_needs_rack) then
            local z = (rack.mode == "pump") and bp.rest_z or bp.parked_z
            motion.set_slide_joint_local_z(z, bp)
        end
        local st = ammo.state(wp)
        if st and (rack.needs_rack or rack.force_needs_rack) then
            st.needs_rack = true
            st.chamber_has_round = false
        end
        publish_rack_globals()
    end

    function motion.update_slide_racking(wp, hand)
        if not slide_dock_enabled() then return end
        if mag_busy() then
            if rack.active then motion.abort_rack_gesture(wp) end
            rack._grip_was = false
            return
        end

        -- Pump: left grip button required to pull. Contact/dock alone must NOT
        -- force grip or start an active completable gesture (false pull_max spikes).
        local grip = grip_down()
        local rise = grip and not rack._grip_was
        rack._grip_was = grip

        if rack.mode == "pump" then
            -- Keep forend at rest_z until a real rearward pull is detected.
            if not rack.active then
                if needs_rack_active() then
                    motion.apply_slide_park()
                    -- No immediate try_start on grip rise — forend must stay at
                    -- rest until a real rearward peek (logs: rearm→peek 0.15
                    -- jumped pump halfway on first contact).
                    if grip then
                        rack._keep_th_grip_up_t = nil
                        -- After shell insert: allow keep once weapon-gripping AND
                        -- near forend; rebase watch so approach motion is not a pull.
                        if rack.mode == "pump"
                            and needs_rack_active()
                            and rack.pump_keep_twohand ~= true
                            and rack.pump_rearm_keep == true
                            and rack.pump_wait_grip_up ~= true
                            and rack.in_range == true
                            and re8vr and re8vr.was_gripping_weapon == true then
                            rack.pump_keep_twohand = true
                            rack.pump_rearm_keep = false
                            rack.pump_watch_local = nil
                            rack.pump_grace_base_local = nil
                        end
                        local raw = rawget(_G, "__vr_raw_lh_pos")
                        local track = (raw and type(raw.x) == "number")
                            and { x = raw.x, y = raw.y, z = raw.z } or hand
                        if track and type(track.x) == "number" then
                            local cur = motion.hand_to_weapon_local_travel(track, wp)
                            -- Shell-insert defer: wait for grip release before any
                            -- motion-start (insert peek was latching LH on forend).
                            if rack.pump_wait_grip_up == true then
                                rack.pump_watch_local = cur
                                rack.pump_grace_base_local = nil
                            elseif os.clock() < (tonumber(rack.pump_arm_grace_until) or 0) then
                                -- Post-shot grace: freeze baseline and NEVER start the
                                -- gesture. Logs: peek≈0.088 > dz_grace≈0.038 on path
                                -- "grace" docked LH mid-recoil (right tilt).
                                if type(rack.pump_grace_base_local) ~= "number" then
                                    rack.pump_grace_base_local = cur
                                end
                                rack.pump_watch_local = rack.pump_grace_base_local
                            else
                                -- First frame after grace: rebase so recoil delta
                                -- cannot instantly trip normal dz_on.
                                if rack.pump_grace_base_local ~= nil then
                                    rack.pump_grace_base_local = nil
                                    rack.pump_watch_local = cur
                                elseif type(rack.pump_watch_local) ~= "number" then
                                    rack.pump_watch_local = cur
                                end
                                -- Not on two-hand forend: keep rebasing so air
                                -- pulls cannot accumulate peek → false start.
                                if not pump_twohand_ready(wp) then
                                    rack.pump_watch_local = cur
                                else
                                    local peek = motion.pump_signed_from_bind_travel(
                                        cur, rack.pump_watch_local, wp) or 0.0
                                    local pull_d = motion.get_effective_pull_dist(wp)
                                    local dz_on = math.max(0.012, math.min(0.028, pull_d * 0.14))
                                    -- Post-shot while grip held: reject recoil micro-peeks
                                    -- (logs: peek≈0.024 just over dz started a stuck gesture).
                                    if rack.pump_post_shot_boost_dz == true then
                                        dz_on = math.max(dz_on, math.min(0.040, pull_d * 0.22))
                                    end
                                    if peek > dz_on then
                                        if motion.try_start_rack_gesture(wp, hand) then
                                            rack.pump_post_shot_boost_dz = false
                                            rack.pump_from_empty_insert = false
                                        end
                                    end
                                end
                            end
                        end
                    else
                        -- Sustained grip-up clears post-shot keep latch (debounce
                        -- so a ~0.5s flicker does not kill keep_th — logs proved that).
                        if rack.pump_keep_twohand == true then
                            local t0 = tonumber(rack._keep_th_grip_up_t)
                            if not t0 then
                                rack._keep_th_grip_up_t = os.clock()
                            elseif (os.clock() - t0) > 0.20 then
                                rack.pump_keep_twohand = false
                                rack.pump_post_shot_boost_dz = false
                                rack._keep_th_grip_up_t = nil
                                if needs_rack_active() then
                                    rack.pump_rearm_keep = true
                                end
                            end
                        else
                            rack._keep_th_grip_up_t = nil
                        end
                        if rack.pump_wait_grip_up == true then
                            rack.pump_wait_grip_up = false
                        end
                        rack.pump_watch_local = nil
                    end
                end
                return
            end
            if not grip then
                -- Always abort on grip release (even mid pull_done) — logs showed
                -- active stuck with signed≈1.27 slamming joint to back_z.
                motion.clear_gesture()
                local bp = motion.get_slide_bind_pose(wp)
                if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
                publish_rack_globals()
                motion.apply_slide_park()
                return
            end
            -- If shell-insert reasserted defer mid-gesture, abort latch immediately.
            if rack.pump_wait_grip_up == true then
                motion.clear_gesture()
                clear_pump_grip_latch()
                local bp = motion.get_slide_bind_pose(wp)
                if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
                publish_rack_globals()
                motion.apply_slide_park()
                return
            end

            local tracking_hand = hand
            local raw_ok = false
            local raw = rawget(_G, "__vr_raw_lh_pos")
            if raw and type(raw.x) == "number" then
                tracking_hand = { x = raw.x, y = raw.y, z = raw.z }
                raw_ok = true
            end
            local raw_signed = motion.get_local_slide_offset(nil, tracking_hand)
            -- Deadzone: keep small in meters so a large UI pull_dist cannot eat
            -- the first ~28% of the gesture (logs: dz=0.066 with pull_d=0.235).
            local pull_d = motion.get_effective_pull_dist(wp)
            local dz_on = math.max(0.012, math.min(0.028, pull_d * 0.14))
            local dz_off = dz_on * 0.55
            -- Hard clamp runaway signed (logs: 1.27 with joint forced to back).
            if raw_signed > pull_d * 1.25 then raw_signed = pull_d * 1.25 end
            if raw_signed < -pull_d * 0.5 then raw_signed = -pull_d * 0.5 end
            local prev_sm = tonumber(rack.pump_smooth) or 0.0
            if math.abs(prev_sm) <= 1e-6 then
                if math.abs(raw_signed) < dz_on then raw_signed = 0.0 end
            else
                if math.abs(raw_signed) < dz_off then raw_signed = 0.0 end
            end
            local sm = rack.pump_smooth
            if type(sm) ~= "number" then
                sm = raw_signed
            else
                -- Faster follow so joint/hand feel matched (was 0.28 → mushy).
                sm = sm + (raw_signed - sm) * 0.45
            end
            rack.pump_smooth = sm
            local signed = sm
            -- Cap per-frame peak growth so a one-frame matrix spike cannot fake pull+push.
            -- Scale with pull_d so large UI values do not take many frames to latch.
            local prev_max = tonumber(rack.pull_max) or 0.0
            local grow = math.max(0.018, pull_d * 0.16)
            local capped = signed
            if capped > prev_max + grow then
                capped = prev_max + grow
            end
            rack.pull_signed = signed
            if capped > prev_max then
                rack.pull_max = capped
            end
            _G.__vr_slide_rack_pull_signed = signed

            -- Latch pull_done from peak travel (not instantaneous signed), at 88%
            -- of pull_d so near-full pulls still complete (logs: max 0.070 < 0.0785).
            local pull_need = pull_d * 0.88
            local peak = tonumber(rack.pull_max) or 0.0
            if pull_d > 1e-5 and peak >= pull_need then
                rack.pump_hold_frames = (rack.pump_hold_frames or 0) + 1
            else
                if rack.pull_done ~= true then
                    -- Soft decay: avoid reset on one-frame dip below threshold.
                    local hf = rack.pump_hold_frames or 0
                    if hf > 0 then
                        rack.pump_hold_frames = hf - 1
                    end
                end
            end
            -- Require sustained full pull (~3 frames) before latching pull_done.
            if rack.pull_done ~= true and (rack.pump_hold_frames or 0) >= 3 then
                rack.pull_done = true
                if CFG._pump and CFG._pump.eject_spent then
                    pcall(function() CFG._pump.eject_spent() end)
                end
                if type(haptic_event) == "function" then
                    pcall(haptic_event, "slide_pull", "left")
                end
                if rack.pull_sfx_played ~= true and type(play_reload_sfx) == "function" then
                    rack.pull_sfx_played = true
                    local pos = rawget(_G, "__vr_slide_hand_world_pos") or hand
                    pcall(play_reload_sfx, "slide_rack_pull", {
                        wp = wp,
                        pos = pos,
                    })
                end
            end

            if rack.pull_done then
                local push_d = motion.get_effective_push_dist(wp)
                local pull_max = tonumber(rack.pull_max) or 0.0
                local push_delta = math.max(0.0, pull_max - math.max(0.0, signed))
                local bp = motion.get_slide_bind_pose(wp)
                local joint_z = bp and motion.read_slide_local_travel(bp) or nil
                local rest_z = bp and tonumber(bp.rest_z) or nil
                local span = tonumber(rack.push_span_m) or tonumber(rack.pull_span_m) or 0.0
                -- Don't require more return than the player actually pulled
                -- (logs: need 0.9*0.105 while pull_max≈0.089 → stuck at joint≈0.263).
                local push_need = math.min(push_d, pull_max) * 0.88
                if span > 1e-4 and push_need < span * 0.55 then
                    push_need = span * 0.55
                end
                local joint_near_rest = false
                if type(joint_z) == "number" and type(rest_z) == "number" then
                    local near = math.max(0.016, span * 0.22)
                    joint_near_rest = math.abs(joint_z - rest_z) <= near
                end
                local can_complete = push_d > 1e-5
                    and push_delta >= push_need
                    and signed <= pull_d * 0.28
                    and joint_near_rest
                -- Visual closed fallback: joint at rest + hand forward, even if
                -- push_delta is a hair short of push_need after a light pull.
                if not can_complete and joint_near_rest
                    and signed <= pull_d * 0.20
                    and push_delta >= math.max(span * 0.50, pull_max * 0.75) then
                    can_complete = true
                end
                if can_complete then
                    motion.complete_rack_cycle(wp, "push")
                    return
                end
            end
            motion.apply_slide_park()
            return
        end

        -- ---- Slide rack path (unchanged) ----
        if rise and needs_rack_active() and rack.in_range then
            motion.try_start_rack_gesture(wp, hand)
        end

        if not rack.active then
            if needs_rack_active() then
                motion.apply_slide_park()
            end
            return
        end

        if grip then
            local signed = motion.get_local_slide_offset(nil, hand)
            rack.pull_signed = signed
            if signed > (rack.pull_max or 0) then
                rack.pull_max = signed
            end
            _G.__vr_slide_rack_pull_signed = signed
            local pull_d = motion.get_effective_pull_dist(wp)
            if pull_d > 1e-5 and signed >= pull_d then
                if rack.pull_done ~= true then
                    if type(haptic_event) == "function" then
                        pcall(haptic_event, "slide_pull")
                    end
                    if rack.pull_sfx_played ~= true and type(play_reload_sfx) == "function" then
                        rack.pull_sfx_played = true
                        local pos = rawget(_G, "__vr_slide_hand_world_pos") or hand
                        pcall(play_reload_sfx, "slide_rack_pull", {
                            wp = wp,
                            pos = pos,
                        })
                    end
                end
                rack.pull_done = true
            end
            if rack.pull_done then
                local push_d = motion.get_effective_push_dist(wp)
                local push_delta = math.max(0.0, (rack.pull_max or 0) - math.max(0.0, signed))
                if push_d > 1e-5 and push_delta >= push_d * 0.98 then
                    motion.complete_rack_cycle(wp, "push")
                    return
                end
            end
            motion.apply_slide_park()
            do
                local dock = rawget(_G, "__vr_slide_hand_world_pos")
                if not dock or type(dock.x) ~= "number" then
                    dock = select(1, get_hand_dock_pose(wp, rack.active_side or "left"))
                end
                local ctrl = hand
                if (not ctrl or type(ctrl.x) ~= "number") and re8vr and re8vr.last_left_hand_position then
                    ctrl = re8vr.last_left_hand_position
                end
                local cvd = -1
                if dock and ctrl and type(ctrl.x) == "number" then
                    local dx = ctrl.x - dock.x
                    local dy = ctrl.y - dock.y
                    local dz = ctrl.z - dock.z
                    cvd = math.sqrt(dx * dx + dy * dy + dz * dz)
                end
                local undock_d = get_undock_dist(wp)
                if cvd >= 0 and cvd > undock_d then
                    local finish = motion.should_finish_on_release(wp)
                    if finish then
                        motion.complete_rack_cycle(wp, "undock_release")
                    else
                        motion.abort_rack_gesture(wp)
                        begin_graceful_undock(true)
                    end
                    return
                end
            end
        else
            if motion.should_finish_on_release(wp) then
                motion.complete_rack_cycle(wp, "release")
            else
                motion.abort_rack_gesture(wp)
            end
        end
    end

    -- Public aliases requested by the Phase B task.
    function M.get_local_slide_offset(weapon_matrix, hand_position)
        return motion.get_local_slide_offset(weapon_matrix, hand_position)
    end

    function M.update_slide_racking(weapon, hand_transform)
        local wp = rack.weapon_name
        if type(weapon) == "string" and weapon ~= "" then wp = weapon end
        local hand = hand_transform
        if hand and hand.x == nil and type(hand.get_Position) == "function" then
            local p = nil
            pcall(function() p = hand:call("get_Position") end)
            if p then hand = { x = p.x, y = p.y, z = p.z } end
        end
        if not hand then hand = read_left_hand_world() end
        motion.update_slide_racking(wp, hand)
    end

    local function apply_arm_bone_offsets(wp)
        -- Pump latched grip already matches default twohand — twist would break it.
        if rack.mode == "pump" and rack.pump_grip_latched == true then
            return
        end
        local twist = get_twist_entry(wp)
        local tf = get_player_transform and get_player_transform() or nil
        if not tf then return end
        local function add_euler(joint_name, pitch, yaw, roll)
            if (pitch == 0 and yaw == 0 and roll == 0) or not joint_name then return end
            local j = sc(tf, "getJointByName", joint_name)
            if not j then return end
            pcall(function()
                local e = j:call("get_LocalEulerAngles") or j:call("get_LocalEulerAngle")
                if not e then return end
                local nx = (tonumber(e.x) or 0) + (tonumber(pitch) or 0)
                local ny = (tonumber(e.y) or 0) + (tonumber(yaw) or 0)
                local nz = (tonumber(e.z) or 0) + (tonumber(roll) or 0)
                j:call("set_LocalEulerAngles", Vector3f.new(nx, ny, nz))
            end)
        end
        add_euler("L_Forearm", twist.forearm_pitch, twist.forearm_yaw, twist.forearm_roll)
        add_euler("L_UpperArm", twist.upper_pitch, twist.upper_yaw, twist.upper_roll)
    end

    local function resolve_dock_write_pos(dock_pos, blend, live_pos)
        if not dock_pos then return nil end
        if blend >= 0.999 then
            return { x = dock_pos.x, y = dock_pos.y, z = dock_pos.z }
        end
        -- Blend from THIS frame's live hand (controller Target), never a frozen
        -- world origin — frozen world detaches under HMD/roomscale/loco.
        local from = live_pos
        if type(from) ~= "table" or type(from.x) ~= "number" then
            from = rack.blend_from_pos or rawget(_G, "__vr_slide_dock_blend_from_pos")
        end
        if type(from) ~= "table" or type(from.x) ~= "number" then
            return { x = dock_pos.x, y = dock_pos.y, z = dock_pos.z }
        end
        local t = blend
        return {
            x = from.x + (dock_pos.x - from.x) * t,
            y = from.y + (dock_pos.y - from.y) * t,
            z = from.z + (dock_pos.z - from.z) * t,
        }
    end

    local function resolve_dock_write_rot(dock_rot, blend, live_rot)
        if not dock_rot then return nil end
        if blend >= 0.999 then return dock_rot end
        local from = live_rot or rack.blend_from_rot or rawget(_G, "__vr_slide_dock_blend_from_rot")
        if not from then return dock_rot end
        return quat_nlerp(from, dock_rot, blend)
    end

    local function write_left_ik_dock(blend, dock_pos, dock_rot)
        if blend <= 0.001 or not dock_pos then return false end
        local ik = re8vr and re8vr.left_hand_ik
        if not ik then return false end
        local target = nil
        pcall(function() target = ik:get_field("Target") end)
        if not target then
            target = re8vr and re8vr.left_hand_ik_transform
        end
        if not target then return false end

        -- Phase 1 stays soft so docking eases in. Only hard-snap Target to the
        -- clamped slide dock once the weight is essentially full OR the player is
        -- actually pulling the slide — soft-lerp mid-pull would twist the arm
        -- toward the raw controller past back_z.
        local write_blend = blend
        local pulling = rack.active == true
            and (rack.pull_done == true or math.abs(rack.pull_signed or 0) > 0.01)
        if pulling or blend >= 0.999 then
            write_blend = 1.0
        end

        local cur_pos = nil
        local cur_rot = nil
        pcall(function() cur_pos = target:call("get_Position") end)
        pcall(function() cur_rot = target:call("get_Rotation") end)
        local live_pos = nil
        if cur_pos and type(cur_pos.x) == "number" then
            live_pos = { x = cur_pos.x, y = cur_pos.y, z = cur_pos.z }
        end
        local live_rot = nil
        if cur_rot and (type(cur_rot.w) == "number" or type(cur_rot.x) == "number") then
            live_rot = { w = cur_rot.w or 1, x = cur_rot.x or 0, y = cur_rot.y or 0, z = cur_rot.z or 0 }
        end

        local write_pos = resolve_dock_write_pos(dock_pos, write_blend, live_pos)
        -- Pump latched grip: never overwrite Target rotation (relative/frozen quats
        -- flipped the wrist). Position-only keeps the default grip orientation.
        local write_rot = nil
        if not (rack.mode == "pump" and rack.pump_grip_latched == true) then
            write_rot = resolve_dock_write_rot(dock_rot, write_blend, live_rot)
        end
        if not write_pos then return false end


        pcall(function()
            target:call("set_Position", Vector3f.new(write_pos.x, write_pos.y, write_pos.z))
        end)
        if write_rot then
            pcall(function()
                target:call("set_Rotation",
                    Quaternion.new(write_rot.w or 1, write_rot.x or 0, write_rot.y or 0, write_rot.z or 0))
            end)
        end
        pcall(function() ik:set_field("Transition", 1.0) end)

        return true
    end

    function M.set_needs_rack(pending)
        -- Keep rack.weapon_name on the live equipped gun (pump arm can race swap).
        do
            local _, name = resolve_weapon()
            if type(name) == "string" and name ~= "" then
                rack.weapon_name = name
            end
        end
        rack.needs_rack = pending == true
        -- Detect pump mode from the probe's __vr_needs_pump global.
        if rawget(_G, "__vr_needs_pump") == true then
            rack.mode = "pump"
        else
            rack.mode = "slide"
        end
        do
            local wp = rack.weapon_name
            local st = ammo.state(wp)
            if st then
                st.needs_rack = rack.needs_rack == true
                if rack.needs_rack then
                    st.chamber_has_round = false
                end
            end
        end
        if not rack.needs_rack then
            motion.clear_gesture()
            snap_hand_dock_off()
            local wp = rack.weapon_name
            if wp and wp ~= "" then
                local bp = motion.get_slide_bind_pose(wp)
                if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
                rack.latch_slide_closed = true
                rack.latch_slide_wp = wp
            end
            rack.slide_hold_rest = true
            rack.slide_hold_rest_until = os.clock() + 0.45
        else
            rack.slide_hold_rest = false
            rack.slide_hold_rest_until = 0.0
            rack.slide_return_active = false
            rack.latch_slide_closed = false
            rack.latch_slide_wp = nil
            motion.clear_gesture()
            -- Pump re-arm: park at rest_z. Do NOT fake a grip-rise (that snapped
            -- the forend to back_z immediately after every shot while still gripping).
            if rack.mode == "pump" then
                local g = grip_down()
                rack._grip_was = g
                rack.pump_watch_local = nil
                rack.pump_grace_base_local = nil
                -- Shot while already LH-gripping the forend: do not force a
                -- grip release to pump (logs: long gaps after arm grip=1 with
                -- no motion_start until re-grip; also micro-peek false starts).
                if g then
                    rack.pump_keep_twohand = true
                    rack.pump_post_shot_boost_dz = true
                    rack.pump_wait_grip_up = false
                    rack._undock_wait_grip_up = false
                    -- Short high-threshold window only (was 0.40s hard rebase —
                    -- logs: arm→start always ≈400ms; felt like waiting for recoil).
                    rack.pump_arm_grace_until = os.clock() + 0.18
                    -- Drop any residual slide-dock blend so native twohand owns LH
                    -- through muzzle recoil (LH peeling left off the forend).
                    snap_hand_dock_off(false)
                else
                    rack.pump_keep_twohand = false
                    rack.pump_post_shot_boost_dz = false
                    rack.pump_arm_grace_until = os.clock() + 0.12
                end
                local wp = rack.weapon_name
                local bp = wp and motion.get_slide_bind_pose(wp) or nil
                if bp then
                    motion.set_slide_joint_local_z(bp.rest_z, bp)
                end
            end
            motion.apply_slide_park()
        end
        publish_rack_globals()
    end

    function M.on_mag_insert_complete(pending, wp_override)
        local wp = type(wp_override) == "string" and wp_override or ""
        if wp == "" then wp = rack.weapon_name end
        if not wp or wp == "" then
            local _, name = resolve_weapon()
            wp = name or ""
        end
        -- Always bind insert weapon (md.weapon_name). Stale rack.weapon_name after
        -- pump→handgun swap made requires_rack early-out and skipped dry arm
        -- (logs: pending wp=MiaHandgun, no insert_complete/gate dump).
        if wp ~= "" then
            rack.weapon_name = wp
            rack.weapon_go = get_weapon_go and get_weapon_go() or rack.weapon_go
            rack.anchor = resolve_slide_anchor(wp, rack.weapon_go)
        end
        if not motion.requires_rack(wp) then
            -- Pump weapons report requires_rack=false, but while __vr_needs_pump is
            -- armed the slide gesture must stay latched (fire-block alone is useless).
            if rawget(_G, "__vr_needs_pump") == true
                or (type(CFG.weapon_cfg) == "table"
                    and type(CFG.weapon_cfg[wp]) == "table"
                    and CFG.weapon_cfg[wp].needs_pump == true
                    and rack.needs_rack == true) then
                rack.mode = "pump"
                rack.needs_rack = true
                publish_rack_globals()
                return
            end
            -- Bypass rack: clear needs and snap closed.
            local st = ammo.state(wp)
            if st then
                st.needs_rack = false
                st.chamber_has_round = (tonumber(st.magazine_ammo) or 0) > 0
            end
            rack.needs_rack = false
            motion.clear_gesture()
            local bp = motion.get_slide_bind_pose(wp)
            if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
            snap_hand_dock_off()
            publish_rack_globals()
            if type(M.twohand_grip_release) == "function" then
                pcall(M.twohand_grip_release, wp, "insert_bypass")
            end
            return
        end
        -- Insert: never clear an active dry needs_rack. Tactical = non-empty
        -- dropped mag / chambered weapon — not "mag has rounds after dry fill".
        local st = ammo.state(wp)
        local tactical = false
        if st then
            if (tonumber(st.cached_dropped_ammo) or 0) > 0 then tactical = true end
            -- Chambered without dry pending: tactical. Do not use magazine_ammo>0
            -- alone (empty-session fill used to demote dry → latch closed).
            if st.chamber_has_round == true
                and pending ~= true
                and st.needs_rack ~= true then
                tactical = true
            end
        end
        local keep = (pending == true)
            or (st and st.needs_rack == true)
            or (rack.needs_rack == true)
            or (rawget(_G, "__vr_needs_rack") == true)
        if tactical and pending ~= true then
            keep = false
        end
        if st and keep then
            st.needs_rack = true
            st.chamber_has_round = false
        elseif st and not keep then
            st.needs_rack = false
            st.chamber_has_round = (tonumber(st.magazine_ammo) or 0) > 0
            st.cached_dropped_ammo = 0
        end
        M.set_needs_rack(keep == true)
        if keep ~= true and type(M.twohand_grip_release) == "function" then
            pcall(M.twohand_grip_release, wp, "mag_insert")
        end
    end

    -- Empty-fire edge: chamber empty, arm rack for this weapon.
    function M.on_weapon_fire_empty(wp)
        if type(wp) ~= "string" or wp == "" then
            wp = rack.weapon_name
        end
        if not wp or wp == "" then
            local _, name = resolve_weapon()
            wp = name or ""
            rack.weapon_name = wp
        end
        local req = motion.requires_rack(wp)
        if not req then return end
        local st = ammo.state(wp)
        if st then
            st.chamber_has_round = false
            st.needs_rack = true
            -- Mag still seated but empty after last round.
            st.magazine_ammo = 0
        end
        rack.weapon_name = wp
        rack.latch_slide_closed = false
        rack.latch_slide_wp = nil
        rack.slide_hold_rest = false
        rack.slide_hold_rest_until = 0.0
        M.set_needs_rack(true)
    end

    -- Mag drop: cache carried ammo for tactical top-off; arm needs_rack only when empty.
    function M.on_mag_dropped(wp, saved_load)
        if type(wp) ~= "string" or wp == "" then
            wp = rack.weapon_name
        end
        local st = ammo.state(wp)
        if not st then return end
        local n = tonumber(saved_load)
        if type(n) ~= "number" or n < 0 then n = 0 end
        n = math.floor(n)

        if n > 0 then
            -- Tactical: mag left with rounds; chamber conceptually still loaded.
            -- needs_rack stays false so insert does not force a rack.
            st.cached_dropped_ammo = n
            st.magazine_ammo = n
            st.chamber_has_round = true
            st.needs_rack = false
            st.reserve_owed = false
            rack.needs_rack = false
            rack.force_needs_rack = false
            publish_rack_globals()
        else
            -- Dry / empty mag: keep any deferred stash, otherwise clear and arm rack.
            st.cached_dropped_ammo = 0
            if st.needs_rack == true and (tonumber(st.magazine_ammo) or 0) > 0 then
                -- Keep deferred logical mag ammo (inventory not consumed yet).
            else
                st.magazine_ammo = 0
            end
            st.chamber_has_round = false
            if motion.requires_rack(wp) then
                st.needs_rack = true
                M.set_needs_rack(true)
            end
        end
        ammo.save_live(wp)
    end

    function M.set_magazine_ammo(wp, n)
        local st = ammo.state(wp)
        if not st then return end
        local v = tonumber(n)
        if type(v) ~= "number" or v < 0 then v = 0 end
        st.magazine_ammo = math.floor(v)
    end

    function M.set_reserve_owed(wp, owed)
        local st = ammo.state(wp)
        if not st then return end
        st.reserve_owed = owed == true
    end

    function M.get_ammo_state(wp)
        return ammo.state(wp)
    end

    -- After native ammo-type change: clear sticky needs_rack / open-slide from
    -- the previous empty chamber. force_clear=true because live loadNum is often
    -- still 0 during changeMode pre (native fills afterward).
    function M.on_ammo_type_changed(wp, live_load, force_clear)
        local name = type(wp) == "string" and wp or ""
        if name == "" then name = rack.weapon_name or "" end
        local n = tonumber(live_load)
        if type(n) ~= "number" then n = -1 end
        local needs_before = needs_rack_active()
        local do_clear = (force_clear == true) or (n > 0)
        local cleared = false
        if do_clear then
            local st = ammo.state(name)
            if st then
                if n > 0 then
                    st.magazine_ammo = math.floor(n)
                    st.chamber_has_round = true
                end
                st.cached_dropped_ammo = 0
                st.needs_rack = false
                st.reserve_owed = false
                st.require_closed_rack = false
            end
            rack.force_needs_rack = false
            rack.slide_from_empty_insert = false
            -- set_needs_rack(false) latches slide closed at rest_z.
            M.set_needs_rack(false)
            cleared = true
        end
        return cleared
    end

    function M.should_defer_load_commit(wp)
        local st = ammo.state(wp)
        if st and st.needs_rack == true then return true end
        if rack.needs_rack == true or rack.force_needs_rack == true then return true end
        return rawget(_G, "__vr_needs_rack") == true
    end

    function M.on_weapon_swapped(prev_wp, next_wp)
        if type(prev_wp) == "string" and prev_wp ~= "" then
            ammo.save_live(prev_wp)
        end
        motion.clear_gesture()
        snap_hand_dock_off()
        rack.force_needs_rack = false
        rack.preview_until = 0.0
        rack._grip_was = false
        if type(next_wp) == "string" and next_wp ~= "" then
            ammo.restore(next_wp)
        else
            rack.needs_rack = false
        end
        publish_rack_globals()
        if type(M.twohand_grip_release) == "function" then
            pcall(M.twohand_grip_release, prev_wp, "weapon_swap")
        end
    end

    function M.clear_dock(reason)
        motion.clear_gesture()
        snap_hand_dock_off(false)
        rack._undock_wait_grip_up = false
        rack.pump_wait_grip_up = false
        if reason == "full_reset" then
            -- Script reload: wipe sticky per-weapon VR ammo state entirely.
            rack.weapon_ammo = {}
            rack.needs_rack = false
            rack.force_needs_rack = false
            rack.in_range = false
            rack.anchor = nil
            rack.weapon_go = nil
            rack.weapon_name = ""
            rack.preview_until = 0.0
            rack._grip_was = false
        end
        publish_rack_globals()
        do
            local r = tostring(reason or "")
            if r == "full_reset" or r == "session_reset"
                or r == "cfg_manual_off" or r == "load_begin"
                or r == "mode_change_restore" then
                if type(M.twohand_grip_release) == "function" then
                    pcall(M.twohand_grip_release, rack.weapon_name, r)
                end
            end
        end
    end

    -- After shell insert: keep needs_pump armed for fire-block, but do not start
    -- pump gesture / LH latch until left grip is released once (logs: insert hand
    -- motion peek→motion_start→grip_latch freezes LH mid multi-insert).
    function M.defer_pump_until_grip_up(reason)
        if rack.mode ~= "pump" and rawget(_G, "__vr_needs_pump") ~= true then
            return
        end
        rack.mode = "pump"
        rack.pump_wait_grip_up = true
        rack._undock_wait_grip_up = true
        rack.pump_watch_local = nil
        rack.pump_support_latched = false
        rack.pump_arm_grace_until = os.clock() + 0.35
        -- Insert forces a grip-up before pump; mark rearm so the next forend
        -- re-grip restores keep_twohand (raw near alone stays blocked).
        rack.pump_rearm_keep = true
        clear_pump_grip_latch()
        if rack.active then
            motion.clear_gesture()
            local bp = motion.get_slide_bind_pose(rack.weapon_name)
            if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
        end
        if (rack.hand_dock_blend or 0) > 0.001 then
            snap_hand_dock_off(false)
        end
        publish_rack_globals()
    end

    -- Shell insert finished: drop wait-grip gate so pump can start while the
    -- player still holds LH grip (empty-save: defer never cleared → softlock).
    function M.clear_pump_insert_gate(reason)
        rack.mode = "pump"
        rack.pump_wait_grip_up = false
        rack._undock_wait_grip_up = false
        -- Keep needs_rack latched (empty-session softlock fix) but do NOT set
        -- keep_twohand — that allowed air-pump right after holster insert
        -- (logs: gate keep_th=1 → gesture_started path=normal in air).
        rack.pump_from_empty_insert = true
        rack.pump_keep_twohand = false
        rack.pump_rearm_keep = true
        rack.pump_post_shot_boost_dz = false
        rack.pump_arm_grace_until = 0
        rack.pump_grace_base_local = nil
        rack.pump_watch_local = nil
        -- Force gesture latch (arm already set it; soft-relatch/empty_tube can drop it).
        rack.needs_rack = true
        rack.force_needs_rack = false
        -- Next grip press must count as rise (arm may have set _grip_was=true mid-insert).
        rack._grip_was = false
        do
            local go, name = resolve_weapon()
            if name and name ~= "" then rack.weapon_name = name end
            if go then rack.weapon_go = go end
            if rack.weapon_name and rack.weapon_name ~= "" then
                local st = ammo.state(rack.weapon_name)
                if st then st.needs_rack = true end
            end
        end
        publish_rack_globals()
    end

    -- Mag insert finished on a dry empty chamber: keep needs_rack latched and
    -- clear closed-slide latch (mirror clear_pump_insert_gate for handguns).
    function M.clear_slide_insert_gate(reason, wp_override)
        if rawget(_G, "__vr_needs_pump") == true then
            return
        end
        local wp = type(wp_override) == "string" and wp_override or ""
        if wp == "" then wp = rack.weapon_name end
        if (not wp or wp == "") then
            local _, name = resolve_weapon()
            wp = name or ""
        end
        if wp ~= "" then
            rack.weapon_name = wp
            local go = get_weapon_go and get_weapon_go() or nil
            if go then rack.weapon_go = go end
            rack.anchor = resolve_slide_anchor(wp, rack.weapon_go)
        end
        if not motion.requires_rack(wp) then
            return
        end
        rack.mode = "slide"
        rack.needs_rack = true
        rack.force_needs_rack = false
        rack.slide_from_empty_insert = true
        rack.latch_slide_closed = false
        rack.latch_slide_wp = nil
        rack.slide_hold_rest = false
        rack.slide_hold_rest_until = 0.0
        rack.slide_return_active = false
        rack._undock_wait_grip_up = false
        -- Next grip press must count as rise (insert may leave _grip_was true).
        rack._grip_was = false
        do
            local st = ammo.state(wp)
            if st then
                st.needs_rack = true
                st.chamber_has_round = false
                local c = type(CFG.weapon_cfg) == "table" and CFG.weapon_cfg[wp]
                if type(c) == "table" and c.open_chamber == true
                    and c.shells_insertion == true then
                    st.require_closed_rack = true
                end
            end
        end
        motion.apply_slide_park()
        publish_rack_globals()
    end

    -- Soft-latch needs_rack without full set_needs_rack re-arm side effects.
    -- Pump: skip grace/_grip_was. Slide: also clear closed latch after dry insert.
    function M.ensure_needs_rack()
        local pump = rawget(_G, "__vr_needs_pump") == true
        if not pump then
            local c = type(CFG.weapon_cfg) == "table"
                and CFG.weapon_cfg[rack.weapon_name]
            pump = type(c) == "table" and c.needs_pump == true
                and rack.mode == "pump"
        end
        if pump then
            if rack.needs_rack == true and rack.mode == "pump" then
                publish_rack_globals()
                return false
            end
            rack.mode = "pump"
            rack.needs_rack = true
            rack.force_needs_rack = false
            rack.pump_wait_grip_up = false
            if rack.weapon_name and rack.weapon_name ~= "" then
                local st = ammo.state(rack.weapon_name)
                if st then st.needs_rack = true end
            end
            publish_rack_globals()
            return true
        end
        if rack.needs_rack == true then
            if rack.latch_slide_closed == true or rack.slide_hold_rest == true then
                rack.latch_slide_closed = false
                rack.latch_slide_wp = nil
                rack.slide_hold_rest = false
                rack.slide_hold_rest_until = 0.0
                motion.apply_slide_park()
                publish_rack_globals()
                return true
            end
            publish_rack_globals()
            return false
        end
        rack.mode = "slide"
        rack.needs_rack = true
        rack.force_needs_rack = false
        rack.latch_slide_closed = false
        rack.latch_slide_wp = nil
        rack.slide_hold_rest = false
        rack.slide_hold_rest_until = 0.0
        if rack.weapon_name and rack.weapon_name ~= "" then
            local st = ammo.state(rack.weapon_name)
            if st then
                st.needs_rack = true
                st.chamber_has_round = false
            end
        end
        motion.apply_slide_park()
        publish_rack_globals()
        return true
    end

    -- Session/save/checkpoint reload: purge transient VR state, then re-sync
    -- needs_rack from freshly loaded weapon clip memory (live_load).
    -- Does not touch slide bind poses / pull math — only flags + dock release.
    function M.reset_mod_session_state(reason, live_load, wp)
        motion.clear_gesture()
        snap_hand_dock_off()
        rack.force_needs_rack = false
        rack.in_range = false
        rack.preview_until = 0.0
        rack._grip_was = false
        rack.active = false
        rack.pull_done = false
        rack.pull_signed = 0.0
        rack.pull_max = 0.0
        rack.grab_slide_z = nil
        rack.grab_hand = nil
        rack.grab_weapon = nil
        rack.pump_start_local = nil
        rack.pull_axis_set = false
        rack.active_side = nil
        rack.slide_hold_rest = false
        rack.slide_hold_rest_until = 0.0
        rack.slide_return_active = false
        rack.latch_slide_closed = false
        rack.latch_slide_wp = nil
        -- Pump latch flags must not survive save loads (empty-tube softlock).
        rack.pump_wait_grip_up = false
        rack._undock_wait_grip_up = false
        rack.pump_keep_twohand = false
        rack.pump_post_shot_boost_dz = false
        rack.pump_rearm_keep = false
        rack.pump_arm_grace_until = 0
        rack.pump_watch_local = nil
        rack.pump_grace_base_local = nil
        rack.pump_support_latched = false
        rack.pump_from_empty_insert = false
        rack.slide_from_empty_insert = false
        -- Drop all session-sticky weapon entries (swap persistence is in-session only).
        rack.weapon_ammo = {}

        local n = tonumber(live_load)
        local name = type(wp) == "string" and wp or ""
        rack.weapon_name = name
        local is_pump = false
        if name ~= "" and type(CFG.weapon_cfg) == "table"
            and type(CFG.weapon_cfg[name]) == "table" then
            is_pump = CFG.weapon_cfg[name].needs_pump == true
        end
        local needs = false
        if type(n) == "number" and n > 0 then
            needs = false
            if name ~= "" then
                local st = ammo.state(name)
                st.needs_rack = false
                st.chamber_has_round = true
                st.magazine_ammo = math.floor(n)
                st.reserve_owed = false
            end
            -- Pump guns: avoid writing joint on session sync (empty-load path
            -- historically shifted the forend; rest comes from bind when needed).
            if not is_pump then
                local bp = motion.get_slide_bind_pose(name)
                if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
            end
        elseif type(n) == "number" and n <= 0 then
            -- Empty clip in loaded save: arm rack only if this weapon requires it.
            -- needs_pump guns never require slide rack on empty tube.
            needs = (not is_pump) and (motion.requires_rack(name) == true)
            if name ~= "" then
                local st = ammo.state(name)
                st.needs_rack = needs
                st.chamber_has_round = false
                st.magazine_ammo = 0
                st.reserve_owed = false
            end
            if needs then
                motion.apply_slide_park()
            elseif not is_pump then
                local bp = motion.get_slide_bind_pose(name)
                if bp then motion.set_slide_joint_local_z(bp.rest_z, bp) end
            end
        else
            -- Unknown live load: clear sticky false-positive needs_rack.
            needs = false
        end
        if is_pump then
            rack.mode = "pump"
        end
        rack.needs_rack = needs
        publish_rack_globals()
        if type(M.twohand_grip_release) == "function" then
            pcall(M.twohand_grip_release, name, tostring(reason or "session_reset"))
        end
    end

    function M.on_frame()
        if type(M.twohand_grip_tick) == "function" then
            pcall(M.twohand_grip_tick)
        end
        if not slide_dock_enabled() then
            if (rack.hand_dock_blend or 0) > 0 then snap_hand_dock_off() end
            publish_rack_globals()
            return
        end

        local go, wp = resolve_weapon()
        if rack.weapon_name ~= "" and wp and wp ~= rack.weapon_name then
            -- Persist needs_rack / chamber across swaps (never auto-clear).
            M.on_weapon_swapped(rack.weapon_name, wp)
        end
        rack.weapon_go = go
        rack.weapon_name = wp or ""
        -- Gesture/passthrough mode: pump only while fire-block/gesture armed.
        -- Always forcing mode=pump for needs_pump cfg made LHP treat every aim
        -- frame as pump_dock and could peel LH left on shot recoil.
        -- Joint resolve still uses wcfg.needs_pump inside resolve_slide_anchor.
        do
            local c = wp and CFG.weapon_cfg and CFG.weapon_cfg[wp]
            if rawget(_G, "__vr_needs_pump") == true
                or (needs_rack_active() and type(c) == "table" and c.needs_pump == true)
                or (rack.active == true and rack.mode == "pump") then
                rack.mode = "pump"
            elseif type(c) == "table" and c.open_chamber == true and c.needs_rack ~= true then
                rack.mode = "slide"
            else
                rack.mode = "slide"
            end
        end
        -- Soft-ensure: fire-block armed but gesture latch dropped (empty-insert path).
        -- Must run before mag_busy/context early-outs so pump idle can execute.
        if rawget(_G, "__vr_needs_pump") == true and rack.mode == "pump"
            and not needs_rack_active() then
            rack.needs_rack = true
            if wp and wp ~= "" then
                local st = ammo.state(wp)
                if st then st.needs_rack = true end
            end
            -- Do not force keep_twohand here (air-pump after insert).
            if rack.pump_from_empty_insert == true then
                rack.pump_wait_grip_up = false
                rack.pump_rearm_keep = true
            end
            publish_rack_globals()
        end
        -- Soft-ensure dry slide: empty-insert latch dropped or closed latch stuck
        -- while chamber still needs rack (handgun empty-session mirror of pump).
        if rack.mode ~= "pump" and motion.requires_rack(wp) then
            local st = wp and ammo.state(wp) or nil
            local want = (st and st.needs_rack == true)
                or (rack.slide_from_empty_insert == true
                    and st
                    and st.chamber_has_round ~= true
                    and (tonumber(st.magazine_ammo) or 0) > 0)
            if want and (not needs_rack_active()
                or rack.latch_slide_closed == true
                or rack.slide_hold_rest == true) then
                rack.needs_rack = true
                rack.latch_slide_closed = false
                rack.latch_slide_wp = nil
                rack.slide_hold_rest = false
                rack.slide_hold_rest_until = 0.0
                if st then
                    st.needs_rack = true
                    st.chamber_has_round = false
                end
                publish_rack_globals()
            end
        end
        rack.anchor = resolve_slide_anchor(wp, go)

        -- Manual Reload off for this gun: no dock, no joint park, clear sticky IK.
        -- Do not wipe needs_rack while pump fire-block is armed (empty-insert softlock).
        -- Also: never early-out on stale resolve wp (logs: pump armed on shotgun while
        -- rack.weapon_name still GasBurner → manual_on/cfg.needs_pump miss → return
        -- every frame → no pump_gate_live / gesture never starts).
        if not manual_on(wp) then
            if rawget(_G, "__vr_needs_pump") == true then
                rack.mode = "pump"
                rack.needs_rack = true
                publish_rack_globals()
            else
                if rack.active then motion.abort_rack_gesture(wp) end
                rack.needs_rack = false
                rack.force_needs_rack = false
                rack.latch_slide_closed = false
                rack.latch_slide_wp = nil
                rack.slide_hold_rest = false
                rack.slide_return_active = false
                if (rack.hand_dock_blend or 0) > 0.001
                    or (rack.hand_dock_target or 0) > 0.5
                    or rawget(_G, "__vr_block_left_hand_ik") == true then
                    snap_hand_dock_off()
                end
                clear_hand_globals()
                publish_rack_globals()
                return
            end
        end

        -- Shell-insert defer must clear even if mag_busy / holster blocks dock:
        -- otherwise pump_wait_grip_up sticks forever after empty-tube insert.
        if rack.pump_wait_grip_up == true and not grip_down() then
            rack.pump_wait_grip_up = false
            rack._undock_wait_grip_up = false
            if needs_rack_active() or rawget(_G, "__vr_needs_pump") == true then
                rack.pump_rearm_keep = true
            end
        end

        if mag_busy() then
            rack.active_side = nil
            if rack.active then motion.abort_rack_gesture(wp) end
            if (rack.hand_dock_blend or 0) > 0.001 then
                update_hand_dock_blend(0)
            end
            publish_rack_globals()
            return
        end

        local preview = os.clock() < (rack.preview_until or 0)
        if not context_ok(wp) and not preview then
            if rack.active then motion.abort_rack_gesture(wp) end
            if (rack.hand_dock_blend or 0) > 0.001 then
                update_hand_dock_blend(0)
            elseif not needs_rack_active() then
                rack.active_side = nil
                clear_hand_globals()
            end
            if (rack.hand_dock_blend or 0) <= 0.001 and (rack.hand_dock_target or 0) < 0.5 then
                rack.active_side = nil
            end
            if needs_rack_active() then
                motion.apply_slide_park()
            end
            publish_rack_globals()
            return
        end

        local hand = read_left_hand_world()
        local thr = get_dock_dist(wp)
        local side = "left"
        local dist = nil
        local docked_lock = (rack.hand_dock_blend or 0) > 0.001
            or (rack.hand_dock_target or 0) > 0.5
            or rack.active == true
        local latched = rack.active_side

        if back_dock_enabled(wp) then
            -- While already docked/racking on one side, never treat the other
            -- side's proximity as "in range" (that caused far-back pulls to
            -- stick to / re-latch the secondary back dock).
            if docked_lock and (latched == "left" or latched == "back") then
                side = latched
                local dock_pos = select(1, get_hand_dock_pose(wp, side))
                dist = vec3_dist(hand, dock_pos)
                rack.in_range = (dist ~= nil and dist <= thr)
            else
                local picked, d_left, d_back = pick_dock_side(wp, hand)
                side = picked or "left"
                if d_left == nil and d_back == nil then
                    local left_pos = select(1, get_hand_dock_pose(wp, "left"))
                    local back_pos = select(1, get_hand_dock_pose(wp, "back"))
                    d_left = vec3_dist(hand, left_pos)
                    d_back = vec3_dist(hand, back_pos)
                end
                rack.in_range = (d_left ~= nil and d_left <= thr) or (d_back ~= nil and d_back <= thr)
                dist = (side == "back") and d_back or d_left
                if dist == nil then
                    dist = d_left or d_back
                end
            end
        else
            local dock_pos = select(1, get_hand_dock_pose(wp, "left"))
            dist = vec3_dist(hand, dock_pos)
            rack.in_range = (dist ~= nil and dist <= thr)
            side = "left"
        end
        rack.last_dock_dist = dist or -1.0

        local grip = grip_down()
        local want = should_hand_dock(grip) and 1.0 or 0.0
        if rack.mode == "pump" then
            -- Once the pump gesture is active, keep LH glued to the forend.
            -- Logs showed want/pub=0 mid-pump → default twohand stayed put while
            -- the forend slid away (visual separation).
            if rack.active == true and grip and rack._undock_wait_grip_up ~= true then
                want = 1.0
                latch_pump_default_grip()
            end
        else
            if preview and grip and rack.in_range and rack._undock_wait_grip_up ~= true then
                want = 1.0
            end
            -- Phase 1 smooth docking: while the rack gesture owns the left hand keep
            -- the target docked (1.0) but let ik_blend_weight ramp in through the
            -- shared delta-time blend instead of snapping straight to 1.0.
            if rack.active == true and grip and rack._undock_wait_grip_up ~= true then
                want = 1.0
            end
        end
        update_hand_dock_blend(want)

        if want >= 0.5 then
            -- Lock side for the whole dock session; only adopt pick when free.
            if docked_lock and (latched == "left" or latched == "back") then
                rack.active_side = latched
            else
                rack.active_side = side
            end
        elseif (rack.hand_dock_blend or 0) <= 0.001 and (rack.hand_dock_target or 0) < 0.5 then
            rack.active_side = nil
        end

        local pub_side = rack.active_side or side or "left"

        -- Phase B first: move slide joint, THEN publish dock so hand tracks slide.
        -- Do not abort active rack on dock thr flicker under locomotion; undock radius owns release.
        motion.update_slide_racking(wp, hand)
        -- Latch / park / hold-rest: keep joint written on the same frame as push-complete.
        if rack.latch_slide_closed == true or needs_rack_active()
            or rack.slide_hold_rest == true or rack.slide_return_active == true then
            motion.apply_slide_park()
        end
        local pub_dock = (rack.hand_dock_blend or 0) > 0.001
        if rack.mode == "pump" then
            -- Keep publishing while active so the hand tracks the forend.
            if rack.active == true and grip_down() then
                pub_dock = true
                if not latch_pump_default_grip() then
                    pub_dock = (rack.hand_dock_blend or 0) > 0.001
                end
            else
                pub_dock = pub_dock and pump_support_ik_wanted()
            end
        elseif rack.active == true then
            pub_dock = true
        end
        if pub_dock then
            publish_hand_dock(wp, pub_side)
        end
        publish_rack_globals()

    end

    local function apply_dock_ik_from_globals()
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        if blend <= 0.001 then return false end
        -- Refresh dock from live slide joint at write time (reduces loco lag jitter).
        local wp = rack.weapon_name
        local side = rack.active_side or rawget(_G, "__vr_slide_dock_side") or "left"
        local dock_pos, dock_rot = get_hand_dock_pose(wp, side)
        if not dock_pos then
            dock_pos = rawget(_G, "__vr_slide_hand_world_pos")
            dock_rot = rawget(_G, "__vr_slide_hand_world_rot")
        else
            _G.__vr_slide_hand_world_pos = dock_pos
            if dock_rot then _G.__vr_slide_hand_world_rot = dock_rot end
        end
        if type(dock_pos) ~= "table" and dock_pos ~= nil then
            dock_pos = { x = dock_pos.x, y = dock_pos.y, z = dock_pos.z }
        end
        if re8vr and re8vr.last_left_hand_position and type(re8vr.last_left_hand_position.x) == "number" then
            local p = re8vr.last_left_hand_position
            rack._jit_last_ctrl = { x = p.x, y = p.y, z = p.z }
        end
        return write_left_ik_dock(blend, dock_pos, dock_rot) == true
    end

    local in_dock_recalc = false

    -- Idle dock (grip on slide, not pulling): post-RH left ik:calc() feeds back into
    -- the weapon/RH chain.
    local function dock_is_idle_hold()
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        if blend < 0.99 then return false end
        if rack.pull_done == true then return false end
        local signed = math.abs(tonumber(rack.pull_signed) or 0)
        if signed > 0.012 then return false end
        return true
    end

    local function apply_dock_and_recalc_left()
        if in_dock_recalc then return false end
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        if blend <= 0.001 then return false end
        local ik = re8vr and re8vr.left_hand_ik
        if not ik then return false end
        in_dock_recalc = true
        local ok = false
        pcall(function()
            local src = rack._jit_write_src or "rh_post"
            rack._jit_write_src = src
            if apply_dock_ik_from_globals() then
                -- Only skip the feedback calc on post-RH idle; pre-LH natural calc
                -- and active pull/push still run full left solve so rack tracks.
                local skip_calc = dock_is_idle_hold() and src == "ik2bone_post_rh"
                if not skip_calc then
                    ik:call("calc")
                end
                ok = true
            end
        end)
        in_dock_recalc = false
        return ok
    end

    local function sync_rack_motion_and_hand(src)
        if not slide_dock_enabled() then return end
        local wp = rack.weapon_name
        if not wp or wp == "" then return end
        if not manual_on(wp) then return end
        local previewing = type(rack.ui_slide_preview_z) == "number"
            and os.clock() < (rack.ui_slide_preview_until or 0)
        local hold_rest = rack.slide_hold_rest == true
            and os.clock() < (tonumber(rack.slide_hold_rest_until) or 0)
        if not hold_rest and rack.slide_hold_rest == true then
            rack.slide_hold_rest = false
        end
        local latch = rack.latch_slide_closed == true
            and not needs_rack_active() and rack.active ~= true
        if needs_rack_active() or rack.active == true or previewing or hold_rest or latch
            or rack.slide_return_active == true then
            motion.apply_slide_park()
        end
        local side = rack.active_side or rawget(_G, "__vr_slide_dock_side") or "left"
        local pub_dock = (rack.hand_dock_blend or 0) > 0.001
        if rack.mode == "pump" then
            pub_dock = pub_dock and pump_support_ik_wanted()
        elseif rack.active == true then
            pub_dock = true
        end
        if pub_dock then
            publish_hand_dock(wp, side)
        end
        rack._jit_write_src = src or "sync"
    end

    function M.on_late_update()
        -- Re-apply slide LocalPosition after animation may have reset it, then
        -- republish dock so the left hand tracks the moving slide joint.
        sync_rack_motion_and_hand("late")
        rack._jit_write_src = "late"
        if apply_dock_and_recalc_left() then
            apply_arm_bone_offsets(rack.weapon_name)
        end
    end

    -- Same timing as recoil: patch Target immediately before IK2Bone.calc.
    -- Engine updates LEFT hand IK before RIGHT. Docking to the slide joint during
    -- left calc samples a pre-weapon pose → HMD/loco detaches the arm. Final
    -- dock must run after right-hand IK (RH post) and/or PrepareRendering.
    local ik_hook_installed = false
    local ik_hook_calls = 0
    local ik_hook_writes = 0
    local ik_hook_left_hits = 0
    local last_ik_was_left = false

    local function is_left_hand_ik(ik_hand)
        if not ik_hand or not re8vr then return false end
        if re8vr.left_hand_ik ~= nil and ik_hand == re8vr.left_hand_ik then
            return true
        end
        local ok_a, a = pcall(function() return ik_hand:get_address() end)
        local ok_b, b = pcall(function()
            return re8vr.left_hand_ik and re8vr.left_hand_ik:get_address()
        end)
        return ok_a and ok_b and a ~= nil and b ~= nil and a == b
    end

    local function on_pre_ik2bone_calc(args)
        ik_hook_calls = ik_hook_calls + 1
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        local ik_hand = sdk.to_managed_object(args[2])
        local is_left = is_left_hand_ik(ik_hand)
        last_ik_was_left = is_left == true
        if is_left then ik_hook_left_hits = ik_hook_left_hits + 1 end
        -- Insert arm-follow / release blend: reuse this proven IK2Bone hook.
        local iaf_follow = rawget(_G, "__vr_ammo_insert_arm_follow") == true
        local iaf_release = rawget(_G, "__vr_iaf_releasing") == true
        if is_left and (iaf_follow or iaf_release) then
            if iaf_release then
                -- Prefer last_left_hand (true free IK), not Target (may still be
                -- our previous blend write).
                local cache_fn = rawget(_G, "__vr_iaf_cache_free")
                if type(cache_fn) == "function" then
                    pcall(cache_fn, false)
                end
                local reapply = rawget(_G, "__vr_iaf_reapply")
                if type(reapply) == "function" then
                    pcall(reapply)
                end
            end
            local px = rawget(_G, "__vr_iaf_px")
            local py = rawget(_G, "__vr_iaf_py")
            local pz = rawget(_G, "__vr_iaf_pz")
            if type(px) == "number" and type(py) == "number" and type(pz) == "number" then
                local ik = re8vr and re8vr.left_hand_ik
                local target = nil
                if ik then
                    pcall(function() target = ik:get_field("Target") end)
                end
                if not target and re8vr then
                    target = re8vr.left_hand_ik_transform
                end
                if target then
                    pcall(function()
                        target:call("set_Position", Vector3f.new(px, py, pz))
                    end)
                    local rw = rawget(_G, "__vr_iaf_rw")
                    if type(rw) == "number" then
                        pcall(function()
                            target:call("set_Rotation", Quaternion.new(
                                rw,
                                tonumber(rawget(_G, "__vr_iaf_rx")) or 0,
                                tonumber(rawget(_G, "__vr_iaf_ry")) or 0,
                                tonumber(rawget(_G, "__vr_iaf_rz")) or 0))
                        end)
                    end
                    if ik then
                        pcall(function() ik:set_field("Transition", 1.0) end)
                    end
                    rawset(_G, "__vr_iaf_slide_hook_n",
                        (tonumber(rawget(_G, "__vr_iaf_slide_hook_n")) or 0) + 1)
                end
            end
        end
        if blend <= 0.001 then return end
        if in_dock_recalc then return end
        if not is_left then return end
        -- While docked/racking: feed clamped slide dock into Target BEFORE left calc
        -- so the arm never solves toward the raw controller past back_z.
        local wrote_pre = false
        if rack.active == true or blend >= 0.999 then
            rack._jit_write_src = "ik2bone_pre_lh"
            wrote_pre = apply_dock_ik_from_globals() == true
            if wrote_pre then ik_hook_writes = ik_hook_writes + 1 end
        end
        return
    end

    local function on_post_ik2bone_calc(retval)
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        -- After RIGHT hand IK: weapon/slide joint is current — re-dock left arm.
        if not last_ik_was_left and (rawget(_G, "__vr_ammo_insert_arm_follow") == true
            or rawget(_G, "__vr_iaf_releasing") == true) then
            local fn = rawget(_G, "__vr_iaf_reapply")
            if type(fn) == "function" then
                pcall(fn)
                rawset(_G, "__vr_iaf_slide_hook_n",
                    (tonumber(rawget(_G, "__vr_iaf_slide_hook_n")) or 0) + 1)
            end
        end
        if blend > 0.001 and not last_ik_was_left and not in_dock_recalc then
            rack._jit_write_src = "ik2bone_post_rh"
            if apply_dock_and_recalc_left() then
                ik_hook_writes = ik_hook_writes + 1
            end
        end

        return retval
    end

    local function install_ik_hook()
        if ik_hook_installed then return end
        -- Diagnostic kill-switch: set _G.__vr_debug_disable_slide_ik_hook = true
        if rawget(_G, "__vr_debug_disable_slide_ik_hook") == true then
            log.info(LOG_TAG .. " slide IK2Bone hook DISABLED by debug flag")
            return
        end
        local td = sdk.find_type_definition("app.IK2Bone")
        local method = td and td:get_method("calc")
        if not method then
            log.warn(LOG_TAG .. " app.IK2Bone.calc not found")
            return
        end
        sdk.hook(method, on_pre_ik2bone_calc, on_post_ik2bone_calc)
        ik_hook_installed = true
        -- After PrepareRendering's update_hand_ik (registered as pre), re-apply
        -- slide travel (animation often resets LocalPosition) then re-dock hand.
        pcall(function()
            re.on_application_entry("PrepareRendering", function()
                local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
                local hold_rest = rack.slide_hold_rest == true
                    and os.clock() < (tonumber(rack.slide_hold_rest_until) or 0)
                local latch = rack.latch_slide_closed == true
                    and not needs_rack_active() and rack.active ~= true
                if blend <= 0.001 and rack.active ~= true and not needs_rack_active()
                    and not hold_rest and not latch then
                    return
                end
                sync_rack_motion_and_hand("prepare_render")
                rack._jit_write_src = "prepare_render"
                if blend > 0.001 or rack.active == true then
                    if apply_dock_and_recalc_left() then
                        apply_arm_bone_offsets(rack.weapon_name)
                    end
                end
            end)
        end)
        log.info(LOG_TAG .. " Hooked app.IK2Bone.calc for slide dock (post-RH)")
    end
    pcall(install_ik_hook)

    function M.extend_preview(sec)
        local s = tonumber(sec) or tonumber(sd().preview_sec) or 6.0
        rack.preview_until = os.clock() + math.max(0.5, s)
        ui.status = string.format("Dock preview %.1fs", s)
    end

    function M.draw_ui()
        local s = sd()
        local c_en, v_en = imgui.checkbox("Slide dock enabled##slide_dock_en", s.enabled ~= false)
        if c_en then
            s.enabled = v_en
            mark_tuning_dirty()
        end

        do
            local h = CFG.haptics
            if type(h) == "table" then
                local c_h, v_h = imgui.checkbox(
                    "Reload haptics (right)##slide_hap_en", h.enabled ~= false)
                if c_h then
                    h.enabled = v_h
                    mark_tuning_dirty()
                end
            end
        end

        local c_force, v_force = imgui.checkbox(
            "Force needs_rack (tuning)##slide_force_rack", rack.force_needs_rack == true)
        if c_force then
            rack.force_needs_rack = v_force
            if not v_force and not rack.needs_rack then
                snap_hand_dock_off()
            end
            publish_rack_globals()
        end

        imgui.text(string.format(
            "needs_rack=%s | in_range=%s | blend=%.2f | dist=%.3f | side=%s",
            tostring(needs_rack_active()),
            tostring(rack.in_range),
            tonumber(rack.hand_dock_blend) or 0,
            tonumber(rack.last_dock_dist) or -1,
            tostring(rack.active_side or rawget(_G, "__vr_slide_dock_side") or "left")))
        imgui.text(string.format(
            "rack.active=%s | pull_done=%s | signed=%.3f | max=%.3f | z=%.4f",
            tostring(rack.active == true),
            tostring(rack.pull_done == true),
            tonumber(rack.pull_signed) or 0,
            tonumber(rack.pull_max) or 0,
            tonumber(rack.cur_slide_z) or -1))

        local cfol, vfol = imgui.checkbox("Follow equipped##slide_follow", ui.follow_equipped ~= false)
        if cfol then ui.follow_equipped = vfol end

        local go, equipped = resolve_weapon()
        if ui.follow_equipped ~= false then
            ui.edit_wp = equipped
        elseif not ui.edit_wp then
            ui.edit_wp = equipped
        end
        local edit_wp = ui.edit_wp or equipped
        imgui.text(string.format("Editing: %s", tostring(edit_wp or "?")))

        if edit_wp then
            s.slide_node_by_wp = s.slide_node_by_wp or {}
            local node = s.slide_node_by_wp[edit_wp] or ""
            local cnode, nnode = imgui.input_text("Slide node##slide_node", node)
            if cnode then
                s.slide_node_by_wp[edit_wp] = nnode
                mark_tuning_dirty()
            end

            imgui.text("Quick pick")
            local candidates = COMMON_SLIDE_NODES
            local labels = { "(none)", "_01", "_02", "_03", "_04", "_05", "_06", "Slide", "slide" }
            local cur_idx = 1
            for i, cand in ipairs(candidates) do
                if cand == (s.slide_node_by_wp[edit_wp] or "") then
                    cur_idx = i
                    break
                end
            end
            local cqp, idx = imgui.combo("##slide_node_qp", cur_idx, labels)
            if cqp and type(idx) == "number" and candidates[idx] ~= nil then
                s.slide_node_by_wp[edit_wp] = candidates[idx]
                mark_tuning_dirty()
            end

            if go and (ui.joint_scan_wp ~= edit_wp or not ui.joint_names) then
                ui.joint_names = scan_weapon_joints(go)
                ui.joint_labels = { "(scan)" }
                for _, nm in ipairs(ui.joint_names) do
                    ui.joint_labels[#ui.joint_labels + 1] = nm
                end
                ui.joint_scan_wp = edit_wp
            end
            if ui.joint_labels and #ui.joint_labels > 1 then
                local cscan, sidx = imgui.combo("From weapon joints##slide_scan", 1, ui.joint_labels)
                if cscan and type(sidx) == "number" and sidx > 1 and ui.joint_names[sidx - 1] then
                    s.slide_node_by_wp[edit_wp] = ui.joint_names[sidx - 1]
                    mark_tuning_dirty()
                end
            end

            local entry = get_slide_dock_entry(edit_wp, "left")
            local twist = get_twist_entry(edit_wp)

            local function drag(label, key, tbl, minv, maxv, step)
                local cur = tonumber(tbl[key]) or 0.0
                local ch, nv = imgui.drag_float(label, cur, step or 0.001, minv or -0.5, maxv or 0.5, "%.4f")
                if ch then
                    tbl[key] = nv
                    mark_tuning_dirty()
                    if needs_rack_active() or os.clock() < (rack.preview_until or 0) then
                        M.extend_preview(sd().preview_sec)
                    end
                end
            end

            imgui.separator()
            imgui.text("Dock offset (joint local) — left / default")
            drag("Dock off X##sdox", "dock_off_x", entry, -0.5, 0.5, 0.001)
            drag("Dock off Y##sdoy", "dock_off_y", entry, -0.5, 0.5, 0.001)
            drag("Dock off Z##sdoz", "dock_off_z", entry, -0.5, 0.5, 0.001)
            imgui.text("Hand pos / rot — left / default")
            drag("Hand pos X##shpx", "hand_pos_x", entry, -0.5, 0.5, 0.001)
            drag("Hand pos Y##shpy", "hand_pos_y", entry, -0.5, 0.5, 0.001)
            drag("Hand pos Z##shpz", "hand_pos_z", entry, -0.5, 0.5, 0.001)
            drag("Hand pitch##shp", "hand_rot_pitch", entry, -180, 180, 0.5)
            drag("Hand yaw##shy", "hand_rot_yaw", entry, -180, 180, 0.5)
            drag("Hand roll##shr", "hand_rot_roll", entry, -180, 180, 0.5)

            s.back_dock_enabled_by_wp = s.back_dock_enabled_by_wp or {}
            local back_en = s.back_dock_enabled_by_wp[edit_wp]
            if back_en == nil then back_en = s.back_dock_enabled_default == true end
            local c_back, v_back = imgui.checkbox("Back approach dock##slide_back_en", back_en == true)
            if c_back then
                s.back_dock_enabled_by_wp[edit_wp] = v_back
                mark_tuning_dirty()
            end

            if back_en == true or s.back_dock_enabled_by_wp[edit_wp] == true then
                local back_entry = get_slide_dock_entry(edit_wp, "back")
                imgui.separator()
                imgui.text("Dock offset (joint local) — back approach")
                drag("Dock off X##sdox_b", "dock_off_x", back_entry, -0.5, 0.5, 0.001)
                drag("Dock off Y##sdoy_b", "dock_off_y", back_entry, -0.5, 0.5, 0.001)
                drag("Dock off Z##sdoz_b", "dock_off_z", back_entry, -0.5, 0.5, 0.001)
                imgui.text("Hand pos / rot — back approach")
                drag("Hand pos X##shpx_b", "hand_pos_x", back_entry, -0.5, 0.5, 0.001)
                drag("Hand pos Y##shpy_b", "hand_pos_y", back_entry, -0.5, 0.5, 0.001)
                drag("Hand pos Z##shpz_b", "hand_pos_z", back_entry, -0.5, 0.5, 0.001)
                drag("Hand pitch##shp_b", "hand_rot_pitch", back_entry, -180, 180, 0.5)
                drag("Hand yaw##shy_b", "hand_rot_yaw", back_entry, -180, 180, 0.5)
                drag("Hand roll##shr_b", "hand_rot_roll", back_entry, -180, 180, 0.5)
            end

            imgui.separator()
            imgui.text("Elbow / arm offsets (deg)")
            drag("Forearm pitch##sfp", "forearm_pitch", twist, -90, 90, 0.5)
            drag("Forearm yaw##sfy", "forearm_yaw", twist, -90, 90, 0.5)
            drag("Forearm roll##sfr", "forearm_roll", twist, -90, 90, 0.5)
            drag("UpperArm pitch##sup", "upper_pitch", twist, -90, 90, 0.5)
            drag("UpperArm yaw##suy", "upper_yaw", twist, -90, 90, 0.5)
            drag("UpperArm roll##sur", "upper_roll", twist, -90, 90, 0.5)
            drag("Target pitch extra##stp", "target_pitch", twist, -90, 90, 0.5)
            drag("Target yaw extra##sty", "target_yaw", twist, -90, 90, 0.5)
            drag("Target roll extra##str", "target_roll", twist, -90, 90, 0.5)

            s.dock_dist_by_wp = s.dock_dist_by_wp or {}
            if s.dock_dist_by_wp[edit_wp] == nil then
                s.dock_dist_by_wp[edit_wp] = tonumber(s.dock_dist_default) or 0.18
            end
            local ddist = tonumber(s.dock_dist_by_wp[edit_wp]) or 0.18
            local cdd, ndd = imgui.drag_float("Dock dist##sdd", ddist, 0.005, 0.05, 0.6, "%.3f")
            if cdd then
                s.dock_dist_by_wp[edit_wp] = ndd
                mark_tuning_dirty()
            end

            local blend_sp = tonumber(s.dock_blend_speed) or 0.12
            local cbs, nbs = imgui.drag_float("Dock blend speed##sbs", blend_sp, 0.01, 0.02, 1.0, "%.2f")
            if cbs then
                s.dock_blend_speed = nbs
                mark_tuning_dirty()
            end

            local undock_sp = tonumber(s.undock_blend_speed) or blend_sp
            local cus, nus = imgui.drag_float("Undock blend speed##subs", undock_sp, 0.01, 0.02, 1.0, "%.2f")
            if cus then
                s.undock_blend_speed = nus
                mark_tuning_dirty()
            end
            imgui.text("Dock/undock ease speed (delta-time scaled; ~90 Hz reference)")

            imgui.separator()
            imgui.text("Phase B — slide bind (joint local travel)")
            -- Requires rack is owned by Manual Reload → Weapon configuration (Needs rack).
            do
                local req = s.requires_rack_by_wp and s.requires_rack_by_wp[edit_wp]
                if req == nil then req = s.requires_rack_default ~= false end
                imgui.text(string.format(
                    "Needs rack (from weapon cfg): %s",
                    tostring(req == true)))
            end

            local bind = motion.get_slide_bind_pose(edit_wp)
            local function drag_bind(label, key)
                local cur = tonumber(bind[key]) or 0.0
                local ch, nv = imgui.drag_float(label, cur, 0.0005, -0.2, 0.2, "%.4f")
                if ch then
                    bind[key] = nv
                    mark_tuning_dirty()
                    rack.pull_span_m = nil
                    rack.push_span_m = nil
                    rack.ui_slide_preview_z = nv
                    rack.ui_slide_preview_until = os.clock() + 8.0
                    motion.set_slide_joint_local_z(nv, bind)
                    M.extend_preview(sd().preview_sec)
                end
            end
            drag_bind("rest_z (closed)##sbrz", "rest_z")
            drag_bind("parked_z (open)##sbpz", "parked_z")
            drag_bind("back_z (full pull)##sbbz", "back_z")
            imgui.text(string.format(
                "pull_span=%.4f | push_span=%.4f | preview_z=%s",
                tonumber(rack.pull_span_m) or -1,
                tonumber(rack.push_span_m) or -1,
                tostring(rack.ui_slide_preview_z)))
            s.pull_dist_by_wp = s.pull_dist_by_wp or {}
            if s.pull_dist_by_wp[edit_wp] == nil then
                s.pull_dist_by_wp[edit_wp] = tonumber(s.pull_dist_default) or 0.12
            end
            local pd = tonumber(s.pull_dist_by_wp[edit_wp]) or 0.12
            local cpd, npd = imgui.drag_float("Pull dist fallback (m)##spull", pd, 0.005, 0.02, 0.5, "%.3f")
            if cpd then
                s.pull_dist_by_wp[edit_wp] = npd
                mark_tuning_dirty()
            end
            s.push_dist_by_wp = s.push_dist_by_wp or {}
            if s.push_dist_by_wp[edit_wp] == nil then
                s.push_dist_by_wp[edit_wp] = tonumber(s.push_dist_default) or 0.10
            end
            local psh = tonumber(s.push_dist_by_wp[edit_wp]) or 0.10
            local cps, nps = imgui.drag_float("Push dist fallback (m)##spush", psh, 0.005, 0.02, 0.5, "%.3f")
            if cps then
                s.push_dist_by_wp[edit_wp] = nps
                mark_tuning_dirty()
            end
            local ret_d = get_slide_return_dur()
            local crd, nrd = imgui.slider_float(
                "Close return duration (s)##sretdur", ret_d, 0.04, 0.60, "%.2f")
            if crd then
                s.slide_return_dur = nrd
                rack.slide_return_dur = nrd
                mark_tuning_dirty()
            end
            imgui.text("Lower = faster close snap-back after pull-release / undock")
            local sign = tonumber(s.pull_axis_sign) or 1.0
            local csg, nsg = imgui.drag_float("Pull axis sign##spsign", sign, 1.0, -1.0, 1.0, "%.0f")
            if csg then
                s.pull_axis_sign = (nsg >= 0) and 1.0 or -1.0
                mark_tuning_dirty()
            end
            if imgui.button("Measure pull/push span##meas_span") then
                motion.refresh_pull_spans(edit_wp)
                mark_tuning_dirty()
            end
            imgui.same_line()
            if imgui.button("Snap parked_z##snap_park") then
                rack.ui_slide_preview_z = bind.parked_z
                rack.ui_slide_preview_until = os.clock() + 8.0
                motion.set_slide_joint_local_z(bind.parked_z, bind)
            end
            imgui.same_line()
            if imgui.button("Snap rest_z##snap_rest") then
                rack.ui_slide_preview_z = bind.rest_z
                rack.ui_slide_preview_until = os.clock() + 8.0
                motion.set_slide_joint_local_z(bind.rest_z, bind)
            end
            imgui.same_line()
            if imgui.button("Snap back_z##snap_back") then
                rack.ui_slide_preview_z = bind.back_z
                rack.ui_slide_preview_until = os.clock() + 8.0
                motion.set_slide_joint_local_z(bind.back_z, bind)
            end
        end

        if imgui.button("Preview dock 6s##slide_prev") then
            M.extend_preview(sd().preview_sec)
        end
        imgui.same_line()
        if imgui.button("Stop dock / clear##slide_stop") then
            rack.preview_until = 0
            rack.ui_slide_preview_z = nil
            rack.ui_slide_preview_until = 0
            motion.clear_gesture()
            snap_hand_dock_off()
            publish_rack_globals()
            ui.status = nil
        end
        if ui.status then
            imgui.text(tostring(ui.status))
        end
        imgui.text("Phase B: dock + span-scaled pull (hand meters ≈ slide world travel).")
    end

    log.info(LOG_TAG .. " slide dock Phase B initialized")

    -- Pump gesture helpers (slide pump dock / bind).
    function M.get_pump_dock_entry(wp)
        local s = sd()
        s.pump_dock_by_wp = s.pump_dock_by_wp or {}
        local def = s.pump_dock_default or {}
        local e = wp and s.pump_dock_by_wp[wp]
        if type(e) ~= "table" then
            e = {
                dock_off_x = tonumber(def.dock_off_x) or 0.0,
                dock_off_y = tonumber(def.dock_off_y) or 0.0,
                dock_off_z = tonumber(def.dock_off_z) or 0.0,
                hand_pos_x = tonumber(def.hand_pos_x) or 0.0,
                hand_pos_y = tonumber(def.hand_pos_y) or 0.0,
                hand_pos_z = tonumber(def.hand_pos_z) or 0.0,
                hand_rot_pitch = tonumber(def.hand_rot_pitch) or 0.0,
                hand_rot_yaw = tonumber(def.hand_rot_yaw) or 0.0,
                hand_rot_roll = tonumber(def.hand_rot_roll) or 0.0,
            }
        end
        return e
    end

    function M.get_pump_joint_name(wp)
        local s = sd()
        if wp and type(s.pump_joint_by_wp) == "table" then
            local n = s.pump_joint_by_wp[wp]
            if type(n) == "string" and n ~= "" then return n end
        end
        return get_slide_node_name(wp) or "_01"
    end

    function M.get_pump_bind_pose(wp)
        return motion.get_slide_bind_pose(wp)
    end

    function M.set_joint_local_z(joint, travel, bp)
        return motion.joint_local_with_bind_travel(joint, travel, bp, bp.travel_axis or "z")
    end

    function M.get_pull_dist_for_pump(wp)
        return motion.get_pull_dist(wp)
    end

    function M.get_push_dist_for_pump(wp)
        return motion.get_push_dist(wp)
    end

    function M.read_left_hand_world()
        return read_left_hand_world()
    end

    function M.is_left_grip_down()
        return grip_down()
    end

    --------------------------------------------------
    -- Twohand grip suppress (merged from re7_vr_twohand_grip_probe).
    -- Chains __re7_arm_ik_update_override; armed per-weapon while reload B
    -- (chamber open / mag drop) until rack done or non-pending mag insert.
    --------------------------------------------------
    local twohand_grip = (function()
        local g = {
            armed = false,
            armed_wp = "",
            armed_reason = "",
            prev_override = nil,
            override_installed = false,
            last_reason = "init",
            apply_n = 0,
        }

        local function re8vr()
            return rawget(_G, "re8vr")
        end

        local function vrmod()
            return rawget(_G, "vrmod")
        end

        local function alive(obj)
            if obj == nil then return false end
            local ok, a = pcall(function()
                if obj.get_address then return obj:get_address() ~= 0 end
                return true
            end)
            return ok and a == true
        end

        local function publish(active)
            rawset(_G, "__vr_twohand_grip_suppress", active == true)
        end

        local function cfg_on(wp)
            if type(deps.is_suppress_twohand_grip) == "function" then
                local ok, v = pcall(deps.is_suppress_twohand_grip, wp)
                return ok and v == true
            end
            return false
        end

        local function current_wp()
            if type(get_weapon_go_name) == "function" then
                local ok, n = pcall(get_weapon_go_name)
                if ok and type(n) == "string" and n ~= "" then return n end
            end
            return g.armed_wp
        end

        local function apply_ik(ik, tf, pos, rot)
            if not alive(ik) or not alive(tf) or not pos or not rot then return false end
            local r = re8vr()
            pcall(function()
                if r and r.set_hand_joints_to_tpose then
                    r:set_hand_joints_to_tpose(ik)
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
            local r = re8vr()
            local vm = vrmod()
            if r == nil or not vm then return false end
            if not vm:is_hmd_active() or not vm:is_using_controllers() then return false end
            if r.can_use_hands ~= true then return false end
            local controllers = vm:get_controllers()
            if not controllers or not controllers[1] or not controllers[2] then return false end
            local left_m = vm:get_transform(controllers[1])
            local right_m = vm:get_transform(controllers[2])
            local hmd_m = vm:get_transform(0)
            local camera = sdk.get_primary_camera()
            if not left_m or not right_m or not hmd_m or not camera then return false end
            local cam_m = nil
            pcall(function() cam_m = camera:call("get_WorldMatrix") end)
            if not cam_m or not cam_m[3] then return false end
            local original_camera_rotation = cam_m:to_quat()
            local updated_camera_pos = Vector3f.new(cam_m[3].x, cam_m[3].y, cam_m[3].z)
            pcall(function()
                vm:apply_hmd_transform(original_camera_rotation, updated_camera_pos)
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
            local lh_roff = r.left_hand_rotation_offset
            local rh_roff = r.right_hand_rotation_offset
            local lh_poff = r.left_hand_position_offset
            local rh_poff = r.right_hand_position_offset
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
            local ok_l = apply_ik(r.left_hand_ik, r.left_hand_ik_transform, lh_pos, lh_rotation)
            local ok_r = apply_ik(r.right_hand_ik, r.right_hand_ik_transform, rh_pos, rh_rotation)
            if not (ok_l and ok_r) then return false end
            pcall(function() r.was_gripping_weapon = false end)
            pcall(function()
                r.last_left_hand_position = lh_pos
                r.last_left_hand_rotation = lh_rotation
                r.last_right_hand_position = rh_pos
                r.last_right_hand_rotation = rh_rotation
            end)
            return true
        end

        local function suppress_active()
            if g.armed ~= true then return false end
            -- Prefer live equipped name only (do not fall back to armed_wp here).
            -- Fallback made a stale armed_wp look "active" after a missed swap.
            local wp = nil
            if type(get_weapon_go_name) == "function" then
                local ok, n = pcall(get_weapon_go_name)
                if ok and type(n) == "string" and n ~= "" then wp = n end
            end
            if type(g.armed_wp) == "string" and g.armed_wp ~= ""
                and type(wp) == "string" and wp ~= ""
                and wp ~= g.armed_wp then
                g.armed = false
                g.armed_wp = ""
                g.armed_reason = ""
                g.last_reason = "auto_release:wp_mismatch"
                return false
            end
            return true
        end

        local function grip_override()
            local active = suppress_active()
            publish(active)
            local prev_fn = g.prev_override
            -- Guard: never recurse into ourselves (IAF heal/restore can self-link).
            if prev_fn == grip_override then
                prev_fn = nil
                g.prev_override = nil
            end
            if not active then
                g.last_reason = "passthrough"
                if type(prev_fn) == "function" then
                    local ok, handled = pcall(prev_fn)
                    if ok and handled == true then return true end
                end
                return false
            end
            local r = re8vr()
            -- Clear gripping before any prior IK. ik_extension's LH-grip path
            -- always runs native twohand+dock; calling it first then skipping
            -- free IK (old light_extract path) left LH under an empty well
            -- while suppress was armed (IN_HAND after force extract).
            pcall(function()
                if r then r.was_gripping_weapon = false end
            end)
            -- Never run prev while suppress is armed: LH grip makes ik_extension
            -- force twohand. Always free both hands to controller.
            if apply_free_controller_hand_ik() then
                g.apply_n = (g.apply_n or 0) + 1
                g.last_reason = "suppress_free_ik"
                return true
            end
            pcall(function()
                if r then r.was_gripping_weapon = false end
            end)
            g.last_reason = "suppress_clear_only"
            return true
        end

        local function uninstall()
            if g.override_installed ~= true then return end
            local cur = rawget(_G, "__re7_arm_ik_update_override")
            if cur == grip_override then
                local prev = g.prev_override
                if prev == grip_override then prev = nil end
                rawset(_G, "__re7_arm_ik_update_override", prev)
            end
            g.override_installed = false
            publish(false)
        end

        local function install()
            if g.override_installed == true then
                local cur = rawget(_G, "__re7_arm_ik_update_override")
                if cur ~= grip_override then
                    if cur ~= nil and cur ~= grip_override then
                        g.prev_override = cur
                    end
                    rawset(_G, "__re7_arm_ik_update_override", grip_override)
                end
                if g.prev_override == grip_override then
                    g.prev_override = nil
                end
                return
            end
            local cur = rawget(_G, "__re7_arm_ik_update_override")
            if cur == grip_override then
                g.prev_override = nil
            else
                g.prev_override = cur
            end
            rawset(_G, "__re7_arm_ik_update_override", grip_override)
            g.override_installed = true
        end

        local function arm(wp, reason)
            wp = type(wp) == "string" and wp or ""
            if wp == "" then wp = current_wp() or "" end
            if wp == "" or not cfg_on(wp) then return false end
            install()
            g.armed = true
            g.armed_wp = wp
            g.armed_reason = tostring(reason or "arm")
            g.last_reason = "armed:" .. g.armed_reason
            publish(true)
            return true
        end

        local function release(wp, reason)
            g.armed = false
            g.armed_wp = ""
            g.armed_reason = ""
            g.last_reason = "release:" .. tostring(reason or "")
            publish(false)
            return true
        end

        return {
            arm = arm,
            release = release,
            install = install,
            uninstall = uninstall,
            tick = function()
                -- Never steal __re7_arm_ik_update_override while insert owns LH
                -- (follow, release blend, INSERTING, or post-seat pose grace via
                -- __vr_ammo_insert_active kept true through grace).
                local iaf = rawget(_G, "__vr_ammo_insert_arm_follow") == true
                    or rawget(_G, "__vr_iaf_releasing") == true
                    or rawget(_G, "__vr_ammo_insert_active") == true
                if g.armed == true and not iaf then
                    install()
                end
                publish(suppress_active())
            end,
            is_armed = function() return g.armed == true end,
            status = function() return g end,
        }
    end)()

    function M.twohand_grip_arm(wp, reason)
        return twohand_grip.arm(wp, reason)
    end

    function M.twohand_grip_release(wp, reason)
        return twohand_grip.release(wp, reason)
    end

    -- Re-seat grip override if another system (IAF hard_clear) restored under it.
    function M.twohand_grip_reassert()
        if twohand_grip.is_armed() == true then
            local iaf = rawget(_G, "__vr_ammo_insert_arm_follow") == true
                or rawget(_G, "__vr_iaf_releasing") == true
                or rawget(_G, "__vr_ammo_insert_active") == true
            if iaf then return false end
            twohand_grip.install()
            return true
        end
        return false
    end

    function M.twohand_grip_tick()
        twohand_grip.tick()
    end

    function M.twohand_grip_status()
        return twohand_grip.status()
    end

    -- Install override chain once (ik_extension may already own the hook).
    twohand_grip.install()

    function M.get_weapon_go_for_pump()
        return get_weapon_go and get_weapon_go() or nil
    end
end

--------------------------------------------------
-- Pump arming / spent eject
--------------------------------------------------
PUMP._cartridge_hooked = false
PUMP.CFG_PATH = (rawget(_G, "__re7_reload_cfg_path") or "re7_vr/re7_vr_reload.json")
PUMP.eject_by_wp = {}
PUMP.eject_loaded = false

function PUMP.eject_defaults()
    -- M37 AxisX points left; negative X is the right-side eject port.
    return {
        px = -0.045, py = 0.058, pz = 0.018,
        dx = -1.0, dy = 0.35, dz = 0.12,
        speed = 3.2,
    }
end

function PUMP.eject_fill(t)
    local d = PUMP.eject_defaults()
    if type(t) ~= "table" then return d end
    if type(t.px) ~= "number" then t.px = d.px end
    if type(t.py) ~= "number" then t.py = d.py end
    if type(t.pz) ~= "number" then t.pz = d.pz end
    if type(t.dx) ~= "number" then t.dx = d.dx end
    if type(t.dy) ~= "number" then t.dy = d.dy end
    if type(t.dz) ~= "number" then t.dz = d.dz end
    if type(t.speed) ~= "number" then t.speed = d.speed end
    return t
end

function PUMP.ensure_eject_cfg()
    if PUMP.eject_loaded then return end
    PUMP.eject_loaded = true
    pcall(function()
        if not json or not json.load_file then return end
        local path = PUMP.CFG_PATH
        local d = json.load_file(path)
        local by = nil
        if type(d) == "table" and type(d.pump_eject) == "table" then
            by = d.pump_eject.by_wp
        end
        if type(by) ~= "table" then
            local pump = json.load_file("re7_vr/re7_vr_reload_pump.json")
            if type(pump) == "table" and type(pump.by_wp) == "table" then
                by = pump.by_wp
                if type(d) ~= "table" then d = {} end
                d.pump_eject = { by_wp = by }
                json.dump_file(path, d)
            end
        end
        if type(by) == "table" then
            PUMP.eject_by_wp = by
        end
    end)
end

function PUMP.save_eject_cfg()
    pcall(function()
        if not json or not json.load_file or not json.dump_file then return end
        local path = PUMP.CFG_PATH
        local d = json.load_file(path)
        if type(d) ~= "table" then d = {} end
        d.pump_eject = { by_wp = PUMP.eject_by_wp }
        json.dump_file(path, d)
    end)
end

function PUMP.get_eject_pose(wp)
    PUMP.ensure_eject_cfg()
    local key = tostring(wp or "")
    if key == "" then return PUMP.eject_defaults() end
    local t = PUMP.eject_by_wp[key]
    if type(t) ~= "table" then
        t = PUMP.eject_defaults()
        PUMP.eject_by_wp[key] = t
    else
        PUMP.eject_fill(t)
    end
    return t
end

function PUMP.init(deps)
    local st = {
        needs_pump = false, tracked_wp = "", last_event = "",
        arm_count = 0, pump_count = 0, block_count = 0, fire_count = 0, swap_clear_count = 0,
        _pre_skipped = false, _arm_pending = false, _arm_prev = -1,
        _eject_pending = false,
        last_test = "",
    }

    local is_master_on = deps.is_master_on or function() return true end
    local is_pump_weapon = deps.is_pump_weapon or function() return false end
    local get_weapon_name = deps.get_weapon_name or function() return "" end
    local read_load_num = deps.read_load_num or function() return -1 end
    local get_weapon_go = deps.get_weapon_go
    local get_player_go = deps.get_player_go
    local slide_set_needs = deps.slide_set_needs
    local slide_ensure_needs = deps.slide_ensure_needs
    local req_rt = nil
    local mesh_rt = nil
    pcall(function()
        local td = sdk.find_type_definition("app.CartridgeRequester")
        if td then req_rt = td:get_runtime_type() end
    end)
    pcall(function()
        local td = sdk.find_type_definition("via.render.Mesh")
        if td then mesh_rt = td:get_runtime_type() end
    end)

    local function drop_eject_pending()
        st._eject_pending = false
    end

    local function find_cartridge_requester()
        if not req_rt then return nil end
        local req = nil
        pcall(function()
            local go = get_weapon_go and get_weapon_go()
            if go then
                req = go:call("getComponent(System.Type)", req_rt)
            end
            if not req then
                local pgo = get_player_go and get_player_go()
                if pgo then
                    req = pgo:call("getComponent(System.Type)", req_rt)
                end
            end
        end)
        return req
    end

    local function spawn_via_shellmgr(req, wgo, wp)
        local ok, perr = pcall(function()
            if not wgo then
                local wg = req:get_field("WeaponGun")
                if wg then wgo = wg:call("get_GameObject") end
            end
            local tf = wgo and wgo:call("get_Transform")
            if not tf then error("no tf") end
            local insert = nil
            local root = nil
            pcall(function() insert = tf:call("getJointByName", "_04") end)
            pcall(function() root = tf:call("getJointByName", "_00") end)
            if not root then root = tf end
            local origin = insert or root
            local jp = origin:call("get_Position")
            local ax = root:call("get_AxisX")
            local ay = root:call("get_AxisY")
            local az = root:call("get_AxisZ")
            local pose = PUMP.get_eject_pose(wp)
            local ox = tonumber(pose.px) or -0.045
            local oy = tonumber(pose.py) or 0.058
            local oz = tonumber(pose.pz) or 0.018
            local pos = Vector3f.new(
                (tonumber(jp.x) or 0) + ax.x * ox + ay.x * oy + az.x * oz,
                (tonumber(jp.y) or 0) + ax.y * ox + ay.y * oy + az.y * oz,
                (tonumber(jp.z) or 0) + ax.z * ox + ay.z * oy + az.z * oz)
            local jr = root:call("get_Rotation")
            local rot = Quaternion.new(jr.w or 1, jr.x or 0, jr.y or 0, jr.z or 0)
            local spd = tonumber(pose.speed) or 3.2
            if spd < 0.2 then spd = 0.2 end
            local mx = tonumber(pose.dx) or -1.0
            local my = tonumber(pose.dy) or 0.35
            local mz = tonumber(pose.dz) or 0.12
            local vel = Vector3f.new(
                ax.x * (spd * mx) + ay.x * (spd * my) + az.x * (spd * mz),
                ax.y * (spd * mx) + ay.y * (spd * my) + az.y * (spd * mz),
                ax.z * (spd * mx) + ay.z * (spd * my) + az.z * (spd * mz))
            local ang = Vector3f.new(8.0, 0.0, 4.0)
            local sm = sdk.get_managed_singleton("app.ShellManager")
            local list = sm and sm:get_field("ShotgunCartridgeList")
            if not sm or not list then error("no shellmgr") end
            local bt_name = "Shotgun_M37"
            local wl = string.lower(tostring(wp or ""))
            if wl:find("1330", 1, true) or wl:find("albert", 1, true) then
                bt_name = "Shotgun_Albert"
            elseif wl:find("1320", 1, true) or wl:find("shotgun_db", 1, true) then
                bt_name = "Shotgun_DB"
            end
            local bt = sdk.find_type_definition("app.ShellManager.BulletType")
                :get_field(bt_name):get_data(nil)
            sm:call(
                "createCartridge(app.ShellManager.BulletType, via.vec3, via.Quaternion, via.vec3, via.vec3)",
                bt, pos, rot, vel, ang)
            local cart = nil
            local items = list:get_field("List"):get_field("mItems")
            local n = tonumber(list:get_field("List"):get_field("mSize")) or 10
            local best_t = 9999.0
            local i = 0
            while i < n do
                local elem = items[i]
                local c = elem and elem:get_field("Behavior")
                if c and c:call("get_isActive") == true then
                    local t = tonumber(c:get_field("ElapsedTimer")) or 9999.0
                    if t < best_t then
                        best_t = t
                        cart = c
                    end
                end
                i = i + 1
            end
            if not cart then error("no used cart") end
            local go = cart:call("get_GameObject")
            local function force_draw(g)
                if not g then return end
                g:call("set_DrawSelf", true)
                g:call("set_UpdateSelf", true)
                if mesh_rt then
                    local mesh = g:call("getComponent(System.Type)", mesh_rt)
                    if mesh then mesh:call("set_DrawSelf", true) end
                end
            end
            force_draw(go)
            local ctf = go and go:call("get_Transform")
            local ch = ctf and ctf:call("get_Child")
            local nch = 0
            while ch and nch < 16 do
                nch = nch + 1
                force_draw(ch:call("get_GameObject"))
                ch = ch:call("get_Next")
            end
            cart:call("set_Enabled", true)
            cart:call("set_isPause", false)
            if ctf then
                ctf:call("set_Position", pos)
                ctf:call("set_Rotation", rot)
            end
            local rb = cart:get_field("RigidBody")
            local dyn = cart:get_field("RigidBodyDynamics")
            if dyn then
                dyn:call("set_isPause", false)
                pcall(function() dyn:call("setVelocity", vel, ang) end)
            end
            if rb then
                rb:call("set_Enabled", true)
                pcall(function() rb:call("setPosition", 0, pos) end)
                pcall(function() rb:call("setLinearVelocity", 0, vel) end)
            end
        end)
        return ok == true, tostring(perr or "")
    end


    local function publish()
        local on = is_master_on() == true and st.needs_pump == true
        _G.__vr_needs_pump = on
    end

    function PUMP.publish() publish() end

    function PUMP.arm(reason)
        do
            local fn = rawget(_G, "__vr_is_interaction_blocked")
            if type(fn) == "function" then
                local ok_b, v_b = pcall(fn)
                if ok_b and v_b == true then
                    st.last_event = "arm_blocked_ui"
                    return
                end
            end
        end
        st.needs_pump = true; st.arm_count = (st.arm_count or 0) + 1
        st._arm_pending = false; st._pre_skipped = false
        st._arm_protect_until = os.clock() + 0.75
        _G.__vr_pump_complete = false
        -- tryAttack polls every frame; require trigger release before dry_fire
        -- so the shot that just armed (or idle aim) cannot loop the click.
        _G.__vr_pump_dry_was = true
        publish(); st.last_event = tostring(reason or "arm")
        -- Delegate gesture to slide ext: arm needs_rack which triggers dock/IK/pull/push.
        if slide_set_needs then pcall(function() slide_set_needs(true) end) end
    end

    function PUMP.clear(reason)
        st.needs_pump = false; st._arm_pending = false; st._pre_skipped = false
        _G.__vr_pump_dry_was = false
        local r = tostring(reason or "clear")
        -- Keep spent-pending across last-round / empty-tube / pump-complete
        -- so the next real pump can still eject. Drop it on swap / cfg / session.
        if r == "weapon_swap" or r == "mode_change" or r == "master_off"
            or r == "cfg_needs_pump_off" or r == "cfg_manual_off"
            or r == "session" then
            drop_eject_pending()
        end
        publish(); st.last_event = r
        -- Release slide ext's needs_rack if we set it.
        if slide_set_needs then pcall(function() slide_set_needs(false) end) end
    end

    function PUMP.complete()
        if st.needs_pump ~= true then st.last_event = "complete (already clear)"; publish(); return false end
        st.pump_count = (st.pump_count or 0) + 1; PUMP.clear("complete_pump"); return true
    end

    function PUMP.is_armed() return st.needs_pump == true end

    function PUMP.should_block(wp)
        if is_master_on() ~= true then return false end
        if st.needs_pump ~= true then return false end
        if type(wp) ~= "string" or wp == "" then wp = get_weapon_name() or "" end
        return is_pump_weapon(wp) == true
    end

    function PUMP.status()
        return {
            needs_pump = st.needs_pump, last_event = st.last_event,
            arm_count = st.arm_count or 0, pump_count = st.pump_count or 0,
            block_count = st.block_count or 0, fire_count = st.fire_count or 0,
            swap_clear_count = st.swap_clear_count or 0,
            arm_pending = st._arm_pending == true,
        }
    end

    function PUMP.cancel_pending() st._arm_pending = false; st._pre_skipped = false end

    -- Fire pre-hook.
    function PUMP.on_fire_pre(method_name, wp)
        if is_master_on() ~= true then return "ignore" end
        if type(wp) ~= "string" or wp == "" then wp = get_weapon_name() or "" end
        if is_pump_weapon(wp) ~= true then st._pre_skipped = false; return "ignore" end
        if st.needs_pump == true then
            st._pre_skipped = true; st.block_count = (st.block_count or 0) + 1
            st.last_event = "blocked @" .. tostring(method_name); return "skip"
        end
        st._pre_skipped = false
        local load_n = read_load_num()
        _G.__vr_pump_pre_load = load_n
        _G.__vr_pump_pre_method = method_name
        if method_name == "tryAttack" or method_name == "shootStart" then
            st._arm_pending = true; st._arm_prev = load_n
        end
        return "allow"
    end

    -- Fire post-hook.
    function PUMP.on_fire_post(method_name, wp)
        if is_master_on() ~= true then return nil end
        if type(wp) ~= "string" or wp == "" then wp = get_weapon_name() or "" end
        if st._pre_skipped == true then
            st._pre_skipped = false
            if method_name == "tryAttack" then return false end
            return nil
        end
        if is_pump_weapon(wp) ~= true then return nil end
        if method_name ~= "shoot" then return nil end
        if st._arm_pending ~= true then return nil end
        local prev = tonumber(st._arm_prev); st._arm_pending = false
        local now_load = read_load_num(); st.fire_count = (st.fire_count or 0) + 1
        if type(prev) ~= "number" then prev = -1 end
        if type(now_load) ~= "number" then now_load = -1 end
        local effective = now_load
        if prev > 0 and (now_load < 0 or now_load >= prev) then effective = math.max(0, prev - 1) end
        _G.__vr_pump_post_prev = prev
        _G.__vr_pump_post_now = now_load
        _G.__vr_pump_post_eff = effective
        -- Spent casing waits for pump; empty-insert pump must not eject.
        if prev > 0 then st._eject_pending = true end
        if prev > 0 and effective > 0 then PUMP.arm("post_shoot tube_remaining")
        elseif prev > 0 and effective <= 0 then PUMP.clear("post_shoot last_round") end
        return nil
    end

    -- Native createCartridge uses this gun's CartridgeData (joint / velocity).
    function PUMP.eject_spent()
        local wp = get_weapon_name() or ""
        local pump_on = is_pump_weapon(wp) == true
        local wgo = nil
        pcall(function() wgo = get_weapon_go and get_weapon_go() end)
        if st._eject_pending ~= true then return false end
        if is_master_on() ~= true then
            drop_eject_pending()
            return false
        end
        if pump_on ~= true then
            drop_eject_pending()
            return false
        end
        local req = find_cartridge_requester()
        if not req then
            drop_eject_pending()
            st.last_event = "eject_spent_no_req"
            return false
        end
        local ok = spawn_via_shellmgr(req, wgo, wp)
        st._eject_pending = false
        st.last_event = ok and "eject_spent" or "eject_spent_fail"
        return ok == true
    end

    function PUMP.test_eject()
        local wp = get_weapon_name() or ""
        local wgo = nil
        pcall(function() wgo = get_weapon_go and get_weapon_go() end)
        local req = find_cartridge_requester()
        if not req then
            st.last_test = "no requester (hold the shotgun)"
            return false
        end
        local ok, err = spawn_via_shellmgr(req, wgo, wp)
        if ok then
            st.last_test = "ok"
        else
            st.last_test = "fail " .. tostring(err or "")
        end
        return ok == true
    end

    PUMP._st = st
    PUMP._is_master_on = is_master_on
    PUMP._is_pump_weapon = is_pump_weapon
    PUMP._get_weapon_name = get_weapon_name

    if PUMP._cartridge_hooked ~= true then
        PUMP._cartridge_hooked = true
        pcall(function()
            local td = sdk.find_type_definition("app.CartridgeRequester")
            local method = td and td:get_method("createCartridge")
            if not method then return end
            sdk.hook(method,
                function(args)
                    local s = PUMP._st
                    if not s then return end
                    local master_on = PUMP._is_master_on
                    local pump_fn = PUMP._is_pump_weapon
                    local name_fn = PUMP._get_weapon_name
                    local wp = ""
                    if type(name_fn) == "function" then wp = name_fn() or "" end
                    local pump_on = type(pump_fn) == "function" and pump_fn(wp) == true
                    if type(master_on) ~= "function" or master_on() ~= true then return end
                    if pump_on ~= true then return end
                    pcall(function()
                        local obj = sdk.to_managed_object(args[2])
                        if not obj then return end
                        local track = obj:get_field("CartridgeRequestTrack")
                        if track then track:set_field("IsRequested", false) end
                    end)
                    return sdk.PreHookResult.SKIP_ORIGINAL
                end,
                function(retval)
                    return retval
                end
            )
        end)
    end

    function PUMP.on_frame()
        if is_master_on() ~= true then
            if rawget(_G, "__vr_needs_pump") == true then _G.__vr_needs_pump = false end
            if st.needs_pump then
                st.needs_pump = false
                st._arm_pending = false
                st._pre_skipped = false
            end
            drop_eject_pending()
            return
        end
        local wp = get_weapon_name() or ""
        if wp ~= st.tracked_wp and st.tracked_wp ~= "" then
            PUMP.clear("weapon_swap"); st.swap_clear_count = (st.swap_clear_count or 0) + 1
        end
        st.tracked_wp = wp

        local load_n = -1
        pcall(function() load_n = tonumber(read_load_num()) or -1 end)

        -- Empty tube cannot need a pump — clear sticky fire-block left over
        -- from a previous session / save. Skip briefly after arm so a stale
        -- loadNum=0 read cannot wipe shell_insert_empty (logs: arm then no gate_live).
        if st.needs_pump == true and is_pump_weapon(wp) == true
            and type(load_n) == "number" and load_n <= 0
            and os.clock() >= (tonumber(st._arm_protect_until) or 0) then
            PUMP.clear("empty_tube")
        end

        -- Sync with slide: rack-complete clears __vr_needs_pump; mirror that here.
        -- Do NOT call set_needs_rack(true) every armed frame — that re-runs pump
        -- re-arm (clear_gesture, grace reset, _grip_was) and blocks the forend pull.
        if st.needs_pump == true and rawget(_G, "__vr_needs_pump") ~= true then
            if rawget(_G, "__vr_needs_rack") ~= true then
                st.needs_pump = false
                st._arm_pending = false
                st._pre_skipped = false
                _G.__vr_pump_dry_was = false
                st.last_event = "synced_clear_from_slide"
                if slide_set_needs then pcall(function() slide_set_needs(false) end) end
            else
                publish()
            end
        elseif st.needs_pump == true and is_pump_weapon(wp) == true then
            publish()
            -- Soft-relatch: force needs_rack without full set_needs_rack re-arm.
            if type(load_n) == "number" and load_n > 0
                and rawget(_G, "__vr_needs_rack") ~= true then
                local ensured = false
                if slide_ensure_needs then
                    local ok_e, v = pcall(slide_ensure_needs)
                    ensured = ok_e and v == true
                elseif slide_set_needs then
                    pcall(function() slide_set_needs(true) end)
                    ensured = true
                end
                if ensured then
                    st.last_event = "soft_relatch_needs_rack"
                end
            end
        else
            publish()
        end

        _G.__vr_pump_st_needs = st.needs_pump
        _G.__vr_pump_st_arm = st._arm_pending
        _G.__vr_pump_st_prev = st._arm_prev
        _G.__vr_pump_st_skip = st._pre_skipped
        _G.__vr_pump_st_fire = st.fire_count
        _G.__vr_pump_st_block = st.block_count
        _G.__vr_pump_st_pump = st.pump_count
    end

    _G.__vr_needs_pump = false
    PUMP.ensure_eject_cfg()

    function PUMP.draw_ui()
        PUMP.ensure_eject_cfg()
        local wp = get_weapon_name() or ""
        imgui.text("Pump spent-shell eject (per weapon)")
        if wp == "" then
            imgui.text("Equip a pump weapon to edit eject pose.")
            return
        end
        imgui.text("Editing: " .. tostring(wp))
        if is_pump_weapon(wp) ~= true then
            imgui.text("Needs pump is off for this weapon.")
            return
        end
        imgui.text("Offset is from insert joint _04 along weapon axes.")
        imgui.text("On the M37, +X is left. Negative X / Dir X = right side.")
        local pose = PUMP.get_eject_pose(wp)
        local dirty = false
        local cpx, npx = imgui.drag_float("Pos X (m)##pe_px", pose.px, 0.001, -0.20, 0.20, "%.3f")
        if cpx then pose.px = npx; dirty = true end
        local cpy, npy = imgui.drag_float("Pos Y up (m)##pe_py", pose.py, 0.001, -0.20, 0.20, "%.3f")
        if cpy then pose.py = npy; dirty = true end
        local cpz, npz = imgui.drag_float("Pos Z fwd (m)##pe_pz", pose.pz, 0.001, -0.20, 0.20, "%.3f")
        if cpz then pose.pz = npz; dirty = true end
        local cdx, ndx = imgui.drag_float("Dir X##pe_dx", pose.dx, 0.02, -2.0, 2.0, "%.2f")
        if cdx then pose.dx = ndx; dirty = true end
        local cdy, ndy = imgui.drag_float("Dir Y up##pe_dy", pose.dy, 0.02, -2.0, 2.0, "%.2f")
        if cdy then pose.dy = ndy; dirty = true end
        local cdz, ndz = imgui.drag_float("Dir Z fwd##pe_dz", pose.dz, 0.02, -2.0, 2.0, "%.2f")
        if cdz then pose.dz = ndz; dirty = true end
        local csp, nsp = imgui.drag_float("Speed##pe_spd", pose.speed, 0.05, 0.2, 10.0, "%.2f")
        if csp then pose.speed = nsp; dirty = true end
        if imgui.button("Flip X (left/right)##pe_flip") then
            pose.px = -(tonumber(pose.px) or 0)
            pose.dx = -(tonumber(pose.dx) or 0)
            dirty = true
        end
        imgui.same_line()
        if imgui.button("Reset default##pe_rst") then
            local d = PUMP.eject_defaults()
            pose.px, pose.py, pose.pz = d.px, d.py, d.pz
            pose.dx, pose.dy, pose.dz = d.dx, d.dy, d.dz
            pose.speed = d.speed
            dirty = true
        end
        imgui.same_line()
        if imgui.button("Test eject##pe_test") then
            PUMP.test_eject()
        end
        if st.last_test and st.last_test ~= "" then
            imgui.text("Last test: " .. tostring(st.last_test))
        end
        if dirty then PUMP.save_eject_cfg() end
    end

    return PUMP
end
    return M
end

-- ========== chamber ==========
local function _load_chamber()

-- RE7 VR manual reload — open/close chamber / cylinder (B toggle).
-- Visual joint lerp + optional kick-up / right-swipe close.
-- Optional manual_ammo_change: spent extract → drop → holster insert.

local M = {}

local COMMON_JOINTS = { "_01", "_02", "_03", "_04", "_05", "_06" }

local VIS = {}
M.vis = VIS

local SHELL = {}
M.shell = SHELL

function M.init(deps)
    local CFG = deps.CFG
    local sc = deps.sc
    local get_weapon_go = deps.get_weapon_go
    local get_weapon_go_name = deps.get_weapon_go_name
    local is_chamber_weapon = deps.is_chamber_weapon
    local is_manual_ammo_change = deps.is_manual_ammo_change
    local is_chamber_ammo_held = deps.is_chamber_ammo_held
    local get_ammo_joint_name = deps.get_ammo_joint_name
    local mark_tuning_dirty = deps.mark_tuning_dirty or function() end
    local play_reload_sfx = deps.play_reload_sfx
    local haptic_event = deps.haptic_event
    local read_load_num = deps.read_load_num
    local set_load_num = deps.set_load_num
    local sync_ammo_prev_load = deps.sync_ammo_prev_load
    local on_chamber_toggled = deps.on_chamber_toggled


    CFG.chamber = CFG.chamber or {
        open_lerp_rate = 6.0,
        joint_by_wp = {},
        open_bind_by_wp = {},
        close_gesture_by_wp = {},
        close_gesture_enabled = true,
        close_gesture_swipe_speed = 0.85,
        close_gesture_swipe_dist = 0.04,
        close_gesture_lateral_ratio = 0.55,
        close_gesture_max_vertical_ratio = 0.4,
        close_gesture_up_swipe_speed = 1.15,
        close_gesture_up_swipe_dist = 0.05,
        close_gesture_up_ratio = 0.68,
        close_gesture_window_min = 0.04,
        close_gesture_window_max = 0.12,
        close_gesture_delay_sec = 0.1,
        close_gesture_cooldown_sec = 0.8,
        -- Gesture-only close lerp (maps swipe m/s → open_t rate).
        close_gesture_lerp_scale = 14.0,
        close_gesture_lerp_min = 8.0,
        close_gesture_lerp_max = 42.0,
    }

    local ch = {
        chamber_open = false,
        open_t = 0.0,
        lerp_t = 0.0,
        swing_joint = nil,
        swing_joint_name = nil,
        swing_joint_wp = nil,
        rest_captured = false,
        rest_wp = nil,
        swing_rest_x = 0.0,
        swing_rest_y = 0.0,
        swing_rest_z = 0.0,
        swing_rest_w = 1.0,
        swing_rest_rx = 0.0,
        swing_rest_ry = 0.0,
        swing_rest_rz = 0.0,
        open_x = 0.0,
        open_y = 0.0,
        open_z = 0.0,
        open_pitch = 0.0,
        open_yaw = 0.0,
        open_roll = 0.0,
        close_pending_until = nil,
        close_cooldown_until = 0.0,
        gesture_close_rate = nil,
        close_anchor_x = nil,
        close_anchor_y = nil,
        close_anchor_z = nil,
        close_anchor_t = 0.0,
        -- Manual ammo change (spent extract).
        spent_in_chamber = false,
        extracted = false,
        extract_grip_prev = false,
        -- LoadNum before extract zero; restored if same round is reinserted in-hand.
        extract_saved_load = 0,
        -- nil=no extract cycle; true=extracted while empty; false=partial (had ammo).
        extract_was_empty = nil,
        -- Force extract pull (grip lock + deadzone + commit distance).
        extract_pull_active = false,
        extract_pull_ox = 0.0,
        extract_pull_oy = 0.0,
        extract_pull_oz = 0.0,
        extract_pull_ex = 0.0,
        extract_pull_ey = 0.0,
        extract_pull_ez = 0.0,
        extract_pull_dist = 0.0,
        extract_pull_deadzone = 0.02,
        extract_pull_commit = 0.06,
        -- Per-weapon park so spent/extracted survive holster swaps.
        weapon_extract = {},
        toggle_cooldown_until = 0.0,
        ui_joint_labels = nil,
        ui_joint_names = nil,
        ui_scan_wp = nil,
    }

    local function cfg()
        return CFG.chamber or {}
    end

    local function current_wp()
        local wp = get_weapon_go_name and get_weapon_go_name() or nil
        if type(wp) == "string" and wp ~= "" then return wp end
        return nil
    end

    local function chamber_on(wp)
        wp = wp or current_wp()
        if type(is_chamber_weapon) == "function" then
            local ok, v = pcall(is_chamber_weapon, wp)
            return ok and v == true
        end
        return false
    end

    local function manual_change_on(wp)
        wp = wp or current_wp()
        if type(is_manual_ammo_change) == "function" then
            local ok, v = pcall(is_manual_ammo_change, wp)
            return ok and v == true
        end
        return false
    end

    local function chamber_ammo_held()
        if type(is_chamber_ammo_held) == "function" then
            local ok, v = pcall(is_chamber_ammo_held)
            return ok and v == true
        end
        return false
    end

    -- Keep chamber open while extracted ammo is held / out (manual ammo change).
    -- Force-extract used to be the only gate; without it, RH swipe / B can close
    -- while LH still holds the casing (grenade launcher: separate chamber joint).
    local function extract_block_close(wp)
        if type(ch.hold_closed_until) == "number"
            and os.clock() < ch.hold_closed_until then
            return false
        end
        if not manual_change_on(wp) then return false end
        if chamber_ammo_held() then return true end
        if ch.extracted == true then
            -- Empty-chamber type-change can fill loadNum while extracted
            -- stays latched (logs: no restore, cannot close, no bullet vis).
            -- If a round is seated and nothing is in-hand, allow close.
            local n = -1
            if type(read_load_num) == "function" then
                pcall(function() n = tonumber(read_load_num()) or -1 end)
            end
            if type(n) == "number" and n > 0 then return false end
            return true
        end
        return false
    end

    -- Compat alias for older call sites / comments.
    local function force_extract_block_close(wp)
        return extract_block_close(wp)
    end

    local function clear_extract_pull()
        ch.extract_pull_active = false
        ch.extract_pull_ox = 0.0
        ch.extract_pull_oy = 0.0
        ch.extract_pull_oz = 0.0
        ch.extract_pull_ex = 0.0
        ch.extract_pull_ey = 0.0
        ch.extract_pull_ez = 0.0
        ch.extract_pull_dist = 0.0
        ch.extract_pull_t0 = 0.0
    end

    local function clear_extract_flags()
        ch.spent_in_chamber = false
        ch.extracted = false
        ch.extract_grip_prev = false
        ch.extract_saved_load = 0
        ch.extract_was_empty = nil
        clear_extract_pull()
    end

    local function park_extract(wp)
        if type(wp) ~= "string" or wp == "" then return end
        ch.weapon_extract = ch.weapon_extract or {}
        if not manual_change_on(wp) then
            ch.weapon_extract[wp] = nil
            return
        end
        if ch.spent_in_chamber == true or ch.extracted == true
            or ch.extract_was_empty ~= nil then
            ch.weapon_extract[wp] = {
                spent = ch.spent_in_chamber == true,
                extracted = ch.extracted == true,
                was_empty = ch.extract_was_empty,
            }
        else
            ch.weapon_extract[wp] = nil
        end
    end

    local function restore_extract(wp)
        clear_extract_flags()
        if type(wp) ~= "string" or wp == "" then return end
        if not manual_change_on(wp) then return end
        local st = ch.weapon_extract and ch.weapon_extract[wp]
        if type(st) ~= "table" then return end
        ch.spent_in_chamber = st.spent == true
        ch.extracted = st.extracted == true
        ch.extract_grip_prev = false
        if st.was_empty == true then
            ch.extract_was_empty = true
        elseif st.was_empty == false then
            ch.extract_was_empty = false
        else
            ch.extract_was_empty = nil
        end
    end

    local function remember_extract(wp)
        if type(wp) ~= "string" or wp == "" then
            wp = current_wp()
        end
        park_extract(wp)
    end

    local function publish()
        if ch.chamber_open == true and chamber_on() then
            rawset(_G, "__vr_chamber_open", true)
        else
            rawset(_G, "__vr_chamber_open", false)
        end
        rawset(_G, "__vr_chamber_spent", ch.spent_in_chamber == true)
        rawset(_G, "__vr_chamber_extracted", ch.extracted == true)
    end

    local function lerp_f(a, b, t)
        return a + (b - a) * t
    end

    local function quat_from_euler_deg(pitch_deg, yaw_deg, roll_deg)
        if not Quaternion or not Quaternion.new then return nil end
        local ok, q = pcall(function()
            return Quaternion.new(Vector3f.new(
                math.rad(tonumber(pitch_deg) or 0.0),
                math.rad(tonumber(yaw_deg) or 0.0),
                math.rad(tonumber(roll_deg) or 0.0))):normalized()
        end)
        return ok and q or nil
    end

    local function quat_slerp(a, b, t)
        if not a or not b then return a or b end
        t = math.max(0.0, math.min(1.0, tonumber(t) or 0.0))
        local aw, ax, ay, az = a.w, a.x, a.y, a.z
        local bw, bx, by, bz = b.w, b.x, b.y, b.z
        local dot = aw * bw + ax * bx + ay * by + az * bz
        if dot < 0.0 then
            dot = -dot
            bw, bx, by, bz = -bw, -bx, -by, -bz
        end
        if dot > 0.9995 then
            local w = aw + (bw - aw) * t
            local x = ax + (bx - ax) * t
            local y = ay + (by - ay) * t
            local z = az + (bz - az) * t
            local inv = 1.0 / math.sqrt(w * w + x * x + y * y + z * z)
            return Quaternion.new(w * inv, x * inv, y * inv, z * inv)
        end
        local theta0 = math.acos(dot)
        local sin0 = math.sin(theta0)
        if sin0 < 1e-6 then return Quaternion.new(aw, ax, ay, az) end
        local theta = theta0 * t
        local s0 = math.sin(theta0 - theta) / sin0
        local s1 = math.sin(theta) / sin0
        return Quaternion.new(
            aw * s0 + bw * s1,
            ax * s0 + bx * s1,
            ay * s0 + by * s1,
            az * s0 + bz * s1)
    end

    local function read_local_pos(joint)
        if not joint then return nil end
        local pos = sc(joint, "get_LocalPosition")
        if pos then return pos end
        local tf = sc(joint, "get_Transform")
        return tf and sc(tf, "get_LocalPosition") or nil
    end

    local function read_local_rot(joint)
        if not joint then return nil end
        local rot = sc(joint, "get_LocalRotation")
        if rot then return rot end
        local tf = sc(joint, "get_Transform")
        return tf and sc(tf, "get_LocalRotation") or nil
    end

    local function write_local_pos(joint, pos)
        if not joint or not pos then return false end
        if sc(joint, "set_LocalPosition", pos) then return true end
        local tf = sc(joint, "get_Transform")
        return tf and sc(tf, "set_LocalPosition", pos) == true
    end

    local function write_local_rot(joint, rot)
        if not joint or not rot then return false end
        if sc(joint, "set_LocalRotation", rot) then return true end
        local tf = sc(joint, "get_Transform")
        return tf and sc(tf, "set_LocalRotation", rot) == true
    end

    local function get_joint_name(wp)
        local c = cfg()
        if wp and type(c.joint_by_wp) == "table" then
            local n = c.joint_by_wp[wp]
            if type(n) == "string" and n ~= "" then return n end
        end
        return "_01"
    end

    function M.ensure_open_bind(wp)
        local c = cfg()
        c.open_bind_by_wp = c.open_bind_by_wp or {}
        if type(wp) ~= "string" or wp == "" then
            return { x = 0.0, y = 0.0, z = 0.0, pitch = 0.0, yaw = 0.0, roll = 0.0 }
        end
        local e = c.open_bind_by_wp[wp]
        if type(e) ~= "table" then
            e = { x = 0.0, y = 0.0, z = 0.0, pitch = 0.0, yaw = 0.0, roll = 0.0 }
            c.open_bind_by_wp[wp] = e
        end
        e.x = tonumber(e.x) or 0.0
        e.y = tonumber(e.y) or 0.0
        e.z = tonumber(e.z) or 0.0
        e.pitch = tonumber(e.pitch) or 0.0
        e.yaw = tonumber(e.yaw) or 0.0
        e.roll = tonumber(e.roll) or 0.0
        return e
    end

    local function load_open_bind(wp)
        local e = M.ensure_open_bind(wp)
        ch.open_x = e.x
        ch.open_y = e.y
        ch.open_z = e.z
        ch.open_pitch = e.pitch
        ch.open_yaw = e.yaw
        ch.open_roll = e.roll
    end

    function M.ensure_gesture_entry(wp)
        local c = cfg()
        c.close_gesture_by_wp = c.close_gesture_by_wp or {}
        if type(wp) ~= "string" or wp == "" then
            return { enabled = true, up = true, right = false }
        end
        local e = c.close_gesture_by_wp[wp]
        if type(e) ~= "table" then
            e = { enabled = true, up = true, right = false }
            c.close_gesture_by_wp[wp] = e
        end
        if e.enabled == nil then e.enabled = true end
        if e.up == nil then e.up = true end
        if e.right == nil then e.right = false end
        return e
    end

    local function gesture_modes(wp)
        local c = cfg()
        if c.close_gesture_enabled == false then
            return { right = false, up = false }
        end
        local e = M.ensure_gesture_entry(wp)
        if e.enabled == false then
            return { right = false, up = false }
        end
        return { right = e.right == true, up = e.up == true }
    end

    local function capture_rest(wp)
        if not ch.swing_joint then return false end
        if (ch.open_t or 0) > 0.001 or ch.chamber_open then return false end
        local pos = read_local_pos(ch.swing_joint)
        local rot = read_local_rot(ch.swing_joint)
        if not pos then return false end
        ch.swing_rest_x = pos.x
        ch.swing_rest_y = pos.y
        ch.swing_rest_z = pos.z
        if rot then
            ch.swing_rest_w = rot.w or 1.0
            ch.swing_rest_rx = rot.x or 0.0
            ch.swing_rest_ry = rot.y or 0.0
            ch.swing_rest_rz = rot.z or 0.0
        end
        ch.rest_wp = wp
        ch.rest_captured = true
        return true
    end

    local function resolve_joint(tf, name)
        if not tf or type(name) ~= "string" or name == "" then return nil end
        local j = sc(tf, "getJointByName", name)
        if j then return j end
        return nil
    end

    local function cache_joint(wp)
        ch.swing_joint = nil
        ch.swing_joint_name = nil
        ch.swing_joint_wp = nil
        local go = get_weapon_go and get_weapon_go() or nil
        if not go then return false end
        local tf = sc(go, "get_Transform")
        if not tf then return false end
        wp = wp or current_wp()
        local name = get_joint_name(wp)
        local joint = resolve_joint(tf, name)
        if not joint then return false end
        ch.swing_joint = joint
        ch.swing_joint_name = name
        ch.swing_joint_wp = wp
        if ch.rest_wp ~= wp or not ch.rest_captured then
            ch.rest_captured = false
            capture_rest(wp)
        end
        load_open_bind(wp)
        return true
    end

    local function ensure_joint()
        local wp = current_wp()
        if not wp or not chamber_on(wp) then return false end
        local expected = get_joint_name(wp)
        if ch.swing_joint and ch.swing_joint_wp == wp and ch.swing_joint_name == expected then
            return true
        end
        return cache_joint(wp)
    end

    local function apply_open_visual(open_t)
        open_t = math.max(0.0, math.min(1.0, tonumber(open_t) or 0.0))
        local wp = current_wp()
        if not wp or not chamber_on(wp) then return end
        if not ch.swing_joint and not ensure_joint() then return end
        load_open_bind(wp)
        if open_t <= 0.001 then
            write_local_pos(ch.swing_joint, Vector3f.new(
                ch.swing_rest_x or 0.0, ch.swing_rest_y or 0.0, ch.swing_rest_z or 0.0))
            write_local_rot(ch.swing_joint, Quaternion.new(
                ch.swing_rest_w or 1.0, ch.swing_rest_rx or 0.0,
                ch.swing_rest_ry or 0.0, ch.swing_rest_rz or 0.0))
            return
        end
        local px = lerp_f(ch.swing_rest_x or 0.0, ch.open_x or 0.0, open_t)
        local py = lerp_f(ch.swing_rest_y or 0.0, ch.open_y or 0.0, open_t)
        local pz = lerp_f(ch.swing_rest_z or 0.0, ch.open_z or 0.0, open_t)
        write_local_pos(ch.swing_joint, Vector3f.new(px, py, pz))
        local q_rest = Quaternion.new(
            ch.swing_rest_w or 1.0, ch.swing_rest_rx or 0.0,
            ch.swing_rest_ry or 0.0, ch.swing_rest_rz or 0.0)
        local q_open = quat_from_euler_deg(ch.open_pitch or 0.0, ch.open_yaw or 0.0, ch.open_roll or 0.0)
        local q = q_open and quat_slerp(q_rest, q_open, open_t) or q_rest
        write_local_rot(ch.swing_joint, q)
    end

    local function tick_animation()
        if not chamber_on() then
            if (ch.open_t or 0) > 0.001 or ch.chamber_open then
                ch.chamber_open = false
                ch.open_t = 0.0
                publish()
            end
            return
        end
        local target = ch.chamber_open and 1.0 or 0.0
        local cur = ch.open_t or 0.0
        local prev = cur
        -- Only touch joints while opening/closing — never pin rest every frame when settled.
        if target > 0.0 or cur > 0.001 then
            ensure_joint()
        end
        local rate = tonumber(cfg().open_lerp_rate) or 6.0
        -- Gesture close only: match chamber lerp speed to swipe intensity.
        if target < cur and type(ch.gesture_close_rate) == "number" and ch.gesture_close_rate > 0 then
            rate = ch.gesture_close_rate
        end
        local now = os.clock()
        local dt = math.min(0.1, now - (ch.lerp_t or now))
        ch.lerp_t = now
        if cur < target then
            cur = math.min(target, cur + dt * rate)
        elseif cur > target then
            cur = math.max(target, cur - dt * rate)
        end
        ch.open_t = cur
        -- Only write while the open/close lerp is moving. Settled-open was
        -- rewriting every frame after extract (same-joint fights IN_HAND + FPS).
        if math.abs(cur - prev) > 1e-5 then
            apply_open_visual(cur)
        elseif prev > 0.001 and cur <= 0.001 then
            -- One snap to rest when the close lerp finishes, then stop writing.
            apply_open_visual(0.0)
            ch.gesture_close_rate = nil
        else
            ch.gesture_close_rate = nil
        end
    end

    local function get_right_gesture_position()
        local vm = rawget(_G, "vrmod")
        if vm then
            local controllers
            pcall(function() controllers = vm:get_controllers() end)
            if controllers and controllers[2] then
                local ok, pos = pcall(function() return vm:get_position(controllers[2]) end)
                if ok and pos and type(pos.x) == "number" then return pos end
            end
        end
        local w = rawget(_G, "__vr_rh_world")
        if w and type(w.x) == "number" then return w end
        if re8vr and re8vr.last_right_hand_position then
            local p = re8vr.last_right_hand_position
            if p and type(p.x) == "number" then return p end
        end
        return nil
    end

    local function clear_close_tracking()
        ch.close_anchor_x = nil
        ch.close_anchor_y = nil
        ch.close_anchor_z = nil
        ch.close_anchor_t = 0.0
        ch.close_pending_until = nil
    end

    local function close_now()
        if not ch.chamber_open then return false end
        local wp = current_wp()
        ch.chamber_open = false
        clear_extract_pull()
        publish()
        if play_reload_sfx then
            pcall(play_reload_sfx, "chamber_close", { wp = wp })
        end
        if type(on_chamber_toggled) == "function" then
            pcall(on_chamber_toggled, wp, false)
        end
        return true
    end

    function M.close_now()
        return close_now()
    end

    local function rate_from_gesture_swipe(swipe)
        local c = cfg()
        local base = tonumber(c.open_lerp_rate) or 6.0
        local scale = tonumber(c.close_gesture_lerp_scale) or 14.0
        local min_r = tonumber(c.close_gesture_lerp_min) or math.max(base, 8.0)
        local max_r = tonumber(c.close_gesture_lerp_max) or 42.0
        if max_r < min_r then max_r = min_r end
        local s = tonumber(swipe) or 0.0
        if s < 0.0 then s = 0.0 end
        local rate = s * scale
        if rate < min_r then rate = min_r end
        if rate > max_r then rate = max_r end
        return rate
    end

    local function schedule_close(mode, swipe)
        local wp = current_wp()
        if force_extract_block_close(wp) then
            return
        end
        local now = os.clock()
        local c = cfg()
        local delay = tonumber(c.close_gesture_delay_sec) or 0.1
        local cooldown = tonumber(c.close_gesture_cooldown_sec) or 0.8
        ch.gesture_close_rate = rate_from_gesture_swipe(swipe)
        ch.close_pending_until = now + delay
        ch.close_cooldown_until = now + cooldown
        if haptic_event then
            pcall(haptic_event, "slide_complete", "right")
        end
    end

    local function try_close_motion(dx, dy, dz, dt, modes)
        if not modes or dt <= 1e-6 then return false end
        local total = math.sqrt(dx * dx + dy * dy + dz * dz)
        if total < 1e-6 then return false end
        local c = cfg()
        local vertical_ratio = math.abs(dy) / total
        local up_ratio = dy > 0 and (dy / total) or 0.0
        local horiz = math.sqrt(dx * dx + dz * dz)
        local right_ratio = horiz > 1e-6 and (math.abs(dx) / horiz) or 0.0

        if modes.right then
            local swipe_min = tonumber(c.close_gesture_swipe_speed) or 0.55
            local swipe_dist_min = tonumber(c.close_gesture_swipe_dist) or 0.025
            local lateral_ratio_min = tonumber(c.close_gesture_lateral_ratio) or 0.45
            local max_vertical_ratio = tonumber(c.close_gesture_max_vertical_ratio) or 0.45
            local lateral = dx
            local swipe = lateral / dt
            if lateral > 0
                and lateral >= swipe_dist_min
                and swipe >= swipe_min
                and right_ratio >= lateral_ratio_min
                and lateral >= math.abs(dy)
                and vertical_ratio <= max_vertical_ratio then
                schedule_close("right", swipe)
                return true
            end
        end

        if modes.up then
            local up_speed_min = tonumber(c.close_gesture_up_swipe_speed) or 0.55
            local up_dist_min = tonumber(c.close_gesture_up_swipe_dist) or 0.025
            local up_ratio_min = tonumber(c.close_gesture_up_ratio) or 0.5
            local up_speed = dy / dt
            if dy > 0
                and dy >= up_dist_min
                and up_speed >= up_speed_min
                and up_ratio >= up_ratio_min
                and dy >= horiz then
                schedule_close("up", up_speed)
                return true
            end
        end
        return false
    end

    local function tick_close_gesture()
        local now = os.clock()
        if ch.close_pending_until and now >= ch.close_pending_until then
            ch.close_pending_until = nil
            if force_extract_block_close() then
                clear_close_tracking()
            else
                close_now()
            end
        end
        if not chamber_on() or not ch.chamber_open then
            clear_close_tracking()
            return
        end
        if force_extract_block_close() then
            clear_close_tracking()
            return
        end
        local modes = gesture_modes(current_wp())
        if not modes.right and not modes.up then
            clear_close_tracking()
            return
        end
        local c = cfg()
        local window_min = tonumber(c.close_gesture_window_min) or 0.035
        local window_max = tonumber(c.close_gesture_window_max) or 0.17
        local on_cooldown = now <= (ch.close_cooldown_until or 0)
        local pos = get_right_gesture_position()
        if not on_cooldown and not ch.close_pending_until and pos then
            if not ch.close_anchor_x or (now - (ch.close_anchor_t or 0)) > window_max then
                ch.close_anchor_x = pos.x
                ch.close_anchor_y = pos.y
                ch.close_anchor_z = pos.z
                ch.close_anchor_t = now
            end
            local dt = now - (ch.close_anchor_t or now)
            if dt >= window_min and dt <= window_max then
                local dx = pos.x - (ch.close_anchor_x or pos.x)
                local dy = pos.y - (ch.close_anchor_y or pos.y)
                local dz = pos.z - (ch.close_anchor_z or pos.z)
                if try_close_motion(dx, dy, dz, dt, modes) then
                    ch.close_anchor_x = nil
                end
            end
        end
    end

    function M.handle_b_edge()
        local wp = current_wp()
        local on = chamber_on(wp)
        local joint_ok = false
        if on then
            local now = os.clock()
            -- VR B can pulse while held; ignore extra edges until release + cooldown.
            if now < (ch.toggle_cooldown_until or 0) then
                return false
            end
            -- Refuse close while extracted ammo is held / out (consume B edge).
            if ch.chamber_open == true and extract_block_close(wp) then
                ch.toggle_cooldown_until = now + 0.35
                return true
            end
            joint_ok = ensure_joint() == true
            if not ch.rest_captured or ch.rest_wp ~= wp then
                capture_rest(wp)
            end
            load_open_bind(wp)
            ch.chamber_open = not ch.chamber_open
            -- B toggle keeps the normal open_lerp_rate (gesture rate is gesture-only).
            ch.gesture_close_rate = nil
            if ch.chamber_open ~= true then
                clear_extract_pull()
            end
            ch.toggle_cooldown_until = now + 0.35
            publish()
            if play_reload_sfx then
                pcall(play_reload_sfx,
                    ch.chamber_open and "chamber_open" or "chamber_close",
                    { wp = wp })
            end
            if type(on_chamber_toggled) == "function" then
                pcall(on_chamber_toggled, wp, ch.chamber_open == true)
            end
        end
        return on == true
    end

    function M.is_open()
        return ch.chamber_open == true and chamber_on()
    end

    function M.wants_manual_change(wp)
        return manual_change_on(wp) == true
    end

    function M.track_spent_after_fire(wp, load_before, load_after)
        if not manual_change_on(wp) then return false end
        local prev = tonumber(load_before)
        local now = tonumber(load_after)
        if type(prev) ~= "number" or type(now) ~= "number" then return false end
        if prev > 0 and now <= 0 then
            -- Extract just vacated a load slot: never treat as a new empty-fire.
            local suppress = ch.extract_spent_suppress_until
            if ch.extracted == true
                or (type(suppress) == "number" and os.clock() < suppress) then
                return false
            end
            ch.spent_in_chamber = true
            ch.extracted = false
            remember_extract(wp)
            publish()
            return true
        end
        return false
    end

    function M.needs_extract(wp)
        if not manual_change_on(wp) then return false end
        if not M.is_open() then return false end
        if ch.extracted == true then return false end
        return ch.spent_in_chamber == true
    end

    -- Arm spent so extract/pull can run (empty fire edge or force-extract open).
    function M.arm_spent_extract(wp, reason)
        if not manual_change_on(wp) then return false end
        if ch.extracted == true then return false end
        ch.spent_in_chamber = true
        remember_extract(wp)
        publish()
        return true
    end

    function M.allows_shell_insert(wp)
        if not chamber_on(wp) then return true end
        local open_ok = ch.chamber_open == true or (ch.open_t or 0) > 0.2
        if not open_ok then return false end
        if not manual_change_on(wp) then return true end
        -- Spent still seated in chamber: must extract first.
        -- In-hand chamber extract (extracted, or held after grab) may reinsert.
        if ch.spent_in_chamber == true and ch.extracted ~= true
            and ch.extract_grip_prev ~= true then
            return false
        end
        return true
    end

    function M.should_block_fire(wp)
        if not chamber_on(wp) then return false end
        if ch.chamber_open == true then return true end
        if manual_change_on(wp) then
            if ch.extracted == true then return true end
        end
        return false
    end

    function M.on_extract_grab(wp)
        if not manual_change_on(wp) then return false end
        if ch.spent_in_chamber ~= true then return false end
        -- Ammo left the chamber into the hand: mark extracted so insert/dry-fire
        -- paths treat the gun as empty, and cache prior load for optional reinsert.
        ch.extract_grip_prev = true
        clear_extract_pull()
        local load_before = -1
        local load_after = -1
        if type(read_load_num) == "function" then
            pcall(function() load_before = tonumber(read_load_num()) or -1 end)
        end
        local saved = 0
        if type(load_before) == "number" and load_before > 0 then
            saved = math.floor(load_before)
        end
        ch.extract_saved_load = saved
        -- True empty (all ammo used) vs partial (still had load before extract zero).
        ch.extract_was_empty = saved <= 0
        if type(set_load_num) == "function" and saved > 0 then
            pcall(function() set_load_num(0) end)
        end
        if type(read_load_num) == "function" then
            pcall(function() load_after = tonumber(read_load_num()) or -1 end)
        end
        if type(sync_ammo_prev_load) == "function" then
            pcall(sync_ammo_prev_load)
        end
        ch.spent_in_chamber = false
        ch.extracted = true
        ch.extract_spent_suppress_until = os.clock() + 1.25
        -- Keep chamber visually open while LH holds the casing (gesture/B must not
        -- leave it closed until drop; drop path also reasserts open).
        if chamber_on(wp) then
            if ch.chamber_open ~= true then
                ch.chamber_open = true
            end
            if (ch.open_t or 0) < 1.0 then
                ch.open_t = 1.0
            end
            clear_close_tracking()
            ch.close_pending_until = nil
            ch.gesture_close_rate = nil
        end
        remember_extract(wp)
        publish()
        return true
    end

    function M.on_extract_dropped(wp)
        if not manual_change_on(wp) then return false end
        ch.spent_in_chamber = false
        ch.extracted = true
        ch.extract_grip_prev = false
        -- Floor discard: cannot restore prior load from a dropped casing.
        -- Keep extract_was_empty so insert still knows empty vs partial reload.
        ch.extract_saved_load = 0
        -- Block fire-post empty-fire re-arm while loadNum is adjusted.
        ch.extract_spent_suppress_until = os.clock() + 1.25
        -- Same-joint / force-extract can leave chamber_open false after the
        -- spent leaves the gun; keep open so holster grab + insert can proceed.
        local reopened = false
        if chamber_on(wp) and ch.chamber_open ~= true then
            ch.chamber_open = true
            if (ch.open_t or 0) < 1.0 then
                ch.open_t = 1.0
            end
            reopened = true
        end
        -- Ensure empty (idempotent if already zeroed on grab).
        local load_before = -1
        local load_after = -1
        if type(read_load_num) == "function" then
            pcall(function() load_before = tonumber(read_load_num()) or -1 end)
        end
        if type(set_load_num) == "function" and type(load_before) == "number"
            and load_before > 0 then
            pcall(function() set_load_num(0) end)
        end
        if type(read_load_num) == "function" then
            pcall(function() load_after = tonumber(read_load_num()) or -1 end)
        end
        if type(sync_ammo_prev_load) == "function" then
            pcall(sync_ammo_prev_load)
        end
        remember_extract(wp)
        publish()
        return true
    end

    function M.peek_extract_saved_load()
        return math.max(0, math.floor(tonumber(ch.extract_saved_load) or 0))
    end

    function M.take_extract_saved_load(wp)
        local n = M.peek_extract_saved_load()
        ch.extract_saved_load = 0
        remember_extract(wp)
        return n
    end

    function M.clear_extract_saved_load(wp)
        ch.extract_saved_load = 0
        remember_extract(wp)
    end

    -- Partial extract: weapon still had ammo when casing was pulled (tactical).
    -- Empty extract: load was already 0 (all carried ammo used) → needs_rack OK.
    function M.is_partial_extract()
        return ch.extract_was_empty == false
    end

    function M.is_empty_extract()
        return ch.extract_was_empty == true
    end

    function M.on_shell_inserted(wp)
        if not manual_change_on(wp) then return false end
        ch.spent_in_chamber = false
        ch.extracted = false
        ch.extract_grip_prev = false
        ch.extract_saved_load = 0
        ch.extract_was_empty = nil
        remember_extract(wp)
        publish()
        return true
    end

    function M.get_extract_grip_prev()
        return ch.extract_grip_prev == true
    end

    function M.set_extract_grip_prev(v)
        ch.extract_grip_prev = v == true
    end

    local function weapon_world_pos()
        local go = get_weapon_go and get_weapon_go() or nil
        if not go then return nil end
        local tf = sc(go, "get_Transform")
        if not tf then return nil end
        local p = sc(tf, "get_Position")
        if not p or type(p.x) ~= "number" then return nil end
        return p
    end

    local function force_extract_limits(wp)
        local c = cfg()
        local dz = tonumber(c.force_extract_deadzone_m) or 0.02
        local pull = tonumber(c.force_extract_pull_m) or 0.06
        if type(wp) == "string" and wp ~= "" and type(c.force_extract_by_wp) == "table" then
            local e = c.force_extract_by_wp[wp]
            if type(e) == "table" then
                if e.deadzone_m ~= nil then dz = tonumber(e.deadzone_m) or dz end
                if e.pull_m ~= nil then pull = tonumber(e.pull_m) or pull end
            end
        end
        if dz < 0.005 then dz = 0.005 end
        if pull < dz + 0.01 then pull = dz + 0.01 end
        return dz, pull
    end

    function M.is_extract_pull_active()
        return ch.extract_pull_active == true
    end

    function M.clear_extract_pull()
        clear_extract_pull()
    end

    -- Lock grip origin + exit/start world; does not commit IN_HAND.
    -- Pull distance = |(hand - hand0) - (weapon - weapon0)| in world space.
    -- Cancels locomotion translation; keeps the same deadzone/pull_m sensitivity.
    -- (Full weapon-local failed: controller does not rotate with the gun → meter spikes.)
    function M.begin_extract_pull(hand, exit_pos, wp)
        if type(hand) ~= "table" or type(exit_pos) ~= "table" then return false end
        local dz, pull = force_extract_limits(wp)
        ch.extract_pull_active = true
        ch.extract_pull_ox = tonumber(hand.x) or 0.0
        ch.extract_pull_oy = tonumber(hand.y) or 0.0
        ch.extract_pull_oz = tonumber(hand.z) or 0.0
        local wp_pos = weapon_world_pos()
        if wp_pos then
            ch.extract_pull_wx = tonumber(wp_pos.x) or 0.0
            ch.extract_pull_wy = tonumber(wp_pos.y) or 0.0
            ch.extract_pull_wz = tonumber(wp_pos.z) or 0.0
            ch.extract_pull_weapon_rel = true
        else
            ch.extract_pull_wx, ch.extract_pull_wy, ch.extract_pull_wz = 0.0, 0.0, 0.0
            ch.extract_pull_weapon_rel = false
        end
        M.extract_pull_weapon_rel = ch.extract_pull_weapon_rel == true
        ch.extract_pull_weapon_local = false
        ch.extract_pull_ex = tonumber(exit_pos.x) or 0.0
        ch.extract_pull_ey = tonumber(exit_pos.y) or 0.0
        ch.extract_pull_ez = tonumber(exit_pos.z) or 0.0
        ch.extract_pull_dist = 0.0
        ch.extract_pull_deadzone = dz
        ch.extract_pull_commit = pull
        ch.extract_pull_t0 = os.clock()
        return true
    end

    -- Returns status, visual_t (0..1), pull_dist, deadzone, commit.
    -- status: "idle" | "deadzone" | "slide" | "ready"
    function M.tick_extract_pull(hand)
        if ch.extract_pull_active ~= true then
            return "idle", 0.0, 0.0, 0.0, 0.0
        end
        if type(hand) ~= "table" then
            return "deadzone", 0.0, ch.extract_pull_dist or 0.0,
                ch.extract_pull_deadzone or 0.02, ch.extract_pull_commit or 0.06
        end
        local hx = tonumber(hand.x) or ch.extract_pull_ox
        local hy = tonumber(hand.y) or ch.extract_pull_oy
        local hz = tonumber(hand.z) or ch.extract_pull_oz
        local dx = hx - (ch.extract_pull_ox or 0.0)
        local dy = hy - (ch.extract_pull_oy or 0.0)
        local dzv = hz - (ch.extract_pull_oz or 0.0)
        if ch.extract_pull_weapon_rel == true then
            local wp_pos = weapon_world_pos()
            if wp_pos then
                dx = dx - ((tonumber(wp_pos.x) or 0.0) - (ch.extract_pull_wx or 0.0))
                dy = dy - ((tonumber(wp_pos.y) or 0.0) - (ch.extract_pull_wy or 0.0))
                dzv = dzv - ((tonumber(wp_pos.z) or 0.0) - (ch.extract_pull_wz or 0.0))
            end
        end
        local dist = math.sqrt(dx * dx + dy * dy + dzv * dzv)
        ch.extract_pull_dist = dist
        local dead = tonumber(ch.extract_pull_deadzone) or 0.02
        local commit = tonumber(ch.extract_pull_commit) or 0.06
        if dist < dead then
            return "deadzone", 0.0, dist, dead, commit
        end
        if dist >= commit then
            return "ready", 1.0, dist, dead, commit
        end
        local span = commit - dead
        local t = 0.0
        if span > 1e-6 then
            t = (dist - dead) / span
        end
        if t < 0.0 then t = 0.0 end
        if t > 1.0 then t = 1.0 end
        return "slide", t, dist, dead, commit
    end

    -- World lerp between pull-start joint and current hand.
    -- Smoothstep + short intro ease so attach→pull does not pop.
    function M.extract_pull_visual_world(hand, t)
        local tt = tonumber(t) or 0.0
        if tt < 0.0 then tt = 0.0 end
        if tt > 1.0 then tt = 1.0 end
        -- Distance ease.
        tt = tt * tt * (3.0 - 2.0 * tt)
        -- Time intro ease (~120ms) softens the first motion after twohand attach.
        local intro = 0.12
        local t0 = tonumber(ch.extract_pull_t0) or 0.0
        if t0 > 0.0 and intro > 1e-4 then
            local u = (os.clock() - t0) / intro
            if u < 0.0 then u = 0.0 end
            if u > 1.0 then u = 1.0 end
            local ease_in = u * u * (3.0 - 2.0 * u)
            tt = tt * ease_in
        end
        local hx = tonumber(hand and hand.x) or ch.extract_pull_ex
        local hy = tonumber(hand and hand.y) or ch.extract_pull_ey
        local hz = tonumber(hand and hand.z) or ch.extract_pull_ez
        return {
            x = ch.extract_pull_ex + (hx - ch.extract_pull_ex) * tt,
            y = ch.extract_pull_ey + (hy - ch.extract_pull_ey) * tt,
            z = ch.extract_pull_ez + (hz - ch.extract_pull_ez) * tt,
        }
    end

    function M.clear(reason)
        local reason_s = tostring(reason or "")
        local was_visual = ch.chamber_open or (ch.open_t or 0) > 0.001
        -- Session/swap/reset: never write joints — GO is dying or will respawn clean.
        local skip_write = reason_s:find("session", 1, true)
            or reason_s:find("script_reset", 1, true)
            or reason_s:find("scene", 1, true)
            or reason_s:find("load", 1, true)
            or reason_s:find("master_off", 1, true)
            or reason_s:find("swap", 1, true)
        ch.chamber_open = false
        ch.open_t = 0.0
        if was_visual and not skip_write and ch.swing_joint and ch.rest_captured then
            apply_open_visual(0.0)
        end
        ch.swing_joint = nil
        ch.swing_joint_name = nil
        ch.swing_joint_wp = nil
        ch.rest_captured = false
        clear_close_tracking()
        ch.close_cooldown_until = 0.0
        ch.gesture_close_rate = nil
        clear_extract_flags()
        if reason_s:find("mode_change", 1, true) then
            ch.hold_closed_until = os.clock() + 0.75
        end
        do
            local wipe_all = reason_s:find("session", 1, true)
                or reason_s:find("script_reset", 1, true)
                or reason_s:find("scene", 1, true)
                or reason_s:find("load", 1, true)
                or reason_s:find("master_off", 1, true)
            if wipe_all then
                ch.weapon_extract = {}
            else
                local wp_clr = current_wp() or ch.swing_joint_wp
                if type(wp_clr) == "string" and wp_clr ~= "" then
                    ch.weapon_extract = ch.weapon_extract or {}
                    ch.weapon_extract[wp_clr] = nil
                end
            end
        end
        publish()
    end

    function M.on_weapon_swapped(prev_wp, next_wp)
        -- Park spent/extracted for the weapon we leave so swap-back still
        -- requires extract (or insert-after-extract) instead of skipping remove.
        park_extract(prev_wp)
        -- Never write joints on swap — old GO is gone / new GO must keep native pose.
        ch.chamber_open = false
        ch.open_t = 0.0
        ch.swing_joint = nil
        ch.swing_joint_name = nil
        ch.swing_joint_wp = nil
        ch.rest_captured = false
        ch.gesture_close_rate = nil
        clear_close_tracking()
        restore_extract(next_wp)
        clear_extract_pull()
        publish()
    end

    function M.on_frame()
        local wp = current_wp()
        if not chamber_on(wp) then
            if ch.chamber_open or (ch.open_t or 0) > 0.001 then
                M.clear("manual_or_feature_off")
            else
                -- Ensure sticky global cannot leak onto pump/rack weapons.
                if rawget(_G, "__vr_chamber_open") == true then
                    rawset(_G, "__vr_chamber_open", false)
                end
            end
            return
        end
        if ch.swing_joint_wp and wp and ch.swing_joint_wp ~= wp then
            M.on_weapon_swapped(ch.swing_joint_wp, wp)
        end
        tick_close_gesture()
        tick_animation()
        publish()
    end

    function M.on_late_update()
        if not chamber_on() then return end
        if type(ch.hold_closed_until) == "number"
            and os.clock() < ch.hold_closed_until then
            if ch.chamber_open == true or (ch.open_t or 0) > 0.001 then
                ch.chamber_open = false
                ch.open_t = 0.0
                if ch.swing_joint and ch.rest_captured then
                    apply_open_visual(0.0)
                end
                publish()
            end
            return
        end
        -- Same-joint only: ammo hand pose owns the shared transform while held.
        -- Separate joints (grenade launcher): keep reasserting open so game anim
        -- cannot snap the chamber closed while the casing is in LH.
        if chamber_ammo_held() then
            local wp = current_wp()
            local chamber_j = get_joint_name(wp)
            local ammo_j = nil
            if type(get_ammo_joint_name) == "function" then
                local ok_a, v_a = pcall(get_ammo_joint_name, wp)
                if ok_a then ammo_j = v_a end
            end
            local same = type(chamber_j) == "string" and chamber_j ~= ""
                and type(ammo_j) == "string" and ammo_j ~= ""
                and chamber_j == ammo_j
            if same then
                return
            end
            -- Fall through: reassert open visual on the chamber joint.
            if ch.chamber_open ~= true and extract_block_close(wp) then
                ch.chamber_open = true
                if (ch.open_t or 0) < 1.0 then
                    ch.open_t = 1.0
                end
            end
        end
        if not (ch.chamber_open or (ch.open_t or 0) > 0.001) then
            return
        end
        local cur = tonumber(ch.open_t) or 0.0
        -- Every LateUpdate while open: game anim overwrites without this.
        -- Keep on_frame settled-no-write for FPS; LU alone fights anim after skeleton.
        if ensure_joint() then
            apply_open_visual(cur)
        end
    end

    function M.capture_rest_now()
        local wp = current_wp()
        if not chamber_on(wp) then return false end
        ensure_joint()
        -- Force capture even if partially open (UI button).
        local was_open = ch.chamber_open
        local was_t = ch.open_t
        ch.chamber_open = false
        ch.open_t = 0.0
        apply_open_visual(0.0)
        local ok = false
        if ch.swing_joint then
            local pos = read_local_pos(ch.swing_joint)
            local rot = read_local_rot(ch.swing_joint)
            if pos then
                ch.swing_rest_x = pos.x
                ch.swing_rest_y = pos.y
                ch.swing_rest_z = pos.z
                if rot then
                    ch.swing_rest_w = rot.w or 1.0
                    ch.swing_rest_rx = rot.x or 0.0
                    ch.swing_rest_ry = rot.y or 0.0
                    ch.swing_rest_rz = rot.z or 0.0
                end
                ch.rest_wp = wp
                ch.rest_captured = true
                ok = true
            end
        end
        ch.chamber_open = was_open
        ch.open_t = was_t
        if was_open or (was_t or 0) > 0 then
            apply_open_visual(was_t or 0)
        end
        return ok
    end

    function M.seed_open_from_rest()
        local wp = current_wp()
        if not wp then return false end
        local e = M.ensure_open_bind(wp)
        e.x = ch.swing_rest_x or 0.0
        e.y = ch.swing_rest_y or 0.0
        e.z = ch.swing_rest_z or 0.0
        e.pitch = 0.0
        e.yaw = 0.0
        e.roll = 0.0
        load_open_bind(wp)
        mark_tuning_dirty()
        return true
    end

    function M.scan_joints()
        local go = get_weapon_go and get_weapon_go() or nil
        local names = {}
        if not go then return names end
        local tf = sc(go, "get_Transform")
        if not tf then return names end
        local joints = nil
        pcall(function() joints = tf:call("get_Joints") end)
        if joints then
            local n = 0
            pcall(function() n = joints:call("get_Count") or 0 end)
            if type(n) ~= "number" then n = 0 end
            for i = 0, math.min(n, 80) - 1 do
                local j = nil
                pcall(function() j = joints:call("get_Item", i) end)
                if j then
                    local nm = sc(j, "get_Name") or sc(j, "get_JointName")
                    if type(nm) == "string" and nm ~= "" then
                        names[#names + 1] = nm
                    end
                end
            end
        end
        table.sort(names)
        return names
    end

    function M.status()
        return {
            open = ch.chamber_open == true,
            open_t = tonumber(ch.open_t) or 0.0,
            joint = ch.swing_joint_name or "",
            rest = ch.rest_captured == true,
            wp = current_wp() or "",
            spent = ch.spent_in_chamber == true,
            extracted = ch.extracted == true,
            manual_change = manual_change_on() == true,
        }
    end

    function M.draw_ui(wp)
        wp = wp or current_wp()
        if not wp then
            imgui.text("Equip a weapon to tune chamber open/close.")
            return
        end
        local c = cfg()
        c.joint_by_wp = c.joint_by_wp or {}
        local joint = c.joint_by_wp[wp] or get_joint_name(wp)
        local cj, nj = imgui.input_text("Chamber joint##ch_joint", joint)
        if cj then
            c.joint_by_wp[wp] = nj
            ch.swing_joint = nil
            mark_tuning_dirty()
        end

        if imgui.button("Scan joints##ch_scan") then
            local names = M.scan_joints()
            ch.ui_joint_names = names
            ch.ui_joint_labels = { "(none)" }
            for i, nm in ipairs(names) do
                ch.ui_joint_labels[i + 1] = nm
            end
            ch.ui_scan_wp = wp
        end
        if ch.ui_scan_wp == wp and type(ch.ui_joint_labels) == "table" then
            local cur = 1
            for i, nm in ipairs(ch.ui_joint_names or {}) do
                if nm == (c.joint_by_wp[wp] or "") then cur = i + 1; break end
            end
            local cq, idx = imgui.combo("##ch_joint_pick", cur, ch.ui_joint_labels)
            if cq and type(idx) == "number" and idx > 1 then
                c.joint_by_wp[wp] = ch.ui_joint_names[idx - 1]
                ch.swing_joint = nil
                mark_tuning_dirty()
            end
        end
        imgui.same_line()
        for _, cand in ipairs(COMMON_JOINTS) do
            if imgui.small_button(cand .. "##chq_" .. cand) then
                c.joint_by_wp[wp] = cand
                ch.swing_joint = nil
                mark_tuning_dirty()
            end
            imgui.same_line()
        end
        imgui.new_line()

        local bind = M.ensure_open_bind(wp)
        imgui.text("Open pose (local pos + euler deg)")
        local cx, nx = imgui.drag_float("Open X##ch_ox", bind.x, 0.001, -0.5, 0.5, "%.4f")
        if cx then bind.x = nx; load_open_bind(wp); mark_tuning_dirty() end
        local cy, ny = imgui.drag_float("Open Y##ch_oy", bind.y, 0.001, -0.5, 0.5, "%.4f")
        if cy then bind.y = ny; load_open_bind(wp); mark_tuning_dirty() end
        local cz, nz = imgui.drag_float("Open Z##ch_oz", bind.z, 0.001, -0.5, 0.5, "%.4f")
        if cz then bind.z = nz; load_open_bind(wp); mark_tuning_dirty() end
        local cp, np = imgui.drag_float("Open pitch##ch_op", bind.pitch, 0.5, -180.0, 180.0, "%.1f")
        if cp then bind.pitch = np; load_open_bind(wp); mark_tuning_dirty() end
        local cyaw, nyaw = imgui.drag_float("Open yaw##ch_oyaw", bind.yaw, 0.5, -180.0, 180.0, "%.1f")
        if cyaw then bind.yaw = nyaw; load_open_bind(wp); mark_tuning_dirty() end
        local cr, nr = imgui.drag_float("Open roll##ch_or", bind.roll, 0.5, -180.0, 180.0, "%.1f")
        if cr then bind.roll = nr; load_open_bind(wp); mark_tuning_dirty() end

        if imgui.button("Capture rest (closed)##ch_cap") then
            M.capture_rest_now()
        end
        imgui.same_line()
        if imgui.button("Seed open = rest##ch_seed") then
            M.seed_open_from_rest()
        end
        imgui.same_line()
        if imgui.button(ch.chamber_open and "Close now##ch_tog" or "Open now##ch_tog") then
            M.handle_b_edge()
        end

        local g = M.ensure_gesture_entry(wp)
        local ce, ve = imgui.checkbox("Close gesture enabled##ch_gen", g.enabled ~= false)
        if ce then g.enabled = ve; mark_tuning_dirty() end
        local cu, vu = imgui.checkbox("  Kick up to close##ch_gup", g.up == true)
        if cu then g.up = vu; mark_tuning_dirty() end
        local crt, vrt = imgui.checkbox("  Swipe right to close##ch_gright", g.right == true)
        if crt then g.right = vrt; mark_tuning_dirty() end

        local st = M.status()
        imgui.text(string.format(
            "Live: open=%s | t=%.2f | joint=%s | rest=%s",
            tostring(st.open), st.open_t, tostring(st.joint), tostring(st.rest)))
    end
end

--------------------------------------------------
-- Chamber slot visibility
--------------------------------------------------
function VIS.init(deps)
    local sc = deps.sc
    local get_weapon_go = deps.get_weapon_go
    local current_wp = deps.current_wp
    local is_enabled = deps.is_enabled
    local get_nodes = deps.get_nodes
    local read_load = deps.read_load
    local mark_tuning_dirty = deps.mark_tuning_dirty or function() end
    local is_chamber_open = deps.is_chamber_open
    local get_open_hide = deps.get_open_hide
    local is_ammo_busy = deps.is_ammo_busy
    local get_ammo_joint_name = deps.get_ammo_joint_name
    local managed_alive = deps.managed_alive
    if type(managed_alive) ~= "function" then
        managed_alive = function(obj)
            if obj == nil then return false end
            local ok, alive = pcall(function()
                if obj.get_address then return obj:get_address() ~= 0 end
                return true
            end)
            return ok and alive == true
        end
    end

    local cv = {
        cache = nil,          -- { wp, nodes = {...}, open_hide = {...} }
        insert_slot = nil,
        sync_frame = 0,
        last_sync_load = -1,
    }

    local function enabled(wp)
        if type(is_enabled) ~= "function" then return false end
        local ok, v = pcall(is_enabled, wp)
        return ok and v == true
    end

    local function nodes_for(wp)
        if type(get_nodes) ~= "function" then return nil end
        local ok, list = pcall(get_nodes, wp)
        if not ok or type(list) ~= "table" or #list < 1 then return nil end
        return list
    end

    local function load_count()
        if type(read_load) ~= "function" then return 0 end
        local ok, n = pcall(read_load)
        if not ok then return 0 end
        n = tonumber(n) or 0
        if n < 0 then n = 0 end
        return n
    end

    local function resolve_joint(go, name)
        if not go or type(name) ~= "string" or name == "" then return nil end
        local tf = sc(go, "get_Transform")
        if not tf then return nil end
        local joint = sc(tf, "getJointByName", name)
        if managed_alive(joint) then return joint end
        return nil
    end

    local function read_scale(joint)
        if not managed_alive(joint) then return nil end
        local s = sc(joint, "get_LocalScale")
        if not s then
            local tf = sc(joint, "get_Transform")
            s = tf and sc(tf, "get_LocalScale")
        end
        if not s then return nil end
        return {
            x = tonumber(s.x) or 1.0,
            y = tonumber(s.y) or 1.0,
            z = tonumber(s.z) or 1.0,
        }
    end

    local function write_scale(joint, sx, sy, sz)
        if not managed_alive(joint) then return end
        local v = Vector3f.new(
            tonumber(sx) or 0.0,
            tonumber(sy) or 0.0,
            tonumber(sz) or 0.0)
        if not sc(joint, "set_LocalScale", v) then
            local tf = sc(joint, "get_Transform")
            if tf then sc(tf, "set_LocalScale", v) end
        end
    end

    local function apply_entry(entry, visible)
        if not entry or not managed_alive(entry.joint) then return end
        if visible then
            local sx = tonumber(entry.sx) or 1.0
            local sy = tonumber(entry.sy) or 1.0
            local sz = tonumber(entry.sz) or 1.0
            -- Rest scale may have been captured while already hidden (0).
            if (math.abs(sx) + math.abs(sy) + math.abs(sz)) < 1e-3 then
                sx, sy, sz = 1.0, 1.0, 1.0
            end
            write_scale(entry.joint, sx, sy, sz)
        else
            write_scale(entry.joint, 0.0, 0.0, 0.0)
        end
    end

    local function open_hide_names(wp)
        if type(get_open_hide) ~= "function" then return nil end
        local ok, list = pcall(get_open_hide, wp)
        if not ok or type(list) ~= "table" or #list < 1 then return nil end
        return list
    end

    local function ammo_busy()
        if type(is_ammo_busy) ~= "function" then return false end
        local ok, v = pcall(is_ammo_busy)
        return ok and v == true
    end

    local function capture_entry(go, nm, prior_list)
        local joint = resolve_joint(go, nm)
        if not managed_alive(joint) then return nil end
        local scv = read_scale(joint)
        local sx, sy, sz = 1.0, 1.0, 1.0
        if scv and (math.abs(scv.x) + math.abs(scv.y) + math.abs(scv.z)) > 1e-4 then
            sx, sy, sz = scv.x, scv.y, scv.z
        elseif type(prior_list) == "table" then
            for _, prev in ipairs(prior_list) do
                if prev.name == nm then
                    sx, sy, sz = prev.sx, prev.sy, prev.sz
                    break
                end
            end
        end
        return { name = nm, joint = joint, sx = sx, sy = sy, sz = sz }
    end

    local function clear_cache()
        cv.cache = nil
        cv.insert_slot = nil
        cv.last_sync_load = -1
    end

    function VIS.cache_joints(wp)
        wp = wp or current_wp()
        if not enabled(wp) then
            clear_cache()
            return false
        end
        local names = nodes_for(wp)
        if not names then
            clear_cache()
            return false
        end
        local go = get_weapon_go and get_weapon_go() or nil
        if not go then
            clear_cache()
            return false
        end
        local prior_nodes = cv.cache and cv.cache.nodes
        local prior_hide = cv.cache and cv.cache.open_hide
        local cached = { wp = wp, nodes = {}, open_hide = {} }
        for _, nm in ipairs(names) do
            if type(nm) == "string" and nm ~= "" then
                local entry = capture_entry(go, nm, prior_nodes)
                if entry then cached.nodes[#cached.nodes + 1] = entry end
            end
        end
        local hide_names = open_hide_names(wp)
        if hide_names then
            for _, nm in ipairs(hide_names) do
                if type(nm) == "string" and nm ~= "" then
                    local entry = capture_entry(go, nm, prior_hide)
                    if entry then cached.open_hide[#cached.open_hide + 1] = entry end
                end
            end
        end
        cv.cache = cached
        return #cached.nodes > 0
    end

    local function ensure_cached(wp)
        wp = wp or current_wp()
        if not enabled(wp) then return false end
        if cv.cache and cv.cache.wp == wp and cv.cache.nodes and #cv.cache.nodes > 0 then
            local first = cv.cache.nodes[1]
            if first and managed_alive(first.joint) then
                -- Refresh open_hide list if cfg changed without full rebuild.
                local want = open_hide_names(wp)
                local have = cv.cache.open_hide
                local want_n = want and #want or 0
                local have_n = have and #have or 0
                if want_n ~= have_n then
                    return VIS.cache_joints(wp) == true
                end
                return true
            end
        end
        return VIS.cache_joints(wp) == true
    end

    local function chamber_is_open()
        if type(is_chamber_open) ~= "function" then return false end
        local ok, v = pcall(is_chamber_open)
        return ok and v == true
    end

    local function sync_open_hide(wp)
        if not cv.cache or type(cv.cache.open_hide) ~= "table" then return end
        local open = chamber_is_open()
        local busy = ammo_busy()
        local ammo_nm = nil
        if type(get_ammo_joint_name) == "function" then
            pcall(function() ammo_nm = get_ammo_joint_name(wp) end)
        end
        if type(ammo_nm) ~= "string" or ammo_nm == "" then ammo_nm = nil end
        for _, entry in ipairs(cv.cache.open_hide) do
            local show = not open
            if open and busy then
                -- Grab/insert: keep the live ammo joint visible; leave other extras hidden.
                if ammo_nm then
                    show = (entry.name == ammo_nm)
                else
                    -- Fail-open if ammo joint name unresolved (never blank the hand shell).
                    show = true
                end
            end
            apply_entry(entry, show)
        end
    end

    function VIS.sync(wp, loaded_override, src)
        wp = wp or current_wp()
        if not enabled(wp) then return false end
        if not ensure_cached(wp) then return false end
        local nodes = cv.cache.nodes
        local loaded = tonumber(loaded_override)
        if loaded == nil then loaded = load_count() end
        if loaded < 0 then loaded = 0 end
        local skip = tonumber(cv.insert_slot)

        for i, entry in ipairs(nodes) do
            if skip and i == skip then
                apply_entry(entry, true)
            else
                apply_entry(entry, i <= loaded)
            end
        end
        cv.last_sync_load = loaded
        sync_open_hide(wp)
        return true
    end

    function VIS.next_slot(wp)
        wp = wp or current_wp()
        local names = nodes_for(wp)
        local max_slots = names and #names or 0
        if max_slots < 1 then return 1 end
        local loaded = load_count()
        if loaded >= max_slots then return max_slots end
        local slot = loaded + 1
        if slot < 1 then slot = 1 end
        if slot > max_slots then slot = max_slots end
        return slot
    end

    function VIS.get_seat_world(wp, slot)
        wp = wp or current_wp()
        slot = tonumber(slot) or VIS.next_slot(wp)
        if not ensure_cached(wp) then return nil, nil end
        local entry = cv.cache.nodes[slot]
        if not entry or not managed_alive(entry.joint) then return nil, nil end
        local pos = sc(entry.joint, "get_Position")
        local rot = sc(entry.joint, "get_Rotation")
        if not pos then
            local tf = sc(entry.joint, "get_Transform")
            pos = tf and sc(tf, "get_Position")
            rot = rot or (tf and sc(tf, "get_Rotation"))
        end
        if not pos then return nil, nil end
        return {
            x = tonumber(pos.x) or 0.0,
            y = tonumber(pos.y) or 0.0,
            z = tonumber(pos.z) or 0.0,
        }, rot
    end

    function VIS.get_seat_local_of_parent(wp, slot, parent_tf, world_to_local_fn)
        local wpos, wrot = VIS.get_seat_world(wp, slot)
        if not wpos or type(world_to_local_fn) ~= "function" then return nil, nil end
        local ok, local_pos, local_rot = pcall(world_to_local_fn, parent_tf, wpos, wrot)
        if not ok then return nil, nil end
        return local_pos, local_rot
    end

    function VIS.begin_insert(wp)
        wp = wp or current_wp()
        if not enabled(wp) then return nil end
        local slot = VIS.next_slot(wp)
        cv.insert_slot = slot
        VIS.sync(wp, nil, "begin_insert")
        return slot
    end

    function VIS.on_insert_done(wp)
        wp = wp or current_wp()
        cv.insert_slot = nil
        if not enabled(wp) then return false end
        return VIS.sync(wp, nil, "insert_done")
    end

    function VIS.on_fire(wp, load_after)
        wp = wp or current_wp()
        if not enabled(wp) then return false end
        return VIS.sync(wp, load_after, "on_fire")
    end

    function VIS.on_chamber_open(wp)
        wp = wp or current_wp()
        if not enabled(wp) then return false end
        return VIS.sync(wp, nil, "on_chamber_open")
    end

    function VIS.on_weapon_swapped(prev_wp, next_wp)
        clear_cache()
        if enabled(next_wp) then
            VIS.cache_joints(next_wp)
            VIS.sync(next_wp, nil, "weapon_swap")
        end
    end

    function VIS.clear(reason)
        clear_cache()
    end

    function VIS.is_slot_name(wp, name)
        if type(name) ~= "string" or name == "" then return false end
        local names = nodes_for(wp)
        if not names then return false end
        for _, nm in ipairs(names) do
            if nm == name then return true end
        end
        return false
    end

    function VIS.get_insert_slot()
        return tonumber(cv.insert_slot)
    end

    function VIS.active(wp)
        return enabled(wp) and nodes_for(wp) ~= nil
    end

    function VIS.on_late_update()
        local wp = current_wp()
        if not enabled(wp) then return end
        cv.sync_frame = (cv.sync_frame or 0) + 1
        -- While breech/chamber is open, re-hide every frame so native open
        -- anim cannot flash empty slot / extra meshes.
        local open = false
        if type(is_chamber_open) == "function" then
            pcall(function() open = is_chamber_open() == true end)
        end
        if not open and (cv.sync_frame % 5) ~= 0 then return end
        VIS.sync(wp, nil, open and "late_open" or "late_update")
    end

    function VIS.draw_ui(wp)
        wp = wp or current_wp()
        if type(wp) ~= "string" or wp == "" then
            imgui.text("(equip a weapon to edit chamber bullet slots)")
            return
        end
        local names = nodes_for(wp) or {}
        imgui.text(string.format(
            "Chamber slots (%d) — order = fill order; visible when i <= load",
            #names))
        imgui.text_colored(
            "Joint scale hide/show. Insert seats into next empty slot.",
            0xFFAAAAAA)

        -- Editable list as comma-separated string for simple binding.
        local joined = table.concat(names, ", ")
        local changed, text = imgui.input_text(
            "Slot joints (ordered)##chvis_nodes", joined, 256)
        if changed and type(text) == "string" then
            local out = {}
            for token in string.gmatch(text, "[^,%s]+") do
                out[#out + 1] = token
            end
            if type(deps.set_nodes) == "function" then
                pcall(deps.set_nodes, wp, out)
                mark_tuning_dirty()
                clear_cache()
                VIS.cache_joints(wp)
                VIS.sync(wp, nil, "ui_nodes")
            end
        end

        local hide = open_hide_names(wp) or {}
        local hide_joined = table.concat(hide, ", ")
        local c_hide, hide_text = imgui.input_text(
            "Hide while open (extras)##chvis_open_hide", hide_joined, 256)
        if c_hide and type(hide_text) == "string" then
            local out = {}
            for token in string.gmatch(hide_text, "[^,%s]+") do
                out[#out + 1] = token
            end
            if type(deps.set_open_hide) == "function" then
                pcall(deps.set_open_hide, wp, out)
                mark_tuning_dirty()
                clear_cache()
                VIS.cache_joints(wp)
                VIS.sync(wp, nil, "ui_open_hide")
            end
        end
        imgui.text_colored(
            "Extra breech/display joints (e.g. _04,_05): scale 0 while chamber open",
            0xFFAAAAAA)

        if imgui.button("Resync scales##chvis_sync") then
            clear_cache()
            VIS.cache_joints(wp)
            VIS.sync(wp, nil, "ui_resync")
        end
        imgui.same_line()
        if imgui.button("Scan joints##chvis_scan") then
            local go = get_weapon_go and get_weapon_go() or nil
            local scanned = {}
            if go and type(deps.scan_joints) == "function" then
                local ok, list = pcall(deps.scan_joints, go)
                if ok and type(list) == "table" then scanned = list end
            end
            imgui.text(string.format("Found %d joints (see log)", #scanned))
            for i = 1, math.min(#scanned, 24) do
                imgui.text(string.format("  [%d] %s", i, tostring(scanned[i])))
            end
        end

        local loaded = load_count()
        local next_s = VIS.next_slot(wp)
        imgui.text(string.format(
            "Live load=%d next_slot=%d insert_slot=%s cache=%s open_hide=%d",
            loaded, next_s,
            tostring(cv.insert_slot or "-"),
            tostring(cv.cache and #cv.cache.nodes or 0),
            tostring(cv.cache and cv.cache.open_hide and #cv.cache.open_hide or 0)))
    end

    function VIS.status()
        local wp = current_wp()
        return {
            wp = wp or "",
            enabled = enabled(wp),
            slots = nodes_for(wp) and #nodes_for(wp) or 0,
            loaded = load_count(),
            insert_slot = cv.insert_slot,
            cached = cv.cache and #cv.cache.nodes or 0,
        }
    end
end

--------------------------------------------------
-- Tube / shells_insertion: set_loadNum then reserve consume
--------------------------------------------------
function SHELL.init(deps)
    deps = deps or {}
    local LOG_TAG = "[re7_vr_reload]"
    local state = {
        last_status = "",
        last_weapon = "",
    }

    local managed_alive = deps.managed_alive
    if type(managed_alive) ~= "function" then
        managed_alive = function(obj)
            if obj == nil then return false end
            local ok, alive = pcall(function()
                if obj.get_address then
                    return obj:get_address() ~= 0
                end
                return true
            end)
            return ok and alive == true
        end
    end

    local read_system_string = deps.read_system_string
    if type(read_system_string) ~= "function" then
        read_system_string = function(v)
            if v == nil then return "" end
            if type(v) == "string" then return v end
            local s = nil
            pcall(function()
                if v.to_string then
                    s = v:to_string()
                elseif v.call then
                    s = v:call("ToString")
                end
            end)
            if type(s) == "string" then return s end
            return tostring(v)
        end
    end

    local get_player_gun = deps.get_player_gun
    local get_weapon_gun = deps.get_weapon_gun
    local get_inventory = deps.get_inventory
    local safe_consume = deps.safe_consume

    if type(get_player_gun) ~= "function" then
        local re8vr = rawget(_G, "re8vr")
        local function get_player_go()
            if re8vr and re8vr.player and managed_alive(re8vr.player) then
                return re8vr.player
            end
            local go = nil
            pcall(function()
                local inv_mgr = sdk.get_managed_singleton("app.InventoryManager")
                if inv_mgr then
                    go = inv_mgr:get_field("_PlayerObj")
                end
            end)
            if managed_alive(go) then return go end
            return nil
        end
        local function find_player_component(type_name)
            local player = get_player_go()
            if not player then return nil end
            local comp = nil
            pcall(function()
                local td = sdk.find_type_definition(type_name)
                if not td then return end
                local rt = td:get_runtime_type()
                if not rt then return end
                comp = player:call("getComponent(System.Type)", rt)
            end)
            if managed_alive(comp) then return comp end
            return nil
        end
        get_player_gun = function()
            local pg = find_player_component("app.PlayerGun")
            if pg then return pg end
            return find_player_component("app.CH8PlayerGun")
                or find_player_component("app.PlayerGunPl2001")
        end
    end

    if type(get_weapon_gun) ~= "function" then
        get_weapon_gun = function(player_gun)
            if not player_gun then return nil end
            local wg = nil
            pcall(function() wg = player_gun:get_field("WeaponGun") end)
            if managed_alive(wg) then return wg end
            return nil
        end
    end

    if type(get_inventory) ~= "function" then
        get_inventory = function(player_gun)
            if not player_gun then return nil end
            local inv = nil
            pcall(function() inv = player_gun:get_field("Inventory") end)
            if managed_alive(inv) then return inv end
            return nil
        end
    end

    if type(safe_consume) ~= "function" then
        safe_consume = function(inv, bullet_id, count)
            local left = math.floor(tonumber(count) or 0)
            if left <= 0 or not inv or type(bullet_id) ~= "string" or bullet_id == "" then
                return 0
            end
            local took = 0
            pcall(function()
                local list = inv:call("findItems(System.String, System.Boolean)", bullet_id, false)
                if not list then return end
                local n = 0
                pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
                for i = 0, n - 1 do
                    if left <= 0 then break end
                    local item = nil
                    pcall(function() item = list:call("get_Item", i) end)
                    if item then
                        local stack = 0
                        pcall(function() stack = tonumber(item:call("getStackNum")) or 0 end)
                        if stack > 0 then
                            local take = math.min(left, stack)
                            local new_stack = stack - take
                            pcall(function()
                                item:call("setStackNum(System.Int32)", new_stack)
                            end)
                            if new_stack <= 0 then
                                pcall(function()
                                    item:call("setDelayDestroyEnabled(System.Boolean)", true)
                                end)
                            end
                            left = left - take
                            took = took + take
                        end
                    end
                end
            end)
            return took
        end
    end

    local function read_weapon_name(wg)
        local name = ""
        pcall(function()
            local go = wg:call("get_GameObject")
            if go then
                name = read_system_string(go:call("get_Name")) or ""
            end
        end)
        return name
    end

    function SHELL.read_snapshot()
        local out = {
            ok = false,
            weapon = "",
            load = -1,
            max_load = -1,
            free = 0,
            reserve = 0,
            bullet_id = "",
            unlimited = false,
        }
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun(pg)
        local inv = pg and get_inventory(pg)
        if not wg or not inv then
            return out
        end
        out.ok = true
        out.weapon = read_weapon_name(wg)
        pcall(function() out.load = tonumber(wg:call("get_loadNum")) or -1 end)
        pcall(function() out.max_load = tonumber(wg:call("get_maxLoadNum")) or -1 end)
        if out.max_load < 0 then
            pcall(function() out.max_load = tonumber(wg:call("get_MaxLoadNum")) or -1 end)
        end
        pcall(function()
            out.bullet_id = read_system_string(wg:call("get_bulletItemDataID")) or ""
        end)
        pcall(function() out.unlimited = inv:call("hasUnlimitedAmmo") == true end)
        if out.bullet_id ~= "" then
            pcall(function()
                out.reserve = tonumber(
                    inv:call("getTotalStackNum(System.String, System.Boolean)",
                        out.bullet_id, false)) or 0
            end)
        end
        if out.reserve < 0 then out.reserve = 0 end
        local load_n = math.max(0, tonumber(out.load) or 0)
        local max_n = math.max(0, tonumber(out.max_load) or 0)
        out.free = math.max(0, max_n - load_n)
        out._pg = pg
        out._wg = wg
        out._inv = inv
        return out
    end

    function SHELL.last_status()
        return tostring(state.last_status or "")
    end

    function SHELL.add_shells(selected)
        local req = math.floor(tonumber(selected) or 0)
        if req <= 0 then
            state.last_status = "invalid request"
            return false
        end

        local snap = SHELL.read_snapshot()
        if not snap.ok then
            state.last_status = "No PlayerGun / WeaponGun / Inventory"
            return false
        end
        state.last_weapon = snap.weapon

        local free = tonumber(snap.free) or 0
        if free <= 0 then
            state.last_status = string.format(
                "tube full (%d/%d) — no write", snap.load, snap.max_load)
            return false
        end

        local want = math.min(req, free)
        if snap.unlimited ~= true then
            local reserve = tonumber(snap.reserve) or 0
            if reserve <= 0 then
                state.last_status = string.format(
                    "no reserve (bullet=%s) — no write", tostring(snap.bullet_id))
                return false
            end
            want = math.min(want, reserve)
        end

        if want <= 0 then
            state.last_status = "nothing to add — no write"
            return false
        end

        local load_before = math.max(0, tonumber(snap.load) or 0)
        local reserve_before = tonumber(snap.reserve) or 0
        local new_load = load_before + want

        local set_ok = false
        pcall(function()
            snap._wg:call("set_loadNum(System.Int32)", new_load)
            set_ok = true
        end)
        if not set_ok then
            state.last_status = "set_loadNum failed — no consume"
            return false
        end

        local consumed = 0
        if snap.unlimited ~= true then
            consumed = safe_consume(snap._inv, snap.bullet_id, want)
            if consumed < want then
                local rollback = load_before + consumed
                pcall(function()
                    snap._wg:call("set_loadNum(System.Int32)", rollback)
                end)
                state.last_status = string.format(
                    "partial consume %d/%d — rolled load to %d (was requesting %d of %d)",
                    consumed, want, rollback, want, req)
                return consumed > 0
            end
        else
            consumed = want
        end

        local after = SHELL.read_snapshot()
        local note = ""
        if want < req then
            if free < req and (snap.unlimited or (reserve_before >= free)) then
                note = " (tube limited)"
            else
                note = " (reserve limited)"
            end
        end
        state.last_status = string.format(
            "added %d of %d%s | load %d->%d | reserve %d->%s",
            want, req, note,
            load_before, tonumber(after.load) or new_load,
            reserve_before,
            snap.unlimited and "unlim" or tostring(tonumber(after.reserve) or (reserve_before - consumed)))
        return true
    end
end
    return M
end

-- ========== audio ==========
local function _load_audio()
-- RE7 VR manual reload — custom SFX via REAudio.dll (soft-fail if missing).
-- Canonical sound kinds; brief aliases (ammo_*/weapon_*) are accepted.

local M = {}

local SOUND_KINDS = {
    "mag_drop",
    "mag_floor",
    "mag_grab",
    "mag_insert",
    "slide_rack_pull",
    "slide_rack_release",
    "pump_fire",
    "dry_fire",
    "chamber_extract",
    "chamber_insert",
    "chamber_open",
    "chamber_close",
}

local KIND_ALIAS = {
    ammo_drop = "mag_drop",
    ammo_floor = "mag_floor",
    ammo_grab = "mag_grab",
    ammo_insert = "mag_insert",
    weapon_pull = "slide_rack_pull",
    weapon_push = "slide_rack_release",
    fire_blocked_mag_out = "dry_fire",
    extract = "chamber_extract",
    shell_extract = "chamber_extract",
    shell_insert = "chamber_insert",
    cylinder_open = "chamber_open",
    cylinder_close = "chamber_close",
}

local DEFAULT_SOUND_ENTRY = {
    mag_drop = "",
    mag_floor = "",
    mag_grab = "",
    mag_insert = "",
    slide_rack_pull = "",
    slide_rack_release = "",
    pump_fire = "",
    dry_fire = "",
    chamber_extract = "",
    chamber_insert = "",
    chamber_open = "",
    chamber_close = "",
}

-- Longer debounce for one-shot chamber events (B can flicker while held).
local KIND_DEBOUNCE_S = {
    chamber_open = 0.45,
    chamber_close = 0.45,
    chamber_extract = 0.25,
    chamber_insert = 0.25,
    dry_fire = 0.35,
}

local KIND_VOLUME_DEFAULT = 1.0
local KIND_VOLUME_MIN = 0.0
local KIND_VOLUME_MAX = 2.0
local DEBOUNCE_S = 0.10
local CACHE_TTL = 2.0
local PATH_SEP = "[\\\\/]"
local FOLDER_SUFFIX = "_media"

local CFG = nil
local get_weapon_go_name = nil
local weapon_display_name = nil
local mark_tuning_dirty = nil
local wp_copy = nil

local debounce = {}
local last_play = {
    kind = nil, wp = nil, file = nil, folder = nil, path = nil, ok = false, reason = nil,
}
local folder_map_cache = { t = 0.0, by_weapon = nil, disk_folders = nil }
local file_cache = { wp = nil, files = nil, t = 0.0 }
local folder_cache = { names = nil, t = 0.0 }
local ui = {
    edit_wp = nil,
    lock_selection = false,
    status = nil,
}
local clipboard = { source_wp = nil, entry = nil }

local function normalize_rel_path(rel)
    if type(rel) ~= "string" then return "" end
    return rel:gsub("\\", "/")
end

local function canonical_wp(wp)
    if type(wp) ~= "string" or wp == "" then return wp end
    return wp:gsub("_media$", "")
end

local function wp_from_folder_name(folder)
    if not folder then return nil end
    return folder:gsub("_media$", "")
end

local function folder_candidates_for_wp(wp)
    if not wp or wp == "" then return {} end
    local out = {}
    local seen = {}
    local function add(name)
        if name and name ~= "" and not seen[name] then
            seen[name] = true
            out[#out + 1] = name
        end
    end
    add(wp)
    if not wp:match("_media$") then
        add(wp .. FOLDER_SUFFIX)
    end
    if wp:match("_media$") then
        add(wp:gsub("_media$", ""))
    end
    return out
end

local function config_keys_for_wp(wp)
    local keys = {}
    local seen = {}
    local function add(key)
        if key and key ~= "" and not seen[key] then
            seen[key] = true
            keys[#keys + 1] = key
        end
    end
    local canon = canonical_wp(wp)
    add(canon)
    for _, candidate in ipairs(folder_candidates_for_wp(canon or wp)) do
        add(candidate)
    end
    return keys
end

local function deep_copy(tbl)
    if type(tbl) ~= "table" then return tbl end
    local out = {}
    for k, v in pairs(tbl) do
        out[k] = deep_copy(v)
    end
    return out
end

local function clamp_kind_volume(v)
    v = tonumber(v)
    if not v then return KIND_VOLUME_DEFAULT end
    if v < KIND_VOLUME_MIN then return KIND_VOLUME_MIN end
    if v > KIND_VOLUME_MAX then return KIND_VOLUME_MAX end
    return v
end

local function ensure_volume_by_kind(tbl)
    if type(tbl) ~= "table" then return end
    tbl.volume_by_kind = tbl.volume_by_kind or {}
end

local function get_kind_volume(tbl, kind)
    if type(tbl) ~= "table" or type(tbl.volume_by_kind) ~= "table" then
        return KIND_VOLUME_DEFAULT
    end
    return clamp_kind_volume(tbl.volume_by_kind[kind])
end

local function set_kind_volume(tbl, kind, value)
    if type(tbl) ~= "table" or not kind then return end
    ensure_volume_by_kind(tbl)
    tbl.volume_by_kind[kind] = clamp_kind_volume(value)
end

local function invalidate_folder_map_cache()
    folder_map_cache.by_weapon = nil
    folder_map_cache.disk_folders = nil
    folder_map_cache.t = 0.0
end

local function resolve_global_table(name)
    local v = rawget(_G, name)
    if v == nil then
        local ok, env = pcall(function() return _ENV end)
        if ok and type(env) == "table" then
            v = env[name]
        end
    end
    if type(v) == "table" then return v end
    return nil
end

local function audio_api()
    for _, name in ipairs({ "re_audio", "my_audio" }) do
        local api = resolve_global_table(name)
        if api ~= nil and type(api.play_path) == "function" then
            local usable = true
            if type(api.is_available) == "function" then
                local ok, avail = pcall(api.is_available)
                if ok and avail == false then usable = false end
            end
            if usable then return api end
        end
    end
    return nil
end

local function weapon_sfx_cfg()
    return CFG and CFG.weapon_sfx
end

local function ensure_weapon_sfx_defaults()
    if type(CFG) ~= "table" then return nil end
    local ws = CFG.weapon_sfx
    if type(ws) ~= "table" then
        ws = {
            enabled = true,
            master_volume = 1.0,
            spatial = true,
            default_fallback_wp = "",
            volume_by_kind = {},
            by_wp = {},
        }
        CFG.weapon_sfx = ws
    end
    if ws.enabled == nil then ws.enabled = true end
    ws.master_volume = tonumber(ws.master_volume) or 1.0
    if ws.spatial == nil then ws.spatial = true end
    if type(ws.default_fallback_wp) ~= "string" then ws.default_fallback_wp = "" end
    ws.by_wp = ws.by_wp or {}
    ensure_volume_by_kind(ws)
    return ws
end

local function sfx_enabled()
    local ws = ensure_weapon_sfx_defaults()
    return ws ~= nil and ws.enabled == true and audio_api() ~= nil
end

local function raw_entry(wp)
    local ws = weapon_sfx_cfg()
    if not ws or type(ws.by_wp) ~= "table" or not wp then return nil end
    return ws.by_wp[wp]
end

local function glob_rel_paths(pattern)
    if fs == nil or type(fs.glob) ~= "function" then return {} end
    local ok, results = pcall(fs.glob, pattern)
    if not ok or type(results) ~= "table" then return {} end
    local paths = {}
    for _, rel in pairs(results) do
        if type(rel) == "string" and rel ~= "" then
            paths[#paths + 1] = normalize_rel_path(rel)
        end
    end
    table.sort(paths)
    return paths
end

local function rebuild_folder_map()
    local now = os.clock()
    if folder_map_cache.by_weapon and (now - folder_map_cache.t) < CACHE_TTL then
        return folder_map_cache.by_weapon, folder_map_cache.disk_folders
    end
    local by_weapon = {}
    local disk_folders = {}
    local disk_seen = {}
    for _, rel in ipairs(glob_rel_paths("custom_sfx" .. PATH_SEP .. ".*\\.(ogg|wav)")) do
        local folder, subpath = rel:match("^custom_sfx/([^/]+)/(.+)$")
        if folder and subpath and folder ~= "common" then
            if not disk_seen[folder] then
                disk_seen[folder] = true
                disk_folders[#disk_folders + 1] = folder
            end
            by_weapon[folder] = by_weapon[folder] or {}
            by_weapon[folder][#by_weapon[folder] + 1] = subpath
        end
    end
    table.sort(disk_folders)
    for _, files in pairs(by_weapon) do
        table.sort(files)
    end
    folder_map_cache.by_weapon = by_weapon
    folder_map_cache.disk_folders = disk_folders
    folder_map_cache.t = now
    return by_weapon, disk_folders
end

local function resolve_sfx_folder(config_wp)
    if not config_wp or config_wp == "" then return nil end
    local canon = canonical_wp(config_wp)
    local entry = raw_entry(canon)
    if entry and type(entry.sfx_folder) == "string" and entry.sfx_folder ~= "" then
        return entry.sfx_folder
    end
    local by_weapon, disk_folders = rebuild_folder_map()
    for _, candidate in ipairs(folder_candidates_for_wp(canon)) do
        if by_weapon[candidate] ~= nil then return candidate end
    end
    for _, folder in ipairs(disk_folders) do
        if wp_from_folder_name(folder) == canon then return folder end
    end
    for _, candidate in ipairs(folder_candidates_for_wp(canon)) do
        if candidate:match("_media$") then return candidate end
    end
    return nil
end

local function ensure_sound_entry(wp)
    local ws = ensure_weapon_sfx_defaults()
    if not ws then return nil end
    wp = canonical_wp(wp or (get_weapon_go_name and get_weapon_go_name()) or nil)
    if not wp then return nil end
    ws.by_wp = ws.by_wp or {}
    local entry = ws.by_wp[wp]
    if not entry then
        entry = deep_copy(DEFAULT_SOUND_ENTRY)
        entry.fallback_wp = ""
        entry.sfx_folder = ""
        ws.by_wp[wp] = entry
    end
    if entry.fallback_wp == nil then entry.fallback_wp = "" end
    if entry.sfx_folder == nil then entry.sfx_folder = "" end
    for _, kind in ipairs(SOUND_KINDS) do
        if entry[kind] == nil then entry[kind] = "" end
    end
    ensure_volume_by_kind(ws)
    ensure_volume_by_kind(entry)
    local legacy_blocked = entry.fire_blocked_mag_out
    if type(legacy_blocked) == "string" and legacy_blocked ~= ""
        and (type(entry.dry_fire) ~= "string" or entry.dry_fire == "") then
        entry.dry_fire = legacy_blocked
    end
    return entry, wp
end

local function resolve_playback_folder(config_wp)
    local canon = canonical_wp(config_wp)
    if not canon or canon == "" then return nil end
    local folder = resolve_sfx_folder(canon)
    if folder then return folder end
    local entry = raw_entry(canon)
    local fb = entry and entry.fallback_wp or ""
    if fb ~= "" then
        folder = resolve_sfx_folder(fb)
        if folder then return folder end
    end
    local ws = weapon_sfx_cfg()
    local default_fb = ws and ws.default_fallback_wp or ""
    if default_fb ~= "" then
        folder = resolve_sfx_folder(default_fb)
        if folder then return folder end
    end
    return nil
end

local function assignment_from_keys(keys, kind)
    for _, key in ipairs(keys) do
        local entry = raw_entry(key)
        local filename = entry and entry[kind]
        if type(filename) == "string" and filename ~= "" then
            return filename, canonical_wp(key)
        end
    end
    return nil, nil
end

local function resolve_assignment(config_wp, kind)
    local canon = canonical_wp(config_wp)
    if not canon or not kind then return nil, nil end
    local filename, assignment_wp = assignment_from_keys(config_keys_for_wp(canon), kind)
    if filename then return filename, assignment_wp end
    local entry = raw_entry(canon)
    local fb = entry and entry.fallback_wp or ""
    if fb ~= "" then
        filename, assignment_wp = assignment_from_keys(config_keys_for_wp(fb), kind)
        if filename then return filename, assignment_wp end
    end
    local ws = weapon_sfx_cfg()
    local default_fb = ws and ws.default_fallback_wp or ""
    if default_fb ~= "" then
        filename, assignment_wp = assignment_from_keys(config_keys_for_wp(default_fb), kind)
        if filename then return filename, assignment_wp end
    end
    return nil, nil
end

local function resolve_kind_volume_multiplier(ws, config_wp, kind, opts)
    local entry = raw_entry(canonical_wp(config_wp))
    local mul = get_kind_volume(ws, kind) * get_kind_volume(entry, kind)
    local opts_vol = opts and tonumber(opts.volume)
    if opts_vol then
        mul = mul * clamp_kind_volume(opts_vol)
    end
    return mul
end

local function set_last_play(fields)
    last_play.kind = fields.kind
    last_play.wp = fields.wp
    last_play.file = fields.file
    last_play.folder = fields.folder
    last_play.path = fields.path
    last_play.ok = fields.ok == true
    last_play.reason = fields.reason
end

local function canonicalize_kind(kind)
    if type(kind) ~= "string" or kind == "" then return nil end
    return KIND_ALIAS[kind] or kind
end

local function vec3_from_vrmod(index)
    if vrmod == nil or type(vrmod.get_position) ~= "function" then return nil end
    local ok, v = pcall(vrmod.get_position, vrmod, index)
    if not ok or v == nil then return nil end
    if type(v) == "table" and v.x ~= nil then
        return { x = v.x, y = v.y, z = v.z }
    end
    -- Vector3f userdata often exposes .x/.y/.z
    local x, y, z = nil, nil, nil
    pcall(function() x = v.x; y = v.y; z = v.z end)
    if type(x) == "number" then
        return { x = x, y = y or 0, z = z or 0 }
    end
    return nil
end

function M.audio_api()
    return audio_api()
end

function M.get_last_play()
    return last_play
end

function M.get_sound_kinds()
    return SOUND_KINDS
end

function M.update_listener()
    if not sfx_enabled() then return end
    local ws = weapon_sfx_cfg()
    if not ws or ws.spatial ~= true then return end
    local api = audio_api()
    if api == nil or type(api.set_listener) ~= "function" then return end

    -- Throttle: listener does not need every-frame updates (perf).
    local now = os.clock()
    if (now - (M._listen_t or 0)) < 0.10 then
        return
    end
    M._listen_t = now

    local hmd_pos = vec3_from_vrmod(0)
    if hmd_pos == nil then return end
    -- Keep a stable default forward/up. vrmod get_rotation is typically a
    -- quaternion; treating xyz as a direction breaks miniaudio spatialization.
    local forward = { x = 0.0, y = 0.0, z = 1.0 }
    local up = { x = 0.0, y = 1.0, z = 0.0 }
    pcall(api.set_listener, {
        pos = hmd_pos,
        forward = forward,
        up = up,
    })
end

function M.play(kind, opts)
    kind = canonicalize_kind(kind)
    if not kind then
        set_last_play({ kind = nil, wp = nil, file = nil, folder = nil, path = nil, ok = false, reason = "invalid" })
        return false
    end
    if not sfx_enabled() then
        set_last_play({ kind = kind, wp = nil, file = nil, folder = nil, path = nil, ok = false, reason = "disabled" })
        return false
    end

    local t = os.clock()
    local debounce_s = KIND_DEBOUNCE_S[kind] or DEBOUNCE_S
    if debounce[kind] and (t - debounce[kind]) < debounce_s then
        set_last_play({ kind = kind, wp = nil, file = nil, folder = nil, path = nil, ok = false, reason = "debounced" })
        return false
    end
    debounce[kind] = t

    local config_wp = canonical_wp((opts and opts.wp) or (get_weapon_go_name and get_weapon_go_name()))
    if not config_wp then
        set_last_play({ kind = kind, wp = nil, file = nil, folder = nil, path = nil, ok = false, reason = "no_weapon" })
        return false
    end

    ensure_sound_entry(config_wp)

    local filename, assignment_wp = resolve_assignment(config_wp, kind)
    if type(filename) ~= "string" or filename == "" then
        set_last_play({
            kind = kind, wp = config_wp, file = nil, folder = nil, path = nil,
            ok = false, reason = "no_assignment",
        })
        return false
    end

    local playback_folder = resolve_playback_folder(assignment_wp or config_wp)
    if not playback_folder or playback_folder == "" then
        set_last_play({
            kind = kind, wp = config_wp, file = filename, folder = nil, path = nil,
            ok = false, reason = "no_file",
        })
        return false
    end

    local ws = weapon_sfx_cfg()
    local api = audio_api()
    local master = tonumber(ws.master_volume) or 1.0
    if master < 0.0 then master = 0.0 elseif master > 1.0 then master = 1.0 end
    local kind_mul = resolve_kind_volume_multiplier(ws, config_wp, kind, opts)
    local play_opts = {
        volume = master * kind_mul,
        spatial = ws.spatial == true,
    }
    -- Spatial must use VR tracking space (controller/HMD).
    -- Game joint world poses (e.g. mag y≈-15) are a different coordinate space
    -- and make miniaudio attenuate events to near-silence.
    if play_opts.spatial then
        local hmd = vec3_from_vrmod(0)
        local ctrl = vec3_from_vrmod(1)
        local pos = ctrl or hmd
        if pos ~= nil then
            play_opts.pos = pos
        end
    end

    local play_path_str
    if filename:match("^common/") then
        play_path_str = filename
    else
        play_path_str = playback_folder .. "/" .. filename
    end

    local ok, result = pcall(api.play_path, play_path_str, play_opts)
    local played = ok and result == true
    set_last_play({
        kind = kind,
        wp = config_wp,
        file = filename,
        folder = playback_folder,
        path = play_path_str,
        ok = played,
        reason = played and "ok" or "api_error",
    })
    return played
end

local function glob_basenames(pattern)
    local files = {}
    for _, rel in ipairs(glob_rel_paths(pattern)) do
        local name = rel:match("([^/]+)$")
        if name and name ~= "" then
            files[#files + 1] = name
        end
    end
    table.sort(files)
    return files
end

local function scan_files_for_folder(folder)
    if not folder or folder == "" then return {} end
    local now = os.clock()
    local cache_key = "folder:" .. folder
    if file_cache.wp == cache_key and file_cache.files and (now - file_cache.t) < CACHE_TTL then
        return file_cache.files
    end
    local by_weapon = rebuild_folder_map()
    local files = {}
    if by_weapon[folder] then
        for _, subpath in ipairs(by_weapon[folder]) do
            files[#files + 1] = subpath
        end
    end
    file_cache.wp = cache_key
    file_cache.files = files
    file_cache.t = now
    return files
end

local function discover_weapon_folders()
    local now = os.clock()
    if folder_cache.names and (now - folder_cache.t) < CACHE_TTL then
        return folder_cache.names
    end
    local seen = {}
    local names = {}
    local function add_wp(wp)
        wp = canonical_wp(wp)
        if wp and wp ~= "" and not seen[wp] then
            seen[wp] = true
            names[#names + 1] = wp
        end
    end
    local _, disk_folders = rebuild_folder_map()
    for _, folder in ipairs(disk_folders) do
        add_wp(wp_from_folder_name(folder))
    end
    local ws = weapon_sfx_cfg()
    if ws and type(ws.by_wp) == "table" then
        for wp in pairs(ws.by_wp) do
            add_wp(wp)
        end
    end
    table.sort(names)
    folder_cache.names = names
    folder_cache.t = now
    return names
end

local function count_assigned(entry)
    if not entry then return 0 end
    local n = 0
    for _, kind in ipairs(SOUND_KINDS) do
        if type(entry[kind]) == "string" and entry[kind] ~= "" then
            n = n + 1
        end
    end
    return n
end

local function sync_edit_wp_to_current()
    if ui.lock_selection then return end
    local wp = get_weapon_go_name and get_weapon_go_name()
    if wp then
        ui.edit_wp = canonical_wp(wp)
    end
end

local function collect_edit_wp_names()
    local seen = {}
    local names = {}
    local function add(wp)
        wp = canonical_wp(wp)
        if wp and wp ~= "" and not seen[wp] then
            seen[wp] = true
            names[#names + 1] = wp
        end
    end
    add(get_weapon_go_name and get_weapon_go_name())
    local ws = weapon_sfx_cfg()
    if ws and type(ws.by_wp) == "table" then
        for wp in pairs(ws.by_wp) do
            add(wp)
        end
    end
    for _, wp in ipairs(discover_weapon_folders()) do
        add(wp)
    end
    table.sort(names)
    return names
end

local function combo_index_for_value(values, value)
    for i, v in ipairs(values) do
        if v == value then return i end
    end
    return 1
end

local function build_file_combo_list(config_wp)
    local folder = resolve_playback_folder(config_wp)
    local files = folder and scan_files_for_folder(folder) or {}
    local common = glob_basenames("custom_sfx" .. PATH_SEP .. "common" .. PATH_SEP .. "[^" .. PATH_SEP .. "]+\\.(ogg|wav)")
    local seen = {}
    local out = { "(none)" }
    for _, f in ipairs(files) do
        if not seen[f] then
            seen[f] = true
            out[#out + 1] = f
        end
    end
    for _, f in ipairs(common) do
        local key = "common/" .. f
        if not seen[key] then
            seen[key] = true
            out[#out + 1] = key
        end
    end
    return out
end

local function wp_label(wp)
    if weapon_display_name then
        local ok, name = pcall(weapon_display_name, wp)
        if ok and type(name) == "string" and name ~= "" then return name end
    end
    return tostring(wp or "?")
end

function M.draw_ui(changed)
    if not imgui then return changed end
    local ws = ensure_weapon_sfx_defaults()
    if not ws then return changed end

    sync_edit_wp_to_current()

    local ch = changed == true
    if not imgui.tree_node("Reload SFX (REAudio)") then
        return ch
    end
    if wp_copy and wp_copy.draw_row then
        pcall(function() wp_copy.draw_row("sfx") end)
    end

    local plugin_ok = audio_api() ~= nil
    if not plugin_ok then
        imgui.text_colored(
            "REAudio not active — put REAudio.dll in reframework/plugins/",
            0xFF8888FF)
        imgui.text("Restart the game after copying the DLL.")
    end

    local c_en, v_en = imgui.checkbox("Enabled##reload_sfx", ws.enabled == true)
    if c_en then
        ws.enabled = v_en == true
        ch = true
    end
    imgui.same_line()
    local vol = tonumber(ws.master_volume) or 1.0
    local cv, nv = imgui.drag_float("Master volume##reload_sfx_vol", vol, 0.01, 0.0, 1.0, "%.2f")
    if cv then
        ws.master_volume = nv
        ch = true
        local api = audio_api()
        if api and type(api.set_master_volume) == "function" then
            pcall(api.set_master_volume, nv)
        end
    end
    imgui.same_line()
    local c_sp, v_sp = imgui.checkbox("Spatial##reload_sfx_spatial", ws.spatial == true)
    if c_sp then
        ws.spatial = v_sp == true
        ch = true
    end

    ensure_volume_by_kind(ws)
    if imgui.tree_node("Global action volumes##reload_sfx_global_vol") then
        imgui.text("Multiplies master volume for every weapon (1.0 = unchanged).")
        for _, kind in ipairs(SOUND_KINDS) do
            local cur = get_kind_volume(ws, kind)
            imgui.text(kind)
            imgui.same_line()
            local cgv, ngv = imgui.drag_float(
                "Vol##reload_sfx_gvol_" .. kind,
                cur, 0.01, KIND_VOLUME_MIN, KIND_VOLUME_MAX, "%.2f")
            if cgv then
                set_kind_volume(ws, kind, ngv)
                ch = true
            end
        end
        imgui.tree_pop()
    end

    imgui.separator()
    local current_wp = get_weapon_go_name and get_weapon_go_name()
    local current_canon = canonical_wp(current_wp)
    imgui.text(string.format("Equipped weapon: %s", current_canon or "none"))

    if not ui.edit_wp then
        ui.edit_wp = current_canon or "default"
    end

    local c_lock, v_lock = imgui.checkbox("Lock selection##reload_sfx_lock", ui.lock_selection == true)
    if c_lock then
        ui.lock_selection = v_lock == true
        if not ui.lock_selection then
            sync_edit_wp_to_current()
        end
    end

    local wp_names = collect_edit_wp_names()
    if #wp_names == 0 then
        wp_names = { ui.edit_wp or "default" }
    end
    do
        local wp_labels = {}
        for i, wp in ipairs(wp_names) do
            wp_labels[i] = wp_label(wp)
        end
        local cur_idx = combo_index_for_value(wp_names, ui.edit_wp)
        local cwp, idx = imgui.combo("Edit weapon##reload_sfx_wp", cur_idx, wp_labels)
        if cwp then
            ui.edit_wp = wp_names[idx]
            ui.lock_selection = true
        end
    end

    local edit_wp = canonical_wp(ui.edit_wp)
    ui.edit_wp = edit_wp
    local entry = ensure_sound_entry(edit_wp)
    if not entry then
        imgui.text_colored("No weapon equipped — equip a gun to create SFX entries.", 0xFFFFCC88)
        imgui.tree_pop()
        if mark_tuning_dirty and ch then mark_tuning_dirty() end
        return ch
    end

    local resolved_folder = resolve_playback_folder(edit_wp)
    local file_count = resolved_folder and #scan_files_for_folder(resolved_folder) or 0
    local assigned_count = count_assigned(entry)

    local _, disk_folders = rebuild_folder_map()
    local folder_labels = { "(auto)" }
    for _, folder in ipairs(disk_folders) do
        folder_labels[#folder_labels + 1] = folder
    end
    local folder_override = entry.sfx_folder or ""
    local folder_idx = 1
    if folder_override ~= "" then
        folder_idx = combo_index_for_value(folder_labels, folder_override)
        if folder_idx == 1 then
            folder_labels[#folder_labels + 1] = folder_override
            folder_idx = #folder_labels
        end
    end
    local cfo, foi = imgui.combo("Sound folder##reload_sfx_folder_" .. tostring(edit_wp), folder_idx, folder_labels)
    if cfo then
        entry.sfx_folder = (foi == 1) and "" or folder_labels[foi]
        ch = true
        invalidate_folder_map_cache()
        file_cache.wp = nil
    end

    if resolved_folder then
        if file_count > 0 then
            imgui.text_colored(string.format(
                "%d/%d assigned | folder: %s (%d files)",
                assigned_count, #SOUND_KINDS, resolved_folder, file_count), 0xFF88FF88)
        else
            imgui.text_colored(string.format(
                "%d/%d assigned | folder: %s (empty)",
                assigned_count, #SOUND_KINDS, resolved_folder), 0xFFFFCC88)
        end
    else
        imgui.text_colored(
            string.format("%d/%d assigned | no folder — pick Sound folder or add custom_sfx/<wp>/",
                assigned_count, #SOUND_KINDS),
            0xFFFF8888)
    end

    local fallback_ids = { "" }
    local fallback_labels = { "(use global default)" }
    for _, wp in ipairs(wp_names) do
        fallback_ids[#fallback_ids + 1] = wp
        fallback_labels[#fallback_labels + 1] = wp_label(wp)
    end
    local fb_val = entry.fallback_wp or ""
    local fb_idx = 1
    if fb_val ~= "" then
        fb_idx = combo_index_for_value(fallback_ids, fb_val)
        if fb_idx == 1 and fb_val ~= fallback_ids[1] then
            fallback_ids[#fallback_ids + 1] = fb_val
            fallback_labels[#fallback_labels + 1] = wp_label(fb_val)
            fb_idx = #fallback_ids
        end
    end
    local cfb, fbi = imgui.combo("Per-weapon fallback##reload_sfx_fb_" .. tostring(edit_wp), fb_idx, fallback_labels)
    if cfb then
        entry.fallback_wp = (fbi == 1) and "" or canonical_wp(fallback_ids[fbi])
        ch = true
    end

    local default_fb = ws.default_fallback_wp or ""
    local cdfb, ndfb = imgui.input_text("Global fallback wp##reload_sfx_gfb", default_fb)
    if cdfb then
        ws.default_fallback_wp = canonical_wp(ndfb) or ""
        ch = true
    end

    imgui.text(string.format("Last play: %s | %s | ok=%s (%s)",
        tostring(last_play.kind or "—"),
        tostring(last_play.path or last_play.file or "—"),
        tostring(last_play.ok),
        tostring(last_play.reason or "—")))

    imgui.separator()
    imgui.text("Per-action file + volume (1.0 = unchanged).")
    local combo_files = build_file_combo_list(edit_wp)
    ensure_volume_by_kind(entry)
    for _, kind in ipairs(SOUND_KINDS) do
        local cur_file = entry[kind] or ""
        imgui.text(kind)
        local labels = combo_files
        local file_idx = 1
        if cur_file ~= "" then
            file_idx = combo_index_for_value(labels, cur_file)
            if file_idx == 1 then
                labels = { "(none)", cur_file }
                for i = 2, #combo_files do
                    labels[#labels + 1] = combo_files[i]
                end
                file_idx = 2
            end
        end
        imgui.set_next_item_width(-1)
        local cf, fi = imgui.combo("File##reload_sfx_file_" .. tostring(edit_wp) .. "_" .. kind, file_idx, labels)
        if cf then
            local picked = labels[fi]
            entry[kind] = (picked == "(none)" or picked == nil) and "" or picked
            ch = true
        end
        imgui.set_next_item_width(90)
        local kind_vol = get_kind_volume(entry, kind)
        local ckv, nkv = imgui.drag_float(
            "Vol##reload_sfx_vol_" .. tostring(edit_wp) .. "_" .. kind,
            kind_vol, 0.01, KIND_VOLUME_MIN, KIND_VOLUME_MAX, "%.2f")
        if ckv then
            set_kind_volume(entry, kind, nkv)
            ch = true
        end
        imgui.same_line()
        if imgui.button("Test##reload_sfx_test_" .. kind) then
            M.play(kind, { wp = edit_wp })
        end
        imgui.same_line()
        if imgui.button("Clear##reload_sfx_clear_" .. kind) then
            entry[kind] = ""
            ch = true
        end
        imgui.spacing()
    end

    if imgui.tree_node("Advanced##reload_sfx_adv") then
        local api = audio_api()
        if plugin_ok and api and type(api.get_base_path) == "function" then
            local ok, base = pcall(api.get_base_path)
            if ok and base then
                imgui.text(string.format("REAudio base: %s", tostring(base)))
            end
        end
        if fs == nil or type(fs.glob) ~= "function" then
            imgui.text_colored("fs.glob unavailable — file picker may be empty", 0xFF8888FF)
        end
        imgui.text(string.format("Editing: %s | playback folder: %s",
            tostring(edit_wp), tostring(resolved_folder or "none")))
        if #disk_folders > 0 then
            imgui.text("Folders with audio on disk:")
            for i = 1, math.min(#disk_folders, 12) do
                imgui.text("  " .. disk_folders[i])
            end
            if #disk_folders > 12 then
                imgui.text(string.format("  ... and %d more", #disk_folders - 12))
            end
        else
            imgui.text("No custom_sfx folders found yet.")
            imgui.text("Add WAV/OGG under reframework/data/custom_sfx/<weapon>/")
        end
        if imgui.button("Refresh file list##reload_sfx_refresh") then
            file_cache.wp = nil
            folder_cache.names = nil
            invalidate_folder_map_cache()
            ui.status = "File list refreshed"
        end
        imgui.same_line()
        if imgui.button("Copy assignments##reload_sfx_copy") then
            clipboard.source_wp = edit_wp
            clipboard.entry = deep_copy(entry)
            ui.status = "Copied SFX from " .. tostring(edit_wp)
        end
        imgui.same_line()
        if imgui.button("Paste assignments##reload_sfx_paste") and clipboard.entry then
            for _, kind in ipairs(SOUND_KINDS) do
                if clipboard.entry[kind] ~= nil then
                    entry[kind] = clipboard.entry[kind]
                end
            end
            if type(clipboard.entry.volume_by_kind) == "table" then
                entry.volume_by_kind = deep_copy(clipboard.entry.volume_by_kind)
            end
            if clipboard.entry.fallback_wp ~= nil then
                entry.fallback_wp = clipboard.entry.fallback_wp
            end
            if clipboard.entry.sfx_folder ~= nil then
                entry.sfx_folder = clipboard.entry.sfx_folder
            end
            ui.status = "Pasted SFX from " .. tostring(clipboard.source_wp)
            ch = true
        end
        if ui.status then
            imgui.text_colored(ui.status, 0xFF88FF88)
        end
        imgui.tree_pop()
    end

    if mark_tuning_dirty and ch then
        mark_tuning_dirty()
    end
    imgui.tree_pop()
    return ch
end

function M.init(deps)
    deps = deps or {}
    CFG = deps.CFG
    get_weapon_go_name = deps.get_weapon_go_name
    weapon_display_name = deps.weapon_display_name
    mark_tuning_dirty = deps.mark_tuning_dirty
    wp_copy = deps.wp_copy
    ensure_weapon_sfx_defaults()
    folder_map_cache.by_weapon = nil
    folder_map_cache.disk_folders = nil
    folder_map_cache.t = 0.0
    sync_edit_wp_to_current()
end
    return M
end

-- ========== wp_copy ==========
local function _load_wp_copy()
-- Per-weapon tune clipboard for RE7 VR manual reload.
-- Copy ALL or one section from the equipped weapon, switch guns, paste.
-- Soft-required by the manual reload hub (local-count isolation).

local M = {}

local CFG = nil
local get_weapon_name = nil
local save_tuning = nil
local save_user = nil

local clipboard = {
    source_wp = nil,
    sections = nil, -- map section_id -> deep-copied value
    mode = nil,     -- "all" | "section"
}

local status = ""
local status_t = 0.0

local SLIDE_BY_WP_KEYS = {
    "slide_node_by_wp",
    "slide_dock_by_wp",
    "slide_dock_back_by_wp",
    "back_dock_enabled_by_wp",
    "slide_ik_twist_by_wp",
    "requires_rack_by_wp",
    "slide_bind_by_wp",
    "dock_dist_by_wp",
    "pull_dist_by_wp",
    "push_dist_by_wp",
    "undock_dist_by_wp",
}

local LHP_CTX = {
    ammo_hold = "ammo_hold",
    ammo_insert = "ammo_insert",
    slide_rack = "slide_rack",
    slide_rack_back = "slide_rack_back",
}

local function deep_copy(v, depth)
    depth = depth or 0
    if depth > 24 then return nil end
    if type(v) ~= "table" then return v end
    local out = {}
    for k, val in pairs(v) do
        out[k] = deep_copy(val, depth + 1)
    end
    return out
end

local function set_status(msg)
    status = tostring(msg or "")
    status_t = os.clock()
end

local function resolve_wp(wp)
    if type(wp) == "string" and wp ~= "" then return wp end
    if get_weapon_name then
        local n = get_weapon_name()
        if type(n) == "string" and n ~= "" then return n end
    end
    return nil
end

local function read_lhp_wp(wp, ctx_key)
    local lhp = CFG and CFG.left_hand_pose
    if type(lhp) ~= "table" then return nil end
    local ctx = lhp[ctx_key]
    if type(ctx) ~= "table" or type(ctx.by_wp) ~= "table" then return nil end
    local e = ctx.by_wp[wp]
    if e == nil then return nil end
    return deep_copy(e)
end

local function write_lhp_wp(wp, ctx_key, val)
    CFG.left_hand_pose = CFG.left_hand_pose or {}
    local lhp = CFG.left_hand_pose
    lhp[ctx_key] = lhp[ctx_key] or { apply_enabled = true, pose = {} }
    local ctx = lhp[ctx_key]
    ctx.by_wp = ctx.by_wp or {}
    if val == nil then
        ctx.by_wp[wp] = nil
    else
        ctx.by_wp[wp] = deep_copy(val)
    end
end

local function read_lhp_all(wp)
    local out = {}
    local any = false
    for _, key in pairs(LHP_CTX) do
        local e = read_lhp_wp(wp, key)
        if e ~= nil then
            out[key] = e
            any = true
        end
    end
    if not any then return nil end
    return out
end

local function write_lhp_all(wp, val)
    if type(val) ~= "table" then return end
    for _, key in pairs(LHP_CTX) do
        if val[key] ~= nil then
            write_lhp_wp(wp, key, val[key])
        end
    end
end

local function read_ammo_hold(wp)
    local root = CFG and CFG.mag_hand_hold
    if type(root) ~= "table" or type(root.by_wp) ~= "table" then return nil end
    local e = root.by_wp[wp]
    if e == nil then return nil end
    return deep_copy(e)
end

local function write_ammo_hold(wp, val)
    CFG.mag_hand_hold = CFG.mag_hand_hold or {
        ox = 0.0, oy = -0.03, oz = 0.05,
        yaw = 0.0, pitch = 0.0, roll = 0.0,
    }
    CFG.mag_hand_hold.by_wp = CFG.mag_hand_hold.by_wp or {}
    if val == nil then
        CFG.mag_hand_hold.by_wp[wp] = nil
    else
        CFG.mag_hand_hold.by_wp[wp] = deep_copy(val)
    end
end

local function read_ammo_insert_hold(wp)
    local root = CFG and CFG.mag_insert_hold
    if type(root) ~= "table" or type(root.by_wp) ~= "table" then return nil end
    local e = root.by_wp[wp]
    if e == nil then return nil end
    return deep_copy(e)
end

local function write_ammo_insert_hold(wp, val)
    CFG.mag_insert_hold = CFG.mag_insert_hold or { by_wp = {} }
    CFG.mag_insert_hold.by_wp = CFG.mag_insert_hold.by_wp or {}
    if val == nil then
        CFG.mag_insert_hold.by_wp[wp] = nil
    else
        CFG.mag_insert_hold.by_wp[wp] = deep_copy(val)
    end
end

local function read_ammo_joint(wp)
    local md = CFG and CFG.ammo_drop
    if type(md) ~= "table" or type(md.ammo_joint_by_wp) ~= "table" then return nil end
    local n = md.ammo_joint_by_wp[wp]
    if type(n) ~= "string" or n == "" then return nil end
    return n
end

local function write_ammo_joint(wp, val)
    CFG.ammo_drop = CFG.ammo_drop or {}
    CFG.ammo_drop.ammo_joint_by_wp = CFG.ammo_drop.ammo_joint_by_wp or {}
    if type(val) == "string" and val ~= "" then
        CFG.ammo_drop.ammo_joint_by_wp[wp] = val
        CFG.ammo_drop.ammo_joint_name = val
    else
        CFG.ammo_drop.ammo_joint_by_wp[wp] = nil
    end
end

local function read_mag_exit(wp)
    local by = CFG and CFG.mag_exit_by_wp
    if type(by) ~= "table" or type(by[wp]) ~= "table" then return nil end
    return deep_copy(by[wp])
end

local function write_mag_exit(wp, val)
    CFG.mag_exit_by_wp = CFG.mag_exit_by_wp or {}
    if val == nil then
        CFG.mag_exit_by_wp[wp] = nil
    else
        CFG.mag_exit_by_wp[wp] = deep_copy(val)
    end
end

local function read_mag_dock(wp)
    local by = CFG and CFG.mag_dock_by_wp
    if type(by) ~= "table" then return nil end
    local v = by[wp]
    if type(v) ~= "number" then return nil end
    return v
end

local function write_mag_dock(wp, val)
    CFG.mag_dock_by_wp = CFG.mag_dock_by_wp or {}
    if type(val) == "number" then
        CFG.mag_dock_by_wp[wp] = val
    else
        CFG.mag_dock_by_wp[wp] = nil
    end
end

local function read_slide_all(wp)
    local s = CFG and CFG.slide_dock
    if type(s) ~= "table" then return nil end
    local out = {}
    local any = false
    for _, key in ipairs(SLIDE_BY_WP_KEYS) do
        local map = s[key]
        if type(map) == "table" and map[wp] ~= nil then
            out[key] = deep_copy(map[wp])
            any = true
        end
    end
    if not any then return nil end
    return out
end

local function write_slide_all(wp, val)
    if type(val) ~= "table" then return end
    CFG.slide_dock = CFG.slide_dock or {}
    local s = CFG.slide_dock
    for _, key in ipairs(SLIDE_BY_WP_KEYS) do
        if val[key] ~= nil then
            s[key] = s[key] or {}
            s[key][wp] = deep_copy(val[key])
        end
    end
end

local function read_chamber(wp)
    local c = CFG and CFG.chamber
    if type(c) ~= "table" then return nil end
    local out = {}
    local any = false
    if type(c.joint_by_wp) == "table" and c.joint_by_wp[wp] ~= nil then
        out.joint = deep_copy(c.joint_by_wp[wp])
        any = true
    end
    if type(c.open_bind_by_wp) == "table" and type(c.open_bind_by_wp[wp]) == "table" then
        out.open_bind = deep_copy(c.open_bind_by_wp[wp])
        any = true
    end
    if type(c.close_gesture_by_wp) == "table" and type(c.close_gesture_by_wp[wp]) == "table" then
        out.close_gesture = deep_copy(c.close_gesture_by_wp[wp])
        any = true
    end
    if not any then return nil end
    return out
end

local function write_chamber(wp, val)
    if type(val) ~= "table" then return end
    CFG.chamber = CFG.chamber or {}
    local c = CFG.chamber
    if val.joint ~= nil then
        c.joint_by_wp = c.joint_by_wp or {}
        c.joint_by_wp[wp] = deep_copy(val.joint)
    end
    if val.open_bind ~= nil then
        c.open_bind_by_wp = c.open_bind_by_wp or {}
        c.open_bind_by_wp[wp] = deep_copy(val.open_bind)
    end
    if val.close_gesture ~= nil then
        c.close_gesture_by_wp = c.close_gesture_by_wp or {}
        c.close_gesture_by_wp[wp] = deep_copy(val.close_gesture)
    end
end

local function read_chamber_vis(wp)
    local root = CFG and CFG.chamber_vis
    if type(root) ~= "table" then return nil end
    local out = {}
    local any = false
    if type(root.nodes_by_wp) == "table" and type(root.nodes_by_wp[wp]) == "table"
        and #root.nodes_by_wp[wp] > 0 then
        out.nodes = deep_copy(root.nodes_by_wp[wp])
        any = true
    end
    if type(root.open_hide_by_wp) == "table" and type(root.open_hide_by_wp[wp]) == "table"
        and #root.open_hide_by_wp[wp] > 0 then
        out.open_hide = deep_copy(root.open_hide_by_wp[wp])
        any = true
    end
    if not any then return nil end
    return out
end

local function write_chamber_vis(wp, val)
    CFG.chamber_vis = CFG.chamber_vis or { nodes_by_wp = {}, open_hide_by_wp = {} }
    CFG.chamber_vis.nodes_by_wp = CFG.chamber_vis.nodes_by_wp or {}
    CFG.chamber_vis.open_hide_by_wp = CFG.chamber_vis.open_hide_by_wp or {}
    if val == nil then
        CFG.chamber_vis.nodes_by_wp[wp] = nil
        CFG.chamber_vis.open_hide_by_wp[wp] = nil
        return
    end
    -- Accept plain array as nodes list.
    local nodes = nil
    local hide = nil
    if type(val) == "table" then
        if type(val.nodes) == "table" then
            nodes = val.nodes
        elseif val[1] ~= nil then
            nodes = val
        end
        if type(val.open_hide) == "table" then hide = val.open_hide end
    end
    local function store(map, list)
        if type(list) ~= "table" then
            map[wp] = nil
            return
        end
        local out = {}
        for _, nm in ipairs(list) do
            if type(nm) == "string" and nm ~= "" then out[#out + 1] = nm end
        end
        if #out < 1 then map[wp] = nil else map[wp] = out end
    end
    if nodes ~= nil then store(CFG.chamber_vis.nodes_by_wp, nodes) end
    if hide ~= nil then store(CFG.chamber_vis.open_hide_by_wp, hide) end
end

local function read_weapon_cfg(wp)
    local by = CFG and CFG.weapon_cfg
    if type(by) ~= "table" or type(by[wp]) ~= "table" then return nil end
    return deep_copy(by[wp])
end

local function write_weapon_cfg(wp, val)
    CFG.weapon_cfg = CFG.weapon_cfg or {}
    if val == nil then
        CFG.weapon_cfg[wp] = nil
        return
    end
    if type(val) ~= "table" then return end
    local e = CFG.weapon_cfg[wp] or {}
    -- Accept weapon_cfg and older combat keys.
    if val.manual_reload ~= nil then
        e.manual_reload = val.manual_reload == true
    elseif val.block_try_reload ~= nil then
        e.manual_reload = val.block_try_reload == true
    end
    if val.ammo_type_vr ~= nil then e.ammo_type_vr = val.ammo_type_vr == true end
    if val.mag_reload ~= nil then e.mag_reload = val.mag_reload == true end
    if val.needs_pump ~= nil then
        e.needs_pump = val.needs_pump == true
    elseif val.block_native_pump ~= nil then
        e.needs_pump = val.block_native_pump == true
    end
    if val.needs_rack ~= nil then
        e.needs_rack = val.needs_rack == true
    end
    if val.open_chamber ~= nil then
        e.open_chamber = val.open_chamber == true
    elseif val.needs_replacement ~= nil then
        e.open_chamber = val.needs_replacement == true
    end
    if val.shells_insertion ~= nil then e.shells_insertion = val.shells_insertion == true end
    if val.shells_per_insert ~= nil then
        local spi = tonumber(val.shells_per_insert)
        if spi == 0 then
            e.shells_per_insert = 0
        elseif spi == 2 then
            e.shells_per_insert = 2
        else
            e.shells_per_insert = 1
        end
    end
    if val.manual_ammo_change ~= nil then
        e.manual_ammo_change = val.manual_ammo_change == true
    end
    if val.chamber_bullet_vis ~= nil then
        e.chamber_bullet_vis = val.chamber_bullet_vis == true
    end
    if val.suppress_twohand_grip ~= nil then
        e.suppress_twohand_grip = val.suppress_twohand_grip == true
    end
    if val.force_extract ~= nil then
        e.force_extract = val.force_extract == true
    end
    if e.needs_pump == true then e.needs_rack = false end
    if e.needs_rack == true then e.needs_pump = false end
    if e.shells_insertion == true then e.mag_reload = false end
    if e.mag_reload == true then e.shells_insertion = false end
    if e.open_chamber == true then e.mag_reload = false end
    if e.mag_reload == true then e.open_chamber = false end
    if e.chamber_bullet_vis == true then
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.manual_ammo_change = false
        e.force_extract = false
    end
    if e.manual_ammo_change == true then
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.chamber_bullet_vis = false
    end
    if e.force_extract == true then
        e.suppress_twohand_grip = true
        e.manual_ammo_change = true
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.chamber_bullet_vis = false
    end
    if e.shells_insertion ~= true or e.open_chamber ~= true then
        e.manual_ammo_change = false
        e.chamber_bullet_vis = false
        e.force_extract = false
    end
    if e.suppress_twohand_grip ~= true or e.manual_ammo_change ~= true then
        e.force_extract = false
    end
    CFG.weapon_cfg[wp] = e
    -- Keep slide requires_rack map aligned (open chamber + rack allowed).
    CFG.slide_dock = CFG.slide_dock or {}
    CFG.slide_dock.requires_rack_by_wp = CFG.slide_dock.requires_rack_by_wp or {}
    CFG.slide_dock.requires_rack_by_wp[wp] = e.needs_rack == true
end

local function read_combat(wp)
    -- Alias: map to weapon_cfg for older clipboard entries.
    return read_weapon_cfg(wp)
end

local function write_combat(wp, val)
    write_weapon_cfg(wp, val)
end

local function read_sfx(wp)
    local root = CFG and CFG.weapon_sfx
    if type(root) ~= "table" or type(root.by_wp) ~= "table" then return nil end
    local e = root.by_wp[wp]
    if e == nil then return nil end
    return deep_copy(e)
end

local function write_sfx(wp, val)
    CFG.weapon_sfx = CFG.weapon_sfx or { by_wp = {} }
    CFG.weapon_sfx.by_wp = CFG.weapon_sfx.by_wp or {}
    if val == nil then
        CFG.weapon_sfx.by_wp[wp] = nil
    else
        CFG.weapon_sfx.by_wp[wp] = deep_copy(val)
    end
end

-- Section catalog (order = UI order).
local SECTIONS = {
    { id = "lhp_all", label = "Left hand poses (all)", group = "lhp", save = "tuning",
      read = read_lhp_all, write = write_lhp_all },
    { id = "lhp_ammo", label = "Left hand pose — Ammo hold", group = "lhp", save = "tuning",
      read = function(wp) return read_lhp_wp(wp, "ammo_hold") end,
      write = function(wp, v) write_lhp_wp(wp, "ammo_hold", v) end },
    { id = "lhp_insert", label = "Left hand pose — Ammo insert", group = "lhp", save = "tuning",
      read = function(wp) return read_lhp_wp(wp, "ammo_insert") end,
      write = function(wp, v) write_lhp_wp(wp, "ammo_insert", v) end },
    { id = "lhp_slide", label = "Left hand pose — Slide dock", group = "lhp", save = "tuning",
      read = function(wp) return read_lhp_wp(wp, "slide_rack") end,
      write = function(wp, v) write_lhp_wp(wp, "slide_rack", v) end },
    { id = "lhp_slide_back", label = "Left hand pose — Slide back", group = "lhp", save = "tuning",
      read = function(wp) return read_lhp_wp(wp, "slide_rack_back") end,
      write = function(wp, v) write_lhp_wp(wp, "slide_rack_back", v) end },
    { id = "ammo_hold", label = "Ammo hold offset", group = "ammo", save = "tuning",
      read = read_ammo_hold, write = write_ammo_hold },
    { id = "ammo_insert_hold", label = "Insert hold offset", group = "ammo", save = "tuning",
      read = read_ammo_insert_hold, write = write_ammo_insert_hold },
    { id = "ammo_joint", label = "Ammo / mag joint", group = "ammo", save = "tuning",
      read = read_ammo_joint, write = write_ammo_joint },
    { id = "mag_exit", label = "Mag exit pose", group = "ammo", save = "tuning",
      read = read_mag_exit, write = write_mag_exit },
    { id = "mag_dock", label = "Mag insert dock dist", group = "ammo", save = "tuning",
      read = read_mag_dock, write = write_mag_dock },
    { id = "slide_all", label = "Slide dock (all)", group = "slide", save = "tuning",
      read = read_slide_all, write = write_slide_all },
    { id = "chamber", label = "Chamber open/close bind", group = "chamber", save = "tuning",
      read = read_chamber, write = write_chamber },
    { id = "chamber_vis", label = "Chamber bullet slot joints", group = "chamber", save = "tuning",
      read = read_chamber_vis, write = write_chamber_vis },
    { id = "weapon_cfg", label = "Weapon config flags", group = "combat", save = "user",
      read = read_weapon_cfg, write = write_weapon_cfg },
    { id = "combat", label = "Combat hooks override", group = "combat", save = "user",
      read = read_combat, write = write_combat },
    { id = "sfx", label = "Reload SFX assignments", group = "sfx", save = "tuning",
      read = read_sfx, write = write_sfx },
}

local SECTION_BY_ID = {}
for _, def in ipairs(SECTIONS) do
    SECTION_BY_ID[def.id] = def
end

local function count_sections(map)
    local n = 0
    if type(map) ~= "table" then return 0 end
    for _ in pairs(map) do n = n + 1 end
    return n
end

local function section_labels(map)
    if type(map) ~= "table" then return "(empty)" end
    local names = {}
    for _, def in ipairs(SECTIONS) do
        if map[def.id] ~= nil then
            names[#names + 1] = def.label
        end
    end
    if #names == 0 then return "(empty)" end
    if #names <= 3 then return table.concat(names, ", ") end
    return string.format("%d sections", #names)
end

local function persist_after_paste(sections)
    local need_tuning = false
    local need_user = false
    if type(sections) ~= "table" then return end
    for id, _ in pairs(sections) do
        local def = SECTION_BY_ID[id]
        if def then
            if def.save == "user" then need_user = true else need_tuning = true end
        end
    end
    if need_tuning and save_tuning then pcall(save_tuning) end
    if need_user and save_user then pcall(save_user) end
end

function M.copy_all(wp)
    wp = resolve_wp(wp)
    if not wp then
        set_status("Equip a weapon to copy")
        return false
    end
    local sections = {}
    local n = 0
    for _, def in ipairs(SECTIONS) do
        -- Prefer coarse groups for "all": skip per-LHP pieces (covered by lhp_all).
        if def.id == "lhp_ammo" or def.id == "lhp_insert"
            or def.id == "lhp_slide" or def.id == "lhp_slide_back" then
            -- skip; included in lhp_all
        else
            local v = def.read(wp)
            if v ~= nil then
                sections[def.id] = deep_copy(v)
                n = n + 1
            end
        end
    end
    clipboard.source_wp = wp
    clipboard.sections = sections
    clipboard.mode = "all"
    set_status(string.format("Copied ALL (%d) from %s", n, wp))
    return n > 0
end

function M.copy_section(id, wp)
    local def = SECTION_BY_ID[id]
    if not def then
        set_status("Unknown section")
        return false
    end
    wp = resolve_wp(wp)
    if not wp then
        set_status("Equip a weapon to copy")
        return false
    end
    local v = def.read(wp)
    if v == nil then
        set_status(string.format("No %s on %s", def.label, wp))
        return false
    end
    clipboard.source_wp = wp
    clipboard.sections = { [id] = deep_copy(v) }
    clipboard.mode = "section"
    set_status(string.format("Copied %s from %s", def.label, wp))
    return true
end

function M.paste_all(wp)
    wp = resolve_wp(wp)
    if not wp then
        set_status("Equip a weapon to paste")
        return false
    end
    if type(clipboard.sections) ~= "table" or count_sections(clipboard.sections) == 0 then
        set_status("Clipboard empty — copy first")
        return false
    end
    if clipboard.source_wp and clipboard.source_wp == wp then
        set_status("Source and dest are the same weapon")
        return false
    end
    local n = 0
    for id, val in pairs(clipboard.sections) do
        local def = SECTION_BY_ID[id]
        if def and val ~= nil then
            def.write(wp, val)
            n = n + 1
        end
    end
    persist_after_paste(clipboard.sections)
    set_status(string.format(
        "Pasted %d section(s) from %s → %s",
        n, tostring(clipboard.source_wp), wp))
    return n > 0
end

function M.paste_section(id, wp)
    local def = SECTION_BY_ID[id]
    if not def then
        set_status("Unknown section")
        return false
    end
    wp = resolve_wp(wp)
    if not wp then
        set_status("Equip a weapon to paste")
        return false
    end
    if type(clipboard.sections) ~= "table" or clipboard.sections[id] == nil then
        set_status(string.format("Clipboard has no %s — copy that section first", def.label))
        return false
    end
    if clipboard.source_wp and clipboard.source_wp == wp then
        set_status("Source and dest are the same weapon")
        return false
    end
    def.write(wp, clipboard.sections[id])
    persist_after_paste({ [id] = true })
    set_status(string.format(
        "Pasted %s from %s → %s",
        def.label, tostring(clipboard.source_wp), wp))
    return true
end

function M.has_section(id)
    return type(clipboard.sections) == "table" and clipboard.sections[id] ~= nil
end

function M.clipboard_info()
    return {
        source_wp = clipboard.source_wp,
        mode = clipboard.mode,
        count = count_sections(clipboard.sections),
        labels = section_labels(clipboard.sections),
        status = status,
    }
end

-- Compact Copy/Paste row for embedding in a section tree.
function M.draw_row(id)
    local def = SECTION_BY_ID[id]
    if not def or not imgui then return end
    local wp = resolve_wp()
    imgui.text(string.format("Copy/Paste · %s", def.label))
    if imgui.button("Copy##wp_copy_" .. id) then
        M.copy_section(id, wp)
    end
    imgui.same_line()
    local can_paste = M.has_section(id)
    if imgui.button("Paste##wp_paste_" .. id) then
        M.paste_section(id, wp)
    end
    if clipboard.source_wp then
        imgui.same_line()
        imgui.text(string.format(
            "clip: %s%s",
            tostring(clipboard.source_wp),
            can_paste and "" or " (other)"))
    end
end

function M.draw_panel()
    if not imgui then return end
    if not imgui.tree_node("Weapon tune copy/paste") then return end

    local wp = resolve_wp()
    imgui.text("Equip source → Copy → equip dest → Paste. Existing tunes on other sections stay.")
    imgui.text(string.format("Equipped: %s", tostring(wp or "(none)")))

    if clipboard.source_wp then
        imgui.text(string.format(
            "Clipboard: from %s | %s | %s",
            tostring(clipboard.source_wp),
            tostring(clipboard.mode or "?"),
            section_labels(clipboard.sections)))
    else
        imgui.text("Clipboard: (empty)")
    end

    if imgui.button("Copy ALL from equipped##wp_copy_all") then
        M.copy_all(wp)
    end
    imgui.same_line()
    if imgui.button("Paste ALL to equipped##wp_paste_all") then
        M.paste_all(wp)
    end

    imgui.separator()
    imgui.text("Individual sections")
    for _, def in ipairs(SECTIONS) do
        imgui.text(def.label)
        imgui.same_line()
        if imgui.button("Copy##wp_sec_c_" .. def.id) then
            M.copy_section(def.id, wp)
        end
        imgui.same_line()
        if imgui.button("Paste##wp_sec_p_" .. def.id) then
            M.paste_section(def.id, wp)
        end
        if M.has_section(def.id) then
            imgui.same_line()
            imgui.text("(in clip)")
        end
    end

    if status ~= "" and (os.clock() - status_t) < 8.0 then
        imgui.text_colored(status, 0xFF88FF88)
    end

    imgui.tree_pop()
end

function M.init(deps)
    deps = deps or {}
    CFG = deps.CFG
    get_weapon_name = deps.get_weapon_name
    save_tuning = deps.save_tuning
    save_user = deps.save_user
end
    return M
end

-- ========== lhp ==========
local function _load_lhp()
-- RE7 VR manual reload — left hand finger pose tuning.

local M = {}

local LOG_TAG = "[re7_vr_reload_lhp]"

function M.init(deps)
    local get_mag_hand = deps.get_mag_hand
    local get_weapon_go_name = deps.get_weapon_go_name
    local weapon_display_name = deps.weapon_display_name or function(wp) return tostring(wp) end
    local current_profile_key = deps.current_profile_key
    local mark_tuning_dirty = deps.mark_tuning_dirty or function() end
    local shell_pose_active = deps.shell_pose_active
    local revolver_pose_active = deps.revolver_pose_active
    local CFG = deps.CFG
    local sc = deps.sc
    local get_player_transform = deps.get_player_transform
    local collect_transforms = deps.collect_transforms
    local poser = deps.poser
    local play_native_reload = deps.play_native_reload
    local get_native_reload_status = deps.get_native_reload_status

    if poser and poser.init then
        poser.init({
            sc = sc,
            collect_transforms = collect_transforms,
        })
    end

    local LEFT_HAND_POSE_BONES = {
        "l_hand_index_0", "l_hand_index_1", "l_hand_index_2",
        "l_hand_middle_0", "l_hand_middle_1", "l_hand_middle_2",
        "l_hand_ring_0", "l_hand_ring_1", "l_hand_ring_2", "l_hand_ring_3",
        "l_hand_little_0", "l_hand_little_1", "l_hand_little_2", "l_hand_little_3",
        "l_hand_thumb_0", "l_hand_thumb_1", "l_hand_thumb_2",
    }

    local LEFT_HAND_POSE_BONE_SET = {}
    for _, bone in ipairs(LEFT_HAND_POSE_BONES) do
        LEFT_HAND_POSE_BONE_SET[bone] = true
    end

    local LEFT_HAND_POSE_GROUPS = {
        { id = "index", label = "Index", bones = {
            "l_hand_index_0", "l_hand_index_1", "l_hand_index_2",
        }},
        { id = "middle", label = "Middle", bones = {
            "l_hand_middle_0", "l_hand_middle_1", "l_hand_middle_2",
        }},
        { id = "ring", label = "Ring", bones = {
            "l_hand_ring_0", "l_hand_ring_1", "l_hand_ring_2", "l_hand_ring_3",
        }},
        { id = "little", label = "Little", bones = {
            "l_hand_little_0", "l_hand_little_1", "l_hand_little_2", "l_hand_little_3",
        }},
        { id = "thumb", label = "Thumb", bones = {
            "l_hand_thumb_0", "l_hand_thumb_1", "l_hand_thumb_2",
        }},
    }

    local LHP_CONTEXT_AMMO = "ammo_hold"
    local LHP_CONTEXT_INSERT = "ammo_insert"
    local LHP_CONTEXT_SLIDE = "slide_rack"
    local LHP_CONTEXT_SLIDE_BACK = "slide_rack_back"

    local lhp_preview = {
        ammo_hold = { active = false, until_t = 0.0 },
        ammo_insert = { active = false, until_t = 0.0 },
        slide_rack = { active = false, until_t = 0.0 },
        slide_rack_back = { active = false, until_t = 0.0 },
    }

    local lhp_ui = {
        status = nil,
        edit_context = LHP_CONTEXT_AMMO,
    }

    local lhp_runtime = {
        ammo_factor = 0.0,
        slide_factor = 0.0,
        slide_ctx = nil,
        last_t = nil,
    }

    local function lhp_pose_has_bones(pose)
        return type(pose) == "table" and next(pose) ~= nil
    end

    local function lhp_entry_has_pose(entry)
        if type(entry) ~= "table" then return false end
        if lhp_pose_has_bones(entry.pose) then return true end
        if type(entry.emv) == "table" and next(entry.emv) ~= nil then return true end
        return false
    end

    local function lhp_context_label(key)
        if key == LHP_CONTEXT_SLIDE_BACK then return "Slide dock back" end
        if key == LHP_CONTEXT_SLIDE then return "Slide dock" end
        if key == LHP_CONTEXT_INSERT then return "Ammo insert" end
        return "Ammo hold"
    end

    local function lhp_any_slide_preview()
        return (lhp_preview.slide_rack and lhp_preview.slide_rack.active)
            or (lhp_preview.slide_rack_back and lhp_preview.slide_rack_back.active)
    end

    local function lhp_preview_sec()
        local lhp = CFG.left_hand_pose or {}
        return tonumber(lhp.preview_sec) or 5.0
    end

    local function lhp_blend_sec()
        local lhp = CFG.left_hand_pose or {}
        return tonumber(lhp.blend_sec) or 0.12
    end

    local function lhp_active_profile_key()
        if current_profile_key then
            return current_profile_key()
        end
        return "default"
    end

    local function lhp_active_weapon_key()
        -- Use cached name (updated every frame by probe's on_frame).
        if type(CFG._lhp_last_wp) == "string" and CFG._lhp_last_wp ~= "" then
            return CFG._lhp_last_wp
        end
        -- Fall back to live lookup (may fail during ImGui).
        if get_weapon_go_name then
            local n = get_weapon_go_name()
            if n and n ~= "" then
                CFG._lhp_last_wp = n
                return n
            end
        end
        return nil
    end

    local function ensure_lhp_wp_profile_table(context_key, wp_name, profile_key)
        CFG.left_hand_pose = CFG.left_hand_pose or {}
        CFG.left_hand_pose[context_key] = CFG.left_hand_pose[context_key] or {}
        local ctx = CFG.left_hand_pose[context_key]
        ctx.by_wp = ctx.by_wp or {}
        ctx.by_wp[wp_name] = ctx.by_wp[wp_name] or {}
        local wp_entry = ctx.by_wp[wp_name]
        wp_entry[profile_key] = wp_entry[profile_key] or {}
        local entry = wp_entry[profile_key]
        if type(entry.pose) ~= "table" then entry.pose = {} end
        return entry
    end

    local function resolve_lhp_context_entry(context_key)
        CFG.left_hand_pose = CFG.left_hand_pose or {}
        local key = context_key or LHP_CONTEXT_AMMO
        CFG.left_hand_pose[key] = CFG.left_hand_pose[key] or {}
        local ctx = CFG.left_hand_pose[key]
        if key == LHP_CONTEXT_AMMO and not lhp_entry_has_pose(ctx) then
            local legacy = CFG.left_hand_pose.mag_hold
            if type(legacy) == "table" and lhp_entry_has_pose(legacy) then
                ctx = legacy
            end
        end

        local wp = lhp_active_weapon_key()
        local profile = lhp_active_profile_key()
        -- Per-weapon entry takes priority.
        if wp and type(ctx.by_wp) == "table" and type(ctx.by_wp[wp]) == "table" then
            local wp_entry = ctx.by_wp[wp]
            local prof_entry = wp_entry[profile] or wp_entry.default
            if type(prof_entry) == "table" and lhp_entry_has_pose(prof_entry) then
                return prof_entry
            end
            -- Per-weapon slot exists but no pose yet: return empty entry, NOT global.
            if type(prof_entry) == "table" then
                return prof_entry
            end
        end
        -- Only fall back to global pose if NO per-weapon data exists at all.
        local has_any_wp = type(ctx.by_wp) == "table" and next(ctx.by_wp) ~= nil
        if not has_any_wp and type(ctx.pose) == "table" and lhp_entry_has_pose(ctx) then
            return ctx
        end
        return ctx
    end

    local function ensure_lhp_context(context_key)
        local key = context_key or LHP_CONTEXT_AMMO
        local wp = lhp_active_weapon_key()
        if wp then
            return ensure_lhp_wp_profile_table(key, wp, lhp_active_profile_key())
        end
        -- No weapon equipped: return global entry for reading only.
        -- Captures must have a weapon to be per-weapon; otherwise they
        -- would overwrite every other weapon's pose.
        CFG.left_hand_pose = CFG.left_hand_pose or {}
        CFG.left_hand_pose[key] = CFG.left_hand_pose[key] or {}
        local entry = CFG.left_hand_pose[key]
        if type(entry.pose) ~= "table" then entry.pose = {} end
        return entry
    end

    local function capture_lhp_context_pose(context_key)
        local key = context_key or LHP_CONTEXT_AMMO
        if not poser or not poser.capture_pl0000_pose then
            lhp_ui.status = "Capture failed — poser module missing"
            return false
        end
        local cap, n = poser.capture_pl0000_pose()
        if not cap or not cap.pose then
            local st = poser.get_state and poser.get_state() or {}
            lhp_ui.status = string.format(
                "Capture failed — pl0000 l_hand_* (src=%s joints=%d)",
                tostring(st.src or "?"), tonumber(st.joint_count) or 0)
            return false
        end
        local entry = ensure_lhp_context(key)
        entry.pose = cap.pose
        entry.emv = cap.emv
        local prev = lhp_preview[key]
        if type(prev) == "table" then
            prev.active = true
            prev.until_t = os.clock() + lhp_preview_sec()
        end
        local bone_n = 0
        for _ in pairs(cap.pose) do bone_n = bone_n + 1 end
        local wp_tag = lhp_active_weapon_key() or "global"
        lhp_ui.status = string.format(
            "Captured %s [%s] (%d bones, src=%s)", key, wp_tag, bone_n,
            tostring((poser.get_state() or {}).capture_src or (poser.get_state() or {}).src or "?"))
        log.info(string.format("%s Left hand pose captured [%s]: %d bones wp=%s", LOG_TAG, key, bone_n, wp_tag))
        pcall(mark_tuning_dirty)
        return true
    end

    local function capture_lhp_context_pose_from_right(context_key)
        local key = context_key or LHP_CONTEXT_AMMO
        if not poser or not poser.capture_pl0000_pose_from_right_mirrored then
            lhp_ui.status = "Mirror capture failed — poser module missing"
            return false
        end
        CFG.left_hand_pose = CFG.left_hand_pose or {}
        local mir = CFG.left_hand_pose.mirror_from_right or {}
        local negate = {
            x = mir.negate_x == true,
            y = mir.negate_y == true,
            z = mir.negate_z == true,
        }
        local cap, n = poser.capture_pl0000_pose_from_right_mirrored({ negate = negate })
        if not cap or not cap.pose then
            local st = poser.get_state and poser.get_state() or {}
            lhp_ui.status = string.format(
                "Mirror capture failed — right hand joints (src=%s n=%s)",
                tostring(st.capture_src or st.src or "?"), tostring(n or 0))
            return false
        end
        local entry = ensure_lhp_context(key)
        entry.pose = cap.pose
        entry.emv = cap.emv
        local prev = lhp_preview[key]
        if type(prev) == "table" then
            prev.active = true
            prev.until_t = os.clock() + lhp_preview_sec()
        end
        local bone_n = 0
        for _ in pairs(cap.pose) do bone_n = bone_n + 1 end
        local wp_tag = lhp_active_weapon_key() or "global"
        lhp_ui.status = string.format(
            "Mirrored R→L into %s [%s] (%d bones, mode=%s, neg=%s%s%s, src=%s)",
            key, wp_tag, bone_n,
            tostring(cap.mirror_mode or "?"),
            negate.x and "X" or "-",
            negate.y and "Y" or "-",
            negate.z and "Z" or "-",
            tostring((poser.get_state() or {}).capture_src or "?"))
        log.info(string.format("%s Left hand pose mirrored from right [%s]: %d bones mode=%s wp=%s",
            LOG_TAG, key, bone_n, tostring(cap.mirror_mode or "?"), wp_tag))
        pcall(mark_tuning_dirty)
        return true
    end

    local function extend_lhp_preview(context_key)
        local key = context_key or lhp_ui.edit_context or LHP_CONTEXT_AMMO
        local prev = lhp_preview[key]
        if type(prev) ~= "table" then return end
        prev.active = true
        prev.until_t = os.clock() + lhp_preview_sec()
    end

    local function cancel_lhp_preview(context_key)
        if context_key and lhp_preview[context_key] then
            lhp_preview[context_key].active = false
            lhp_preview[context_key].until_t = 0.0
            return
        end
        for _, prev in pairs(lhp_preview) do
            if type(prev) == "table" then
                prev.active = false
                prev.until_t = 0.0
            end
        end
    end

    local function tick_lhp_preview()
        local now = os.clock()
        for _, prev in pairs(lhp_preview) do
            if type(prev) == "table" and prev.active and now >= (prev.until_t or 0) then
                prev.active = false
            end
        end
    end

    local function lhp_update_blend(want_ammo, want_slide)
        local now = os.clock()
        local last = lhp_runtime.last_t
        lhp_runtime.last_t = now
        local dt = (last == nil) and (1 / 60) or (now - last)
        if dt < 0 or dt > 0.25 then dt = 1 / 60 end
        local bt = lhp_blend_sec()
        local step = (bt <= 0.0001) and 1.0 or math.min(1.0, dt / bt)
        lhp_runtime.ammo_factor = lhp_runtime.ammo_factor + ((want_ammo and 1.0 or 0.0) - lhp_runtime.ammo_factor) * step
        lhp_runtime.slide_factor = lhp_runtime.slide_factor + ((want_slide and 1.0 or 0.0) - lhp_runtime.slide_factor) * step
    end

    local function ammo_in_hand_for_pose()
        if get_mag_hand and get_mag_hand() and get_mag_hand().active then
            return true
        end
        if type(shell_pose_active) == "function" and shell_pose_active() == true then
            return true
        end
        if type(revolver_pose_active) == "function" and revolver_pose_active() == true then
            return true
        end
        if rawget(_G, "__vr_shell_in_left_hand") == true then return true end
        if rawget(_G, "__vr_bullet_in_left_hand") == true then return true end
        if rawget(_G, "__vr_ammo_in_left_hand") == true then return true end
        if rawget(_G, "__vr_ammo_insert_arm_follow") == true then return true end
        return false
    end

    local function slide_docked_for_pose()
        local blend = tonumber(rawget(_G, "__vr_slide_dock_blend_factor")) or 0
        if blend > 0.001 then return true end
        -- Allow pose while needs_rack (approaching dock) if already blending target.
        local target = tonumber(rawget(_G, "__vr_slide_hand_dock_target")) or 0
        return target > 0.5
    end

    local function apply_left_hand_pose_entry(entry, factor)
        if not lhp_entry_has_pose(entry) or factor <= 0.0001 then return false end
        if not poser then return false end
        local n = 0
        if poser.apply_pl0000_pose then
            n = poser.apply_pl0000_pose(entry, factor)
        elseif poser.load_emv_pose_to_frozen then
            n = poser.load_emv_pose_to_frozen(entry, factor)
            if n > 0 and poser.apply_frozen then poser.apply_frozen() end
        end
        return n > 0
    end

    local function tick_left_hand_pose_apply()
        tick_lhp_preview()
        -- Keep a live weapon-name cache so captures during ImGui always have a key.
        if get_weapon_go_name then
            local live_n = get_weapon_go_name()
            if live_n and live_n ~= "" then
                CFG._lhp_last_wp = live_n
            end
        end
        local lhp = CFG.left_hand_pose or {}
        local master = lhp.apply_enabled == true
        local want_ammo = false
        local want_slide = false
        local slide_ctx = nil
        local insert_u = tonumber(rawget(_G, "__vr_iaf_insert_u"))
        local inserting = rawget(_G, "__vr_ammo_insert_arm_follow") == true
            or rawget(_G, "__vr_iaf_preview_insert") == true
        local releasing = rawget(_G, "__vr_iaf_releasing") == true
        local release_w = tonumber(rawget(_G, "__vr_iaf_release_w")) or 0.0
        if release_w < 0 then release_w = 0 elseif release_w > 1 then release_w = 1 end
        local insert_entry = resolve_lhp_context_entry(LHP_CONTEXT_INSERT)
        local insert_pose_ready = insert_entry.apply_enabled ~= false
            and lhp_entry_has_pose(insert_entry)
        local has_insert_pose = inserting and insert_pose_ready

        if lhp_preview.ammo_insert and lhp_preview.ammo_insert.active then
            want_ammo = true
        elseif lhp_preview.ammo_hold.active then
            want_ammo = true
        elseif master then
            local entry = resolve_lhp_context_entry(LHP_CONTEXT_AMMO)
            if entry.apply_enabled ~= false and lhp_entry_has_pose(entry) and ammo_in_hand_for_pose() then
                want_ammo = true
            end
            -- Smooth finger return with arm IK release (same release_w).
            if releasing and release_w > 0.001 then
                local ammo_entry = resolve_lhp_context_entry(LHP_CONTEXT_AMMO)
                if insert_pose_ready
                    or (ammo_entry.apply_enabled ~= false and lhp_entry_has_pose(ammo_entry)) then
                    want_ammo = true
                end
            end
        end

        -- Pump dock reuses slide dock IK but must keep the native hand pose.
        local pump_dock = rawget(_G, "__vr_needs_pump") == true
            or rawget(_G, "__vr_slide_rack_mode") == "pump"

        if lhp_preview.slide_rack_back.active then
            want_slide = true
            slide_ctx = LHP_CONTEXT_SLIDE_BACK
        elseif lhp_preview.slide_rack.active then
            want_slide = true
            slide_ctx = LHP_CONTEXT_SLIDE
        elseif master and not pump_dock and slide_docked_for_pose() then
            local side = rawget(_G, "__vr_slide_dock_side") or "left"
            if side == "back" then
                local back_entry = resolve_lhp_context_entry(LHP_CONTEXT_SLIDE_BACK)
                if back_entry.apply_enabled ~= false and lhp_entry_has_pose(back_entry) then
                    want_slide = true
                    slide_ctx = LHP_CONTEXT_SLIDE_BACK
                else
                    local left_entry = resolve_lhp_context_entry(LHP_CONTEXT_SLIDE)
                    if left_entry.apply_enabled ~= false and lhp_entry_has_pose(left_entry) then
                        want_slide = true
                        slide_ctx = LHP_CONTEXT_SLIDE
                    end
                end
            else
                local left_entry = resolve_lhp_context_entry(LHP_CONTEXT_SLIDE)
                if left_entry.apply_enabled ~= false and lhp_entry_has_pose(left_entry) then
                    want_slide = true
                    slide_ctx = LHP_CONTEXT_SLIDE
                end
            end
        end

        -- Mag-in-hand / insert wins over slide dock when both would apply.
        if want_ammo and want_slide
            and not lhp_preview.ammo_hold.active
            and not (lhp_preview.ammo_insert and lhp_preview.ammo_insert.active)
            and not lhp_any_slide_preview() then
            want_slide = false
            slide_ctx = nil
        end

        if lhp_preview.ammo_hold.active
            or (lhp_preview.ammo_insert and lhp_preview.ammo_insert.active)
            or lhp_any_slide_preview() then
            lhp_runtime.ammo_factor = want_ammo and 1.0 or 0.0
            lhp_runtime.slide_factor = want_slide and 1.0 or 0.0
        elseif releasing and release_w > 0.001 and want_ammo then
            -- Drive fingers with arm release weight (no snap to native).
            lhp_runtime.ammo_factor = release_w
            local now = os.clock()
            local last = lhp_runtime.last_t
            lhp_runtime.last_t = now
            local dt = (last == nil) and (1 / 60) or (now - last)
            if dt < 0 or dt > 0.25 then dt = 1 / 60 end
            local bt = lhp_blend_sec()
            local step = (bt <= 0.0001) and 1.0 or math.min(1.0, dt / bt)
            lhp_runtime.slide_factor = lhp_runtime.slide_factor
                + ((want_slide and 1.0 or 0.0) - lhp_runtime.slide_factor) * step
        else
            lhp_update_blend(want_ammo, want_slide)
        end
        if slide_ctx then
            lhp_runtime.slide_ctx = slide_ctx
        elseif (lhp_runtime.slide_factor or 0) <= 0.001 then
            lhp_runtime.slide_ctx = nil
        end

        rawset(_G, "__vr_left_hand_pose_ammo_active", (lhp_runtime.ammo_factor or 0) > 0.001)
        rawset(_G, "__vr_left_hand_pose_mag_active", (lhp_runtime.ammo_factor or 0) > 0.001)
        rawset(_G, "__vr_left_hand_pose_insert_active",
            (has_insert_pose and type(insert_u) == "number" and insert_u > 0.001)
            or (releasing and release_w > 0.001 and insert_pose_ready))
        rawset(_G, "__vr_left_hand_pose_slide_active", (lhp_runtime.slide_factor or 0) > 0.001)
        rawset(_G, "__vr_left_hand_pose_slide_back_active",
            (lhp_runtime.slide_factor or 0) > 0.001 and lhp_runtime.slide_ctx == LHP_CONTEXT_SLIDE_BACK)
        rawset(_G, "__vr_left_hand_pose_shell_active", false)
        rawset(_G, "__vr_left_hand_pose_bullet_active", false)

        local applied = false
        if lhp_preview.ammo_insert and lhp_preview.ammo_insert.active then
            apply_left_hand_pose_entry(resolve_lhp_context_entry(LHP_CONTEXT_INSERT), 1.0)
            applied = true
        elseif releasing and release_w > 0.001 and (lhp_runtime.ammo_factor or 0) > 0.001 then
            -- Fade end-of-insert pose → native with arm release_w.
            if insert_pose_ready then
                apply_left_hand_pose_entry(insert_entry, release_w)
            else
                apply_left_hand_pose_entry(resolve_lhp_context_entry(LHP_CONTEXT_AMMO), release_w)
            end
            applied = true
        elseif lhp_runtime.ammo_factor > 0.001 then
            apply_left_hand_pose_entry(resolve_lhp_context_entry(LHP_CONTEXT_AMMO), lhp_runtime.ammo_factor)
            applied = true
            if has_insert_pose and type(insert_u) == "number" then
                local t = insert_u
                if t < 0 then t = 0 elseif t > 1 then t = 1 end
                t = t * t * (3.0 - 2.0 * t)
                if t > 0.0001 then
                    apply_left_hand_pose_entry(insert_entry, lhp_runtime.ammo_factor * t)
                end
            end
        end
        if lhp_runtime.slide_factor > 0.001 and lhp_runtime.slide_ctx then
            apply_left_hand_pose_entry(resolve_lhp_context_entry(lhp_runtime.slide_ctx), lhp_runtime.slide_factor)
            applied = true
        end
        if not applied and poser and poser.clear_frozen then
            poser.clear_frozen()
        end

    end

    function M.on_late_update()
        pcall(tick_left_hand_pose_apply)
        lhp_runtime._applied_this_lu = true
    end

    function M.on_prepare_rendering()
        local inserting = rawget(_G, "__vr_ammo_insert_arm_follow") == true
            or rawget(_G, "__vr_iaf_releasing") == true
        if not inserting
            and lhp_runtime._applied_this_lu == true
            and (lhp_runtime.ammo_factor or 0) >= 0.999
            and (lhp_runtime.slide_factor or 0) <= 0.001 then
            return
        end
        tick_left_hand_pose_apply()
    end

    function M.on_joint_expression()
        tick_left_hand_pose_apply()
        lhp_runtime._applied_this_lu = false
    end

    function M.on_tuning_restored()
        cancel_lhp_preview(nil)
        lhp_ui.status = "Restored saved finger pose tuning"
    end

    function M.draw_ui(changed)
        local ch = changed
        imgui.text("Finger poses: Ammo hold, Ammo insert, Slide dock, Slide dock back.")
        imgui.text("Capture / Preview work with Probe Enabled off. Saved to re7_vr/re7_vr_reload.json.")
        CFG.left_hand_pose = CFG.left_hand_pose or {}
        local lhp = CFG.left_hand_pose
        lhp.ammo_hold = lhp.ammo_hold or { apply_enabled = true, pose = {} }
        lhp.ammo_insert = lhp.ammo_insert or { apply_enabled = true, pose = {} }
        lhp.slide_rack = lhp.slide_rack or { apply_enabled = true, pose = {} }
        lhp.slide_rack_back = lhp.slide_rack_back or { apply_enabled = true, pose = {} }

        local lhp_master = lhp.apply_enabled == true
        local ch_lhp, v_lhp = imgui.checkbox("Apply left hand poses (master)", lhp_master)
        if ch_lhp then lhp.apply_enabled = v_lhp; mark_tuning_dirty() end
        local blend = tonumber(lhp.blend_sec) or 0.12
        local c_bl, v_bl = imgui.drag_float("Pose blend sec##lhp_blend", blend, 0.01, 0.0, 0.5, "%.2f")
        if c_bl then lhp.blend_sec = v_bl; mark_tuning_dirty() end
        local prev_sec = tonumber(lhp.preview_sec) or 5.0
        local c_ps, v_ps = imgui.drag_float("Slider preview sec##lhp_prev", prev_sec, 0.1, 1.0, 15.0, "%.1f")
        if c_ps then lhp.preview_sec = v_ps; mark_tuning_dirty() end

        local ctx_names = {
            LHP_CONTEXT_AMMO, LHP_CONTEXT_INSERT, LHP_CONTEXT_SLIDE, LHP_CONTEXT_SLIDE_BACK,
        }
        local ctx_labels = { "Ammo hold", "Ammo insert", "Slide dock", "Slide dock back" }
        local ctx_idx = 1
        for i, name in ipairs(ctx_names) do
            if name == lhp_ui.edit_context then
                ctx_idx = i
                break
            end
        end
        local c_ctx, idx = imgui.combo("Edit pose context##lhp_ctx", ctx_idx, ctx_labels)
        if c_ctx and type(idx) == "number" and ctx_names[idx] then
            lhp_ui.edit_context = ctx_names[idx]
        end
        local edit_ctx = lhp_ui.edit_context or LHP_CONTEXT_AMMO
        local ctx_label = lhp_context_label(edit_ctx)

        local edit_wp = lhp_active_weapon_key() or "?"
        local edit_profile = lhp_active_profile_key()
        local ctx_entry = ensure_lhp_context(edit_ctx)
        imgui.text(string.format("%s | %s / %s", ctx_label, weapon_display_name(edit_wp), tostring(edit_profile)))
        if edit_ctx == LHP_CONTEXT_INSERT then
            imgui.text("Blends from Ammo hold → this pose during insert (Insert arm follow).")
            imgui.text("If empty for this weapon, Ammo hold is used for the whole insert.")
            imgui.text("Live tune: grab mag, enable Insert hold live preview, set blend=1,")
            imgui.text("then Capture / Preview here — or use Preview button alone.")
        elseif edit_ctx == LHP_CONTEXT_SLIDE then
            imgui.text("Applies while left-docked (per equipped weapon).")
        elseif edit_ctx == LHP_CONTEXT_SLIDE_BACK then
            imgui.text("Applies while back-docked (requires Back approach dock).")
        end
        if edit_ctx == LHP_CONTEXT_SLIDE or edit_ctx == LHP_CONTEXT_SLIDE_BACK then
            imgui.text(string.format(
                "Runtime dock side: %s",
                tostring(rawget(_G, "__vr_slide_dock_side") or "left")))
        end

        local ctx_apply = ctx_entry.apply_enabled ~= false
        local ch_ca, v_ca = imgui.checkbox("Apply " .. ctx_label .. "##lhp_apply_" .. edit_ctx, ctx_apply)
        if ch_ca then
            ctx_entry.apply_enabled = v_ca
            mark_tuning_dirty()
        end

        if type(ctx_entry.pose) ~= "table" then ctx_entry.pose = {} end
        local pose_tbl = ctx_entry.pose
        local bone_n = 0
        for _ in pairs(pose_tbl) do bone_n = bone_n + 1 end
        imgui.text(string.format(
            "bones: %d | ammo in hand: %s | insert_u: %s | docked: %s | active: ammo=%s insert=%s slide=%s",
            bone_n,
            tostring(ammo_in_hand_for_pose()),
            tostring(rawget(_G, "__vr_iaf_insert_u")),
            tostring(slide_docked_for_pose()),
            tostring(rawget(_G, "__vr_left_hand_pose_ammo_active") == true),
            tostring(rawget(_G, "__vr_left_hand_pose_insert_active") == true),
            tostring(rawget(_G, "__vr_left_hand_pose_slide_active") == true)))

        imgui.text("Pose fingers, then Capture (stores for this weapon).")
        imgui.separator()
        imgui.text("Native reload helper (capture from game animation)")
        imgui.text("Pulses RELOAD input only (no silent ammo restore).")
        imgui.text("Needs reserve ammo; if mag full, nicks 1 shell.")
        if play_native_reload and imgui.button("Play native reload##lhp_native_reload") then
            local ok = false
            pcall(function() ok = play_native_reload() == true end)
            if ok then
                lhp_ui.status = "Native reload pulsed — capture mid-anim"
            else
                lhp_ui.status = "Native reload failed — check gun/reserve ammo"
            end
        end
        if get_native_reload_status then
            local st = ""
            pcall(function() st = get_native_reload_status() or "" end)
            if st ~= "" then
                imgui.text("Helper: " .. st)
            end
        end
        imgui.separator()
        CFG.left_hand_pose.mirror_from_right = CFG.left_hand_pose.mirror_from_right or {
            negate_x = false, negate_y = false, negate_z = false,
        }
        local mir = CFG.left_hand_pose.mirror_from_right
        imgui.text("Mirror R→L uses rest-relative transfer (right motion from bind → left bind).")
        imgui.text("Delta negate (usually leave off):")
        local cx, vx = imgui.checkbox("Negate X##lhp_mir_x", mir.negate_x == true)
        if cx then mir.negate_x = vx; mark_tuning_dirty() end
        imgui.same_line()
        local cy, vy = imgui.checkbox("Negate Y##lhp_mir_y", mir.negate_y == true)
        if cy then mir.negate_y = vy; mark_tuning_dirty() end
        imgui.same_line()
        local cz, vz = imgui.checkbox("Negate Z##lhp_mir_z", mir.negate_z == true)
        if cz then mir.negate_z = vz; mark_tuning_dirty() end
        if imgui.button("Capture skeleton now##lhp_cap_" .. edit_ctx) then
            lhp_ui.status = "Capturing..."
            local ok_cap, err_cap = pcall(function() capture_lhp_context_pose(edit_ctx) end)
            if not ok_cap then
                lhp_ui.status = "Capture error: " .. tostring(err_cap)
            end
        end
        imgui.same_line()
        if imgui.button("Capture mirror from right##lhp_cap_mir_" .. edit_ctx) then
            lhp_ui.status = "Capturing mirror R→L..."
            local ok_cap, err_cap = pcall(function() capture_lhp_context_pose_from_right(edit_ctx) end)
            if not ok_cap then
                lhp_ui.status = "Mirror capture error: " .. tostring(err_cap)
            end
        end
        imgui.same_line()
        if imgui.button("Clear pose##lhp_clr_" .. edit_ctx) then
            ctx_entry.pose = {}
            ctx_entry.emv = nil
            cancel_lhp_preview(edit_ctx)
            lhp_ui.status = "Cleared " .. edit_ctx
            mark_tuning_dirty()
        end
        imgui.same_line()
        if imgui.button("Preview##lhp_prev_" .. edit_ctx) then
            extend_lhp_preview(edit_ctx)
        end
        imgui.same_line()
        if imgui.button("Stop preview##lhp_stop_" .. edit_ctx) then
            cancel_lhp_preview(edit_ctx)
        end

        if lhp_ui.status then
            imgui.text_colored(lhp_ui.status, 0xFF8888FF)
        end
        local prev = lhp_preview[edit_ctx]
        if prev and prev.active then
            local left = math.max(0.0, (prev.until_t or 0) - os.clock())
            imgui.text_colored(string.format("Live preview %.1fs", left), 0xFF88FF88)
        end

        if bone_n > 0 and type(pose_tbl) == "table" then
            for _, group in ipairs(LEFT_HAND_POSE_GROUPS) do
                if imgui.tree_node(group.label .. "##lhp_grp_" .. edit_ctx .. "_" .. group.id) then
                    for _, bone in ipairs(group.bones) do
                        local vec = pose_tbl[bone]
                        if vec then
                            imgui.text_colored(bone, 0xFF88CCFF)
                            imgui.indent(12)
                            local vx = tonumber(vec[1]) or 0.0
                            local vy = tonumber(vec[2]) or 0.0
                            local vz = tonumber(vec[3]) or 0.0
                            local suf = "##lhp_" .. edit_ctx .. "_" .. bone
                            local cx, nx = imgui.drag_float("X" .. suf, vx, 0.05, -180.0, 180.0, "%.2f")
                            if cx then vec[1] = nx; extend_lhp_preview(edit_ctx); mark_tuning_dirty() end
                            local cy, ny = imgui.drag_float("Y" .. suf, vy, 0.05, -180.0, 180.0, "%.2f")
                            if cy then vec[2] = ny; extend_lhp_preview(edit_ctx); mark_tuning_dirty() end
                            local cz, nz = imgui.drag_float("Z" .. suf, vz, 0.05, -180.0, 180.0, "%.2f")
                            if cz then vec[3] = nz; extend_lhp_preview(edit_ctx); mark_tuning_dirty() end
                            imgui.unindent(12)
                        end
                    end
                    imgui.tree_pop()
                end
            end
        else
            imgui.text("No pose captured yet for this context / weapon.")
        end
        CFG.left_hand_pose = lhp
        return ch
    end
end
    return M
end

return {
    slide = _load_slide(),
    chamber = _load_chamber(),
    audio = _load_audio(),
    wp_copy = _load_wp_copy(),
    lhp = _load_lhp(),
}