-- RE7 native reload + shotgun pump suppress.
-- Validated:
--   PlayerGun.tryReload  — blocks native reload attempt
--   AimShoot scrub       — kills post-fire pump baked into ShotgunP_AimShoot
--   Wwise cartridge ids  — blocks pump/cock SFX
-- One pump toggle drives both scrub + SFX. Defaults off. No ammo commits.

if reframework:get_game_name() ~= "re7" then
    return {}
end


local MR = {
    enabled = true,
    -- Fallback defaults used by combat_flag when weapon_cfg has no entry yet.
    block_try_reload = true,
    block_native_pump = false,
    ammo_type_vr = false,
    -- Seed for one-cycle migrate into weapon_cfg when present on disk.
    combat_by_wp = {},
    -- Per-weapon manual reload config:
    -- [weapon_go_name] = {
    --   manual_reload, ammo_type_vr, mag_reload, needs_rack, needs_pump,
    --   open_chamber, shells_insertion, suppress_twohand_grip, force_extract }
    weapon_cfg = {},
    hooks_installed = false,
    hook_count = 0,
    generation = 0,
    counters = {},
    pump_scrub_until = 0.0,
    scrub_count = 0,
    pump_sfx_ids = {},
    pump_sfx_names = {},
    pump_sfx_learned = {}, -- ids observed during pump-suppress window
    ammo = nil,              -- live snapshot from read_ammo_snapshot()
    ammo_tests_armed = false, -- gated write tests (default off)
    ammo_saved_load = nil,   -- ammo-drop simulate: saved loadNum
    ammo_last_test = "",
    -- Baseline handgun ammo drop (B button). Nested table keeps locals down.
    ammo_drop = {
        enabled = true,          -- UI gate (persisted in re7_vr_reload.json)
        state = "SEATED",         -- SEATED | DROPPING | OUT | IN_HAND | INSERTING
        insert_t0 = 0.0,
        insert_sx = 0.0,
        insert_sy = 0.0,
        insert_sz = 0.0,
        last_dock_t = 0.0,
        last_dock_dist = -1.0,
        ammo_joint_name = "_04",
        -- Per-weapon mag/ammo joint (like slide_node_by_wp). Handguns default to _04.
        ammo_joint_default = "_04",
        ammo_joint_by_wp = {},
        ammo_seated = true,
        ammo_dropped = false,
        -- Detached mode; per-weapon park uses weapon_states + active_weapon_id.
        detached = false,
        active_weapon_id = "",
        weapon_states = {},
        b_prev = false,
        b_down = false,          -- live B state (diagnostic)
        chamber_b_latched = false, -- hold-until-release for open-chamber B
        edge_count = 0,          -- B rising edges seen (diagnostic)
        weapon_name = "",
        weapon_addr = 0,
        joint = nil,
        saved_pos = nil,          -- {x,y,z} bind local position
        saved_scale = nil,        -- {x,y,z} bind local scale
        holster_grab_enabled = true,
        holster_grip_prev = false,
        holster_ready_prev = false,
        holster_can_prev = false,
        holster_release_until = 0.0,
        holster_last_grab_t = -1.0,
        holster_zone_prev = false,
        holster_release_streak = 0,
        -- Chamber extract: spent round held from mag-exit (not holster reserve).
        from_chamber = false,
        -- After chamber/force extract: must leave dock before same-round reinsert.
        chamber_reinsert_cleared = false,
        in_hand_since = 0.0,
        hand_mesh_active = false,
        weapon_mesh = nil,
        out_mesh_retry_t = 0.0,
        hand_hold = { ox = 0.0, oy = -0.03, oz = 0.05 },
        hand_hold_local_valid = false,
        hand_hold_rot_local_valid = false,
        hand_frozen_valid = false,
        hand_frozen_lx = 0.0,
        hand_frozen_ly = 0.0,
        hand_frozen_lz = 0.0,
        hand_frozen_rw = 1.0,
        hand_frozen_rx = 0.0,
        hand_frozen_ry = 0.0,
        hand_frozen_rz = 0.0,
        hand_pose_log_t = 0.0,
        slide_offset = { x = 0.0, y = -0.08, z = 0.0 },
        slide_duration = 0.18,
        slide_t0 = 0.0,
        saved_load = nil,
        last_result = "",
        -- Fall mode: timed hide or raycast_physics.
        fall_mode = "raycast_physics",
        -- Hand-release throw (same family as physical-grab item toss).
        throw = {
            enabled = true,
            vel_scale = 0.58,
            max_speed = 4.0,
            up_scale = 0.82,
            vel_smooth = 0.35,
        },
        throw_track = {
            prev_x = nil, prev_y = nil, prev_z = nil, prev_t = 0.0,
            vx = 0.0, vy = 0.0, vz = 0.0,
        },
        physics = {
            gravity = 9.81,
            restitution = 0.28,
            friction = 0.42,
            clearance = 0.025,
            release_lateral = 0.18,
            release_spin = 4.5,
            upright_spin = 0.35,
            impact_tumble = 1.15,
            surface_align = 8.0,
            rest_flatness = 0.96,
            settle_lin = 0.12,
            settle_ang = 0.55,
            max_lifetime = 4.5,
        },
        physics_status = nil,
        physics_fallback = "",
        -- World-space fall (gravity drop from joint world pose).
        fall = {
            active = false,
            t0 = 0.0,
            dur = 0.7,
            dist = 0.6,        -- meters dropped over dur (t^2 accel)
            sx = 0.0, sy = 0.0, sz = 0.0,   -- world start position
            rx = 0.0, ry = 0.0, rz = 0.0, rw = 1.0, -- world start rotation
            has_get_pos = false,
            has_set_pos = false,
            last_t = 0.0,
            last_req_y = 0.0,
            last_pre_y = 0.0,
            last_post_y = 0.0,
            log_t = 0.0,
        },
    },
    left_hand_pose = {
        apply_enabled = true,
        blend_sec = 0.12,
        preview_sec = 5.0,
        ammo_hold = { apply_enabled = true, pose = {} },
        ammo_insert = { apply_enabled = true, pose = {} },
        slide_rack = { apply_enabled = true, pose = {} },
        slide_rack_back = { apply_enabled = true, pose = {} },
    },
    -- Ammo-in-hand local offset (ox/oy/oz + yaw/pitch/roll).
    mag_hand_hold = {
        ox = 0.0,
        oy = -0.03,
        oz = 0.05,
        yaw = 0.0,
        pitch = 0.0,
        roll = 0.0,
    },
    -- Optional per-weapon insert hold (blends from mag_hand_hold during INSERTING).
    -- Unset weapons keep using mag_hand_hold only.
    mag_insert_hold = {
        by_wp = {},
    },
    -- Mag exit local pose (slide-out end / future insert start).
    use_mag_exit_pose = true,
    mag_exit_default = {
        x = 0.0, y = -0.08, z = 0.0,
        pitch = 0.0, yaw = 0.0, roll = 0.0,
    },
    mag_exit_by_wp = {},
    mag_exit_preview_sec = 6.0,
    mag_insert_enabled = true,
    mag_dock_default = 0.12,
    mag_dock_by_wp = {},
    slide_dock = {
        enabled = true,
        dock_dist_default = 0.18,
        dock_dist_by_wp = {},
        dock_blend_speed = 0.12,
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
        undock_dist_default = 0.18,
        undock_dist_by_wp = {},
    },
    -- Open/close chamber / cylinder (B toggle joint lerp + kick-up close).
    chamber = {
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
        close_gesture_lerp_scale = 14.0,
        close_gesture_lerp_min = 8.0,
        close_gesture_lerp_max = 42.0,
        force_extract_deadzone_m = 0.02,
        force_extract_pull_m = 0.06,
        force_extract_by_wp = {},
    },
    -- Multi-chamber bullet slot joints (ordered; scale hide by loadNum).
    chamber_vis = {
        nodes_by_wp = {},
        open_hide_by_wp = {},
    },
    -- Optional right-controller haptic cues (mag insert / slide pull / slide complete).
    haptics = {
        enabled = true,
        insert = true,
        slide_pull = true,
        slide_complete = true,
        duration = 0.05,
        frequency = 160.0,
        amplitude = 0.45,
    },
    anim = {
        drop_sec = 0.18,
        insert_sec = 0.18,
    },
    mag_exit_preview = {
        active = false,
        until_t = 0.0,
        follow_equipped = true,
        edit_wp = nil,
        status = nil,
        has_rest = false,
        rest_x = 0.0, rest_y = 0.0, rest_z = 0.0,
        rest_scale = nil,
        joint = nil,
        weapon_name = "",
    },
}

local LOG_TAG = "[re7_vr_reload]"
local MR_BUILD = "20260730_shells_vr_holster"
-- Early tables so hook/frame closures can call helpers defined later
-- (Lua locals declared below those closures are NOT upvalues — they become nil).
local ammo_xfer = {}
local mode_chg = {}
-- Per-weapon mag joint helpers (table methods = local-count relief).
local ammo_joint = {}
-- Per-weapon mag-drop runtime (park/bind on swap; methods filled later).
local weapon_drop = {}
-- Soft-fail SFX bridge (filled after require). Call sites use this table only.
local audio_manager = {
    mod = nil,
}
local MR_CFG_PATH = "re7_vr/re7_vr_reload.json"
rawset(_G, "__re7_reload_cfg_path", MR_CFG_PATH)

local function mr_cfg_read()
    local d = nil
    pcall(function() d = json.load_file(MR_CFG_PATH) end)
    if type(d) ~= "table" then return {} end
    return d
end

local function mr_cfg_write(d)
    if type(d) ~= "table" then return end
    pcall(function() json.dump_file(MR_CFG_PATH, d) end)
end

-- One-shot assemble from split files if the unified file is missing sections.
local function mr_cfg_ensure()
    local d = mr_cfg_read()
    local has_user = type(d.user) == "table"
    local has_tuning = type(d.tuning) == "table"
    local has_pump = type(d.pump_eject) == "table"
    if has_user and has_tuning and has_pump then
        return d
    end

    if not has_user then
        if d.weapon_cfg ~= nil or d.ammo_drop_enabled ~= nil or d.enabled ~= nil then
            local user = {}
            for k, v in pairs(d) do
                if k ~= "tuning" and k ~= "user" and k ~= "pump_eject"
                    and k ~= "left_hand_pose" and k ~= "mag_hand_hold"
                    and k ~= "slide_dock" and k ~= "chamber" then
                    user[k] = v
                end
            end
            d.user = user
            has_user = true
        else
            local alt = nil
            pcall(function() alt = json.load_file("re7_vr/re7_vr_reload_probe.json") end)
            if type(alt) == "table" and (alt.weapon_cfg ~= nil or alt.enabled ~= nil) then
                d.user = alt
                has_user = true
            else
                d.user = d.user or {}
            end
        end
    end

    if not has_tuning then
        if type(d.left_hand_pose) == "table" then
            local tuning = {}
            for k, v in pairs(d) do
                if k ~= "user" and k ~= "tuning" and k ~= "pump_eject"
                    and k ~= "enabled" and k ~= "weapon_cfg"
                    and k ~= "ammo_drop_enabled" and k ~= "holster_grab_enabled"
                    and k ~= "fall_mode" and k ~= "throw" and k ~= "combat_by_wp"
                    and k ~= "block_try_reload" and k ~= "block_native_pump"
                    and k ~= "ammo_type_vr" then
                    tuning[k] = v
                end
            end
            d.tuning = tuning
            has_tuning = true
        else
            local root = nil
            pcall(function() root = json.load_file("re7_reload.json") end)
            if type(root) == "table" and type(root.left_hand_pose) == "table" then
                d.tuning = root
                has_tuning = true
            else
                d.tuning = d.tuning or {}
            end
        end
    end

    if not has_pump then
        local pump = nil
        pcall(function() pump = json.load_file("re7_vr/re7_vr_reload_pump.json") end)
        if type(pump) == "table" and type(pump.by_wp) == "table" then
            d.pump_eject = { by_wp = pump.by_wp }
        elseif type(pump) == "table" and type(pump.pump_eject) == "table" then
            d.pump_eject = pump.pump_eject
        else
            d.pump_eject = d.pump_eject or { by_wp = {} }
        end
    end

    -- Drop flat duplicates once sections exist.
    for _, k in ipairs({
        "enabled", "ammo_drop_enabled", "holster_grab_enabled", "fall_mode", "throw",
        "weapon_cfg", "combat_by_wp", "block_try_reload", "block_native_pump", "ammo_type_vr",
        "left_hand_pose", "mag_hand_hold", "mag_insert_hold", "mag_exit_default", "mag_exit_by_wp",
        "mag_exit_preview_sec", "use_mag_exit_pose", "mag_insert_enabled", "mag_dock_default",
        "mag_dock_by_wp", "ammo_joint_default", "ammo_joint_by_wp", "slide_dock", "chamber",
        "chamber_vis", "haptics", "anim", "weapon_sfx", "by_wp",
    }) do
        d[k] = nil
    end

    mr_cfg_write(d)
    return d
end

local function mr_cfg_patch(section, payload)
    local d = mr_cfg_ensure()
    d[section] = payload
    mr_cfg_write(d)
end
local motion_type = nil
pcall(function() motion_type = sdk.typeof("via.motion.Motion") end)

-- Isolated raycast physics module (local-count relief). Soft-require so timed
-- drop still works if the file is missing from autorun.
local drop_physics = nil
pcall(function() drop_physics = require("re7_vr_drop_physics") end)

local drop_mesh = nil
if drop_physics then drop_mesh = drop_physics.mesh end
if drop_mesh and drop_mesh.configure then
    pcall(function()
        drop_mesh.configure({
            part_index = 4,
            offset_y = -0.015,
        })
    end)
end

local ammo_holster = nil
pcall(function()
    local hap = require("re7_vr_haptics")
    if hap and hap.ammo then ammo_holster = hap.ammo end
end)
if not ammo_holster then
    ammo_holster = rawget(_G, "__re7_ammo_holster_mod")
end

local reload_ext = nil
pcall(function()
    package.loaded["re7_vr_reload_ext"] = nil
    reload_ext = require("re7_vr_reload_ext")
end)
if type(reload_ext) ~= "table" then
    reload_ext = {}
end

local reload_poser = nil
pcall(function() reload_poser = require("re7_vr_hand_poser") end)

local reload_slide = reload_ext.slide
local reload_support = reload_ext
MR._pump = reload_slide and reload_slide.pump

-- Open/close chamber / cylinder (B toggle + kick-up close).
-- Tube shells_insertion lives on chamber.shell (MR._shell alias).
MR._chamber = reload_ext.chamber
MR._chamber_vis = MR._chamber and MR._chamber.vis
MR._shell = MR._chamber and MR._chamber.shell

audio_manager.mod = reload_support.audio

function audio_manager.play(kind, opts)
    local m = audio_manager.mod
    if m and m.play then
        local ok, played = pcall(m.play, kind, opts)
        return ok and played == true
    end
    return false
end

function audio_manager.update_listener()
    local m = audio_manager.mod
    if m and m.update_listener then
        pcall(m.update_listener)
    end
end

local HOOK_SPECS = {
    {
        key = "PlayerGun.tryReload",
        type_name = "app.PlayerGun",
        method_name = "tryReload",
        family = "try_reload",
        post_bool_false = true,
    },
    {
        key = "WeaponGun.reload(Inventory)",
        type_name = "app.WeaponGun",
        method_name = "reload(app.Inventory)",
        family = "try_reload",
        post_bool_false = true,
    },
    {
        key = "PlayerGun.reload(Inventory)",
        type_name = "app.PlayerGun",
        method_name = "reload(app.Inventory)",
        family = "try_reload",
        post_bool_false = true,
    },
    -- Ammo-type change: observe + restore magwell if mag was dropped first.
    {
        key = "PlayerGun.tryChangeMode",
        type_name = "app.PlayerGun",
        method_name = "tryChangeMode",
        family = "change_mode",
        on_change_mode = true,
    },
    {
        key = "PlayerGun.changeMode",
        type_name = "app.PlayerGun",
        method_name = "changeMode",
        family = "change_mode",
        on_change_mode = true,
    },
    {
        key = "PlayerGun.processChangeMode",
        type_name = "app.PlayerGun",
        method_name = "processChangeMode",
        family = "change_mode",
        on_change_mode = true,
    },
    {
        key = "WeaponGun.changeMode(Inventory)",
        type_name = "app.WeaponGun",
        method_name = "changeMode(app.Inventory)",
        family = "change_mode",
        on_change_mode = true,
    },
    -- Fire block + pump arm (tryAttack is earlier than shootStart for FX suppress).
    {
        key = "PlayerGun.tryAttack",
        type_name = "app.PlayerGun",
        method_name = "tryAttack",
        family = "fire",
        on_fire = true,
        post_bool_false = true,
    },
    {
        key = "PlayerGun.shootStart",
        type_name = "app.PlayerGun",
        method_name = "shootStart",
        family = "fire",
        on_fire = true,
    },
    {
        key = "PlayerGun.shoot",
        type_name = "app.PlayerGun",
        method_name = "shoot",
        family = "fire",
        on_fire = true,
    },
    -- Cartridge/cock SFX via Wwise; block only shotgun cartridge trigger ids.
    {
        key = "WwiseContainerApp.trigger(uint)",
        type_name = "app.WwiseContainerApp",
        method_name = "trigger(System.UInt32)",
        family = "wwise_sfx",
        capture_trigger_id = true,
    },
    {
        key = "WwiseContainerApp.trigger(uint,RequestInfo)",
        type_name = "app.WwiseContainerApp",
        method_name = "trigger(System.UInt32, via.wwise.RequestInfo)",
        family = "wwise_sfx",
        capture_trigger_id = true,
    },
    {
        key = "WwiseContainerApp.trigger(uint,GameObject)",
        type_name = "app.WwiseContainerApp",
        method_name = "trigger(System.UInt32, via.GameObject)",
        family = "wwise_sfx",
        capture_trigger_id = true,
    },
    {
        key = "WwiseContainerApp.triggerByFsm(uint,RequestInfo)",
        type_name = "app.WwiseContainerApp",
        method_name = "triggerByFsm(System.UInt32, via.wwise.RequestInfo)",
        family = "wwise_sfx",
        capture_trigger_id = true,
    },
}

local function log_info(msg)
    if log and log.info then
        pcall(function() log.info(LOG_TAG .. " " .. tostring(msg)) end)
    end
end

local function log_warn(msg)
    if log and log.warn then
        pcall(function() log.warn(LOG_TAG .. " " .. tostring(msg)) end)
    end
end


local function read_static_uint(type_name, field_name)
    local v = nil
    pcall(function()
        local td = sdk.find_type_definition(type_name)
        if not td then return end
        local f = td:get_field(field_name)
        if not f then return end
        v = f:get_data(nil)
    end)
    if type(v) == "number" then return v & 0xFFFFFFFF end
    return nil
end

local function refresh_pump_sfx_ids()
    local ids = {}
    local names = {}
    local specs = {
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR_CARTRIDGE_SHOTGUN", "SND_DF_WP_MTR_CARTRIDGE_SHOTGUN" },
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR_CARTRIDGE_SHOTGUN", "SND_PHY_WP_MTR_CARTRIDGE" },
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR_CARTRIDGE", "SND_DF_WP_MTR_CARTRIDGE" },
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR_CARTRIDGE", "SND_PHY_WP_MTR_CARTRIDGE" },
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR", "SND_DF_WP_MTR_CARTRIDGE_SHOTGUN" },
        { "app.wwise.TRIGGER_SND_EVENTLIST_WP_MTR", "SND_PHY_WP_MTR_CARTRIDGE" },
    }
    for _, s in ipairs(specs) do
        local id = read_static_uint(s[1], s[2])
        if id and id ~= 0 then
            ids[id] = s[2]
            names[#names + 1] = string.format("%s=%d", s[2], id)
        end
    end
    MR.pump_sfx_ids = ids
    MR.pump_sfx_names = names
    return #names > 0
end

local function is_pump_sfx_id(id)
    if type(id) ~= "number" then return false end
    id = id & 0xFFFFFFFF
    if MR.pump_sfx_ids[id] ~= nil then return true end
    -- Learned IDs during a pump-suppress scrub window (persists for session).
    local learned = MR.pump_sfx_learned
    return type(learned) == "table" and learned[id] == true
end

local function read_wwise_trigger_id(args)
    local id = nil
    pcall(function() id = sdk.to_int64(args[3]) end)
    if type(id) ~= "number" then
        pcall(function() id = sdk.to_int64(args[2]) end)
    end
    if type(id) ~= "number" then return nil end
    return id & 0xFFFFFFFF
end

local function managed_alive(obj)
    if not obj then return false end
    if sdk.is_valid_obj then
        local okv, valid = pcall(function() return sdk.is_valid_obj(obj) end)
        if okv and valid == false then return false end
    end
    local ok, addr = pcall(function() return obj:get_address() end)
    if not ok or addr == nil or addr == 0 then return false end
    local ok2, td = pcall(function() return obj:get_type_definition() end)
    return ok2 and td ~= nil
end

local function read_system_string(s)
    if s == nil then return nil end
    if type(s) == "string" then return s end
    local ok, v = pcall(function()
        if s.call then return tostring(s:call("ToString")) end
        return tostring(s)
    end)
    if ok and type(v) == "string" then
        v = v:gsub("%z.*", "")
        if v ~= "" and not v:find("REManagedObject", 1, true) then
            return v
        end
    end
    return nil
end

local function bump_counter(key)
    MR.counters[key] = (MR.counters[key] or 0) + 1
end

local function get_player_go()
    -- Title/main menu: re8vr.status is nil. Never walk a stale player GO —
    -- getComponent throws InvalidOperationException and hammers perf.
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    if r == nil or r.status == nil then
        return nil
    end
    if r.player and managed_alive(r.player) then
        return r.player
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

-- True while an in-game player session is live (not title / main menu).
local function mr_in_gameplay()
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    if r == nil or r.status == nil then
        return false
    end
    return true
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

local function get_player_gun()
    local pg = find_player_component("app.PlayerGun")
    if pg then return pg end
    return find_player_component("app.CH8PlayerGun")
        or find_player_component("app.PlayerGunPl2001")
end

local function get_weapon_gun_from(player_gun)
    if not player_gun then return nil end
    local wg = nil
    pcall(function() wg = player_gun:get_field("WeaponGun") end)
    if managed_alive(wg) then return wg end
    return nil
end

local function get_inventory_from(player_gun)
    if not player_gun then return nil end
    local inv = nil
    pcall(function() inv = player_gun:get_field("Inventory") end)
    if managed_alive(inv) then return inv end
    return nil
end

-- Live ammo model: WeaponGun load + reserve (Inventory bullet stack).
local function read_ammo_snapshot()
    local out = {
        ok = false,
        weapon_name = "",
        load_num = -1,
        max_load_num = -1,
        bullet_stack_num = -1,
        inv_stack_num = -1,
        bullet_item_data_id = "",
        is_ammo_empty = false,
        is_ammo_full = false,
        is_reloadable = false,
        has_unlimited_ammo = false,
        is_load_infinity = false,
        is_stack_infinity = false,
    }

    local player_gun = get_player_gun()
    if not player_gun then
        MR.ammo = out
        return out
    end

    local weapon_gun = get_weapon_gun_from(player_gun)
    local inv = get_inventory_from(player_gun)
    if not weapon_gun then
        MR.ammo = out
        return out
    end

    out.ok = true
    pcall(function()
        local go = weapon_gun:call("get_GameObject")
        if go then
            out.weapon_name = read_system_string(go:call("get_Name")) or ""
        end
    end)
    pcall(function() out.load_num = tonumber(weapon_gun:call("get_loadNum")) or -1 end)
    pcall(function() out.max_load_num = tonumber(weapon_gun:call("get_maxLoadNum")) or -1 end)
    pcall(function() out.bullet_stack_num = tonumber(weapon_gun:call("get_bulletStackNum")) or -1 end)
    pcall(function()
        out.bullet_item_data_id = read_system_string(weapon_gun:call("get_bulletItemDataID")) or ""
    end)
    pcall(function() out.is_ammo_empty = weapon_gun:call("get_isMagazineEmpty") == true end)
    pcall(function() out.is_ammo_full = weapon_gun:call("get_isMagazineFull") == true end)
    pcall(function() out.is_load_infinity = weapon_gun:call("get_isLoadNumInfinity") == true end)
    pcall(function() out.is_stack_infinity = weapon_gun:call("get_isBulletStackNumInfinity") == true end)

    if inv then
        pcall(function()
            out.is_reloadable = weapon_gun:call("isReloadable(app.Inventory)", inv) == true
        end)
        pcall(function() out.has_unlimited_ammo = inv:call("hasUnlimitedAmmo") == true end)
        if out.bullet_item_data_id ~= "" then
            pcall(function()
                out.inv_stack_num = tonumber(
                    inv:call("getTotalStackNum(System.String, System.Boolean)",
                        out.bullet_item_data_id, false)) or -1
            end)
        end
    end

    MR.ammo = out
    return out
end

-- LHP capture helper: play native reload *animation* via RELOAD input pulse.
-- Never calls reload(Inventory) or tryReload from Lua (those can silent-restore ammo).
MR.play_native_reload_helper = function()
    local player_gun = get_player_gun()
    local wg = player_gun and get_weapon_gun_from(player_gun)
    local inv = player_gun and get_inventory_from(player_gun)
    if not player_gun or not wg then
        MR._native_reload_helper_status = "No PlayerGun / WeaponGun"
        log_warn("native reload helper: missing gun")
        return false
    end

    local md = MR.ammo_drop
    if md and (md.state == "IN_HAND" or md.state == "OUT" or md.state == "DROPPING"
        or md.mag_is_dropped == true or md.ammo_dropped == true) then
        MR._native_reload_helper_status = "Seat the mag first (ammo is out)"
        return false
    end

    -- Native reload anim will not start if already full — nick one shell for capture.
    local nicked = false
    local load_n, max_n = -1, -1
    local reloadable = nil
    pcall(function()
        load_n = tonumber(wg:call("get_loadNum")) or -1
        max_n = tonumber(wg:call("get_maxLoadNum")) or -1
        if max_n < 0 then
            max_n = tonumber(wg:call("get_MaxLoadNum")) or -1
        end
        if load_n >= 0 and max_n > 0 and load_n >= max_n then
            wg:call("set_loadNum(System.Int32)", max_n - 1)
            load_n = max_n - 1
            nicked = true
        end
        if inv then
            reloadable = wg:call("isReloadable(app.Inventory)", inv) == true
        end
    end)
    if reloadable == false then
        MR._native_reload_helper_status = string.format(
            "Not reloadable (need reserve ammo). load=%s/%s nicked=%s",
            tostring(load_n), tostring(max_n), tostring(nicked))
        return false
    end

    -- Bypass Manual Reload tryReload block; call tryReload/reload directly.
    MR._native_reload_helper_until = os.clock() + 6.0
    MR._native_reload_pulse_until = os.clock() + 1.0
    MR._native_reload_pulse_frames = 0
    MR._native_reload_helper_note = ""

    MR._native_reload_helper_status = string.format(
        "Pulsing RELOAD input (anim path). nicked=%s load=%s/%s",
        tostring(nicked), tostring(load_n), tostring(max_n))
    log_info("native reload helper: " .. MR._native_reload_helper_status)
    return true
end

-- Call PlayerGun.tryReload directly during UpdateHID bypass window.
-- PlayerGun.tryReload is the method that triggers the native reload
-- *animation* (WeaponGun.tryReload just does ammo math).
MR._pulse_native_reload_input = function()
    local until_t = tonumber(MR._native_reload_pulse_until) or 0
    if until_t <= 0 or os.clock() >= until_t then
        return false
    end
    local pg = get_player_gun()
    if not managed_alive(pg) then return false end
    -- Bypass hook block so tryReload runs the original (anim-triggering) code.
    rawset(_G, "__vr_mag_ammo_commit_bypass", true)
    pcall(function() pg:call("tryReload") end)
    rawset(_G, "__vr_mag_ammo_commit_bypass", nil)
    MR._native_reload_pulse_frames = (MR._native_reload_pulse_frames or 0) + 1
    MR._native_reload_helper_note = string.format(
        "pulse frames=%d", MR._native_reload_pulse_frames)
    return true
end

--------------------------------------------------
-- Baseline ammo drop (handgun + B button + _04)
--------------------------------------------------

local function vec3_pack(v)
    if not v then return nil end
    local x, y, z = nil, nil, nil
    pcall(function()
        x = tonumber(v.x)
        y = tonumber(v.y)
        z = tonumber(v.z)
    end)
    if x == nil or y == nil or z == nil then return nil end
    return { x = x, y = y, z = z }
end

local function ammo_drop_publish_globals()
    local md = MR.ammo_drop
    if weapon_drop.sync_active then
        pcall(weapon_drop.sync_active)
    end
    local in_hand = md.state == "IN_HAND"
    local out_blocking = (md.state == "DROPPING" or md.state == "OUT" or md.state == "INSERTING")
    -- Only block holsters while actively holding ammo (IN_HAND/INSERTING).
    -- OUT/DROPPING (mag on floor) does not block — player can switch weapons.
    _G.__vr_ammo_in_left_hand = in_hand
    _G.__vr_ammo_dropped = out_blocking
    _G.__vr_ammo_blocks_weapon_holster = in_hand or md.state == "INSERTING"
    _G.__vr_ammo_insert_active = md.state == "INSERTING"
    -- Dedicated LHP signal: do not flip __vr_ammo_in_left_hand during INSERTING.
    _G.__vr_ammo_insert_arm_follow = md.state == "INSERTING"
        and md._insert_arm_follow == true
end

local function ammo_drop_mag_blocks_weapon_holster()
    local md = MR.ammo_drop
    if md.enabled ~= true then return false end
    -- Only block holsters while actively holding/inserting ammo.
    -- OUT/DROPPING (mag on floor) is fine — player can switch weapons.
    return md.state == "IN_HAND" or md.state == "INSERTING"
end

local function ammo_drop_clear_globals()
    _G.__vr_ammo_dropped = false
    _G.__vr_ammo_blocks_weapon_holster = false
    _G.__vr_ammo_in_left_hand = false
    _G.__vr_ammo_insert_active = false
    _G.__vr_ammo_insert_arm_follow = false
    -- Only tear down IAF when a return-blend is active (or stuck override after insert).
    if MR._iaf_releasing == true then
        pcall(MR._iaf_hard_clear)
    end
end

local function ammo_drop_is_blocking_reload()
    local md = MR.ammo_drop
    if md.enabled ~= true then return false end
    if md.state == "IN_HAND" or md.state == "INSERTING" then return true end
    return md.state == "DROPPING" or md.state == "OUT"
end

local function ammo_drop_stop_motion()
    local md = MR.ammo_drop
    md.fall.active = false
    if drop_physics and drop_physics.reset then
        pcall(function() drop_physics.reset("motion stopped") end)
    end
end

local function ammo_drop_can_grab()
    local md = MR.ammo_drop
    if md.enabled ~= true or md.holster_grab_enabled ~= true then return false end
    if md.state == "IN_HAND" or md.state == "INSERTING" then return false end

    -- Must not call mr_resolve_edit_weapon_name here: that local is declared
    -- later in this chunk, so a direct call binds the GLOBAL (nil) and throws.
    local wp = nil
    do
        local fn = MR.resolve_edit_weapon_name or MR._current_weapon_name
        if type(fn) == "function" then
            local ok, v = pcall(fn)
            if ok and type(v) == "string" and v ~= "" then wp = v end
        end
        if not wp and type(md.weapon_name) == "string" and md.weapon_name ~= "" then
            wp = md.weapon_name
        end
    end

    -- Shells path (new vs Backup 7.26): grab from SEATED/OUT with free tube + reserve.
    if wp and MR.wcfg.shells_on(wp) then
        -- Open-chamber weapons: shells only while chamber/cylinder is open.
        if MR.wcfg.open_chamber_on(wp) then
            local allow = false
            local open = false
            local spent = rawget(_G, "__vr_chamber_spent") == true
            local extracted = rawget(_G, "__vr_chamber_extracted") == true
            if MR._chamber and MR._chamber.allows_shell_insert then
                local ok_a, v = pcall(MR._chamber.allows_shell_insert, wp)
                allow = ok_a and v == true
            elseif MR._chamber and MR._chamber.is_open then
                local ok_o, v = pcall(MR._chamber.is_open)
                allow = ok_o and v == true
            end
            if MR._chamber and MR._chamber.is_open then
                local ok_o, v = pcall(MR._chamber.is_open)
                open = ok_o and v == true
            end
            if not allow then
                return false
            end
        end
        if md.state ~= "SEATED" and md.state ~= "OUT" then
            return false
        end
        if not MR._shell or not MR._shell.read_snapshot then return false end
        local snap = nil
        pcall(function() snap = MR._shell.read_snapshot() end)
        if not snap or snap.ok ~= true then
            return false
        end
        local free = tonumber(snap.free) or 0
        local load_n = tonumber(snap.load) or -1
        local max_n = tonumber(snap.max_load) or -1
        local reserve = tonumber(snap.reserve) or 0
        -- Extracted casing: loadNum may still count the vacated slot.
        if free <= 0 and rawget(_G, "__vr_chamber_extracted") == true then
            free = 1
        end
        if free <= 0 then
            return false
        end
        if snap.unlimited ~= true and reserve <= 0 then
            return false
        end
        return true
    end

    -- Mag path = Backup 7.26: holster re-arm when active weapon mag is out.
    local dropped = md.ammo_dropped == true or md.mag_is_dropped == true
        or md.state == "OUT" or md.state == "DROPPING"
    if not dropped then return false end

    -- Out of reserve: deny pouch grab (caller plays double deny haptic). Keep
    -- mag-out until the player picks up ammo. Still allow if the dropped mag
    -- still carries rounds (tactical cache / saved_load).
    do
        local snap = read_ammo_snapshot()
        if snap and snap.ok == true then
            if snap.has_unlimited_ammo == true or snap.is_stack_infinity == true then
                return true
            end
            local reserve = tonumber(snap.inv_stack_num) or 0
            if reserve > 0 then return true end
        end
        local saved = tonumber(md.saved_load) or tonumber(MR.ammo_saved_load) or 0
        if saved > 0 then return true end
        if reload_slide and reload_slide.get_ammo_state
            and type(wp) == "string" and wp ~= "" then
            local ok_s, st = pcall(function()
                return reload_slide.get_ammo_state(wp)
            end)
            if ok_s and st and (tonumber(st.cached_dropped_ammo) or 0) > 0 then
                return true
            end
        end
        return false
    end
end

local function ammo_drop_resolve_l_hand_joint()
    local md = MR.ammo_drop
    local j = md.lh_joint
    if managed_alive(j) then
        return j, md.lh_joint_name or "L_Hand"
    end
    md.lh_joint = nil
    md.lh_joint_name = ""
    local player = get_player_go()
    if not player then return nil, "" end
    local tf = nil
    pcall(function() tf = player:call("get_Transform") end)
    if not tf then return nil, "" end
    -- Chapter.Chapter3.Pl0000: body wrist is L_Hand (reach-clamped), not controller IK.
    for _, name in ipairs({ "L_Hand", "L_Hand_s", "L_Palm", "l_arm_wrist" }) do
        local jj = nil
        pcall(function() jj = tf:call("getJointByName", name) end)
        if managed_alive(jj) then
            md.lh_joint = jj
            md.lh_joint_name = name
            return jj, name
        end
    end
    return nil, ""
end

local function ammo_drop_resolve_hand_pose()
    local md = MR.ammo_drop
    local pos, rot = nil, nil
    local src = "none"
    local ik_pos = nil

    -- Prefer clamped body wrist so mag cannot follow controller past arm reach.
    do
        local j, jname = ammo_drop_resolve_l_hand_joint()
        if j then
            pcall(function()
                local p = j:call("get_Position")
                if p and type(p.x) == "number" then
                    pos = { x = p.x, y = p.y, z = p.z }
                end
                local q = j:call("get_Rotation")
                if q then rot = { w = q.w, x = q.x, y = q.y, z = q.z } end
            end)
            if pos then src = jname ~= "" and jname or "L_Hand" end
        end
    end

    if not pos then
        if re8vr and re8vr.left_hand_ik_transform then
            pcall(function()
                local p = re8vr.left_hand_ik_transform:call("get_Position")
                if p and type(p.x) == "number" then
                    ik_pos = { x = p.x, y = p.y, z = p.z }
                end
            end)
        end
        if ik_pos then
            pos = ik_pos
            src = "ik_transform"
            if re8vr and re8vr.left_hand_ik_transform then
                pcall(function()
                    local q = re8vr.left_hand_ik_transform:call("get_Rotation")
                    if q then rot = { w = q.w, x = q.x, y = q.y, z = q.z } end
                end)
            end
        end
    end
    if not pos then
        local pose_fn = rawget(_G, "__re7_holster_get_left_hand_world_pose")
        if type(pose_fn) == "function" then
            pcall(function()
                local p, r = pose_fn()
                pos, rot = p, r
            end)
            if pos then src = "holster_pose" end
        end
    end
    if not pos then
        local pos_fn = rawget(_G, "__re7_holster_get_left_hand_world")
        if type(pos_fn) == "function" then
            pcall(function() pos = pos_fn() end)
            if pos then src = "holster_world" end
        end
    end
    if not rot and vrmod then
        pcall(function()
            local idx_fn = rawget(_G, "__re7_holster_lh_ctrl_idx")
            local idx = 1
            if type(idx_fn) == "function" then idx = idx_fn() or 1 end
            local m = vrmod:get_transform(idx)
            if m and m[0] and m[1] and m[2] then
                local c0, c1, c2 = m[0], m[1], m[2]
                local tr = c0.x + c1.y + c2.z
                local w, x, y, z
                if tr > 0 then
                    local s = math.sqrt(tr + 1) * 2
                    w, x, y, z = 0.25 * s, (c1.z - c2.y) / s, (c2.x - c0.z) / s, (c0.y - c1.x) / s
                else
                    w, x, y, z = 1, 0, 0, 0
                end
                rot = { w = w, x = x, y = y, z = z }
            end
        end)
    end

    if not pos then return nil, nil end
    return pos, rot
end

-- Hold offset in hand-local space (not world axes).
local function ammo_drop_quat_rotate_vec(q, vx, vy, vz)
    if not q then return vx, vy, vz end
    local ox, oy, oz = vx, vy, vz
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local off = Vector3f.new(vx, vy, vz)
        local world_off = hq * off
        ox, oy, oz = world_off.x, world_off.y, world_off.z
    end)
    return ox, oy, oz
end

local function ammo_drop_quat_inv_rotate_vec(q, vx, vy, vz)
    if not q then return vx, vy, vz end
    local ox, oy, oz = vx, vy, vz
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local inv = hq:conjugate()
        local delta = Vector3f.new(vx, vy, vz)
        local local_off = inv * delta
        ox, oy, oz = local_off.x, local_off.y, local_off.z
    end)
    return ox, oy, oz
end

local function ammo_drop_quat_mul(a, b)
    local out = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    if not a or not b then return out end
    pcall(function()
        local qa = Quaternion.new(a.w or 1.0, a.x or 0.0, a.y or 0.0, a.z or 0.0)
        local qb = Quaternion.new(b.w or 1.0, b.x or 0.0, b.y or 0.0, b.z or 0.0)
        local t = qa * qb
        out = { w = t.w, x = t.x, y = t.y, z = t.z }
    end)
    return out
end

-- quat_from_ypr: yaw(Z) * pitch(Y) * roll(X), degrees.
local function ammo_drop_quat_from_ypr(yaw_deg, pitch_deg, roll_deg)
    local hy = math.rad(tonumber(yaw_deg) or 0.0) * 0.5
    local hp = math.rad(tonumber(pitch_deg) or 0.0) * 0.5
    local hr = math.rad(tonumber(roll_deg) or 0.0) * 0.5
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

local function mr_resolve_edit_weapon_name()
    -- Resolve live equipped GO name (must not depend on drop-session weapon_name).
    local wp = nil
    pcall(function()
        local player_gun = get_player_gun()
        local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
        if not weapon_gun then return end
        local go = weapon_gun:call("get_GameObject")
        if go then
            wp = read_system_string(go:call("get_Name")) or ""
        end
    end)
    if (not wp or wp == "") and type(MR.ammo) == "table"
        and type(MR.ammo.weapon_name) == "string" and MR.ammo.weapon_name ~= "" then
        wp = MR.ammo.weapon_name
    end
    if (not wp or wp == "") and MR.ammo_drop
        and type(MR.ammo_drop.weapon_name) == "string" and MR.ammo_drop.weapon_name ~= "" then
        wp = MR.ammo_drop.weapon_name
    end
    if wp == "" then wp = nil end
    return wp
end

local function mr_read_load_num()
    local load_n = -1
    pcall(function()
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        if wg then
            load_n = tonumber(wg:call("get_loadNum")) or -1
        elseif pg then
            load_n = tonumber(pg:call("get_loadNum")) or -1
        end
    end)
    return load_n
end

local function mr_current_weapon_name()
    local name = ""
    pcall(function()
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        if not wg then return end
        local go = wg:call("get_GameObject")
        if go then
            name = read_system_string(go:call("get_Name")) or ""
        end
    end)
    if name == "" then
        name = mr_resolve_edit_weapon_name() or ""
    end
    return name
end

MR._read_load_num = mr_read_load_num
MR._current_weapon_name = mr_current_weapon_name
MR.resolve_edit_weapon_name = mr_resolve_edit_weapon_name

-- Per-weapon manual reload config (methods on MR.wcfg — no main-chunk locals).
MR.wcfg = {}

function MR.wcfg.blank()
    return {
        manual_reload = false,
        ammo_type_vr = false,
        mag_reload = true,
        needs_rack = true,
        needs_pump = false,
        open_chamber = false,
        shells_insertion = false,
        shells_per_insert = 1,
        shells_insert_to_exit = false,
        -- Shells insert: LH IK follows ammo joint into loading gate (off by default).
        enable_shell_insert_anim = false,
        manual_ammo_change = false,
        chamber_bullet_vis = false,
        suppress_twohand_grip = false,
        force_extract = false,
        -- Mag insert: LH IK follows joint via grab-hold offset (off by default).
        insert_arm_follow = false,
    }
end

function MR.wcfg.ensure(wp)
    if type(wp) ~= "string" or wp == "" then return nil end
    MR.weapon_cfg = MR.weapon_cfg or {}
    local e = MR.weapon_cfg[wp]
    if type(e) ~= "table" then
        e = MR.wcfg.blank()
        MR.weapon_cfg[wp] = e
    else
        local blank = MR.wcfg.blank()
        for k, def in pairs(blank) do
            if e[k] == nil then e[k] = def end
        end
    end
    return e
end

function MR.wcfg.get(wp, key)
    local e = MR.wcfg.ensure(wp)
    if not e then return false end
    return e[key] == true
end

function MR.wcfg.set(wp, key, val)
    local e = MR.wcfg.ensure(wp)
    if not e then return end
    e[key] = val == true
    if key == "needs_pump" and val == true then
        e.needs_rack = false
    elseif key == "needs_rack" and val == true then
        e.needs_pump = false
    end
    if key == "shells_insertion" and val == true then
        e.mag_reload = false
    elseif key == "mag_reload" and val == true then
        e.shells_insertion = false
        e.manual_ammo_change = false
        e.chamber_bullet_vis = false
        e.force_extract = false
    end
    -- Manual ammo change requires shells + open chamber; excludes chamber_bullet_vis.
    -- needs_rack may stay on (chamber open + slide rack after empty insert).
    if key == "manual_ammo_change" and val == true then
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.chamber_bullet_vis = false
    end
    -- Chamber bullet slots: shells + open chamber; excludes manual_ammo_change.
    if key == "chamber_bullet_vis" and val == true then
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.manual_ammo_change = false
        e.force_extract = false
    end
    if key == "shells_insertion" and val ~= true then
        e.manual_ammo_change = false
        e.chamber_bullet_vis = false
        e.force_extract = false
    end
    if key == "open_chamber" and val ~= true then
        e.manual_ammo_change = false
        e.chamber_bullet_vis = false
        e.force_extract = false
    end
    if key == "manual_ammo_change" and val ~= true then
        e.force_extract = false
    end
    if key == "suppress_twohand_grip" and val ~= true then
        e.force_extract = false
    end
    -- Force extract: pull-to-extract; requires suppress + manual ammo change.
    -- Compatible with needs_rack (empty → extract → insert → rack).
    if key == "force_extract" and val == true then
        e.suppress_twohand_grip = true
        e.manual_ammo_change = true
        e.shells_insertion = true
        e.open_chamber = true
        e.mag_reload = false
        e.chamber_bullet_vis = false
    end
    -- Open chamber uses B for toggle; disable mag B-drop for this weapon.
    -- Compatible with needs_rack / needs_pump (orthogonal roles).
    if key == "open_chamber" and val == true then
        e.mag_reload = false
    elseif key == "mag_reload" and val == true then
        e.open_chamber = false
        e.manual_ammo_change = false
        e.chamber_bullet_vis = false
        e.force_extract = false
        if MR._chamber and MR._chamber.clear then
            pcall(function() MR._chamber.clear("cfg_mag_on") end)
        end
        if MR._chamber_vis and MR._chamber_vis.clear then
            pcall(function() MR._chamber_vis.clear("cfg_mag_on") end)
        end
    end
    -- Keep slide requires_rack map aligned whenever rack/pump/manual/chamber flags change.
    -- Always write the map (not only when manual_reload): empty-fire / insert arm
    -- and reload JSON migrate both read requires_rack_by_wp.
    if key == "needs_rack" or key == "needs_pump" or key == "manual_reload"
        or key == "open_chamber" or key == "force_extract"
        or key == "manual_ammo_change" or key == "shells_insertion" then
        local s = MR.slide_dock
        if type(s) == "table" then
            s.requires_rack_by_wp = s.requires_rack_by_wp or {}
            s.requires_rack_by_wp[wp] = e.needs_rack == true
        end
    end
    if key == "needs_pump" and val ~= true and MR._pump and MR._pump.clear then
        pcall(function() MR._pump.clear("cfg_needs_pump_off") end)
    end
    if key == "manual_reload" and val ~= true and MR._pump and MR._pump.clear then
        pcall(function() MR._pump.clear("cfg_manual_off") end)
    end
    if key == "manual_reload" and val ~= true and reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("cfg_manual_off") end)
    end
    if key == "manual_reload" and val ~= true and MR._chamber and MR._chamber.clear then
        pcall(function() MR._chamber.clear("cfg_manual_off") end)
    end
    if key == "open_chamber" and val ~= true and MR._chamber and MR._chamber.clear then
        pcall(function() MR._chamber.clear("cfg_open_chamber_off") end)
    end
    if key == "open_chamber" and val ~= true and MR._chamber_vis and MR._chamber_vis.clear then
        pcall(function() MR._chamber_vis.clear("cfg_open_chamber_off") end)
    end
    if key == "chamber_bullet_vis" and val ~= true and MR._chamber_vis and MR._chamber_vis.clear then
        pcall(function() MR._chamber_vis.clear("cfg_chamber_vis_off") end)
    end
end

function MR.wcfg.shells_per_insert(wp)
    local e = MR.wcfg.ensure(wp)
    if not e then return 1 end
    local n = tonumber(e.shells_per_insert)
    -- 0 = fill to max (mag-style from inventory); 1 / 2 = fixed count.
    if n == 0 then return 0 end
    if n == 2 then return 2 end
    return 1
end

function MR.wcfg.set_shells_per_insert(wp, n)
    local e = MR.wcfg.ensure(wp)
    if not e then return end
    local v = tonumber(n)
    if v == 0 then
        e.shells_per_insert = 0
    elseif v == 2 then
        e.shells_per_insert = 2
    else
        e.shells_per_insert = 1
    end
end

function MR.wcfg.shells_fill_max(wp)
    return MR.wcfg.shells_per_insert(wp) == 0
end

function MR.pack_active()
    return MR.enabled == true and rawget(_G, "__vr_reloaded_master_enabled") ~= false
end

function MR.wcfg.manual_on(wp)
    if not MR.pack_active() then return false end
    if type(wp) ~= "string" or wp == "" then
        wp = mr_resolve_edit_weapon_name()
    end
    if not wp then return false end
    return MR.wcfg.get(wp, "manual_reload")
end

function MR.wcfg.mag_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "mag_reload")
end

function MR.wcfg.pump_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "needs_pump")
end

function MR.wcfg.shells_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "shells_insertion")
end

function MR.wcfg.open_chamber_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "open_chamber")
end

function MR.wcfg.suppress_twohand_grip_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "suppress_twohand_grip")
end

function MR.wcfg.force_extract_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    local e = MR.wcfg.ensure(wp)
    if not e then return false end
    -- Explicit opt-in only (suppress + MAC alone must not imply force extract).
    return e.force_extract == true
        and e.shells_insertion == true
        and e.open_chamber == true
        and e.chamber_bullet_vis ~= true
end

function MR.wcfg.manual_ammo_change_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    local e = MR.wcfg.ensure(wp)
    if not e then return false end
    return e.manual_ammo_change == true
        and e.shells_insertion == true
        and e.open_chamber == true
        and e.chamber_bullet_vis ~= true
end

function MR.wcfg.chamber_bullet_vis_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    local e = MR.wcfg.ensure(wp)
    if not e then return false end
    return e.chamber_bullet_vis == true
        and e.shells_insertion == true
        and e.open_chamber == true
        and e.manual_ammo_change ~= true
end

function MR.wcfg.shells_insert_to_exit(wp)
    return MR.wcfg.get(wp, "shells_insert_to_exit")
end

function MR.wcfg.enable_shell_insert_anim_on(wp)
    if not MR.wcfg.shells_on(wp) then return false end
    return MR.wcfg.get(wp, "enable_shell_insert_anim")
end

function MR.wcfg.insert_arm_follow_on(wp)
    if not MR.wcfg.manual_on(wp) then return false end
    return MR.wcfg.get(wp, "insert_arm_follow")
end

function MR.chamber_vis_nodes(wp)
    MR.chamber_vis = MR.chamber_vis or { nodes_by_wp = {} }
    MR.chamber_vis.nodes_by_wp = MR.chamber_vis.nodes_by_wp or {}
    if type(wp) ~= "string" or wp == "" then return nil end
    local list = MR.chamber_vis.nodes_by_wp[wp]
    if type(list) ~= "table" or #list < 1 then return nil end
    return list
end

function MR.chamber_vis_set_nodes(wp, list)
    MR.chamber_vis = MR.chamber_vis or { nodes_by_wp = {}, open_hide_by_wp = {} }
    MR.chamber_vis.nodes_by_wp = MR.chamber_vis.nodes_by_wp or {}
    if type(wp) ~= "string" or wp == "" then return end
    if type(list) ~= "table" or #list < 1 then
        MR.chamber_vis.nodes_by_wp[wp] = nil
        return
    end
    local out = {}
    for _, nm in ipairs(list) do
        if type(nm) == "string" and nm ~= "" then
            out[#out + 1] = nm
        end
    end
    if #out < 1 then
        MR.chamber_vis.nodes_by_wp[wp] = nil
    else
        MR.chamber_vis.nodes_by_wp[wp] = out
    end
end

function MR.chamber_vis_open_hide(wp)
    MR.chamber_vis = MR.chamber_vis or { nodes_by_wp = {}, open_hide_by_wp = {} }
    MR.chamber_vis.open_hide_by_wp = MR.chamber_vis.open_hide_by_wp or {}
    if type(wp) ~= "string" or wp == "" then return nil end
    local list = MR.chamber_vis.open_hide_by_wp[wp]
    if type(list) ~= "table" or #list < 1 then return nil end
    return list
end

function MR.chamber_vis_set_open_hide(wp, list)
    MR.chamber_vis = MR.chamber_vis or { nodes_by_wp = {}, open_hide_by_wp = {} }
    MR.chamber_vis.open_hide_by_wp = MR.chamber_vis.open_hide_by_wp or {}
    if type(wp) ~= "string" or wp == "" then return end
    if type(list) ~= "table" or #list < 1 then
        MR.chamber_vis.open_hide_by_wp[wp] = nil
        return
    end
    local out = {}
    for _, nm in ipairs(list) do
        if type(nm) == "string" and nm ~= "" then
            out[#out + 1] = nm
        end
    end
    if #out < 1 then
        MR.chamber_vis.open_hide_by_wp[wp] = nil
    else
        MR.chamber_vis.open_hide_by_wp[wp] = out
    end
end

function MR.wcfg.ammo_holster_on(wp)
    return MR.wcfg.mag_on(wp) or MR.wcfg.shells_on(wp)
end

function MR.wcfg.migrate_from_legacy()
    MR.weapon_cfg = MR.weapon_cfg or {}
    local by = MR.combat_by_wp
    if type(by) == "table" then
        for wp, e in pairs(by) do
            if type(wp) == "string" and type(e) == "table" then
                local cfg = MR.wcfg.ensure(wp)
                if e.block_try_reload ~= nil then
                    cfg.manual_reload = e.block_try_reload == true
                end
                if e.ammo_type_vr ~= nil then
                    cfg.ammo_type_vr = e.ammo_type_vr == true
                end
                if e.block_native_pump == true then
                    cfg.needs_pump = true
                    cfg.needs_rack = false
                end
            end
        end
    end
    local s = MR.slide_dock
    if type(s) == "table" and type(s.requires_rack_by_wp) == "table" then
        for wp, v in pairs(s.requires_rack_by_wp) do
            if type(wp) == "string" then
                local cfg = MR.wcfg.ensure(wp)
                if cfg.needs_pump ~= true then
                    cfg.needs_rack = v == true
                end
            end
        end
    end
    if type(s) == "table" then
        s.requires_rack_by_wp = s.requires_rack_by_wp or {}
        for wp, cfg in pairs(MR.weapon_cfg) do
            if type(cfg) == "table" then
                s.requires_rack_by_wp[wp] = cfg.needs_rack == true
            end
        end
    end
end

function MR.wcfg.snapshot_for_save()
    local out = {}
    local src = MR.weapon_cfg
    if type(src) ~= "table" then return out end
    for wp, e in pairs(src) do
        if type(wp) == "string" and type(e) == "table" then
            out[wp] = {
                manual_reload = e.manual_reload == true,
                ammo_type_vr = e.ammo_type_vr == true,
                mag_reload = e.mag_reload == true,
                needs_rack = e.needs_rack == true,
                needs_pump = e.needs_pump == true,
                open_chamber = e.open_chamber == true,
                shells_insertion = e.shells_insertion == true,
                shells_per_insert = (function()
                    local spi = tonumber(e.shells_per_insert)
                    if spi == 0 then return 0 end
                    if spi == 2 then return 2 end
                    return 1
                end)(),
                shells_insert_to_exit = e.shells_insert_to_exit == true,
                enable_shell_insert_anim = e.enable_shell_insert_anim == true,
                manual_ammo_change = e.manual_ammo_change == true,
                chamber_bullet_vis = e.chamber_bullet_vis == true,
                suppress_twohand_grip = e.suppress_twohand_grip == true,
                force_extract = e.force_extract == true,
                insert_arm_follow = e.insert_arm_follow == true,
            }
        end
    end
    return out
end

-- combat_flag fallback for hooks/UI; weapon_cfg is the source of truth.
local function combat_flag(key, wp)
    wp = wp or mr_resolve_edit_weapon_name()
    if not wp then
        if key == "block_try_reload" then return false end
        if key == "block_native_pump" then return false end
        if key == "ammo_type_vr" then return false end
        return false
    end
    if key == "block_try_reload" then
        return MR.wcfg.manual_on(wp)
    end
    if key == "block_native_pump" then
        return MR.wcfg.pump_on(wp)
    end
    if key == "ammo_type_vr" then
        return MR.wcfg.manual_on(wp) and MR.wcfg.get(wp, "ammo_type_vr")
    end
    return false
end

local function get_mag_hand_hold_entry()
    local root = MR.mag_hand_hold or {}
    local wp = mr_resolve_edit_weapon_name()
    local profile = "default"
    if wp and type(root.by_wp) == "table" and type(root.by_wp[wp]) == "table" then
        local wp_entry = root.by_wp[wp]
        local prof_entry = wp_entry[profile] or wp_entry.default
        if type(prof_entry) == "table" then
            return prof_entry
        end
    end
    return root
end

local function ensure_mag_hand_hold_entry()
    MR.mag_hand_hold = MR.mag_hand_hold or {
        ox = 0.0, oy = -0.03, oz = 0.05,
        yaw = 0.0, pitch = 0.0, roll = 0.0,
    }
    local wp = mr_resolve_edit_weapon_name()
    if not wp then
        return MR.mag_hand_hold
    end
    local profile = "default"
    MR.mag_hand_hold.by_wp = MR.mag_hand_hold.by_wp or {}
    MR.mag_hand_hold.by_wp[wp] = MR.mag_hand_hold.by_wp[wp] or {}
    local wp_entry = MR.mag_hand_hold.by_wp[wp]
    if type(wp_entry[profile]) ~= "table" then
        local root = MR.mag_hand_hold
        wp_entry[profile] = {
            ox = tonumber(root.ox) or 0.0,
            oy = tonumber(root.oy) or -0.03,
            oz = tonumber(root.oz) or 0.05,
            yaw = tonumber(root.yaw) or 0.0,
            pitch = tonumber(root.pitch) or 0.0,
            roll = tonumber(root.roll) or 0.0,
        }
    end
    return wp_entry[profile]
end

-- Optional per-weapon insert hold. Returns nil when unset (use ammo hold only).
MR._mag_hold_for_wp = function(wp)
    local root = MR.mag_hand_hold or {}
    if type(wp) == "string" and wp ~= "" and type(root.by_wp) == "table" then
        local wp_entry = root.by_wp[wp]
        if type(wp_entry) == "table" then
            local pe = wp_entry.default or wp_entry["default"]
            if type(pe) == "table" then return pe end
        end
    end
    return root
end

MR._mag_insert_hold_for_wp = function(wp)
    local root = MR.mag_insert_hold
    if type(root) ~= "table" then return nil end
    if type(wp) ~= "string" or wp == "" then return nil end
    local by = root.by_wp
    if type(by) ~= "table" then return nil end
    local wp_entry = by[wp]
    if type(wp_entry) ~= "table" then return nil end
    local pe = wp_entry.default
    if type(pe) ~= "table" then return nil end
    return pe
end

MR._ensure_mag_insert_hold = function(wp)
    wp = wp or mr_resolve_edit_weapon_name()
    if type(wp) ~= "string" or wp == "" then return nil end
    MR.mag_insert_hold = MR.mag_insert_hold or { by_wp = {} }
    MR.mag_insert_hold.by_wp = MR.mag_insert_hold.by_wp or {}
    local by = MR.mag_insert_hold.by_wp
    by[wp] = by[wp] or {}
    if type(by[wp].default) ~= "table" then
        local src = MR._mag_hold_for_wp(wp) or {}
        by[wp].default = {
            ox = tonumber(src.ox) or 0.0,
            oy = tonumber(src.oy) or -0.03,
            oz = tonumber(src.oz) or 0.05,
            yaw = tonumber(src.yaw) or 0.0,
            pitch = tonumber(src.pitch) or 0.0,
            roll = tonumber(src.roll) or 0.0,
        }
    end
    return by[wp].default
end

MR._clear_mag_insert_hold = function(wp)
    wp = wp or mr_resolve_edit_weapon_name()
    if type(wp) ~= "string" or wp == "" then return end
    local root = MR.mag_insert_hold
    if type(root) ~= "table" or type(root.by_wp) ~= "table" then return end
    root.by_wp[wp] = nil
end

MR._blend_hold_offsets = function(a, b, t)
    if type(a) ~= "table" then a = {} end
    if type(b) ~= "table" then return a end
    if type(t) ~= "number" then t = 0 end
    if t < 0 then t = 0 elseif t > 1 then t = 1 end
    local function lerp(x, y)
        x = tonumber(x) or 0
        y = tonumber(y) or 0
        return x + (y - x) * t
    end
    local function lerp_ang(x, y)
        x = tonumber(x) or 0
        y = tonumber(y) or 0
        local d = y - x
        while d > 180 do d = d - 360 end
        while d < -180 do d = d + 360 end
        return x + d * t
    end
    return {
        ox = lerp(a.ox, b.ox),
        oy = lerp(a.oy, b.oy),
        oz = lerp(a.oz, b.oz),
        yaw = lerp_ang(a.yaw, b.yaw),
        pitch = lerp_ang(a.pitch, b.pitch),
        roll = lerp_ang(a.roll, b.roll),
    }
end

local function get_mag_exit_entry(wp)
    local def = MR.mag_exit_default or {
        x = 0.0, y = -0.08, z = 0.0,
        pitch = 0.0, yaw = 0.0, roll = 0.0,
    }
    wp = wp or mr_resolve_edit_weapon_name()
    local by_wp = MR.mag_exit_by_wp
    if wp and type(by_wp) == "table" and type(by_wp[wp]) == "table" then
        return by_wp[wp]
    end
    return def
end

local function ensure_mag_exit_entry(wp)
    MR.mag_exit_default = MR.mag_exit_default or {
        x = 0.0, y = -0.08, z = 0.0,
        pitch = 0.0, yaw = 0.0, roll = 0.0,
    }
    MR.mag_exit_by_wp = MR.mag_exit_by_wp or {}
    wp = wp or mr_resolve_edit_weapon_name()
    if not wp then
        return MR.mag_exit_default
    end
    local entry = MR.mag_exit_by_wp[wp]
    if type(entry) ~= "table" then
        local def = MR.mag_exit_default
        entry = {
            x = tonumber(def.x) or 0.0,
            y = tonumber(def.y) or -0.08,
            z = tonumber(def.z) or 0.0,
            pitch = tonumber(def.pitch) or 0.0,
            yaw = tonumber(def.yaw) or 0.0,
            roll = tonumber(def.roll) or 0.0,
        }
        MR.mag_exit_by_wp[wp] = entry
    end
    entry.x = tonumber(entry.x) or 0.0
    entry.y = tonumber(entry.y) or -0.08
    entry.z = tonumber(entry.z) or 0.0
    entry.pitch = tonumber(entry.pitch) or 0.0
    entry.yaw = tonumber(entry.yaw) or 0.0
    entry.roll = tonumber(entry.roll) or 0.0
    return entry
end

local function get_mag_dock_dist(wp)
    wp = wp or mr_resolve_edit_weapon_name()
    local by_wp = MR.mag_dock_by_wp
    if wp and type(by_wp) == "table" and type(by_wp[wp]) == "number" then
        return tonumber(by_wp[wp]) or 0.12
    end
    return tonumber(MR.mag_dock_default) or 0.12
end

local function ensure_mag_dock_dist(wp)
    MR.mag_dock_by_wp = MR.mag_dock_by_wp or {}
    wp = wp or mr_resolve_edit_weapon_name()
    if not wp then
        return get_mag_dock_dist(nil)
    end
    if MR.mag_dock_by_wp[wp] == nil then
        MR.mag_dock_by_wp[wp] = tonumber(MR.mag_dock_default) or 0.12
    end
    return tonumber(MR.mag_dock_by_wp[wp]) or 0.12
end

local function ammo_drop_compute_mag_hand_world_pose(hand_pos, hand_rot)
    if not hand_pos then return nil, nil end
    local hold = get_mag_hand_hold_entry()
    -- Live insert-hold preview while ammo is in hand (UI checkbox).
    if rawget(_G, "__vr_iaf_preview_insert") == true then
        local wp = mr_resolve_edit_weapon_name()
        local hold_b = MR._mag_insert_hold_for_wp(wp)
        if hold_b then
            local u = tonumber(rawget(_G, "__vr_iaf_insert_u")) or 1.0
            if u < 0 then u = 0 elseif u > 1 then u = 1 end
            local t = u * u * (3.0 - 2.0 * u)
            hold = MR._blend_hold_offsets(hold, hold_b, t)
        end
    end
    local ox = tonumber(hold.ox) or 0.0
    local oy = tonumber(hold.oy) or 0.0
    local oz = tonumber(hold.oz) or 0.0
    local wx, wy, wz = ox, oy, oz
    if hand_rot then
        wx, wy, wz = ammo_drop_quat_rotate_vec(hand_rot, ox, oy, oz)
    end
    local target_pos = {
        x = hand_pos.x + wx,
        y = hand_pos.y + wy,
        z = hand_pos.z + wz,
    }
    local target_rot = hand_rot
    if hand_rot then
        local off_rot = ammo_drop_quat_from_ypr(hold.yaw, hold.pitch, hold.roll)
        target_rot = ammo_drop_quat_mul(hand_rot, off_rot)
    end
    return target_pos, target_rot, "cfg"
end

local function mr_deep_copy_tbl(v, depth)
    depth = depth or 0
    if depth > 14 then return v end
    if type(v) ~= "table" then return v end
    local out = {}
    for k, val in pairs(v) do
        out[k] = mr_deep_copy_tbl(val, depth + 1)
    end
    return out
end

local function mr_merge_left_hand_pose(dst, src)
    if type(dst) ~= "table" or type(src) ~= "table" then return end
    for k, v in pairs(src) do
        if type(v) == "table" and type(dst[k]) == "table" and k ~= "pose" then
            mr_merge_left_hand_pose(dst[k], v)
        else
            dst[k] = mr_deep_copy_tbl(v)
        end
    end
end

local function mr_get_player_transform_for_lhp()
    local player = get_player_go()
    if not player then return nil end
    local tf = nil
    pcall(function() tf = player:call("get_Transform") end)
    return tf
end

local function mr_collect_transforms_for_lhp()
    local holster_list = nil
    pcall(function()
        local fn = rawget(_G, "__re7_holster_collect_transforms")
        if type(fn) == "function" then
            holster_list = fn()
        end
    end)
    if type(holster_list) == "table" and #holster_list > 0 then
        return holster_list
    end
    local out = {}
    local seen = {}
    local function add(tf, src)
        if not tf then return end
        local key = tostring(tf)
        pcall(function()
            if tf.get_address then key = tostring(tf:get_address()) end
        end)
        if seen[key] then return end
        seen[key] = true
        out[#out + 1] = { tf = tf, src = src or "?" }
    end
    add(mr_get_player_transform_for_lhp(), "player")
    if re8vr and re8vr.player then
        pcall(function()
            add(re8vr.player:call("get_Transform"), "player_go")
        end)
    end
    return out
end

local function mr_save_reload_json()
    pcall(function()
        mr_cfg_patch("tuning", {
            left_hand_pose = mr_deep_copy_tbl(MR.left_hand_pose),
            mag_hand_hold = mr_deep_copy_tbl(MR.mag_hand_hold),
            mag_insert_hold = mr_deep_copy_tbl(MR.mag_insert_hold),
            mag_exit_default = mr_deep_copy_tbl(MR.mag_exit_default),
            mag_exit_by_wp = mr_deep_copy_tbl(MR.mag_exit_by_wp),
            mag_exit_preview_sec = tonumber(MR.mag_exit_preview_sec) or 6.0,
            use_mag_exit_pose = MR.use_mag_exit_pose ~= false,
            mag_insert_enabled = MR.mag_insert_enabled ~= false,
            mag_dock_default = tonumber(MR.mag_dock_default) or 0.12,
            mag_dock_by_wp = mr_deep_copy_tbl(MR.mag_dock_by_wp),
            ammo_joint_default = (MR.ammo_drop and MR.ammo_drop.ammo_joint_default) or "_04",
            ammo_joint_by_wp = mr_deep_copy_tbl(MR.ammo_drop and MR.ammo_drop.ammo_joint_by_wp),
            slide_dock = mr_deep_copy_tbl(MR.slide_dock),
            chamber = mr_deep_copy_tbl(MR.chamber),
            chamber_vis = mr_deep_copy_tbl(MR.chamber_vis),
            haptics = mr_deep_copy_tbl(MR.haptics),
            anim = mr_deep_copy_tbl(MR.anim),
            weapon_sfx = mr_deep_copy_tbl(MR.weapon_sfx),
        })
    end)
end

local function mr_migrate_haptics()
    MR.haptics = MR.haptics or {}
    local h = MR.haptics
    if h.enabled == nil then h.enabled = true end
    if h.insert == nil then h.insert = true end
    if h.slide_pull == nil then h.slide_pull = true end
    if h.slide_complete == nil then h.slide_complete = true end
    h.duration = tonumber(h.duration) or 0.05
    h.frequency = tonumber(h.frequency) or 160.0
    h.amplitude = tonumber(h.amplitude) or 0.45
end

-- Controller pulse. kind: "insert" | "slide_pull" | "slide_complete"
-- hand: "right" (default) | "left" — pump pull/push uses left.
local function mr_haptic_right(kind, hand)
    local h = MR.haptics
    if type(h) ~= "table" or h.enabled == false then return end
    if kind == "insert" and h.insert == false then return end
    if kind == "slide_pull" and h.slide_pull == false then return end
    if kind == "slide_complete" and h.slide_complete == false then return end
    if not vrmod then return end
    local ok_hmd = true
    pcall(function()
        if vrmod.is_hmd_active and not vrmod:is_hmd_active() then ok_hmd = false end
        if vrmod.is_using_controllers and not vrmod:is_using_controllers() then ok_hmd = false end
    end)
    if not ok_hmd then return end
    local joy = nil
    pcall(function()
        if hand == "left" then
            joy = vrmod:get_left_joystick()
        else
            joy = vrmod:get_right_joystick()
        end
    end)
    if not joy then return end
    local dur = tonumber(h.duration) or 0.05
    local freq = tonumber(h.frequency) or 160.0
    local amp = tonumber(h.amplitude) or 0.45
    pcall(function()
        vrmod:trigger_haptic_vibration(0.0, dur, freq, amp, joy)
    end)
end

MR.haptic_right = mr_haptic_right
MR.haptic = mr_haptic_right

local function mr_init_lhp()
    if not reload_support.lhp or not reload_support.lhp.init then return end
    local function sc(obj, method, ...)
        if not obj then return nil end
        local ok, val = pcall(function(...)
            return obj:call(method, ...)
        end, ...)
        if ok then return val end
        return nil
    end
    pcall(function()
        reload_support.lhp.init({
            CFG = MR,
            sc = sc,
            get_player_transform = mr_get_player_transform_for_lhp,
            collect_transforms = mr_collect_transforms_for_lhp,
            get_mag_hand = function()
                return { active = MR.ammo_drop.state == "IN_HAND" }
            end,
            get_weapon_go_name = mr_get_weapon_go_name_for_lhp,
            weapon_display_name = function(wp) return tostring(wp or "?") end,
            current_profile_key = function() return "default" end,
            mark_tuning_dirty = function() mr_save_reload_json() end,
            poser = reload_poser,
            wp_copy = reload_support.wp_copy,
            play_native_reload = function()
                if MR.play_native_reload_helper then
                    return MR.play_native_reload_helper()
                end
                return false
            end,
            get_native_reload_status = function()
                local st = tostring(MR._native_reload_helper_status or "")
                local note = tostring(MR._native_reload_helper_note or "")
                if note ~= "" then
                    return st .. " | " .. note
                end
                return st
            end,
        })
    end)
end

local function mr_migrate_ammo_hold()
    local lhp = MR.left_hand_pose
    if type(lhp) ~= "table" then return end
    local function has_pose(entry)
        if type(entry) ~= "table" then return false end
        if type(entry.pose) == "table" and next(entry.pose) ~= nil then return true end
        if type(entry.emv) == "table" and next(entry.emv) ~= nil then return true end
        if type(entry.by_wp) == "table" and next(entry.by_wp) ~= nil then return true end
        return false
    end
    if not has_pose(lhp.ammo_hold) and has_pose(lhp.mag_hold) then
        lhp.ammo_hold = mr_deep_copy_tbl(lhp.mag_hold)
    end
    lhp.ammo_hold = lhp.ammo_hold or { apply_enabled = true, pose = {} }
    if type(lhp.ammo_hold.pose) ~= "table" then lhp.ammo_hold.pose = {} end
    lhp.slide_rack = lhp.slide_rack or { apply_enabled = true, pose = {} }
    if type(lhp.slide_rack.pose) ~= "table" then lhp.slide_rack.pose = {} end
    if lhp.slide_rack.apply_enabled == nil then lhp.slide_rack.apply_enabled = true end
    lhp.slide_rack_back = lhp.slide_rack_back or { apply_enabled = true, pose = {} }
    if type(lhp.slide_rack_back.pose) ~= "table" then lhp.slide_rack_back.pose = {} end
    if lhp.slide_rack_back.apply_enabled == nil then lhp.slide_rack_back.apply_enabled = true end

    -- Migrate global poses to per-weapon if a global pose exists but no by_wp entries.
    -- Without this, a global capture overrides all weapons. Migrate once, then clear global.
    local contexts = { "ammo_hold", "slide_rack", "slide_rack_back" }
    for _, ctx_key in ipairs(contexts) do
        local ctx = lhp[ctx_key]
        if type(ctx) == "table" and type(ctx.pose) == "table" and next(ctx.pose) ~= nil then
            ctx.by_wp = ctx.by_wp or {}
            if next(ctx.by_wp) == nil then
                -- No per-weapon data yet: save global pose as default fallback.
                -- Next capture will override per-weapon for the equipped gun.
            end
        end
    end

    -- Migrate nested slide_rack.pose_back → dedicated slide_rack_back context.
    local function migrate_pose_back_entry(src_entry, dst_entry)
        if type(src_entry) ~= "table" or type(dst_entry) ~= "table" then return end
        local has_dst = (type(dst_entry.pose) == "table" and next(dst_entry.pose) ~= nil)
            or (type(dst_entry.emv) == "table" and next(dst_entry.emv) ~= nil)
        local has_src = (type(src_entry.pose_back) == "table" and next(src_entry.pose_back) ~= nil)
            or (type(src_entry.emv_back) == "table" and next(src_entry.emv_back) ~= nil)
        if has_src and not has_dst then
            if type(src_entry.pose_back) == "table" then
                dst_entry.pose = mr_deep_copy_tbl(src_entry.pose_back)
            end
            if type(src_entry.emv_back) == "table" then
                dst_entry.emv = mr_deep_copy_tbl(src_entry.emv_back)
            end
        end
        src_entry.pose_back = nil
        src_entry.emv_back = nil
    end

    migrate_pose_back_entry(lhp.slide_rack, lhp.slide_rack_back)
    if type(lhp.slide_rack.by_wp) == "table" then
        lhp.slide_rack_back.by_wp = lhp.slide_rack_back.by_wp or {}
        for wp, wp_entry in pairs(lhp.slide_rack.by_wp) do
            if type(wp_entry) == "table" then
                lhp.slide_rack_back.by_wp[wp] = lhp.slide_rack_back.by_wp[wp] or {}
                for profile, src_entry in pairs(wp_entry) do
                    if type(src_entry) == "table" then
                        local dst = lhp.slide_rack_back.by_wp[wp][profile]
                        if type(dst) ~= "table" then
                            dst = { apply_enabled = true, pose = {} }
                            lhp.slide_rack_back.by_wp[wp][profile] = dst
                        end
                        migrate_pose_back_entry(src_entry, dst)
                    end
                end
            end
        end
    end
end

local function mr_migrate_slide_dock()
    local s = MR.slide_dock
    if type(s) ~= "table" then return end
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
end

local function mr_migrate_mag_hand_hold()
    MR.mag_hand_hold = MR.mag_hand_hold or {
        ox = 0.0, oy = -0.03, oz = 0.05,
        yaw = 0.0, pitch = 0.0, roll = 0.0,
    }
    local hh = MR.mag_hand_hold
    local legacy = MR.ammo_drop and MR.ammo_drop.hand_hold
    if type(legacy) == "table" then
        if hh.ox == nil or (hh.ox == 0.0 and hh.oy == -0.03 and hh.oz == 0.05
            and (tonumber(legacy.ox) or 0) ~= 0) then
            if legacy.ox ~= nil then hh.ox = tonumber(legacy.ox) or hh.ox end
            if legacy.oy ~= nil then hh.oy = tonumber(legacy.oy) or hh.oy end
            if legacy.oz ~= nil then hh.oz = tonumber(legacy.oz) or hh.oz end
        end
    end
    hh.ox = tonumber(hh.ox) or 0.0
    hh.oy = tonumber(hh.oy) or -0.03
    hh.oz = tonumber(hh.oz) or 0.05
    hh.yaw = tonumber(hh.yaw) or 0.0
    hh.pitch = tonumber(hh.pitch) or 0.0
    hh.roll = tonumber(hh.roll) or 0.0
    MR.mag_insert_hold = MR.mag_insert_hold or { by_wp = {} }
    MR.mag_insert_hold.by_wp = MR.mag_insert_hold.by_wp or {}
    MR.left_hand_pose = MR.left_hand_pose or {}
    MR.left_hand_pose.ammo_insert = MR.left_hand_pose.ammo_insert
        or { apply_enabled = true, pose = {} }
end

local function mr_migrate_mag_exit()
    MR.mag_exit_default = MR.mag_exit_default or {
        x = 0.0, y = -0.08, z = 0.0,
        pitch = 0.0, yaw = 0.0, roll = 0.0,
    }
    MR.mag_exit_by_wp = MR.mag_exit_by_wp or {}
    MR.anim = MR.anim or { drop_sec = 0.18, insert_sec = 0.18 }
    local def = MR.mag_exit_default
    def.x = tonumber(def.x) or 0.0
    def.y = tonumber(def.y) or -0.08
    def.z = tonumber(def.z) or 0.0
    def.pitch = tonumber(def.pitch) or 0.0
    def.yaw = tonumber(def.yaw) or 0.0
    def.roll = tonumber(def.roll) or 0.0
    local anim = MR.anim
    anim.drop_sec = tonumber(anim.drop_sec) or 0.18
    anim.insert_sec = tonumber(anim.insert_sec) or 0.18
    if anim.drop_sec < 0.01 then anim.drop_sec = 0.01 end
    if MR.ammo_drop then
        MR.ammo_drop.slide_duration = anim.drop_sec
    end
    MR.mag_exit_preview_sec = tonumber(MR.mag_exit_preview_sec) or 6.0
    if MR.use_mag_exit_pose == nil then
        MR.use_mag_exit_pose = true
    end
    if MR.mag_insert_enabled == nil then
        MR.mag_insert_enabled = true
    end
    MR.mag_dock_default = tonumber(MR.mag_dock_default) or 0.12
    MR.mag_dock_by_wp = MR.mag_dock_by_wp or {}
    if anim.insert_sec < 0.01 then anim.insert_sec = 0.01 end
end

function ammo_joint.migrate()
    local md = MR.ammo_drop
    if type(md) ~= "table" then return end
    if type(md.ammo_joint_default) ~= "string" or md.ammo_joint_default == "" then
        md.ammo_joint_default = "_04"
    end
    md.ammo_joint_by_wp = md.ammo_joint_by_wp or {}
    if type(md.ammo_joint_name) ~= "string" or md.ammo_joint_name == "" then
        md.ammo_joint_name = md.ammo_joint_default
    end
end

local function mr_merge_mag_exit_default(dst, src)
    if type(dst) ~= "table" or type(src) ~= "table" then return end
    for _, k in ipairs({ "x", "y", "z", "pitch", "yaw", "roll" }) do
        if src[k] ~= nil then dst[k] = tonumber(src[k]) or dst[k] end
    end
end

local function mr_merge_mag_exit_by_wp(dst, src)
    if type(dst) ~= "table" or type(src) ~= "table" then return end
    for wp, entry in pairs(src) do
        if type(entry) == "table" then
            dst[wp] = dst[wp] or {}
            for _, k in ipairs({ "x", "y", "z", "pitch", "yaw", "roll" }) do
                if entry[k] ~= nil then
                    dst[wp][k] = tonumber(entry[k]) or dst[wp][k]
                end
            end
        end
    end
end

local function mr_merge_mag_hand_hold(dst, src)
    if type(dst) ~= "table" or type(src) ~= "table" then return end
    for k, v in pairs(src) do
        if k == "by_wp" and type(v) == "table" then
            dst.by_wp = dst.by_wp or {}
            for wp, wp_entry in pairs(v) do
                if type(wp_entry) == "table" then
                    dst.by_wp[wp] = dst.by_wp[wp] or {}
                    for prof, pe in pairs(wp_entry) do
                        if type(pe) == "table" then
                            dst.by_wp[wp][prof] = dst.by_wp[wp][prof] or {}
                            for ek, ev in pairs(pe) do
                                dst.by_wp[wp][prof][ek] = ev
                            end
                        end
                    end
                end
            end
        elseif type(v) ~= "table" then
            dst[k] = v
        end
    end
end

local function mr_load_reload_json()
    pcall(function()
        local file = mr_cfg_ensure()
        local d = file.tuning
        if type(d) ~= "table" then d = {} end
        local merged = false
        if type(d.left_hand_pose) == "table" then
                MR.left_hand_pose = MR.left_hand_pose or {}
                mr_merge_left_hand_pose(MR.left_hand_pose, d.left_hand_pose)
                merged = true
            end
            if type(d.mag_hand_hold) == "table" then
                MR.mag_hand_hold = MR.mag_hand_hold or {}
                mr_merge_mag_hand_hold(MR.mag_hand_hold, d.mag_hand_hold)
                merged = true
            end
            if type(d.mag_insert_hold) == "table" then
                MR.mag_insert_hold = MR.mag_insert_hold or { by_wp = {} }
                mr_merge_mag_hand_hold(MR.mag_insert_hold, d.mag_insert_hold)
                merged = true
            end
            if type(d.mag_exit_default) == "table" then
                MR.mag_exit_default = MR.mag_exit_default or {}
                mr_merge_mag_exit_default(MR.mag_exit_default, d.mag_exit_default)
                merged = true
            end
            if type(d.mag_exit_by_wp) == "table" then
                MR.mag_exit_by_wp = MR.mag_exit_by_wp or {}
                mr_merge_mag_exit_by_wp(MR.mag_exit_by_wp, d.mag_exit_by_wp)
                merged = true
            end
            if d.mag_exit_preview_sec ~= nil then
                MR.mag_exit_preview_sec = tonumber(d.mag_exit_preview_sec) or MR.mag_exit_preview_sec
                merged = true
            end
            if d.use_mag_exit_pose ~= nil then
                MR.use_mag_exit_pose = d.use_mag_exit_pose == true
                merged = true
            end
            if d.mag_insert_enabled ~= nil then
                MR.mag_insert_enabled = d.mag_insert_enabled == true
                merged = true
            end
            if d.mag_dock_default ~= nil then
                local mdv = tonumber(d.mag_dock_default) or MR.mag_dock_default
                if mdv < 0.08 then mdv = 0.08 end
                MR.mag_dock_default = mdv
                merged = true
            end
            if type(d.mag_dock_by_wp) == "table" then
                MR.mag_dock_by_wp = MR.mag_dock_by_wp or {}
                for wp, v in pairs(d.mag_dock_by_wp) do
                    if type(v) == "number" then
                        if v < 0.08 then v = 0.08 end
                        MR.mag_dock_by_wp[wp] = v
                    end
                end
                merged = true
            end
            if type(d.slide_dock) == "table" then
                MR.slide_dock = MR.slide_dock or {}
                mr_merge_left_hand_pose(MR.slide_dock, d.slide_dock)
                merged = true
            end
            if type(d.chamber) == "table" then
                MR.chamber = MR.chamber or {}
                mr_merge_left_hand_pose(MR.chamber, d.chamber)
                merged = true
            end
            if type(d.chamber_vis) == "table" then
                MR.chamber_vis = MR.chamber_vis or { nodes_by_wp = {}, open_hide_by_wp = {} }
                if type(d.chamber_vis.nodes_by_wp) == "table" then
                    MR.chamber_vis.nodes_by_wp = MR.chamber_vis.nodes_by_wp or {}
                    for wp, list in pairs(d.chamber_vis.nodes_by_wp) do
                        if type(wp) == "string" and type(list) == "table" then
                            local out = {}
                            for _, nm in ipairs(list) do
                                if type(nm) == "string" and nm ~= "" then
                                    out[#out + 1] = nm
                                end
                            end
                            if #out > 0 then
                                MR.chamber_vis.nodes_by_wp[wp] = out
                            end
                        end
                    end
                end
                if type(d.chamber_vis.open_hide_by_wp) == "table" then
                    MR.chamber_vis.open_hide_by_wp = MR.chamber_vis.open_hide_by_wp or {}
                    for wp, list in pairs(d.chamber_vis.open_hide_by_wp) do
                        if type(wp) == "string" and type(list) == "table" then
                            local out = {}
                            for _, nm in ipairs(list) do
                                if type(nm) == "string" and nm ~= "" then
                                    out[#out + 1] = nm
                                end
                            end
                            if #out > 0 then
                                MR.chamber_vis.open_hide_by_wp[wp] = out
                            end
                        end
                    end
                end
                merged = true
            end
            if type(d.haptics) == "table" then
                MR.haptics = MR.haptics or {}
                for k, v in pairs(d.haptics) do
                    MR.haptics[k] = v
                end
                merged = true
            end
            if type(d.anim) == "table" then
                MR.anim = MR.anim or { drop_sec = 0.18, insert_sec = 0.18 }
                if d.anim.drop_sec ~= nil then
                    MR.anim.drop_sec = tonumber(d.anim.drop_sec) or MR.anim.drop_sec
                end
                if d.anim.insert_sec ~= nil then
                    MR.anim.insert_sec = tonumber(d.anim.insert_sec) or MR.anim.insert_sec
                end
                merged = true
            end
            if type(d.weapon_sfx) == "table" then
                MR.weapon_sfx = MR.weapon_sfx or {}
                for k, v in pairs(d.weapon_sfx) do
                    if k == "by_wp" and type(v) == "table" then
                        MR.weapon_sfx.by_wp = MR.weapon_sfx.by_wp or {}
                        for wp, entry in pairs(v) do
                            if type(entry) == "table" then
                                MR.weapon_sfx.by_wp[wp] = entry
                            end
                        end
                    else
                        MR.weapon_sfx[k] = v
                    end
                end
                merged = true
            end
            if type(d.ammo_joint_default) == "string" and d.ammo_joint_default ~= "" then
                MR.ammo_drop = MR.ammo_drop or {}
                MR.ammo_drop.ammo_joint_default = d.ammo_joint_default
                merged = true
            end
            if type(d.ammo_joint_by_wp) == "table" then
                MR.ammo_drop = MR.ammo_drop or {}
                MR.ammo_drop.ammo_joint_by_wp = MR.ammo_drop.ammo_joint_by_wp or {}
                for wp, node in pairs(d.ammo_joint_by_wp) do
                    if type(wp) == "string" and type(node) == "string" then
                        MR.ammo_drop.ammo_joint_by_wp[wp] = node
                    end
                end
                merged = true
            end
        if MR.left_hand_pose.apply_enabled == nil then
            MR.left_hand_pose.apply_enabled = true
        end
        mr_migrate_ammo_hold()
        mr_migrate_slide_dock()
        mr_migrate_haptics()
        mr_migrate_mag_hand_hold()
        mr_migrate_mag_exit()
        ammo_joint.migrate()
    end)
end

local function mr_load_user_cfg()
    pcall(function()
        local file = mr_cfg_ensure()
        local d = file.user
        if type(d) ~= "table" then return end
        if d.enabled ~= nil then MR.enabled = d.enabled == true end
        local ad = MR.ammo_drop
        if d.ammo_drop_enabled ~= nil then ad.enabled = d.ammo_drop_enabled == true end
        if d.holster_grab_enabled ~= nil then ad.holster_grab_enabled = d.holster_grab_enabled == true end
        if type(d.fall_mode) == "string" and d.fall_mode ~= "" then ad.fall_mode = d.fall_mode end
        if type(d.throw) == "table" then
            ad.throw = ad.throw or {}
            if d.throw.enabled ~= nil then ad.throw.enabled = d.throw.enabled == true end
            if d.throw.vel_scale ~= nil then ad.throw.vel_scale = tonumber(d.throw.vel_scale) or ad.throw.vel_scale end
            if d.throw.max_speed ~= nil then ad.throw.max_speed = tonumber(d.throw.max_speed) or ad.throw.max_speed end
            if d.throw.up_scale ~= nil then ad.throw.up_scale = tonumber(d.throw.up_scale) or ad.throw.up_scale end
            if d.throw.vel_smooth ~= nil then ad.throw.vel_smooth = tonumber(d.throw.vel_smooth) or ad.throw.vel_smooth end
        end
        if d.block_try_reload ~= nil then MR.block_try_reload = d.block_try_reload == true end
        if d.block_native_pump ~= nil then MR.block_native_pump = d.block_native_pump == true end
        if d.ammo_type_vr ~= nil then MR.ammo_type_vr = d.ammo_type_vr == true end
        if type(d.combat_by_wp) == "table" then
            MR.combat_by_wp = MR.combat_by_wp or {}
            for wp, e in pairs(d.combat_by_wp) do
                if type(wp) == "string" and type(e) == "table" then
                    MR.combat_by_wp[wp] = {
                        block_try_reload = e.block_try_reload == true,
                        block_native_pump = e.block_native_pump == true,
                        ammo_type_vr = e.ammo_type_vr == true,
                    }
                end
            end
        end
        if type(d.weapon_cfg) == "table" then
            MR.weapon_cfg = MR.weapon_cfg or {}
            for wp, e in pairs(d.weapon_cfg) do
                if type(wp) == "string" and type(e) == "table" then
                    local cfg = MR.wcfg.ensure(wp)
                    cfg.manual_reload = e.manual_reload == true
                    cfg.ammo_type_vr = e.ammo_type_vr == true
                    cfg.mag_reload = e.mag_reload ~= false
                    cfg.needs_rack = e.needs_rack == true
                    cfg.needs_pump = e.needs_pump == true
                    if e.open_chamber ~= nil then
                        cfg.open_chamber = e.open_chamber == true
                    elseif e.needs_replacement == true then
                        cfg.open_chamber = true
                    else
                        cfg.open_chamber = false
                    end
                    cfg.shells_insertion = e.shells_insertion == true
                    do
                        local spi = tonumber(e.shells_per_insert)
                        if spi == 0 then
                            cfg.shells_per_insert = 0
                        elseif spi == 2 then
                            cfg.shells_per_insert = 2
                        else
                            cfg.shells_per_insert = 1
                        end
                    end
                    cfg.shells_insert_to_exit = e.shells_insert_to_exit == true
                    cfg.enable_shell_insert_anim = e.enable_shell_insert_anim == true
                        and cfg.shells_insertion == true
                    cfg.manual_ammo_change = e.manual_ammo_change == true
                        and cfg.shells_insertion == true
                        and cfg.open_chamber == true
                    cfg.chamber_bullet_vis = e.chamber_bullet_vis == true
                        and cfg.shells_insertion == true
                        and cfg.open_chamber == true
                    cfg.suppress_twohand_grip = e.suppress_twohand_grip == true
                    cfg.force_extract = e.force_extract == true
                        and cfg.suppress_twohand_grip == true
                        and cfg.manual_ammo_change == true
                    cfg.insert_arm_follow = e.insert_arm_follow == true
                    if cfg.needs_pump == true then cfg.needs_rack = false end
                    if cfg.needs_rack == true then cfg.needs_pump = false end
                    if cfg.shells_insertion == true then cfg.mag_reload = false end
                    if cfg.mag_reload == true then
                        cfg.shells_insertion = false
                        cfg.open_chamber = false
                        cfg.manual_ammo_change = false
                        cfg.chamber_bullet_vis = false
                        cfg.force_extract = false
                        cfg.enable_shell_insert_anim = false
                    end
                    if cfg.open_chamber == true then cfg.mag_reload = false end
                    if cfg.shells_insertion ~= true then
                        cfg.enable_shell_insert_anim = false
                    end
                    if cfg.shells_insertion ~= true or cfg.open_chamber ~= true then
                        cfg.manual_ammo_change = false
                        cfg.chamber_bullet_vis = false
                        cfg.force_extract = false
                    end
                    if cfg.chamber_bullet_vis == true and cfg.manual_ammo_change == true then
                        cfg.manual_ammo_change = false
                        cfg.force_extract = false
                    end
                    if cfg.suppress_twohand_grip ~= true or cfg.manual_ammo_change ~= true then
                        cfg.force_extract = false
                    end
                end
            end
        end
        MR.wcfg.migrate_from_legacy()
    end)
end

local function mr_save_user_cfg()
    pcall(function()
        mr_cfg_patch("user", {
            enabled = MR.enabled == true,
            ammo_drop_enabled = MR.ammo_drop.enabled == true,
            holster_grab_enabled = MR.ammo_drop.holster_grab_enabled == true,
            fall_mode = MR.ammo_drop.fall_mode or "raycast_physics",
            throw = {
                enabled = (MR.ammo_drop.throw and MR.ammo_drop.throw.enabled) ~= false,
                vel_scale = tonumber(MR.ammo_drop.throw and MR.ammo_drop.throw.vel_scale) or 0.58,
                max_speed = tonumber(MR.ammo_drop.throw and MR.ammo_drop.throw.max_speed) or 4.0,
                up_scale = tonumber(MR.ammo_drop.throw and MR.ammo_drop.throw.up_scale) or 0.82,
                vel_smooth = tonumber(MR.ammo_drop.throw and MR.ammo_drop.throw.vel_smooth) or 0.35,
            },
            weapon_cfg = MR.wcfg.snapshot_for_save(),
        })
    end)
end

local function mr_init_wp_copy()
    if not reload_support.wp_copy or not reload_support.wp_copy.init then return end
    pcall(function()
        reload_support.wp_copy.init({
            CFG = MR,
            get_weapon_name = mr_resolve_edit_weapon_name,
            save_tuning = mr_save_reload_json,
            save_user = mr_save_user_cfg,
        })
    end)
end

-- Forward declarations: hand attach runs above joint I/O helpers (Lua block scope).
local read_joint_local
local write_joint_local
local read_joint_world
local write_joint_world_pos
local write_joint_world_rot
local write_joint_local_rot
local ammo_joint_parent_tf
local world_pose_to_parent_local
local ammo_drop_keep_scale_visible
local ammo_drop_hand_mesh_despawn
local ammo_drop_hand_mesh_follow
local ammo_drop_weapon_xform
local ammo_drop_hand_mesh_spawn_at
local ammo_drop_release_from_hand
local ammo_drop_begin_fall
local ammo_drop_begin_legacy_fall
local ammo_drop_begin_physics_fall
local ammo_drop_begin_fall_at
local ammo_drop_physics_enabled
local ammo_drop_sync_physics_cfg
local ammo_drop_refresh_physics_status
local cancel_mag_exit_preview

local function ammo_drop_cache_hand_frozen(local_pos, local_rot)
    local md = MR.ammo_drop
    if not local_pos then
        md.hand_frozen_valid = false
        return
    end
    md.hand_frozen_lx = local_pos.x
    md.hand_frozen_ly = local_pos.y
    md.hand_frozen_lz = local_pos.z
    if local_rot then
        md.hand_frozen_rw = local_rot.w or 1.0
        md.hand_frozen_rx = local_rot.x or 0.0
        md.hand_frozen_ry = local_rot.y or 0.0
        md.hand_frozen_rz = local_rot.z or 0.0
    end
    md.hand_frozen_valid = true
end

local function ammo_drop_apply_hand_frozen()
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or md.hand_frozen_valid ~= true then return false end
    if not managed_alive(md.joint) then return false end
    local pos = {
        x = md.hand_frozen_lx,
        y = md.hand_frozen_ly,
        z = md.hand_frozen_lz,
    }
    local vis_scale = md.saved_scale or { x = 1.0, y = 1.0, z = 1.0 }
    write_joint_local(md.joint, pos, vis_scale)
    write_joint_local_rot(md.joint, {
        w = md.hand_frozen_rw,
        x = md.hand_frozen_rx,
        y = md.hand_frozen_ry,
        z = md.hand_frozen_rz,
    })
    ammo_drop_keep_scale_visible()
    return true
end

-- Force-extract hand-attach multi-frame blend removed (fought IN_HAND frozen follow).
MR._ammo_drop_clear_fe_hand_blend = function()
    local md = MR.ammo_drop
    md.fe_hand_blend_t0 = nil
    md.fe_hand_blend_dur = nil
    md.fe_hand_blend_fx = nil
    md.fe_hand_blend_fy = nil
    md.fe_hand_blend_fz = nil
end

-- apply_mag_hand_transform: hand IK world -> parent-local on weapon joint, every frame.
-- Write LOCAL only (set_mag_frozen_local_full + write local pos/rot). World writes lose to anim.
local function ammo_drop_apply_hand_pose(pos, rot)
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or not managed_alive(md.joint) or not pos then return false end
    local offset_mode = "cfg"
    local tpos, trot, mode = ammo_drop_compute_mag_hand_world_pose(pos, rot)
    if tpos then
        pos = tpos
        rot = trot or rot
        offset_mode = mode or offset_mode
    end
    local mode_apply = "fail"
    local parent_src = "none"
    local parent_tf = ammo_joint_parent_tf(md.joint)
    if parent_tf then
        parent_src = "joint_parent"
    else
        parent_tf = ammo_drop_weapon_xform()
        if parent_tf then parent_src = "weapon_xform" end
    end
    local local_pos, local_rot = nil, nil
    if parent_tf then
        local_pos, local_rot = world_pose_to_parent_local(parent_tf, pos, rot)
    end
    if local_pos and not local_rot and rot then
        -- Parent-local rot may fail if rot lacks .w; still freeze position.
        local_rot = rot
    end
    local vis_scale = md.saved_scale or { x = 1.0, y = 1.0, z = 1.0 }
    if local_pos then
        mode_apply = local_rot and "local_full" or "local_pos"
        write_joint_local(md.joint, { x = local_pos.x, y = local_pos.y, z = local_pos.z }, vis_scale)
        if local_rot then
            if type(local_rot.w) == "number" then
                write_joint_local_rot(md.joint, local_rot)
            else
                md._pose_write = true
                pcall(function() md.joint:call("set_LocalRotation", local_rot) end)
                md._pose_write = false
            end
        end
        ammo_drop_cache_hand_frozen(local_pos, local_rot)
    else
        -- Last-resort world write (anim often wins; still attempt).
        mode_apply = "world_fallback"
        write_joint_world_pos(md.joint, pos.x, pos.y, pos.z)
        if rot then write_joint_world_rot(md.joint, rot) end
        ammo_drop_keep_scale_visible()
    end
    return mode_apply ~= "fail"
end

ammo_drop_begin_fall_at = function(wpos, wrot, opts)
    local md = MR.ammo_drop
    md.physics_fallback = ""
    if not managed_alive(md.joint) or not wpos then
        md.physics_fallback = "no joint or pos"
        return false
    end
    -- Seed joint + fall start from the provided world pose (held offset pose).
    md.fall.has_get_pos = true
    md.fall.has_set_pos = write_joint_world_pos(md.joint, wpos.x, wpos.y, wpos.z)
    md.fall.sx, md.fall.sy, md.fall.sz = wpos.x, wpos.y, wpos.z
    if wrot then
        write_joint_world_rot(md.joint, wrot)
        md.fall.rx = wrot.x or 0.0
        md.fall.ry = wrot.y or 0.0
        md.fall.rz = wrot.z or 0.0
        md.fall.rw = wrot.w or 1.0
    end
    if ammo_drop_keep_scale_visible then ammo_drop_keep_scale_visible() end

    if ammo_drop_physics_enabled() and drop_physics then
        ammo_drop_sync_physics_cfg()
        local ok, err = false, ""
        pcall(function()
            ok, err = drop_physics.begin(md.joint, wpos, wrot, opts)
        end)
        if ok == true then
            md.fall.active = false
            -- New fall cycle (B-drop or hand-release): allow mag_floor again.
            md._floor_sfx_played = false
            ammo_drop_keep_scale_visible()
            ammo_drop_refresh_physics_status()
            pcall(function() ammo_drop_hand_mesh_spawn_at(wpos, wrot) end)
            return true
        end
        md.physics_fallback = (type(err) == "string" and err ~= "" and err)
            or "physics begin failed"
        if drop_physics.reset then pcall(function() drop_physics.reset(md.physics_fallback) end) end
        -- Fall through to timed fall seeded at same pose.
    end

    -- Timed fall starting exactly at held world pose.
    local f = md.fall
    f.active = true
    f.t0 = os.clock()
    f.last_t, f.last_req_y, f.last_pre_y, f.last_post_y, f.log_t =
        0.0, f.sy, f.sy, f.sy, 0.0
    md._floor_sfx_played = false
    pcall(function() ammo_drop_hand_mesh_spawn_at(wpos, wrot) end)
    return true
end

local function ammo_drop_grab_to_hand()
    local md = MR.ammo_drop
    if not ammo_drop_can_grab() then return false end
    local hand_pos, hand_rot = ammo_drop_resolve_hand_pose()
    if not hand_pos then
        md.last_result = "IN_HAND grab failed: no left hand pose"
            return false
    end
    local player_gun = get_player_gun()
    local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
    if weapon_gun then
        pcall(function()
            md.weapon_mesh = resolve_weapon_render_mesh(weapon_gun) or md.weapon_mesh
        end)
        -- Ensure live mag joint after swap (parked handle may be stale).
        if not managed_alive(md.joint) then
            local j = ammo_joint.resolve(weapon_gun)
            if managed_alive(j) then md.joint = j end
        end
        local wid = weapon_drop.id_from_gun(weapon_gun)
        if wid and wid ~= "" then
            md.active_weapon_id = wid
            md.weapon_name = wid
            if drop_mesh and drop_mesh.set_context then
                pcall(function() drop_mesh.set_context(wid) end)
            end
        end
    end
    if not managed_alive(md.joint) then
        md.last_result = "IN_HAND grab failed: no mag joint"
            return false
    end
    -- Shells grab from SEATED: cache bind pose for reseat after insert (no B-drop).
    -- If open-hide already zeroed the ammo joint, do not lock in scale 0 (invisible hand shell).
    do
        local wp_g = mr_resolve_edit_weapon_name()
        if MR.wcfg.shells_on(wp_g) then
            local function scale_ok(s)
                if type(s) ~= "table" then return false end
                local ax = math.abs(tonumber(s.x) or 0)
                local ay = math.abs(tonumber(s.y) or 0)
                local az = math.abs(tonumber(s.z) or 0)
                return (ax + ay + az) > 1e-3
            end
            if not md.saved_pos or not scale_ok(md.saved_scale) then
                local pos, scale = read_joint_local(md.joint)
                if pos and not md.saved_pos then md.saved_pos = pos end
                if scale_ok(scale) then
                    md.saved_scale = scale
                else
                    md.saved_scale = { x = 1.0, y = 1.0, z = 1.0 }
                end
            end
        end
    end
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    md.in_hand_since = os.clock()
    md.holster_release_streak = 0
    md.holster_grip_prev = true
    -- Reset throw tracking (helper is declared later in this chunk).
    do
        local track = md.throw_track
        if type(track) == "table" then
            track.prev_x, track.prev_y, track.prev_z = nil, nil, nil
            track.prev_t = 0.0
            track.vx, track.vy, track.vz = 0.0, 0.0, 0.0
        end
    end
    -- Shells grab: don't flag as dropped — loadNum stays, no ammo change.
    do
        local wp_g2 = mr_resolve_edit_weapon_name()
        if MR.wcfg.shells_on(wp_g2) then
            -- Shells stay "seated" in weapon sense; only joint leaves its rest pose.
        else
            md.ammo_dropped = true
            md.mag_is_dropped = true
        end
    end
    md.ammo_seated = false
    md.detached = false
    md.from_chamber = false
    md.state = "IN_HAND"
    md.chamber_reinsert_cleared = false
    -- Holster ammo is reserve-sourced; discard any chamber reinsert cache.
    if MR._chamber and MR._chamber.clear_extract_saved_load then
        local wp_clr = mr_resolve_edit_weapon_name()
        pcall(function() MR._chamber.clear_extract_saved_load(wp_clr) end)
    end
    -- Use cfg mag_hand_hold (ox/oy/oz + ypr); do not snap-override.
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("mag_grab") end)
    end
    local pose_ok, pose_err = pcall(function()
        ammo_drop_apply_hand_pose(hand_pos, hand_rot)
    end)
    if pose_ok ~= true then
        md.state = "OUT"
            return false
    end
    ammo_drop_stop_motion()
    md.physics_status = nil
    md.fall.active = false
    -- Floor clone is OUT-only; show the weapon mag joint on the hand.
    pcall(function() ammo_drop_hand_mesh_despawn("holster grab to hand") end)
    -- Force ammo joint child GameObjects + mesh parts visible.
    -- RE7 hides them via set_DrawSelf/setPartsEnable after native reload anim.
    MR._vis_force(md.joint)
    md._vis_enforce_t = os.clock()
    ammo_drop_publish_globals()
    do
        local wp_g = mr_resolve_edit_weapon_name()
        if MR.wcfg.shells_on(wp_g) then
            md.last_result = "IN_HAND shell holster grab (no load clear)"
        else
            md.last_result = "IN_HAND holster grab (floor mag -> left hand)"
        end
    end
    audio_manager.play("mag_grab", {
        wp = md.weapon_name ~= "" and md.weapon_name or nil,
        pos = hand_pos,
    })
    return true
end

local function ammo_drop_read_left_grip()
    if rawget(_G, "__re7_ammo_holster_grip_live") == true then
        return true, "holster_live"
    end
    local fn = rawget(_G, "__re7_holster_get_left_grip")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        if ok and v == true then return true, "holster_fn" end
    end
    if re8vr and re8vr.is_holding_left_grip == true then
        return true, "re8vr_grip"
    end
    if vrmod then
        local lj = nil
        pcall(function() lj = vrmod:get_left_joystick() end)
        if lj then
            local action = nil
            pcall(function() action = vrmod:get_action_grip() end)
            if action then
                local ok, v = pcall(function() return vrmod:is_action_active(action, lj) end)
                if ok and v == true then return true, "vrmod_action" end
            end
            local axis = nil
            pcall(function()
                if vrmod.get_action_grip_axis then
                    axis = vrmod:get_action_grip_axis(lj)
                elseif vrmod.get_grip_axis then
                    axis = vrmod:get_grip_axis(lj)
                end
            end)
            if type(axis) == "number" and axis >= 0.35 then
                return true, "vrmod_axis"
            end
        end
    end
    return false, "none"
end

-- Left grip via vrmod action only (no sticky re8vr flag).
-- Used for IN_HAND hold/release so mag can leave the hand when grip opens.
local function ammo_drop_read_left_grip_strict()
    local fn = rawget(_G, "__re7_holster_get_left_grip")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        if ok then return v == true, "holster_fn" end
    end
    if rawget(_G, "__re7_ammo_holster_grip_live") == true then
        return true, "holster_live"
    end
    if vrmod then
        local lj = nil
        pcall(function() lj = vrmod:get_left_joystick() end)
        if lj then
            local action = nil
            pcall(function() action = vrmod:get_action_grip() end)
            if action then
                local ok, v = pcall(function() return vrmod:is_action_active(action, lj) end)
                if ok and v == true then return true, "vrmod_action" end
            end
            local axis = nil
            pcall(function()
                if vrmod.get_action_grip_axis then
                    axis = vrmod:get_action_grip_axis(lj)
                elseif vrmod.get_grip_axis then
                    axis = vrmod:get_grip_axis(lj)
                end
            end)
            -- Match FLASH holster threshold (0.65), not the looser 0.35 grab path.
            if type(axis) == "number" and axis >= 0.65 then
                return true, "vrmod_axis"
            end
        end
    end
    return false, "none"
end

local function ammo_drop_read_grab_input()
    -- Left GRIP only (not left trigger / right grip).
    local down, src = ammo_drop_read_left_grip_strict()
    if down ~= true then return false, src or "none" end
    if vrmod then
        local rj, lj, act = nil, nil, nil
        pcall(function()
            rj = vrmod:get_right_joystick()
            lj = vrmod:get_left_joystick()
            act = vrmod:get_action_grip()
        end)
        if act and rj and lj then
            local ra, la = false, false
            pcall(function() ra = vrmod:is_action_active(act, rj) == true end)
            pcall(function() la = vrmod:is_action_active(act, lj) == true end)
            if ra == true and la ~= true then
                return false, "right_only"
            end
        end
    end
    return true, src
end

-- Sample / clear / consume LH throw velocity (one table = one local).
local ammo_throw = {}

function ammo_throw.sample()
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" then return end
    local thr = md.throw
    if type(thr) ~= "table" then
        thr = { enabled = true, vel_scale = 0.58, max_speed = 4.0, up_scale = 0.82, vel_smooth = 0.35 }
        md.throw = thr
    end
    if thr.enabled == false then return end
    local track = md.throw_track
    if type(track) ~= "table" then
        track = { prev_x = nil, prev_y = nil, prev_z = nil, prev_t = 0.0, vx = 0.0, vy = 0.0, vz = 0.0 }
        md.throw_track = track
    end
    local now = os.clock()
    local prev_t = tonumber(track.prev_t) or 0.0
    local dt = now - prev_t
    -- Hold pose runs UM/LU/PR each frame; ignore sub-frame reentry or vel spikes.
    if prev_t > 0.0 and dt < 0.008 then
        return
    end
    local pos = nil
    -- Prefer raw LH controller (matches physical grab throw feel).
    do
        local raw = rawget(_G, "__vr_raw_lh_pos")
        if type(raw) == "table" and type(raw.x) == "number" then
            pos = raw
        end
    end
    if not pos then
        pcall(function()
            local vm = vrmod
            if vm == nil then vm = rawget(_G, "vrmod") end
            if not vm or not vm.get_controllers or not vm.get_position then return end
            local controllers = vm:get_controllers()
            if not controllers or not controllers[1] then return end
            local p = vm:get_position(controllers[1])
            if p and type(p.x) == "number" then
                pos = { x = p.x, y = p.y, z = p.z }
            end
        end)
    end
    if not pos then
        pos = select(1, ammo_drop_resolve_hand_pose())
    end
    if not pos or type(pos.x) ~= "number" then return end
    if type(track.prev_x) == "number" and prev_t > 0.0 and dt > 1e-4 then
        if dt > 0.1 then dt = 0.1 end
        local raw_vx = (pos.x - track.prev_x) / dt
        local raw_vy = (pos.y - track.prev_y) / dt
        local raw_vz = (pos.z - track.prev_z) / dt
        local a = tonumber(thr.vel_smooth) or 0.35
        if a < 0.05 then a = 0.05 end
        if a > 1.0 then a = 1.0 end
        track.vx = a * raw_vx + (1.0 - a) * (tonumber(track.vx) or 0.0)
        track.vy = a * raw_vy + (1.0 - a) * (tonumber(track.vy) or 0.0)
        track.vz = a * raw_vz + (1.0 - a) * (tonumber(track.vz) or 0.0)
    end
    track.prev_x, track.prev_y, track.prev_z = pos.x, pos.y, pos.z
    track.prev_t = now
end

function ammo_throw.clear()
    local md = MR.ammo_drop
    local track = md.throw_track
    if type(track) ~= "table" then return end
    track.prev_x, track.prev_y, track.prev_z = nil, nil, nil
    track.prev_t = 0.0
    track.vx, track.vy, track.vz = 0.0, 0.0, 0.0
end

function ammo_throw.consume()
    local md = MR.ammo_drop
    local thr = md.throw
    local track = md.throw_track
    if type(thr) ~= "table" or thr.enabled == false then
        ammo_throw.clear()
        return 0.0, 0.0, 0.0
    end
    local vx = (track and tonumber(track.vx)) or 0.0
    local vy = (track and tonumber(track.vy)) or 0.0
    local vz = (track and tonumber(track.vz)) or 0.0
    local scale = tonumber(thr.vel_scale) or 0.58
    local up_scale = tonumber(thr.up_scale) or 0.82
    local max_spd = tonumber(thr.max_speed) or 4.0
    if scale < 0.05 then scale = 0.05 end
    if up_scale < 0.05 then up_scale = 0.05 end
    if max_spd < 0.5 then max_spd = 0.5 end
    vx = vx * scale
    vy = vy * scale
    vz = vz * scale
    if vy > 0.0 then
        vy = vy * up_scale
    end
    local spd = math.sqrt(vx * vx + vy * vy + vz * vz)
    -- Below soft-place speed: pass zeros so drop physics keeps upright settle.
    local soft_spd = 0.35
    do
        local phys = md.physics
        if type(phys) == "table" and phys.soft_place_speed ~= nil then
            soft_spd = tonumber(phys.soft_place_speed) or soft_spd
        end
    end
    if spd < soft_spd then
        ammo_throw.clear()
        return 0.0, 0.0, 0.0
    end
    if spd > max_spd and spd > 1e-6 then
        local f = max_spd / spd
        vx = vx * f
        vy = vy * f
        vz = vz * f
    end
    ammo_throw.clear()
    return vx, vy, vz
end

-- Mag holster grip grab: run after holster zone tick (same frame).
local function ammo_drop_tick_in_hand_release(src_tag)
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" then return false end
    local now = os.clock()
    local grip_now, grip_src = ammo_drop_read_left_grip_strict()
    local grace = (now - (md.in_hand_since or 0)) < 0.35
    local release_edge = (not grace) and md.holster_grip_prev == true and grip_now ~= true
    -- Level fallback: grip open for several frames (edge can miss if prev never set).
    if grip_now then
        md.holster_release_streak = 0
    elseif not grace then
        md.holster_release_streak = (md.holster_release_streak or 0) + 1
    end
    local release_level = (not grace) and grip_now ~= true
        and (md.holster_release_streak or 0) >= 4
    if release_edge or release_level then
        md.in_hand_since = 0.0
        md.holster_release_until = now + 0.35
        md.holster_release_streak = 0
        local tx, ty, tz = ammo_throw.consume()
        local ok_rel = ammo_drop_release_from_hand(tx, ty, tz) == true
        md.holster_grip_prev = false
        return ok_rel
    end
    md.holster_grip_prev = grip_now == true
    return false
end

local function ammo_drop_tick_holster_grab(in_zone_override)
    local md = MR.ammo_drop
    local ammo_holster_mod = rawget(_G, "__re7_ammo_holster_mod")
    -- Second pulse of deny double-haptic (inventory-full style).
    if ammo_holster_mod and type(ammo_holster_mod.tick_deny_haptic) == "function" then
        pcall(ammo_holster_mod.tick_deny_haptic)
    end
    local wp = mr_resolve_edit_weapon_name()
    -- Gate matches Backup 7.26 (enabled flags only — no ammo_holster_on/wcfg).
    if md.enabled ~= true or md.holster_grab_enabled ~= true then
        md.holster_grip_prev = select(1, ammo_drop_read_grab_input())
        md.holster_ready_prev = false
        md.holster_can_prev = false
        md.holster_zone_prev = in_zone_override == true
        return
    end

    local holster_zone = (in_zone_override == true)
        or rawget(_G, "__vr_in_ammo_holster_zone") == true
    local grab_btn, grab_src = ammo_drop_read_grab_input()
    local now = os.clock()
    local state = md.state
    local zone_prev = md.holster_zone_prev == true
    md.holster_zone_prev = holster_zone
    local zone_edge = holster_zone and not zone_prev

    -- Per-weapon: mag/shells holster only when Manual Reload + feature enabled.
    if not MR.wcfg.ammo_holster_on(wp) then
        md.holster_ready_prev = false
        md.holster_can_prev = false
        md.holster_grip_prev = grab_btn
        return
    end

    if state == "IN_HAND" then
        md.holster_ready_prev = false
        md.holster_can_prev = false
        ammo_drop_tick_in_hand_release("holster_tick")
        return
    end

    if now < (md.holster_release_until or 0.0) then
        md.holster_grip_prev = grab_btn
        return
    end

    local ready = holster_zone and grab_btn
    local can = ammo_drop_can_grab() == true
    -- Rising can while already zone+grip (e.g. B-drop with grip held in holster).
    local can_rise = ready and can and (md.holster_can_prev ~= true)
    local grab_edge = (ready and not md.holster_ready_prev)
        or (zone_edge and grab_btn and can)
        or can_rise
    local ready_prev_was = md.holster_ready_prev == true
    md.holster_ready_prev = ready
    md.holster_can_prev = can
    md.holster_grip_prev = grab_btn

    if not grab_edge then return end

    if ammo_drop_can_grab() ~= true then
        -- Grab attempted in zone without mag-drop / insert / shells conditions.
        if ammo_holster_mod and type(ammo_holster_mod.deny_grab_haptic) == "function" then
            pcall(ammo_holster_mod.deny_grab_haptic)
        end
        return
    end

    if (now - (md.holster_last_grab_t or -1)) < 0.45 then return end
    md.holster_last_grab_t = now
    local pcall_ok, grab_result = pcall(function()
        return ammo_drop_grab_to_hand() == true
    end)
    local ok = pcall_ok == true and grab_result == true
    if ok == true then
        -- Optional grab-success haptic (same family as holster grab rumble).
        local want = rawget(_G, "__re7_holster_ammo_grab_haptic_enabled")
        if want ~= false and ammo_holster_mod and type(ammo_holster_mod.grab_success_haptic) == "function" then
            pcall(ammo_holster_mod.grab_success_haptic)
        end
    elseif ok ~= true then
        md.holster_ready_prev = false
        if ammo_holster_mod and type(ammo_holster_mod.deny_grab_haptic) == "function" then
            pcall(ammo_holster_mod.deny_grab_haptic)
        end
    end
end

ammo_drop_release_from_hand = function(vx, vy, vz)
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or not managed_alive(md.joint) then return false end
    MR._ammo_drop_clear_fe_hand_blend()
    local was_chamber = md.from_chamber == true
    local chamber_wp = md.weapon_name
    local ok_all, err_all = true, ""
    local step = "enter"
    local phys_after = false
    local fall_active = false
    ok_all, err_all = pcall(function()
        -- Mag hand release: fall starts at compute_mag_hand_world_pose
        -- (hand + hold offset), not raw wrist and not a re-sampled joint.
        step = "resolve_hand"
        local hand_pos, hand_rot = ammo_drop_resolve_hand_pose()
        local wpos, wrot = nil, nil
        if hand_pos then
            pcall(function() ammo_drop_apply_hand_pose(hand_pos, hand_rot) end)
            wpos, wrot = ammo_drop_compute_mag_hand_world_pose(hand_pos, hand_rot)
        end
        if not wpos then
            step = "read_joint"
            wpos, wrot = read_joint_world(md.joint)
        end
        step = "despawn"
        pcall(function() ammo_drop_hand_mesh_despawn("release") end)
        if not wpos then
            error("no held world pose")
        end
        md.hand_frozen_valid = false
        md.hand_hold_local_valid = false
        md.hand_hold_rot_local_valid = false
        md.from_chamber = false
        md.state = "OUT"
        -- Shells: dropped flag stays false (no ammo was ejected).
        -- Chamber extract: also keep shells-style (load already 0).
        do
            local wp_rel = md.weapon_name
            if type(wp_rel) ~= "string" or wp_rel == "" then
                wp_rel = mr_resolve_edit_weapon_name() or ""
            end
            if not MR.wcfg.shells_on(wp_rel) and not was_chamber then
                md.ammo_dropped = true
            end
        end
        md.ammo_seated = false
        ammo_drop_publish_globals()

        step = "begin_fall"
        -- Always begin fall/physics from the held offset pose (guide by left hand).
        local began = false
        if ammo_drop_begin_fall_at then
            began = ammo_drop_begin_fall_at(wpos, wrot, {
                from_hand = true,
                vx = tonumber(vx) or 0.0,
                vy = tonumber(vy) or 0.0,
                vz = tonumber(vz) or 0.0,
            }) == true
        end
        if not began then
            error("begin_fall_at failed: " .. tostring(md.physics_fallback or "?"))
        end
        step = "post_begin"
        pcall(function()
            phys_after = drop_physics and drop_physics.is_active
                and drop_physics.is_active() == true
        end)
        fall_active = md.fall.active == true
        if not phys_after and not fall_active then
            error("fall did not activate phys=" .. tostring(md.physics_fallback))
        end
        md.last_result = string.format(
            "OUT hand-release from hold-pose phys=%s legacy=%s v=(%.2f,%.2f,%.2f)%s",
            tostring(phys_after), tostring(fall_active),
            tonumber(vx) or 0.0, tonumber(vy) or 0.0, tonumber(vz) or 0.0,
            was_chamber and " chamber_extract" or "")
        end)
    if ok_all == true and was_chamber then
        if type(chamber_wp) ~= "string" or chamber_wp == "" then
            chamber_wp = mr_resolve_edit_weapon_name() or ""
        end
        if MR._chamber and MR._chamber.on_extract_dropped then
            pcall(function()
                MR._chamber.on_extract_dropped(chamber_wp)
            end)
        end
        -- Keep slide mag cache in sync with emptied chamber extract.
        if reload_slide and reload_slide.set_magazine_ammo then
            pcall(function()
                reload_slide.set_magazine_ammo(chamber_wp, 0)
            end)
        end
        -- Always sync fire-post baseline after extract (load may have changed).
        MR._ammo_prev_load = mr_read_load_num()
    end
    return ok_all == true
end

local function is_vr_reload_b_down()
    if not vrmod then return false end
    local ok, down = pcall(function()
        local action = vrmod:get_action_b_button()
        local rj = vrmod:get_right_joystick()
        if not action or not rj then return false end
        return vrmod:is_action_active(action, rj) == true
    end)
    return ok and down == true
end

local function get_weapon_go_from_gun(weapon_gun)
    if not managed_alive(weapon_gun) then return nil end
    local go = nil
    pcall(function() go = weapon_gun:call("get_GameObject") end)
    if managed_alive(go) then return go end
    return nil
end

local function mr_get_weapon_go_name_for_lhp()
    -- Prefer live equipped name so SEATED / follow-equipped works before any drop.
    local pg = get_player_gun()
    local wg = pg and get_weapon_gun_from(pg)
    local go = wg and get_weapon_go_from_gun(wg)
    if go then
        local nm = ""
        pcall(function() nm = read_system_string(go:call("get_Name")) or "" end)
        if nm ~= "" then return nm end
    end
    local md = MR.ammo_drop
    if md.weapon_name and md.weapon_name ~= "" then
        return md.weapon_name
    end
    -- Fallback to edit weapon name (set by ImGui weapon tracking).
    return mr_resolve_edit_weapon_name()
end

local function mr_init_audio()
    if not reload_support.audio or not reload_support.audio.init then return end
    pcall(function()
        reload_support.audio.init({
            CFG = MR,
            get_weapon_go_name = mr_get_weapon_go_name_for_lhp,
            weapon_display_name = function(wp) return tostring(wp or "?") end,
            mark_tuning_dirty = function() mr_save_reload_json() end,
            wp_copy = reload_support.wp_copy,
        })
    end)
    audio_manager.mod = reload_support.audio
end

local function mr_init_slide()
    if not reload_slide or not reload_slide.init then return end
    local function sc(obj, method, ...)
        if not obj then return nil end
        local ok, val = pcall(function(...)
            return obj:call(method, ...)
        end, ...)
        if ok then return val end
        return nil
    end
    pcall(function()
        reload_slide.init({
            CFG = MR,
            sc = sc,
            get_weapon_go = function()
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                return wg and get_weapon_go_from_gun(wg) or nil
            end,
            -- Same resolver as pump_ext — LHP helper could lag on swap and leave
            -- rack.weapon_name on the previous gun (blocked pump gesture).
            get_weapon_go_name = mr_resolve_edit_weapon_name,
            get_player_transform = mr_get_player_transform_for_lhp,
            is_left_grip_down = function()
                local down = select(1, ammo_drop_read_left_grip())
                return down == true
            end,
            mark_tuning_dirty = function() mr_save_reload_json() end,
            play_reload_sfx = function(kind, opts)
                return audio_manager.play(kind, opts)
            end,
            haptic_event = function(kind, hand)
                mr_haptic_right(kind, hand or "right")
            end,
            is_suppress_twohand_grip = function(wp)
                return MR.wcfg.suppress_twohand_grip_on(wp) == true
            end,
            -- Commit chamber/clip ammo only from successful rack complete.
            -- Uses ammo_xfer (early table) + setStackNum; never reload/reduceItem.
            set_weapon_load_num = function(n, _wp)
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                local inv = pg and get_inventory_from(pg)
                if not wg then return false end
                local v = tonumber(n)
                if type(v) ~= "number" or v < 0 then v = 0 end
                v = math.floor(v)
                local owed = true
                if reload_slide and reload_slide.get_ammo_state then
                    local ok_s, st = pcall(function()
                        return reload_slide.get_ammo_state(_wp)
                    end)
                    if ok_s and st and st.reserve_owed == false then
                        owed = false
                    end
                end
                local want = v
                local consumed = 0
                local method = "set_only"
                if v > 0 and inv and ammo_xfer.compute then
                    local xfer = ammo_xfer.compute(wg, inv)
                    if not xfer.aborted then
                        if xfer.unlimited then
                            want = math.min(v, tonumber(xfer.needed) or v)
                            method = "unlimited"
                        else
                            local avail = math.max(0, tonumber(xfer.reserve) or 0)
                            want = math.min(v, avail)
                        end
                    end
                    pcall(function()
                        wg:call("set_loadNum(System.Int32)", want)
                    end)
                    if owed and not xfer.unlimited and want > 0 and ammo_xfer.safe_consume then
                        consumed = ammo_xfer.safe_consume(inv, xfer.bullet_id, want)
                        method = "stack_consume"
                    end
                else
                    pcall(function()
                        wg:call("set_loadNum(System.Int32)", want)
                    end)
                end
                local after = -1
                pcall(function() after = tonumber(wg:call("get_loadNum")) or -1 end)
                if reload_slide and reload_slide.set_reserve_owed then
                    pcall(function() reload_slide.set_reserve_owed(_wp, false) end)
                end
                return (tonumber(after) or -1) >= 0
            end,
            wp_copy = reload_support.wp_copy,
        })
    end)
end

local function mr_init_pump()
    if not MR._pump or not MR._pump.init then return end
    pcall(function()
        MR._pump.init({
            is_master_on = function()
                return MR.pack_active()
            end,
            is_pump_weapon = function(wp)
                return MR.wcfg.pump_on(wp)
            end,
            get_weapon_name = function()
                return mr_resolve_edit_weapon_name() or ""
            end,
            read_load_num = function()
                local fn = MR._read_load_num
                if type(fn) == "function" then return fn() end
                return -1
            end,
            get_weapon_go = function()
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                return wg and get_weapon_go_from_gun(wg) or nil
            end,
            get_player_go = get_player_go,
            -- Gesture deps: borrowed from slide ext.
            slide_set_needs = function(pending)
                if not reload_slide or not reload_slide.set_needs_rack then return end
                pcall(function() reload_slide.set_needs_rack(pending) end)
            end,
            slide_ensure_needs = function()
                if not reload_slide or not reload_slide.ensure_needs_rack then return false end
                local ok, v = pcall(reload_slide.ensure_needs_rack)
                return ok and v == true
            end,
        })
    end)
end

local function mr_init_chamber()
    if not MR._chamber or not MR._chamber.init then return end
    local function sc(obj, method, ...)
        if not obj then return nil end
        local ok, val = pcall(function(...)
            return obj:call(method, ...)
        end, ...)
        if ok then return val end
        return nil
    end
    pcall(function()
        MR._chamber.init({
            CFG = MR,
            sc = sc,
            get_weapon_go = function()
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                return wg and get_weapon_go_from_gun(wg) or nil
            end,
            get_weapon_go_name = mr_get_weapon_go_name_for_lhp,
            is_chamber_weapon = function(wp)
                return MR.wcfg.open_chamber_on(wp) == true
            end,
            is_manual_ammo_change = function(wp)
                return MR.wcfg.manual_ammo_change_on(wp) == true
            end,
            is_chamber_ammo_held = function()
                local md = MR.ammo_drop
                if type(md) ~= "table" then return false end
                if md.from_chamber ~= true then return false end
                local st = md.state
                return st == "IN_HAND" or st == "OUT" or st == "DROPPING"
                    or st == "INSERTING"
            end,
            get_ammo_joint_name = function(wp)
                if ammo_joint and ammo_joint.get_name then
                    return ammo_joint.get_name(wp)
                end
                return nil
            end,
            read_load_num = function()
                local fn = MR._read_load_num
                if type(fn) == "function" then return fn() end
                return -1
            end,
            set_load_num = function(n)
                local want = math.floor(tonumber(n) or -1)
                if want < 0 then return false end
                local ok = false
                pcall(function()
                    local pg = get_player_gun()
                    local wg = pg and get_weapon_gun_from(pg)
                    if wg then
                        wg:call("set_loadNum(System.Int32)", want)
                        ok = true
                    end
                end)
                return ok
            end,
            sync_ammo_prev_load = function()
                MR._ammo_prev_load = mr_read_load_num()
            end,
            mark_tuning_dirty = function()
                mr_save_reload_json()
            end,
            play_reload_sfx = function(kind, opts)
                return audio_manager.play(kind, opts)
            end,
            haptic_event = function(kind, hand)
                mr_haptic_right(kind, hand or "right")
            end,
            on_chamber_toggled = function(wp, is_open)
                if is_open and MR._chamber_vis and MR._chamber_vis.on_chamber_open then
                    pcall(function()
                        MR._chamber_vis.on_chamber_open(wp)
                    end)
                elseif MR._chamber_vis and MR._chamber_vis.sync then
                    -- Closed: still reassert hide scales.
                    pcall(function() MR._chamber_vis.sync(wp) end)
                end
                if reload_slide and reload_slide.twohand_grip_arm
                    and reload_slide.twohand_grip_release then
                    if is_open == true then
                        -- Force extract: keep twohand snap until pull commit.
                        if MR.wcfg.force_extract_on(wp) ~= true then
                            pcall(function()
                                reload_slide.twohand_grip_arm(wp, "chamber_open")
                            end)
                        end
                    else
                        -- Empty chamber→rack reload: keep suppress through close so
                        -- LH does not auto twohand before the rack gesture.
                        if MR._keep_twohand_suppress_for_rack ~= true then
                            pcall(function()
                                reload_slide.twohand_grip_release(wp, "chamber_close")
                            end)
                        end
                        if MR.wcfg.get(wp, "needs_rack") ~= true
                            and reload_slide.set_needs_rack then
                            pcall(function()
                                reload_slide.set_needs_rack(false)
                            end)
                        end
                    end
                end
                -- Arm extract when opening: force-extract always; else empty clip only.
                if is_open == true and MR._chamber and MR._chamber.arm_spent_extract
                    and MR.wcfg.manual_ammo_change_on(wp) then
                    local force = MR.wcfg.force_extract_on(wp) == true
                    local load = -1
                    if type(MR._read_load_num) == "function" then
                        pcall(function() load = tonumber(MR._read_load_num()) or -1 end)
                    end
                    if force or (type(load) == "number" and load <= 0) then
                        pcall(function()
                            MR._chamber.arm_spent_extract(wp,
                                force and "force_open" or "empty_open")
                        end)
                    end
                end
            end,
        })
    end)
    if MR._shell and MR._shell.init then
        pcall(function()
            MR._shell.init({
                managed_alive = managed_alive,
                read_system_string = read_system_string,
                get_player_gun = get_player_gun,
                get_weapon_gun = get_weapon_gun_from,
                get_inventory = get_inventory_from,
                safe_consume = ammo_xfer.safe_consume,
            })
        end)
    end
end

local function mr_init_chamber_vis()
    if not MR._chamber_vis or not MR._chamber_vis.init then return end
    local function sc(obj, method, ...)
        if not obj then return nil end
        local ok, val = pcall(function(...)
            return obj:call(method, ...)
        end, ...)
        if ok then return val end
        return nil
    end
    pcall(function()
        MR._chamber_vis.init({
            sc = sc,
            get_weapon_go = function()
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                return wg and get_weapon_go_from_gun(wg) or nil
            end,
            current_wp = mr_resolve_edit_weapon_name,
            is_enabled = function(wp)
                return MR.wcfg.chamber_bullet_vis_on(wp) == true
                    and MR.chamber_vis_nodes(wp) ~= nil
            end,
            is_chamber_open = function()
                if MR._chamber and MR._chamber.is_open then
                    local ok, v = pcall(MR._chamber.is_open)
                    if ok and v == true then return true end
                end
                if rawget(_G, "__vr_chamber_open") == true then return true end
                return false
            end,
            get_nodes = function(wp)
                return MR.chamber_vis_nodes(wp)
            end,
            set_nodes = function(wp, list)
                MR.chamber_vis_set_nodes(wp, list)
            end,
            get_open_hide = function(wp)
                return MR.chamber_vis_open_hide(wp)
            end,
            set_open_hide = function(wp, list)
                MR.chamber_vis_set_open_hide(wp, list)
            end,
            is_ammo_busy = function()
                local st = MR.ammo_drop and MR.ammo_drop.state
                return st == "IN_HAND" or st == "INSERTING"
            end,
            get_ammo_joint_name = function(wp)
                if ammo_joint and ammo_joint.get_name then
                    return ammo_joint.get_name(wp)
                end
                return nil
            end,
            read_load = function()
                local fn = MR._read_load_num
                if type(fn) == "function" then return fn() end
                return -1
            end,
            scan_joints = function(go)
                return ammo_joint.scan(go)
            end,
            managed_alive = managed_alive,
            mark_tuning_dirty = function()
                mr_save_reload_json()
            end,
        })
    end)
end

local HANDGUN_APPEND_TYPES = {
    "app.WeaponHandgunAppend",
    "app.WeaponHandgunAlbertAppend",
}

local function ammo_get_component(go, type_name)
    if not go then return nil end
    local comp = nil
    pcall(function()
        local td = sdk.find_type_definition(type_name)
        if not td then return end
        local rt = td:get_runtime_type()
        if not rt then return end
        comp = go:call("getComponent(System.Type)", rt)
    end)
    if managed_alive(comp) then return comp end
    return nil
end

local function is_handgun_weapon(weapon_gun)
    local go = get_weapon_go_from_gun(weapon_gun)
    if not go then return false end
    for _, tn in ipairs(HANDGUN_APPEND_TYPES) do
        if ammo_get_component(go, tn) then return true end
    end
    -- Fallback: GameObject name (e.g. "Handgun_G17").
    local name = ""
    pcall(function() name = read_system_string(go:call("get_Name")) or "" end)
    if name ~= "" and string.find(string.lower(name), "handgun", 1, true) then
        return true
    end
    return false
end

ammo_joint.COMMON = {
    "_04", "_03", "_05", "_06", "_02", "_01",
    "Mag", "mag", "Magazine", "magazine", "Clip", "clip",
}

function ammo_joint.get_name(wp)
    local md = MR.ammo_drop
    md.ammo_joint_by_wp = md.ammo_joint_by_wp or {}
    if type(wp) == "string" and wp ~= "" then
        local n = md.ammo_joint_by_wp[wp]
        if type(n) == "string" and n ~= "" then
            return n
        end
    end
    local def = md.ammo_joint_default
    if type(def) ~= "string" or def == "" then def = "_04" end
    return def
end

function ammo_joint.is_explicit(wp)
    local by = MR.ammo_drop and MR.ammo_drop.ammo_joint_by_wp
    return type(wp) == "string" and wp ~= ""
        and type(by) == "table"
        and type(by[wp]) == "string"
        and by[wp] ~= ""
end

function ammo_joint.wp_from_gun(weapon_gun)
    local go = get_weapon_go_from_gun(weapon_gun)
    if not go then return "" end
    local wname = ""
    pcall(function() wname = read_system_string(go:call("get_Name")) or "" end)
    return wname
end

-- Handguns work with default _04. Other guns need an explicit joint assignment.
function ammo_joint.allows(weapon_gun)
    if not managed_alive(weapon_gun) then
        return false, "no WeaponGun"
    end
    if is_handgun_weapon(weapon_gun) then
        return true, "handgun"
    end
    local wp = ammo_joint.wp_from_gun(weapon_gun)
    if ammo_joint.is_explicit(wp) then
        return true, "configured"
    end
    return false, "assign ammo joint for this weapon (Mag joint UI)"
end

local function resolve_weapon_render_mesh(weapon_gun)
    if not managed_alive(weapon_gun) then return nil end
    local mesh = nil
    pcall(function() mesh = weapon_gun:get_field("Mesh") end)
    if managed_alive(mesh) then return mesh end
    local go = get_weapon_go_from_gun(weapon_gun)
    if not go then return nil end
    pcall(function()
        local t = go:call("get_Transform")
        local mesh_td = sdk.typeof("via.render.Mesh")
        if t and mesh_td then
            mesh = t:find(mesh_td)
        end
    end)
    if managed_alive(mesh) then return mesh end
    local rt = nil
    pcall(function()
        local td = sdk.find_type_definition("via.render.Mesh")
        if td then rt = td:get_runtime_type() end
    end)
    if not rt then return nil end

    local function mesh_on_go(g, depth)
        if not managed_alive(g) or (depth or 0) > 12 then return nil end
        local found = nil
        pcall(function() found = g:call("getComponent(System.Type)", rt) end)
        if managed_alive(found) then return found end
        local tf = nil
        pcall(function() tf = g:call("get_Transform") end)
        if not tf then return nil end
        local n = 0
        pcall(function() n = tonumber(tf:call("get_ChildCount")) or 0 end)
        for i = 0, n - 1 do
            local ctf = nil
            pcall(function() ctf = tf:call("get_Child", i) end)
            if ctf then
                local cg = nil
                pcall(function() cg = ctf:call("get_GameObject") end)
                local child_mesh = mesh_on_go(cg, (depth or 0) + 1)
                if child_mesh then return child_mesh end
            end
        end
        return nil
    end
    return mesh_on_go(go, 0)
end

local function ammo_drop_hide_joint_magwell()
    local md = MR.ammo_drop
    if not managed_alive(md.joint) then return end
    local pos = md.saved_pos
    if not pos then
        pos = select(1, read_joint_local(md.joint))
    end
    if pos then
        write_joint_local(md.joint, pos, { x = 0.0, y = 0.0, z = 0.0 })
    end
end

ammo_drop_hand_mesh_despawn = function(reason)
    local md = MR.ammo_drop
    md.hand_mesh_active = false
    local id = md.active_weapon_id
    if (not id or id == "") and md.weapon_name ~= "" then id = md.weapon_name end
    if drop_mesh and drop_mesh.set_context and id and id ~= "" then
        pcall(function() drop_mesh.set_context(id) end)
    end
    if drop_mesh and drop_mesh.despawn then
        if id and id ~= "" then
            pcall(function() drop_mesh.despawn(id, reason or "") end)
        else
            pcall(function() drop_mesh.despawn(reason or "") end)
        end
    end
    md.mag_mesh_instance = nil
end

ammo_drop_hand_mesh_spawn_at = function(pos, rot)
    local md = MR.ammo_drop
    if not drop_mesh or not drop_mesh.spawn or not pos then
        return false
    end
    local src = md.weapon_mesh
    if not managed_alive(src) then
        return false
    end
    local id = md.active_weapon_id
    if (not id or id == "") and md.weapon_name ~= "" then id = md.weapon_name end
    if not id or id == "" then id = "_default" end
    if drop_mesh.set_context then
        pcall(function() drop_mesh.set_context(id) end)
    end
    local wrot = nil
    if rot and rot.w then
        wrot = Quaternion.new(rot.w, rot.x or 0.0, rot.y or 0.0, rot.z or 0.0)
    end
    local ok = false
    pcall(function() ok = drop_mesh.spawn(id, src, pos, wrot) == true end)
    md.hand_mesh_active = ok == true
    md.mag_mesh_instance = ok and id or nil
    return ok == true
end

ammo_drop_hand_mesh_follow = function(pos, rot)
    if not pos or not drop_mesh or not drop_mesh.set_pose then return false end
    local md = MR.ammo_drop
    local id = md.active_weapon_id or md.mag_mesh_instance or md.weapon_name
    if id and id ~= "" and drop_mesh.set_context then
        pcall(function() drop_mesh.set_context(id) end)
    end
    if md.hand_mesh_active ~= true then return false end
    local active = false
    if id and id ~= "" then
        pcall(function() active = drop_mesh.is_active(id) == true end)
    else
        pcall(function() active = drop_mesh.is_active() == true end)
    end
    if not active then
        md.hand_mesh_active = false
        return false
    end
    local wrot = nil
    if rot and rot.w then
        wrot = Quaternion.new(rot.w, rot.x or 0.0, rot.y or 0.0, rot.z or 0.0)
    end
    local ok = false
    if id and id ~= "" then
        pcall(function() ok = drop_mesh.set_pose(id, pos, wrot) == true end)
    else
        pcall(function() ok = drop_mesh.set_pose(pos, wrot) == true end)
    end
    return ok == true
end

local function ammo_drop_sync_drop_mesh_from_physics()
    local md = MR.ammo_drop
    if md.hand_mesh_active ~= true or md.state ~= "OUT" then return end
    -- Only follow while still falling/bouncing — never when settled/resting.
    if not drop_physics or not drop_physics.is_simulating
        or not drop_physics.is_simulating() then
        return
    end
    local st = md.physics_status
    if type(st) ~= "table" or type(st.px) ~= "number" then return end
    local pos = { x = st.px, y = st.py, z = st.pz }
    local rot = select(2, read_joint_world(md.joint))
    ammo_drop_hand_mesh_follow(pos, rot)
end

function ammo_joint.resolve(weapon_gun)
    local md = MR.ammo_drop
    local go = get_weapon_go_from_gun(weapon_gun)
    if not go then return nil end
    local wp = ammo_joint.wp_from_gun(weapon_gun)
    local node = ammo_joint.get_name(wp)
    md.ammo_joint_name = node
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    if not tf then return nil end
    local joint = nil
    pcall(function() joint = tf:call("getJointByName", node) end)
    if managed_alive(joint) then return joint end
    return nil
end

function ammo_joint.scan(go)
    local names = {}
    if not go then return names end
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    if not tf then return names end
    local joints = nil
    pcall(function() joints = tf:call("get_Joints") end)
    if not joints then return names end
    local n = 0
    pcall(function() n = joints:call("get_Count") or 0 end)
    if type(n) ~= "number" then n = 0 end
    local max_n = math.min(n, 80)
    for i = 0, max_n - 1 do
        local j = nil
        pcall(function() j = joints:call("get_Item", i) end)
        if j then
            local nm = nil
            pcall(function() nm = j:call("get_Name") end)
            if type(nm) ~= "string" or nm == "" then
                pcall(function() nm = j:call("get_JointName") end)
            end
            if type(nm) == "string" and nm ~= "" then
                names[#names + 1] = nm
            end
        end
    end
    table.sort(names)
    return names
end

read_joint_local = function(joint)
    if not managed_alive(joint) then return nil, nil end
    local pos, scale = nil, nil
    pcall(function() pos = vec3_pack(joint:call("get_LocalPosition")) end)
    pcall(function() scale = vec3_pack(joint:call("get_LocalScale")) end)
    return pos, scale
end

write_joint_local = function(joint, pos, scale)
    if not managed_alive(joint) then return false end
    MR.ammo_drop._pose_write = true
    if pos then
        pcall(function()
            joint:call("set_LocalPosition", Vector3f.new(pos.x, pos.y, pos.z))
        end)
    end
    if scale then
        pcall(function()
            joint:call("set_LocalScale", Vector3f.new(scale.x, scale.y, scale.z))
        end)
    end
    MR.ammo_drop._pose_write = false
    return true
end

-- World-space transform access for the fall phase.
read_joint_world = function(joint)
    if not managed_alive(joint) then return nil, nil end
    local pos, rot = nil, nil
    pcall(function() pos = vec3_pack(joint:call("get_Position")) end)
    pcall(function()
        local q = joint:call("get_Rotation")
        if q then rot = { x = q.x, y = q.y, z = q.z, w = q.w } end
    end)
    return pos, rot
end

write_joint_world_pos = function(joint, x, y, z)
    if not managed_alive(joint) then return false end
    MR.ammo_drop._pose_write = true
    local ok = false
    pcall(function()
        joint:call("set_Position", Vector3f.new(x, y, z))
        ok = true
    end)
    MR.ammo_drop._pose_write = false
    return ok
end

write_joint_world_rot = function(joint, r)
    if not managed_alive(joint) or not r then return end
    MR.ammo_drop._pose_write = true
    pcall(function()
        joint:call("set_Rotation", Quaternion.new(r.w or 1.0, r.x or 0.0, r.y or 0.0, r.z or 0.0))
    end)
    MR.ammo_drop._pose_write = false
end

write_joint_local_rot = function(joint, r)
    if not managed_alive(joint) or not r then return false end
    MR.ammo_drop._pose_write = true
    local ok = false
    pcall(function()
        local q = r
        if type(r.w) == "number" and Quaternion and Quaternion.new then
            q = Quaternion.new(r.w, r.x or 0.0, r.y or 0.0, r.z or 0.0)
        end
        joint:call("set_LocalRotation", q)
        ok = true
    end)
    MR.ammo_drop._pose_write = false
    return ok
end

ammo_joint_parent_tf = function(joint)
    if not managed_alive(joint) then return nil end
    local parent = nil
    -- via.Joint: try Parent directly, then Transform.Parent.
    pcall(function() parent = joint:call("get_Parent") end)
    if parent then return parent end
    pcall(function()
        local tf = joint:call("get_Transform")
        if tf then parent = tf:call("get_Parent") end
    end)
    return parent
end

ammo_drop_weapon_xform = function()
    local parent = nil
    pcall(function()
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        local go = wg and get_weapon_go_from_gun(wg)
        if go then parent = go:call("get_Transform") end
    end)
    return parent
end

-- Walk joint's Transform hierarchy and force all child GameObjects visible.
-- RE7 hides shell/cartridge mesh parts via set_DrawSelf + setPartsEnable after
-- native reload anim (joint only visible during anim).
-- Attached to MR._vis_force to avoid a main-chunk local (200-limit).
MR._vis_force = function(joint)
    if not managed_alive(joint) then return end
    local md = MR.ammo_drop
    pcall(function()
        local wg = get_weapon_gun_from(get_player_gun() or nil)
        if not managed_alive(wg) then return end
        local go = get_weapon_go_from_gun(wg)
        local mesh = md.weapon_mesh or resolve_weapon_render_mesh(wg)
        -- Native render mesh setPartsEnable only (no managed weapon calls).
        -- Managed setPartsEnable/setBulletDisplayShotGun can trigger side-
        -- effects (ammo count changes, display state shifts). The native
        -- via.render.Mesh path is safe (drop_mesh uses it).
        if managed_alive(mesh) then
            local count = 0
            pcall(function() count = mesh:call("getPartsEnableCount") end)
            count = tonumber(count) or 0
            local wp_vis = tostring(md.weapon_name or "")
            local go_nm = ""
            if go then
                pcall(function() go_nm = read_system_string(go:call("get_Name")) or "" end)
            end
            -- Never enable-all: attachment variants (scopes) share this mesh.
            -- Capture the live mask once per mesh and restore it instead.
            local addr = 0
            pcall(function() addr = mesh:get_address() or 0 end)
            local cache = md._parts_cache
            if type(cache) ~= "table" or cache.addr ~= addr or type(cache.en) ~= "table" then
                cache = { addr = addr, en = {}, n = count }
                for i = 0, math.max(count - 1, 0) do
                    local en = false
                    pcall(function() en = mesh:call("getPartsEnable", i) == true end)
                    cache.en[i] = en
                end
                md._parts_cache = cache
            end
            local nrest = tonumber(cache.n) or count
            for i = 0, math.max(nrest - 1, 0) do
                local en = cache.en[i] == true
                pcall(function() mesh:call("setPartsEnable", i, en) end)
            end
            -- Shells holster-hold: ammo mesh parts are off in the seated cache.
            -- Enable those only while IN_HAND. Mag guns keep restore-only so
            -- attachment variants stay off.
            local wp_shell = wp_vis
            if wp_shell == "" then wp_shell = go_nm end
            if md.state == "IN_HAND" and MR.wcfg.shells_on(wp_shell) then
                for i = 0, math.max(nrest - 1, 0) do
                    if cache.en[i] ~= true then
                        pcall(function() mesh:call("setPartsEnable", i, true) end)
                    end
                end
            end
        end
        -- Walk joint owner for child GameObjects
        local owner = nil
        pcall(function() owner = joint:call("get_Owner") end)
        if not owner then pcall(function() owner = joint:call("get_Transform") end) end
        if owner then
            local child_count = 0
            local child = nil
            pcall(function() child = owner:call("get_Child") end)
            while child and child_count < 50 do
                child_count = child_count + 1
                pcall(function()
                    local cgo = child:call("get_GameObject")
                    if cgo then
                        cgo:call("set_DrawSelf", true)
                    end
                end)
                local next_child = nil
                pcall(function() next_child = child:call("get_Next") end)
                child = next_child
            end
        end
    end)
    -- Re-assert chamber slot joint scales after mesh force-visible (do not
    -- leave empty slots un-hidden when chamber_bullet_vis is active).
    if MR._chamber_vis and MR._chamber_vis.sync then
        local wp_v = md.weapon_name
        if type(wp_v) ~= "string" or wp_v == "" then
            wp_v = mr_resolve_edit_weapon_name()
        end
        if MR.wcfg.chamber_bullet_vis_on(wp_v) then
            pcall(function() MR._chamber_vis.sync(wp_v, nil, "vis_force") end)
        end
    end
end

-- Throttled mesh force-visible for extract/hold paths (full walk is expensive).
MR._vis_force_throttled = function(joint, min_dt)
    min_dt = tonumber(min_dt) or 0.35
    local now = os.clock()
    if (now - (MR._vis_force_thr_t or 0)) < min_dt then
        return false
    end
    MR._vis_force_thr_t = now
    MR._vis_force(joint)
    return true
end

world_pose_to_parent_local = function(parent_tf, world_pos, world_rot)
    if not parent_tf or not world_pos then return nil, nil end
    local parent_pos, parent_rot = nil, nil
    pcall(function() parent_pos = parent_tf:call("get_Position") end)
    pcall(function() parent_rot = parent_tf:call("get_Rotation") end)
    if not parent_pos or not parent_rot then return nil, nil end
    local inv = parent_rot:conjugate()
    local delta = Vector3f.new(
        world_pos.x - parent_pos.x,
        world_pos.y - parent_pos.y,
        world_pos.z - parent_pos.z)
    local local_pos = inv * delta
    if not world_rot then
        return local_pos, nil
    end
    -- Accept table {w,x,y,z} or Quaternion userdata.
    local w = tonumber(world_rot.w)
    local x = tonumber(world_rot.x) or 0.0
    local y = tonumber(world_rot.y) or 0.0
    local z = tonumber(world_rot.z) or 0.0
    if w == nil then
        return local_pos, nil
    end
    local wq = Quaternion.new(w, x, y, z)
    local local_rot = inv * wq
    return local_pos, local_rot
end

local function ammo_drop_restore_visual()
    local md = MR.ammo_drop
    if md.state == "IN_HAND" or md.state == "OUT" then
        return
    end
    if managed_alive(md.joint) and md.saved_pos and md.saved_scale then
        write_joint_local(md.joint, md.saved_pos, md.saved_scale)
    end
end

ammo_drop_physics_enabled = function()
    return MR.ammo_drop.fall_mode == "raycast_physics"
end

ammo_drop_sync_physics_cfg = function()
    if not drop_physics or not drop_physics.configure then return end
    pcall(function() drop_physics.configure(MR.ammo_drop.physics) end)
end

ammo_drop_refresh_physics_status = function()
    local md = MR.ammo_drop
    if drop_physics and drop_physics.status then
        local st = nil
        pcall(function() st = drop_physics.status() end)
        md.physics_status = st
    else
        md.physics_status = { ready = false, init_err = "module missing" }
    end
end

local function ammo_drop_reset_session(reason)
    local md = MR.ammo_drop
    cancel_mag_exit_preview(false)
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("session_reset") end)
    end
    md.fall.active = false
    if drop_physics and drop_physics.reset then
        pcall(function() drop_physics.reset(reason or "") end)
    end
    -- Reset targets the ACTIVE weapon only (leave other parked mags alone),
    -- unless the feature is being disabled entirely.
    local wipe_all = type(reason) == "string"
        and string.find(reason, "feature disabled", 1, true) ~= nil
    if wipe_all and drop_mesh and drop_mesh.despawn_all then
        pcall(function() drop_mesh.despawn_all(reason or "") end)
        md.hand_mesh_active = false
        md.mag_mesh_instance = nil
    else
        ammo_drop_hand_mesh_despawn("reset")
    end
    -- Force seated restore for THIS weapon (bypass OUT/IN_HAND early-out).
    do
        local prev = md.state
        md.state = "SEATED"
        if managed_alive(md.joint) and md.saved_pos and md.saved_scale then
            write_joint_local(md.joint, md.saved_pos, md.saved_scale)
        end
        md.state = prev
    end
    local aid = md.active_weapon_id
    if (not aid or aid == "") and md.weapon_name ~= "" then aid = md.weapon_name end
    md.state = "SEATED"
    md.ammo_seated = true
    md.ammo_dropped = false
    md.mag_is_dropped = false
    md.detached = false
    md.joint = nil
    md.weapon_mesh = nil
    md._parts_cache = nil
    md.saved_pos = nil
    md.saved_scale = nil
    md.slide_t0 = 0.0
    md.weapon_name = ""
    md.weapon_addr = 0
    md.saved_load = nil
    md.physics_fallback = ""
    md.physics_status = nil
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    md.from_chamber = false
    md.chamber_reinsert_cleared = false
    md._insert_arm_follow = false
    md.lh_joint = nil
    md.lh_joint_name = ""
    if reason and reason ~= "" then
        md.last_result = reason
    end
    if wipe_all then
        md.weapon_states = {}
        md.active_weapon_id = ""
    elseif aid and aid ~= "" and type(md.weapon_states) == "table" then
        md.weapon_states[aid] = nil
        if md.active_weapon_id == aid then md.active_weapon_id = "" end
    end
    if ammo_holster and ammo_holster.reset then
        pcall(function() ammo_holster.reset(reason or "") end)
    end
    if MR._iaf_hard_clear then
        MR._iaf_twohand_hold = false
        pcall(MR._iaf_hard_clear)
    end
    ammo_drop_clear_globals()
end

-- Resolve cached rounds that left the magwell on VR drop (loadNum was zeroed).
local function ammo_drop_resolve_cached_restore_n()
    local md = MR.ammo_drop
    local n = tonumber(md.saved_load)
    if n == nil then n = tonumber(MR.ammo_saved_load) end
    local wp = md.weapon_name or ""
    local cached = nil
    local mag_st = nil
    local chambered = nil
    local needs = nil
    if reload_slide and reload_slide.get_ammo_state then
        local ok_s, st = pcall(function()
            return reload_slide.get_ammo_state(wp ~= "" and wp or nil)
        end)
        if ok_s and st then
            cached = tonumber(st.cached_dropped_ammo)
            mag_st = tonumber(st.magazine_ammo)
            chambered = st.chamber_has_round == true
            needs = st.needs_rack == true
            if type(cached) == "number" and (n == nil or cached > n) then
                n = cached
            end
            if (n == nil or n <= 0) and type(mag_st) == "number" and mag_st > 0
                and chambered == true then
                n = mag_st
            end
        end
    end
    if type(n) ~= "number" or n < 0 then n = 0 end
    return math.floor(n), {
        wp = wp,
        cached = cached,
        mag_st = mag_st,
        chambered = chambered,
        needs = needs,
    }
end

local function ammo_drop_mag_out_for_mode_change()
    local md = MR.ammo_drop
    if md.enabled ~= true then return false end
    if md.ammo_dropped == true then return true end
    if md.state == "DROPPING" or md.state == "OUT"
        or md.state == "IN_HAND" or md.state == "INSERTING" then
        return true
    end
    return false
end

-- Before native ammo-type change: reseat mag + restore cached loadNum (no reserve consume).
local function ammo_drop_restore_magwell_for_mode_change(src)
    local md = MR.ammo_drop
    local out = ammo_drop_mag_out_for_mode_change()
    local restore_n, meta = ammo_drop_resolve_cached_restore_n()
    local live_before = -1
    pcall(function()
        local snap = read_ammo_snapshot()
        live_before = tonumber(snap.load_num) or -1
    end)
    if not out then
        return false
    end

    cancel_mag_exit_preview(false)
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("mode_change_restore") end)
    end
    md.fall.active = false
    if drop_physics and drop_physics.reset then
        pcall(function() drop_physics.reset("mode_change_restore") end)
    end
    pcall(function() ammo_drop_hand_mesh_despawn("mode_change_restore") end)

    -- Force magwell bind pose even while OUT/IN_HAND (restore_visual blocks those).
    if managed_alive(md.joint) and md.saved_pos and md.saved_scale then
        write_joint_local(md.joint, md.saved_pos, md.saved_scale)
    end

    local pg = get_player_gun()
    local wg = pg and get_weapon_gun_from(pg)
    if wg then
        pcall(function()
            wg:call("set_loadNum(System.Int32)", restore_n)
        end)
    end

    local live_after = -1
    pcall(function()
        if wg then live_after = tonumber(wg:call("get_loadNum")) or -1 end
    end)

    local wp = meta.wp or md.weapon_name or ""
    if reload_slide then
        if reload_slide.set_magazine_ammo and wp ~= "" then
            pcall(function() reload_slide.set_magazine_ammo(wp, restore_n) end)
        end
        if reload_slide.get_ammo_state then
            local ok_s, st = pcall(function()
                return reload_slide.get_ammo_state(wp ~= "" and wp or nil)
            end)
            if ok_s and st then
                st.cached_dropped_ammo = 0
                if restore_n > 0 then
                    st.chamber_has_round = true
                    st.needs_rack = false
                    st.reserve_owed = false
                end
            end
        end
        -- Always clear sticky empty-rack / open-slide on type-change restore.
        -- Native may still fill loadNum after this pre-hook.
        if reload_slide.on_ammo_type_changed then
            pcall(function()
                reload_slide.on_ammo_type_changed(wp, restore_n, true)
            end)
        elseif reload_slide.set_needs_rack then
            pcall(function() reload_slide.set_needs_rack(false) end)
        end
    end

    md.state = "SEATED"
    md.ammo_seated = true
    md.ammo_dropped = false
    md.mag_is_dropped = false
    md.detached = false
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    md.insert_t0 = 0.0
    md.saved_load = nil
    MR.ammo_saved_load = nil
    md.last_result = string.format(
        "mode_change restore n=%d src=%s", restore_n, tostring(src or ""))
    ammo_drop_publish_globals()

    return true
end

-- After native changeMode: sync needs_rack + slide.
-- Assigned onto early mode_chg table so hook closures see a real function
-- (chunk-local helpers declared here are nil inside earlier closures).
-- force_clear: clear even when live is still 0 (native fills after pre-hook).
mode_chg.sync = function(src, force_clear)
    local live = mr_read_load_num()
    local wp = mr_current_weapon_name()
    local needs_before = rawget(_G, "__vr_needs_rack") == true
    local cleared = false
    local force = force_clear == true or needs_before == true
    if reload_slide and reload_slide.on_ammo_type_changed then
        local ok_c, c = pcall(function()
            return reload_slide.on_ammo_type_changed(wp, live, force)
        end)
        cleared = ok_c and c == true
    elseif force and reload_slide and reload_slide.set_needs_rack then
        pcall(function() reload_slide.set_needs_rack(false) end)
        cleared = true
    end
    return cleared == true
end

-- Before native ammo-type change: put this weapon back to a seated, closed,
-- fireable manual-reload baseline so changeMode is not fighting VR chamber /
-- extract / rack / IAF state. Manual reload stays enabled afterward.
mode_chg.restore_manual = function(src)
    local wp = mr_current_weapon_name() or ""
    local md = MR.ammo_drop
    local mag_out = ammo_drop_mag_out_for_mode_change()
    local extracted = rawget(_G, "__vr_chamber_extracted") == true
    -- Reseat mag/shells in hand first so late-update cannot re-open chamber.
    if mag_out or extracted or (md and (md.state == "IN_HAND" or md.from_chamber == true)) then
        pcall(function()
            ammo_drop_restore_magwell_for_mode_change(src)
        end)
    end
    MR._keep_twohand_suppress_for_rack = nil
    MR._iaf_pending_twohand = nil
    if md then
        md.from_chamber = false
        md.chamber_reinsert_cleared = false
    end
    if MR._iaf_hard_clear then
        MR._iaf_twohand_hold = false
        pcall(MR._iaf_hard_clear)
    end
    -- Force-close chamber joint + clear extract/spent (not close_now: that
    -- is blocked while extracted).
    if MR._chamber and MR._chamber.clear then
        pcall(function() MR._chamber.clear("mode_change") end)
    end
    if MR._chamber_vis and MR._chamber_vis.sync then
        pcall(function() MR._chamber_vis.sync(wp) end)
    end
    if reload_slide then
        if reload_slide.clear_dock then
            pcall(function() reload_slide.clear_dock("mode_change_restore") end)
        end
        if reload_slide.on_ammo_type_changed then
            pcall(function()
                reload_slide.on_ammo_type_changed(wp, mr_read_load_num(), true)
            end)
        elseif reload_slide.set_needs_rack then
            pcall(function() reload_slide.set_needs_rack(false) end)
        end
        if reload_slide.twohand_grip_release then
            pcall(function()
                reload_slide.twohand_grip_release(wp, "mode_change_restore")
            end)
        end
    end
    if MR._pump and MR._pump.clear then
        pcall(function() MR._pump.clear("mode_change") end)
    end
end

mode_chg.arm = function(src)
    -- Native fill can land well after changeMode; watch longer than one tick.
    MR._ammo_type_resync_frames = 90
    MR._ammo_type_resync_src = tostring(src or "")
end

mode_chg.tick = function()
    -- Detect a real ammo-type swap while chamber/extract is dirty.
    -- tryChangeMode is polled (logs) and does not mean a type change.
    pcall(function()
        local wp = mr_current_weapon_name() or ""
        if wp == "" or MR.wcfg.open_chamber_on(wp) ~= true then
            MR._mode_chg_bid = nil
            MR._mode_chg_load = nil
            return
        end
        local bid = ""
        local live = -1
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        if wg then
            pcall(function()
                bid = read_system_string(wg:call("get_bulletItemDataID")) or ""
            end)
            pcall(function() live = tonumber(wg:call("get_loadNum")) or -1 end)
        end
        local prev_bid = MR._mode_chg_bid
        local prev_load = MR._mode_chg_load
        MR._mode_chg_bid = bid
        MR._mode_chg_load = live
        local dirty = rawget(_G, "__vr_chamber_open") == true
            or rawget(_G, "__vr_chamber_extracted") == true
        if dirty ~= true then return end
        -- Insert 0→1 with the same bullet id is a manual reload, not a type change.
        local bid_ch = type(prev_bid) == "string" and prev_bid ~= ""
            and bid ~= "" and bid ~= prev_bid
        if bid_ch and mode_chg.restore_manual then
            mode_chg.restore_manual("bullet_id")
        end
    end)
    local left = tonumber(MR._ammo_type_resync_frames) or 0
    if left <= 0 then return end
    MR._ammo_type_resync_frames = left - 1
    local live = mr_read_load_num()
    local needs = rawget(_G, "__vr_needs_rack") == true
    if needs or (type(live) == "number" and live > 0) then
        local log_it = needs or left >= 89 or left <= 1
        if log_it then
            mode_chg.sync(
                "deferred:" .. tostring(MR._ammo_type_resync_src or ""),
                needs == true)
        else
            if reload_slide and reload_slide.on_ammo_type_changed then
                pcall(function()
                    reload_slide.on_ammo_type_changed(
                        mr_current_weapon_name(), live, needs == true)
                end)
            end
        end
        if needs == false and type(live) == "number" and live > 0 then
            MR._ammo_type_resync_frames = 0
        end
    end
end

local function ammo_drop_lerp_pose(u)
    local md = MR.ammo_drop
    if not md.saved_pos or not md.saved_scale then return nil, nil end
    if u < 0.0 then u = 0.0 end
    if u > 1.0 then u = 1.0 end
    local pos
    if MR.use_mag_exit_pose ~= false then
        local exit = get_mag_exit_entry(md.weapon_name)
        local ex = tonumber(exit.x) or 0.0
        local ey = tonumber(exit.y) or -0.08
        local ez = tonumber(exit.z) or 0.0
        pos = {
            x = md.saved_pos.x + (ex - md.saved_pos.x) * u,
            y = md.saved_pos.y + (ey - md.saved_pos.y) * u,
            z = md.saved_pos.z + (ez - md.saved_pos.z) * u,
        }
    else
        local off = md.slide_offset
        pos = {
            x = md.saved_pos.x + off.x * u,
            y = md.saved_pos.y + off.y * u,
            z = md.saved_pos.z + off.z * u,
        }
    end
    -- Keep full scale during slide; hide happens at OUT (timed fall only).
    return pos, md.saved_scale
end

local function ammo_drop_apply_exit_local_rot(joint, wp, u)
    if MR.use_mag_exit_pose == false or not joint then return end
    local exit = get_mag_exit_entry(wp)
    local pitch = tonumber(exit.pitch) or 0.0
    local yaw = tonumber(exit.yaw) or 0.0
    local roll = tonumber(exit.roll) or 0.0
    if pitch == 0.0 and yaw == 0.0 and roll == 0.0 then return end
    u = tonumber(u) or 1.0
    if u < 0.0 then u = 0.0 end
    if u > 1.0 then u = 1.0 end
    local rot = ammo_drop_quat_from_ypr(yaw * u, pitch * u, roll * u)
    write_joint_local_rot(joint, rot)
end

local function ammo_drop_apply_visual(u, hide)
    local md = MR.ammo_drop
    if md.state == "IN_HAND" then return false end
    if not managed_alive(md.joint) then return false end
    local pos, scale = ammo_drop_lerp_pose(u)
    if not pos then return false end
    if hide then
        scale = { x = 0.0, y = 0.0, z = 0.0 }
    end
    local ok = write_joint_local(md.joint, pos, scale)
    if ok and hide ~= true then
        ammo_drop_apply_exit_local_rot(md.joint, md.weapon_name, u)
    end
    return ok
end

ammo_drop_keep_scale_visible = function()
    local md = MR.ammo_drop
    if not managed_alive(md.joint) or not md.saved_scale then return end
    md._pose_write = true
    pcall(function()
        md.joint:call("set_LocalScale",
            Vector3f.new(md.saved_scale.x, md.saved_scale.y, md.saved_scale.z))
    end)
    md._pose_write = false
end

ammo_drop_begin_legacy_fall = function()
    local md = MR.ammo_drop
    local f = md.fall
    local wpos, wrot = read_joint_world(md.joint)
    f.has_get_pos = wpos ~= nil
    if wpos then
        f.has_set_pos = write_joint_world_pos(md.joint, wpos.x, wpos.y, wpos.z)
        f.sx, f.sy, f.sz = wpos.x, wpos.y, wpos.z
    else
        f.has_set_pos = false
    end
    if wrot then
        f.rx, f.ry, f.rz, f.rw = wrot.x, wrot.y, wrot.z, wrot.w
    end
    f.active = wpos ~= nil
    f.t0 = os.clock()
    f.last_t, f.last_req_y, f.last_pre_y, f.last_post_y, f.log_t = 0.0, f.sy, f.sy, f.sy, 0.0
end

ammo_drop_begin_physics_fall = function()
    local md = MR.ammo_drop
    md.physics_fallback = ""
    if not drop_physics then
        md.physics_fallback = "module missing"
        return false
    end
    ammo_drop_sync_physics_cfg()
    local wpos, wrot = read_joint_world(md.joint)
    if not wpos then
        md.physics_fallback = "no world pos"
        return false
    end
    md.fall.has_get_pos = true
    md.fall.has_set_pos = write_joint_world_pos(md.joint, wpos.x, wpos.y, wpos.z)
    md.fall.sx, md.fall.sy, md.fall.sz = wpos.x, wpos.y, wpos.z
    if wrot then
        md.fall.rx, md.fall.ry, md.fall.rz, md.fall.rw = wrot.x, wrot.y, wrot.z, wrot.w
    end
    local ok, err = false, ""
    local pcall_err = ""
    local pok, perr = pcall(function()
        ok, err = drop_physics.begin(md.joint, wpos, wrot)
    end)
    if not pok then
        pcall_err = tostring(perr or "pcall failed")
        ok = false
    end
    if ok ~= true then
        md.physics_fallback = (type(err) == "string" and err ~= "" and err)
            or pcall_err
            or "physics begin failed"
        if drop_physics.reset then pcall(function() drop_physics.reset(md.physics_fallback) end) end
        return false
    end
    md.fall.active = false -- physics owns the OUT motion
    -- Joint remains the fall visual until world mesh proves viewable.
    ammo_drop_keep_scale_visible()
    ammo_drop_hand_mesh_spawn_at(wpos, wrot)
    md._floor_settle_cached = false
    md.out_mesh_retry_t = os.clock()
    md._floor_sfx_played = false
    ammo_drop_refresh_physics_status()
    return true
end

ammo_drop_begin_fall = function()
    local md = MR.ammo_drop
    if ammo_drop_physics_enabled() then
        if ammo_drop_begin_physics_fall() then
            return
        end
        -- Soft fallback to timed fall.
        log_warn("ammo_drop physics fallback: " .. tostring(md.physics_fallback))
    end
    ammo_drop_begin_legacy_fall()
end

local function ammo_drop_tick_legacy_fall()
    local md = MR.ammo_drop
    local f = md.fall
    if md.state ~= "OUT" or f.active ~= true then return end
    if not managed_alive(md.joint) then
        f.active = false
        return
    end
    local dur = tonumber(f.dur) or 0.7
    if dur < 0.01 then dur = 0.01 end
    local t = (os.clock() - (f.t0 or 0.0)) / dur
    if t < 0.0 then t = 0.0 end
    if t > 1.0 then t = 1.0 end
    local req_y = f.sy - (tonumber(f.dist) or 0.6) * (t * t)

    local pre = nil
    pcall(function() pre = vec3_pack(md.joint:call("get_Position")) end)
    ammo_drop_keep_scale_visible()
    write_joint_world_pos(md.joint, f.sx, req_y, f.sz)
    write_joint_world_rot(md.joint, { x = f.rx, y = f.ry, z = f.rz, w = f.rw })
    local post = nil
    pcall(function() post = vec3_pack(md.joint:call("get_Position")) end)

    f.last_t = t
    f.last_req_y = req_y
    if pre then f.last_pre_y = pre.y end
    if post then f.last_post_y = post.y end

    if t >= 1.0 then
        f.active = false
        local id = md.active_weapon_id or md.weapon_name
        if id and id ~= "" then
            local jw, jr = read_joint_world(md.joint)
            if jw then
                weapon_drop.cache_floor_transform(id, {
                    x = jw.x, y = jw.y, z = jw.z,
                    rw = jr and jr.w or 1.0,
                    rx = jr and jr.x or 0.0,
                    ry = jr and jr.y or 0.0,
                    rz = jr and jr.z or 0.0,
                })
                weapon_drop.freeze_floor_mesh(id)
            else
                weapon_drop.cache_floor_transform(id)
            end
        end
        f.has_get_pos = false
        f.sx, f.sy, f.sz = nil, nil, nil
        ammo_drop_apply_visual(1.0, true)
        if md._floor_sfx_played ~= true then
            md._floor_sfx_played = true
            audio_manager.play("mag_floor", {
                wp = md.weapon_name ~= "" and md.weapon_name or nil,
            })
        end
        end
end

local function ammo_drop_get_dt()
    local dt = nil
    pcall(function()
        if re7 and type(re7.delta_time) == "number" and re7.delta_time > 0 then
            dt = re7.delta_time
        end
    end)
    if type(dt) ~= "number" or dt <= 0 then
        -- Approximate if RE7 utility hasn't updated yet.
        dt = 1.0 / 90.0
    end
    if dt > 0.05 then dt = 0.05 end
    return dt
end

local function ammo_drop_tick_physics_fall()
    local md = MR.ammo_drop
    if md.state ~= "OUT" then return end
    if not drop_physics or not drop_physics.is_active or not drop_physics.is_active() then
        return
    end
    if not managed_alive(md.joint) then
        pcall(function() drop_physics.reset("joint lost") end)
        return
    end
    local dt = ammo_drop_get_dt()
    pcall(function() drop_physics.tick(dt) end)
    local simulating = drop_physics.is_simulating and drop_physics.is_simulating() == true
    local resting = drop_physics.is_resting and drop_physics.is_resting() == true
    if simulating then
        -- Joint drives the visible fall; world mesh follows when active.
        ammo_drop_keep_scale_visible()
        pcall(function() drop_physics.apply_pose(md.joint) end)
        ammo_drop_refresh_physics_status()
        ammo_drop_sync_drop_mesh_from_physics()
    elseif resting then
        -- Keep physics RESTING active so apply_pose freezes the mag in world space
        -- (do NOT reset — that made the joint follow the weapon again).
        ammo_drop_keep_scale_visible()
        pcall(function() drop_physics.apply_pose(md.joint) end)
        ammo_drop_refresh_physics_status()
        local id = md.active_weapon_id or md.weapon_name
        if md._floor_settle_cached ~= true then
            md._floor_settle_cached = true
            local st = md.physics_status
            local pose = nil
            if type(st) == "table" and type(st.px) == "number" then
                pose = {
                    x = st.px, y = st.py, z = st.pz,
                    rw = 1.0, rx = 0.0, ry = 0.0, rz = 0.0,
                }
            end
            if id and id ~= "" then
                if pose then
                    weapon_drop.cache_floor_transform(id, pose)
                else
                    weapon_drop.cache_floor_transform(id)
                end
                weapon_drop.freeze_floor_mesh(id)
                md.dropped_mag_transform = weapon_drop.ensure(id).dropped_mag_transform
            end
        elseif id and id ~= "" then
            weapon_drop.freeze_floor_mesh(id)
        end
    end
    -- First bounce / floor impact: one-shot SFX.
    if md._floor_sfx_played ~= true then
        local st = md.physics_status
        local bc = st and tonumber(st.bounce_count) or 0
        if bc >= 1 then
            md._floor_sfx_played = true
            audio_manager.play("mag_floor", {
                wp = md.weapon_name ~= "" and md.weapon_name or nil,
            })
        end
    end
    local now = os.clock()
    if (now - (md.out_phys_log_t or 0.0)) >= 0.5 then
        md.out_phys_log_t = now
    end
end

local function ammo_drop_tick_fall()
    local md = MR.ammo_drop
    if md.state == "IN_HAND" then return end
    if drop_physics and drop_physics.is_active and drop_physics.is_active() then
        ammo_drop_tick_physics_fall()
        return
    end
    ammo_drop_tick_legacy_fall()
end

local function ammo_drop_finish_out()
    local md = MR.ammo_drop
    md.state = "OUT"
    md.ammo_seated = false
    md.ammo_dropped = true
    ammo_drop_publish_globals()
    ammo_drop_begin_fall()
    local mode = md.fall_mode or "legacy"
    if drop_physics and drop_physics.is_active and drop_physics.is_active() then
        mode = "raycast_physics"
    elseif md.physics_fallback ~= "" then
        mode = "legacy(fallback)"
    end
    md.last_result = string.format(
        "OUT mode=%s weapon=%s saved_load=%s joint=%s fb=%s",
        mode,
        md.weapon_name ~= "" and md.weapon_name or "?",
        tostring(md.saved_load),
        md.ammo_joint_name,
        md.physics_fallback ~= "" and md.physics_fallback or "-")
end

cancel_mag_exit_preview = function(restore_pose)
    local pv = MR.mag_exit_preview
    if not pv or pv.active ~= true then return end
    if restore_pose ~= false and pv.has_rest == true and managed_alive(pv.joint) then
        write_joint_local(pv.joint, {
            x = pv.rest_x, y = pv.rest_y, z = pv.rest_z,
        }, pv.rest_scale)
    end
    pv.active = false
    pv.until_t = 0.0
    pv.has_rest = false
    pv.joint = nil
    pv.weapon_name = ""
    pv.rest_scale = nil
end

local function apply_mag_exit_preview_pose()
    local pv = MR.mag_exit_preview
    if not pv or pv.active ~= true or not managed_alive(pv.joint) then return end
    local exit = get_mag_exit_entry(pv.weapon_name)
    local pos = {
        x = tonumber(exit.x) or 0.0,
        y = tonumber(exit.y) or -0.08,
        z = tonumber(exit.z) or 0.0,
    }
    write_joint_local(pv.joint, pos, pv.rest_scale)
    ammo_drop_apply_exit_local_rot(pv.joint, pv.weapon_name, 1.0)
    -- Force shell/mag mesh visible during preview so user can see the joint.
    MR._vis_force(pv.joint)
end

local function tick_mag_exit_preview()
    local pv = MR.mag_exit_preview
    if not pv or pv.active ~= true then return end
    local md = MR.ammo_drop
    if md.state ~= "SEATED" then
        cancel_mag_exit_preview(true)
        return
    end
    local cur_wp = mr_resolve_edit_weapon_name()
    if cur_wp ~= pv.weapon_name then
        cancel_mag_exit_preview(true)
        return
    end
    if os.clock() >= (pv.until_t or 0.0) then
        cancel_mag_exit_preview(true)
        return
    end
    if not managed_alive(pv.joint) then
        cancel_mag_exit_preview(false)
        return
    end
    apply_mag_exit_preview_pose()
end

local function extend_mag_exit_preview(wp_name)
    local pv = MR.mag_exit_preview
    pv = pv or {}
    MR.mag_exit_preview = pv
    pv.status = nil
    wp_name = wp_name or mr_resolve_edit_weapon_name()
    if not wp_name then
        pv.status = "Equip a handgun to preview mag exit"
        return false
    end
    local md = MR.ammo_drop
    if md.state ~= "SEATED" then
        pv.status = "Preview only while SEATED (mag in gun)"
        return false
    end

    local player_gun = get_player_gun()
    local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
    if not weapon_gun then
        pv.status = "No WeaponGun"
        return false
    end
    local allow, why = ammo_joint.allows(weapon_gun)
    if not allow then
        pv.status = tostring(why or "weapon not set up for mag drop")
        return false
    end
    local joint = ammo_joint.resolve(weapon_gun)
    if not joint then
        pv.status = "Missing ammo joint " .. tostring(MR.ammo_drop.ammo_joint_name)
        return false
    end

    if pv.active == true and pv.weapon_name ~= wp_name then
        cancel_mag_exit_preview(true)
    end

    if pv.active ~= true then
        local pos, scale = read_joint_local(joint)
        if not pos then
            pv.status = "Cannot read mag joint local pose"
            return false
        end
        pv.joint = joint
        pv.weapon_name = wp_name
        pv.rest_x = pos.x
        pv.rest_y = pos.y
        pv.rest_z = pos.z
        pv.rest_scale = scale
        pv.has_rest = true
        pv.active = true
    end

    local sec = tonumber(MR.mag_exit_preview_sec) or 6.0
    if sec < 0.5 then sec = 0.5 end
    pv.until_t = os.clock() + sec
    ensure_mag_exit_entry(wp_name)
    apply_mag_exit_preview_pose()
    return true
end

local function trigger_ammo_drop(force)
    cancel_mag_exit_preview(true)
    local md = MR.ammo_drop
    if md.enabled ~= true and force ~= true then
        md.last_result = "drop ignored: feature disabled"
        return false
    end
    -- Per-weapon Mag reload gate (force test button still allowed).
    if force ~= true then
        local wp_gate = mr_resolve_edit_weapon_name()
        if not MR.wcfg.mag_on(wp_gate) then
            md.last_result = "drop ignored: mag reload off for weapon"
            return false
        end
    end
    -- Bind active weapon first so we refuse only THIS gun's mag-out state.
    do
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        local wid = wg and weapon_drop.id_from_gun(wg)
        if wid then
            if weapon_drop.active_id() ~= wid then
                weapon_drop.on_swapped(weapon_drop.active_id(), wid, wg)
            elseif not md.active_weapon_id or md.active_weapon_id == "" then
                weapon_drop.bind(wid, wg)
            end
        end
    end
    if md.mag_is_dropped == true or (md.state ~= "SEATED" and md.ammo_dropped == true) then
        md.last_result = "drop ignored: already dropped for " .. tostring(md.active_weapon_id or "?")
        return false
    end
    if md.state ~= "SEATED" then
        md.last_result = "drop ignored: already " .. tostring(md.state)
        return false
    end

    local player_gun = get_player_gun()
    local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
    if not weapon_gun then
        md.last_result = "drop failed: no WeaponGun"
        log_warn(md.last_result)
        return false
    end
    local allow, why = ammo_joint.allows(weapon_gun)
    if not allow then
        md.last_result = "drop ignored: " .. tostring(why or "weapon not allowed")
        return false
    end

    local joint = ammo_joint.resolve(weapon_gun)
    if not joint then
        md.last_result = "drop failed: missing joint " .. tostring(md.ammo_joint_name)
        log_warn(md.last_result)
        return false
    end

    local pos, scale = read_joint_local(joint)
    if not pos or not scale then
        md.last_result = "drop failed: cannot read joint bind pose"
        log_warn(md.last_result)
        return false
    end


    local before = read_ammo_snapshot()
    local saved = before.load_num
    if type(saved) ~= "number" or saved < 0 then saved = 0 end
    md.saved_load = saved
    MR.ammo_saved_load = saved

    -- Clear chamber/clip ammo immediately (physical ammo leaving the gun).
    pcall(function() weapon_gun:call("set_loadNum(System.Int32)", 0) end)

    local go = get_weapon_go_from_gun(weapon_gun)
    local wname = ""
    local waddr = 0
    if go then
        pcall(function() wname = read_system_string(go:call("get_Name")) or "" end)
        pcall(function() waddr = go:get_address() or 0 end)
    end
    if wname ~= "" then
        md.active_weapon_id = wname
        if drop_mesh and drop_mesh.set_context then
            pcall(function() drop_mesh.set_context(wname) end)
        end
    end

    -- Stash magazine_ammo on slide state; never clears needs_rack.
    if reload_slide and reload_slide.on_mag_dropped then
        pcall(function() reload_slide.on_mag_dropped(wname, saved) end)
    end

    md.joint = joint
    md.weapon_mesh = resolve_weapon_render_mesh(weapon_gun)
    md.saved_pos = pos
    md.saved_scale = scale
    md.weapon_name = wname
    md.weapon_addr = waddr
    do
        local anim = MR.anim or {}
        local drop_sec = tonumber(anim.drop_sec) or tonumber(md.slide_duration) or 0.18
        if drop_sec < 0.01 then drop_sec = 0.01 end
        md.slide_duration = drop_sec
    end
    md.slide_t0 = os.clock()
    md.state = "DROPPING"
    md.ammo_seated = false
    md.ammo_dropped = true
    md.mag_is_dropped = true
    md.detached = false
    ammo_drop_publish_globals()
    ammo_drop_apply_visual(0.0, false)

    local after = read_ammo_snapshot()
    md.last_result = string.format(
        "DROPPING %s load %s -> %s",
        wname ~= "" and wname or "?",
        tostring(saved),
        tostring(after.load_num))
    bump_counter("ammo_drop#trigger")
    do
        local wpos = select(1, read_joint_world(md.joint))
        audio_manager.play("mag_drop", {
            wp = wname ~= "" and wname or nil,
            pos = wpos,
        })
    end
    if reload_slide and reload_slide.twohand_grip_arm then
        pcall(function()
            reload_slide.twohand_grip_arm(wname, "ammo_drop")
        end)
    end
    return true
end

local function ammo_drop_tick_animation()
    local md = MR.ammo_drop
    if md.state ~= "DROPPING" then return end
    if not managed_alive(md.joint) then
        ammo_drop_reset_session("drop aborted: joint lost")
            return
    end
    local dur = tonumber(md.slide_duration) or 0.18
    if dur < 0.01 then dur = 0.01 end
    local u = (os.clock() - (md.slide_t0 or 0.0)) / dur
    if u >= 1.0 then
        ammo_drop_finish_out()
        return
    end
    ammo_drop_apply_visual(u, false)
end

local function ammo_drop_vec3_dist(ax, ay, az, bx, by, bz)
    local dx = (tonumber(ax) or 0.0) - (tonumber(bx) or 0.0)
    local dy = (tonumber(ay) or 0.0) - (tonumber(by) or 0.0)
    local dz = (tonumber(az) or 0.0) - (tonumber(bz) or 0.0)
    return math.sqrt(dx * dx + dy * dy + dz * dz)
end

-- Manual chamber ammo change: park spent at mag-exit, LH grip edge → IN_HAND,
-- grip release → physics drop (on_extract_dropped). On MR to skip a chunk local.
-- Force extract: grip near + pull past deadzone before commit (see chamber_ext).
MR._commit_chamber_extract_grab = function(wp, dist, thr)
    local md = MR.ammo_drop
    local ch = MR._chamber
    local hand_pos2, hand_rot = ammo_drop_resolve_hand_pose()
    if not hand_pos2 then return false end
    -- Optional: park at full pull visual one frame before IN_HAND attach.
    if MR.wcfg.force_extract_on(wp) == true and ch and ch.extract_pull_visual_world then
        local ok_v, vis1 = pcall(function()
            return ch.extract_pull_visual_world(hand_pos2, 1.0)
        end)
        if ok_v and type(vis1) == "table" then
            MR._apply_extract_pull_visual(wp, vis1)
        end
    end
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    md.in_hand_since = os.clock()
    md.holster_release_streak = 0
    md.holster_grip_prev = true
    md.from_chamber = true
    md.chamber_reinsert_cleared = false
    ammo_throw.clear()
    md.ammo_dropped = false
    md.mag_is_dropped = false
    md.ammo_seated = false
    md.detached = false
    md.state = "IN_HAND"
    -- Never leave a half-blend armed (broke IN_HAND follow / looked glitchy).
    if MR._ammo_drop_clear_fe_hand_blend then
        MR._ammo_drop_clear_fe_hand_blend()
    end
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("chamber_extract") end)
    end
    local pose_ok = pcall(function()
        ammo_drop_apply_hand_pose(hand_pos2, hand_rot)
    end)
    if pose_ok ~= true then
        md.state = "SEATED"
        md.from_chamber = false
        return false
    end
    ammo_drop_stop_motion()
    md.physics_status = nil
    md.fall.active = false
    pcall(function() ammo_drop_hand_mesh_despawn("chamber extract grab") end)
    MR._vis_force(md.joint)
    md._vis_enforce_t = os.clock()
    ammo_drop_publish_globals()
    if ch and ch.on_extract_grab then
        pcall(function() ch.on_extract_grab(wp) end)
    end
    do
        local saved = 0
        if ch and ch.peek_extract_saved_load then
            local ok_p, v = pcall(ch.peek_extract_saved_load)
            if ok_p then saved = math.max(0, math.floor(tonumber(v) or 0)) end
        end
        if saved > 0 and MR.wcfg.force_extract_on(wp) == true then
            md.saved_load = saved
            if reload_slide and reload_slide.on_mag_dropped then
                pcall(function() reload_slide.on_mag_dropped(wp, saved) end)
            end
        end
    end
    if ch and ch.clear_extract_pull then
        pcall(function() ch.clear_extract_pull() end)
    end
    md.last_result = "IN_HAND chamber extract grab (spent)"
    audio_manager.play("chamber_extract", {
        wp = wp,
        pos = hand_pos2,
    })
    return true
end

-- Force-extract pull hand: left controller world (not L_Hand / IK welded to gun).
-- Weapon-local distance needs controller motion; body wrist stays on the grip.
MR._fe_pull_controller_hand = function()
    local pos = nil
    pcall(function()
        local vm = vrmod
        if vm == nil then vm = rawget(_G, "vrmod") end
        if not vm or not vm.get_controllers or not vm.get_transform then return end
        local controllers = vm:get_controllers()
        if not controllers or not controllers[1] then return end
        local m = vm:get_transform(controllers[1])
        if not m or not m[3] then return end
        local p = m[3]
        if type(p.x) == "number" then
            pos = { x = p.x, y = p.y, z = p.z }
        end
    end)
    if pos then return pos, "controller" end
    pcall(function()
        local fn = rawget(_G, "__re7_holster_get_left_hand_world")
        if type(fn) == "function" then
            local p = fn()
            if type(p) == "table" and type(p.x) == "number" then
                pos = { x = p.x, y = p.y, z = p.z }
            end
        end
    end)
    if pos then return pos, "holster_world" end
    local p2 = select(1, ammo_drop_resolve_hand_pose())
    if type(p2) == "table" then return p2, "l_hand_fallback" end
    return nil, "none"
end

MR._apply_extract_pull_visual = function(wp, world_pos)
    local md = MR.ammo_drop
    if not managed_alive(md.joint) or type(world_pos) ~= "table" then return end
    local parent_tf = ammo_joint_parent_tf(md.joint)
    if not parent_tf or not world_pose_to_parent_local then return end
    local local_pos = select(1, world_pose_to_parent_local(parent_tf, world_pos, nil))
    if not local_pos then return end
    write_joint_local(md.joint, {
        x = tonumber(local_pos.x) or 0.0,
        y = tonumber(local_pos.y) or 0.0,
        z = tonumber(local_pos.z) or 0.0,
    }, md.saved_scale)
    ammo_drop_apply_exit_local_rot(md.joint, wp, 1.0)
    -- Do not call full mesh vis_force every pull frame (setPartsEnable storm).
end


MR._tick_chamber_extract = function()
    local md = MR.ammo_drop
    local ch = MR._chamber
    if not ch or type(ch.needs_extract) ~= "function" then return end
    local wp = mr_resolve_edit_weapon_name()
    if type(wp) ~= "string" or wp == "" then
        wp = md.weapon_name
    end
    if type(wp) ~= "string" or wp == "" then return end
    if MR.wcfg.manual_ammo_change_on(wp) ~= true then
        if ch.set_extract_grip_prev then
            pcall(function() ch.set_extract_grip_prev(false) end)
        end
        if ch.clear_extract_pull then
            pcall(function() ch.clear_extract_pull() end)
        end
        return
    end

    local needs = false
    pcall(function() needs = ch.needs_extract(wp) == true end)
    if not needs then
        if ch.set_extract_grip_prev then
            pcall(function() ch.set_extract_grip_prev(false) end)
        end
        if ch.clear_extract_pull then
            pcall(function() ch.clear_extract_pull() end)
        end
        return
    end

    if md.state == "IN_HAND" or md.state == "INSERTING"
        or md.state == "DROPPING" then
        return
    end
    if md.state == "OUT" and (md.fall.active == true
        or (drop_physics and drop_physics.is_active
            and drop_physics.is_active() == true)) then
        return
    end

    if not managed_alive(md.joint) then
        local player_gun = get_player_gun()
        local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
        if weapon_gun then
            local j = ammo_joint.resolve(weapon_gun)
            if managed_alive(j) then
                md.joint = j
                local wid = weapon_drop.id_from_gun(weapon_gun)
                if wid and wid ~= "" then
                    md.active_weapon_id = wid
                    md.weapon_name = wid
                end
                pcall(function()
                    md.weapon_mesh = resolve_weapon_render_mesh(weapon_gun)
                        or md.weapon_mesh
                end)
            end
        end
    end
    if not managed_alive(md.joint) then
        return
    end
    if not md.saved_pos or not md.saved_scale then
        local pos, scale = read_joint_local(md.joint)
        if pos and scale then
            md.saved_pos = pos
            local ax = math.abs(tonumber(scale.x) or 0)
            local ay = math.abs(tonumber(scale.y) or 0)
            local az = math.abs(tonumber(scale.z) or 0)
            if (ax + ay + az) > 1e-3 then
                md.saved_scale = scale
            else
                md.saved_scale = { x = 1.0, y = 1.0, z = 1.0 }
            end
        end
    elseif md.saved_scale then
        local ax = math.abs(tonumber(md.saved_scale.x) or 0)
        local ay = math.abs(tonumber(md.saved_scale.y) or 0)
        local az = math.abs(tonumber(md.saved_scale.z) or 0)
        if (ax + ay + az) <= 1e-3 then
            md.saved_scale = { x = 1.0, y = 1.0, z = 1.0 }
        end
    end
    if not md.saved_pos or not md.saved_scale then return end

    cancel_mag_exit_preview(false)

    local force_on = MR.wcfg.force_extract_on(wp) == true
    local pull_active = false
    if ch.is_extract_pull_active then
        local ok_pa, v_pa = pcall(ch.is_extract_pull_active)
        pull_active = ok_pa and v_pa == true
    end

    -- Same joint for chamber open + ammo: never snap to mag-exit (fights open pose).
    local ammo_jname = ""
    if ammo_joint and ammo_joint.get_name then
        ammo_jname = tostring(ammo_joint.get_name(wp) or "")
    end
    local chamber_jname = ""
    do
        local c = MR.chamber
        if type(c) == "table" and type(c.joint_by_wp) == "table" then
            chamber_jname = tostring(c.joint_by_wp[wp] or "")
        end
    end
    local same_joint = (ammo_jname ~= "" and ammo_jname == chamber_jname)

    local exit = get_mag_exit_entry(wp)
    local exit_local = {
        x = tonumber(exit.x) or 0.0,
        y = tonumber(exit.y) or -0.08,
        z = tonumber(exit.z) or 0.0,
    }
    -- Keep exit pose unless mid force-pull or same-joint chamber/ammo.
    if not same_joint and not (force_on and pull_active) then
        write_joint_local(md.joint, exit_local, md.saved_scale)
        ammo_drop_apply_exit_local_rot(md.joint, wp, 1.0)
        MR._vis_force_throttled(md.joint, 0.40)
    end
    md.state = "SEATED"
    md.ammo_seated = false
    md.from_chamber = false

    local hand_pos = select(1, ammo_drop_resolve_hand_pose())
    local jpos = select(1, read_joint_world(md.joint))
    if not hand_pos or not jpos then
        if ch.set_extract_grip_prev then
            pcall(function() ch.set_extract_grip_prev(false) end)
        end
        if ch.clear_extract_pull then
            pcall(function() ch.clear_extract_pull() end)
        end
        return
    end
    -- Near check uses exit world (stable), not mid-pull joint.
    local thr = get_mag_dock_dist(wp)
    if type(thr) ~= "number" or thr < 0.08 then thr = 0.08 end
    thr = thr * 1.35
    local near_ref = jpos
    if force_on and pull_active and ch.extract_pull_visual_world then
        local ok_vis, vis0 = pcall(function()
            return ch.extract_pull_visual_world(hand_pos, 0.0)
        end)
        if ok_vis and type(vis0) == "table" then
            near_ref = vis0
        end
    end
    local dist = ammo_drop_vec3_dist(
        hand_pos.x, hand_pos.y, hand_pos.z,
        near_ref.x, near_ref.y, near_ref.z)
    local near = dist <= thr
    local grip_now = select(1, ammo_drop_read_grab_input())
    local was_grip = false
    pcall(function()
        local r = rawget(_G, "re8vr")
        was_grip = r ~= nil and r.was_gripping_weapon == true
    end)
    -- Force extract: twohand latch counts as "near" (pull while snapped).
    if force_on and was_grip and grip_now then
        near = true
    end
    -- While pulling, keep near true if still gripped (hand may leave dock radius).
    if force_on and pull_active and grip_now then
        near = true
    end
    local grip_prev = false
    if ch.get_extract_grip_prev then
        local ok_g, v = pcall(ch.get_extract_grip_prev)
        grip_prev = ok_g and v == true
    end
    local grab_edge = near and grip_now and not grip_prev


    if force_on then
        -- Need twohand snap + grip to start/continue pull extract.
        local can_pull = was_grip == true and grip_now == true
        if not can_pull then
            MR._fe_pull_settle_t0 = nil
            MR._fe_pull_prev_d = nil
            MR._fe_pull_past_n = nil
            if pull_active and ch.clear_extract_pull then
                pcall(function() ch.clear_extract_pull() end)
                if not same_joint then
                    write_joint_local(md.joint, exit_local, md.saved_scale)
                    ammo_drop_apply_exit_local_rot(md.joint, wp, 1.0)
                    MR._vis_force_throttled(md.joint, 0.40)
                end
            end
            if ch.set_extract_grip_prev then
                pcall(function()
                    ch.set_extract_grip_prev(near and grip_now)
                end)
            end
            return
        end
        -- Wait for twohand latch to settle before locking pull origin. Beginning
        -- on the first grip frame counted dock-to-gun motion as a full pull
        -- (log: deadzone 0 → ready 0.9 in 2 frames) and extracted without gesture.
        local now_fe = os.clock()
        if type(MR._fe_pull_settle_t0) ~= "number" then
            MR._fe_pull_settle_t0 = now_fe
        end
        local settled = (now_fe - MR._fe_pull_settle_t0) >= 0.18
        if not settled then
            if pull_active and ch.clear_extract_pull then
                pcall(function() ch.clear_extract_pull() end)
            end
            if not same_joint then
                write_joint_local(md.joint, exit_local, md.saved_scale)
                ammo_drop_apply_exit_local_rot(md.joint, wp, 1.0)
            end
            if ch.set_extract_grip_prev then
                pcall(function()
                    ch.set_extract_grip_prev(near and grip_now)
                end)
            end
            return
        end
        -- Pull tracking uses controller (weapon-local), not L_Hand on the grip.
        local pull_hand, pull_src = nil, "none"
        if type(MR._fe_pull_controller_hand) == "function" then
            pull_hand, pull_src = MR._fe_pull_controller_hand()
        end
        if type(pull_hand) ~= "table" then
            pull_hand = hand_pos
            pull_src = "l_hand"
        end
        if not pull_active and ch.begin_extract_pull then
            -- Start pull from CURRENT ammo world pose (no hard snap to mag-exit).
            local start_w = jpos
            pcall(function()
                local cur = select(1, read_joint_world(md.joint))
                if cur then start_w = cur end
            end)
            pcall(function()
                ch.begin_extract_pull(pull_hand, start_w, wp)
            end)
            pull_active = true
            MR._fe_pull_prev_d = 0.0
            MR._fe_pull_past_n = 0
            -- One mesh force at pull start (not every pull frame).
            MR._vis_force(md.joint)
            -- Pin visual at start immediately so attach→pull is continuous.
            if ch.extract_pull_visual_world then
                local ok_w, w0 = pcall(function()
                    return ch.extract_pull_visual_world(pull_hand, 0.0)
                end)
                if ok_w and w0 then
                    MR._apply_extract_pull_visual(wp, w0)
                end
            end
        end
        if pull_active and ch.tick_extract_pull then
            local status, vis_t = "idle", 0.0
            local pull_d = 0.0
            local dead_m = 0.02
            local commit_m = 0.06
            pcall(function()
                status, vis_t, pull_d, dead_m, commit_m = ch.tick_extract_pull(pull_hand)
            end)
            pull_d = tonumber(pull_d) or 0.0
            dead_m = tonumber(dead_m) or 0.02
            commit_m = tonumber(commit_m) or 0.06
            local prev_d = tonumber(MR._fe_pull_prev_d) or 0.0
            -- Impossible jump or meter-scale noise: re-lock origin, never commit.
            local spike = (status == "slide" or status == "ready")
                and (
                    (prev_d < dead_m and (pull_d - prev_d) > math.max(0.08, dead_m * 2.5))
                    or pull_d > math.max(0.22, commit_m * 3.0)
                )
            if spike then
                local start_w = jpos
                pcall(function()
                    local cur = select(1, read_joint_world(md.joint))
                    if cur then start_w = cur end
                end)
                pcall(function()
                    ch.begin_extract_pull(pull_hand, start_w, wp)
                end)
                status = "deadzone"
                vis_t = 0.0
                pull_d = 0.0
                MR._fe_pull_past_n = 0
            end
            if status == "deadzone" then
                MR._fe_pull_past_n = 0
            else
                MR._fe_pull_past_n = (tonumber(MR._fe_pull_past_n) or 0) + 1
            end
            -- Need sustained pull frames before visual/commit (blocks loco flicker).
            local past_n = tonumber(MR._fe_pull_past_n) or 0
            if status == "slide" and past_n < 3 then
                status = "deadzone"
                vis_t = 0.0
            elseif status == "ready" and past_n < 4 then
                status = "slide"
                vis_t = math.min(0.95, tonumber(vis_t) or 0.0)
                if past_n < 3 then
                    status = "deadzone"
                    vis_t = 0.0
                end
            end
            MR._fe_pull_prev_d = pull_d
            -- Visual follows body hand (stable), distance uses controller.
            if status == "slide" and ch.extract_pull_visual_world then
                local ok_w, wpos = pcall(function()
                    return ch.extract_pull_visual_world(hand_pos, vis_t or 0.0)
                end)
                if ok_w and wpos then
                    MR._apply_extract_pull_visual(wp, wpos)
                end
            elseif status == "deadzone" then
                if not same_joint then
                    write_joint_local(md.joint, exit_local, md.saved_scale)
                    ammo_drop_apply_exit_local_rot(md.joint, wp, 1.0)
                end
            elseif status == "ready" then
                if ch.extract_pull_visual_world then
                    local ok_w, wpos = pcall(function()
                        return ch.extract_pull_visual_world(hand_pos, 1.0)
                    end)
                    if ok_w and wpos then
                        MR._apply_extract_pull_visual(wp, wpos)
                    end
                end
                if ch.set_extract_grip_prev then
                    pcall(function() ch.set_extract_grip_prev(true) end)
                end
                -- Extract + twohand suppress together on pull commit only.
                MR._commit_chamber_extract_grab(wp, dist, thr)
                if reload_slide and reload_slide.twohand_grip_arm then
                    pcall(function()
                        reload_slide.twohand_grip_arm(wp, "force_extract_commit")
                    end)
                end
                MR._fe_pull_settle_t0 = nil
                MR._fe_pull_prev_d = nil
                MR._fe_pull_past_n = nil
                return
            end
        end
        if ch.set_extract_grip_prev then
            pcall(function()
                ch.set_extract_grip_prev(near and grip_now)
            end)
        end
        return
    end

    if ch.set_extract_grip_prev then
        pcall(function()
            ch.set_extract_grip_prev(near and grip_now)
        end)
    end
    if not grab_edge then return end
    MR._commit_chamber_extract_grab(wp, dist, thr)
end

local function ammo_drop_get_dock_local_distance()
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or not managed_alive(md.joint) then return nil end
    local hand_pos, hand_rot = ammo_drop_resolve_hand_pose()
    local mag_world = nil
    if hand_pos then
        mag_world = select(1, ammo_drop_compute_mag_hand_world_pose(hand_pos, hand_rot))
    end
    if not mag_world then
        mag_world = select(1, read_joint_world(md.joint))
    end
    if not mag_world then return nil end
    local parent_tf = ammo_joint_parent_tf(md.joint)
    local mag_local = select(1, world_pose_to_parent_local(parent_tf, mag_world, nil))
    if not mag_local then return nil end
    local exit = get_mag_exit_entry(md.weapon_name)
    local ex = tonumber(exit.x) or 0.0
    local ey = tonumber(exit.y) or -0.08
    local ez = tonumber(exit.z) or 0.0
    local mx = tonumber(mag_local.x) or 0.0
    local my = tonumber(mag_local.y) or 0.0
    local mz = tonumber(mag_local.z) or 0.0
    local dist = ammo_drop_vec3_dist(mx, my, mz, ex, ey, ez)
    md.last_dock_dist = dist
    return dist
end

-- Clamped reserve→mag sizing. Does NOT mutate inventory.
function ammo_xfer.compute(wg, inv)
    local out = {
        transfer = 0,
        needed = 0,
        reserve = -1,
        max_load = -1,
        cur_load = -1,
        bullet_id = "",
        reduced = false,
        aborted = false,
        unlimited = false,
    }
    if not wg or not inv then
        out.aborted = true
        return out
    end

    pcall(function() out.max_load = tonumber(wg:call("get_maxLoadNum")) or -1 end)
    pcall(function() out.cur_load = tonumber(wg:call("get_loadNum")) or -1 end)
    pcall(function()
        out.bullet_id = read_system_string(wg:call("get_bulletItemDataID")) or ""
    end)

    local max_n = tonumber(out.max_load) or 0
    local cur_n = tonumber(out.cur_load) or 0
    if max_n < 0 then max_n = 0 end
    if cur_n < 0 then cur_n = 0 end
    out.needed = math.max(0, max_n - cur_n)

    pcall(function() out.unlimited = inv:call("hasUnlimitedAmmo") == true end)

    if out.bullet_id ~= "" then
        pcall(function()
            out.reserve = tonumber(
                inv:call("getTotalStackNum(System.String, System.Boolean)",
                    out.bullet_id, false)) or -1
        end)
    end

    local avail = tonumber(out.reserve) or 0
    if out.unlimited then
        out.transfer = out.needed
    else
        if avail < 0 then avail = 0 end
        out.transfer = math.min(out.needed, avail)
    end

    if out.transfer <= 0 then
        out.aborted = true
    end
    return out
end

-- Safe consume: findItems + setStackNum. Never reload/reduceItem (last-stack crash).
-- Empty stacks get setStackNum(0) + delay-destroy; destroyItem is not called here.
function ammo_xfer.safe_consume(inv, bullet_id, count)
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

local function ammo_drop_commit_insert_ammo()
    local md = MR.ammo_drop
    local player_gun = get_player_gun()
    local wg = player_gun and get_weapon_gun_from(player_gun)
    local inv = player_gun and get_inventory_from(player_gun)
    if not wg then
        md.last_result = "insert ammo failed: no WeaponGun"
        return false
    end
    local saved = tonumber(md.saved_load)
    if saved == nil then saved = tonumber(MR.ammo_saved_load) end
    -- Fallbacks if active md.saved_load was cleared between OUT and insert.
    if (saved == nil or saved <= 0) and type(md.active_weapon_id) == "string" then
        local stw = md.weapon_states and md.weapon_states[md.active_weapon_id]
        if type(stw) == "table" then
            local s2 = tonumber(stw.saved_load) or tonumber(stw.cached_dropped_ammo)
            if type(s2) == "number" and s2 > 0 then saved = s2 end
        end
    end
    local wp = md.weapon_name
    if (not wp or wp == "") then
        wp = md.active_weapon_id or ""
    end
    if (not wp or wp == "") and type(MR.resolve_edit_weapon_name) == "function" then
        pcall(function() wp = MR.resolve_edit_weapon_name() or "" end)
    end

    -- Resolve cached dropped ammo (tactical) from md or per-weapon store.
    local cached = 0
    if type(saved) == "number" and saved > 0 then
        cached = math.floor(saved)
    end
    if reload_slide and reload_slide.get_ammo_state then
        local ok_s, st = pcall(function() return reload_slide.get_ammo_state(wp) end)
        if ok_s and st then
            local c2 = tonumber(st.cached_dropped_ammo)
            if type(c2) == "number" and c2 > cached then
                cached = math.floor(c2)
            end
            if cached <= 0 then
                local m2 = tonumber(st.magazine_ammo)
                if type(m2) == "number" and m2 > 0 and st.needs_rack ~= true then
                    cached = math.floor(m2)
                end
            end
        end
    end

    -- Dry needs_rack: defer live loadNum until rack; still size the mag.
    local defer = false
    if reload_slide and reload_slide.should_defer_load_commit then
        local ok_d, d = pcall(function()
            return reload_slide.should_defer_load_commit(wp)
        end)
        defer = ok_d and d == true
    end
    if not defer and rawget(_G, "__vr_needs_rack") == true then
        defer = true
    end
    -- Tactical mag contents always win: never zero loadNum after a non-empty drop.
    -- Sticky needs_rack from a prior dry cycle must not defer a mag that still has rounds.
    if cached > 0 then
        defer = false
    end

    local mag_n = 0
    local consumed = 0
    local transfer = 0
    local method = "none"
    local max_load = -1
    local reserve = -1
    local bullet_id = ""
    local unlimited = false
    pcall(function() max_load = tonumber(wg:call("get_maxLoadNum")) or -1 end)
    if inv then
        pcall(function() unlimited = inv:call("hasUnlimitedAmmo") == true end)
        pcall(function()
            bullet_id = read_system_string(wg:call("get_bulletItemDataID")) or ""
        end)
        if bullet_id ~= "" then
            pcall(function()
                reserve = tonumber(
                    inv:call("getTotalStackNum(System.String, System.Boolean)",
                        bullet_id, false)) or -1
            end)
        end
    end


    -- Tactical / dry top-off math:
    -- needed_from_reserve = max_cap - cached_dropped_ammo
    -- actual_transfer = min(needed, reserve)
    -- new_carried = cached + actual_transfer
    local max_n = tonumber(max_load) or 0
    if max_n < 0 then max_n = 0 end
    local needed = math.max(0, max_n - cached)
    if unlimited then
        transfer = needed
    else
        local avail = tonumber(reserve) or 0
        if avail < 0 then avail = 0 end
        transfer = math.min(needed, avail)
    end
    mag_n = cached + transfer

    if mag_n <= 0 and needed > 0 and not unlimited then
        method = "aborted"
        md.last_result = "insert aborted: no reserve ammo"
        return false
    elseif defer then
        -- Dry: stash full mag size; consume reserve transfer on successful rack.
        method = "defer_stash"
    else
        -- Tactical / ready: apply live load immediately; deduct only NEW rounds.
        method = (cached > 0) and "tactical_topoff" or "live_stack"
        pcall(function()
            wg:call("set_loadNum(System.Int32)", mag_n)
        end)
        if transfer > 0 and not unlimited and inv then
            consumed = ammo_xfer.safe_consume(inv, bullet_id, transfer)
        end
    end

    if reload_slide and reload_slide.set_magazine_ammo then
        pcall(function() reload_slide.set_magazine_ammo(wp, mag_n) end)
    end
    if reload_slide and reload_slide.set_reserve_owed then
        -- Owe only the reserve portion not yet consumed (dry defer).
        local owed = (method == "defer_stash" and transfer > 0)
        pcall(function() reload_slide.set_reserve_owed(wp, owed) end)
    end
    -- Clear tactical cache after sizing (live or deferred stash now owns mag_n).
    if reload_slide and reload_slide.get_ammo_state then
        local ok_s, st = pcall(function() return reload_slide.get_ammo_state(wp) end)
        if ok_s and st then
            st.cached_dropped_ammo = 0
            -- Only tactical (cached>0 before clear) may clear dry needs_rack.
            -- Empty-session live_stack fill used to wipe needs_rack here → no slide.
            if not defer and mag_n > 0 and cached > 0 then
                st.chamber_has_round = true
                st.needs_rack = false
            end
        end
    end


    if defer then
        pcall(function() wg:call("set_loadNum(System.Int32)", 0) end)
    elseif mag_n > 0 then
        local live = -1
        pcall(function() live = tonumber(wg:call("get_loadNum")) or -1 end)
        if type(live) ~= "number" or live ~= mag_n then
            pcall(function() wg:call("set_loadNum(System.Int32)", mag_n) end)
        end
    end

    md.saved_load = nil
    MR.ammo_saved_load = nil
    return true
end

local function ammo_drop_finish_insert()
    local md = MR.ammo_drop
    -- Capture follow before teardown. Keep arm-follow + insert_active ownership
    -- through seating so grip/twohand cannot reinstall mid-finish (logs: follow
    -- cleared at finish_start → grip.tick stole LH before SEATED).
    local was_follow = md._insert_arm_follow == true
    local lh_held = false
    pcall(function()
        lh_held = select(1, ammo_drop_read_left_grip()) == true
    end)
    MR._iaf_finish_lh_held = lh_held
    MR._iaf_skip_return = was_follow == true and lh_held == true
    MR._iaf_twohand_hold = false
    if was_follow == true then
        local shells_iaf = false
        pcall(function()
            shells_iaf = MR.wcfg.shells_on(md.weapon_name) == true
                and MR.wcfg.enable_shell_insert_anim_on(md.weapon_name) == true
        end)
        if shells_iaf then
            -- Hold follow at u=1 through seat write; end IAF only after SEATED.
            rawset(_G, "__vr_iaf_insert_u", 1.0)
            MR._iaf_keep_follow_until_seat = true
            if MR._iaf_entry_clear then
                pcall(MR._iaf_entry_clear)
            end
        else
            md._insert_arm_follow = false
            _G.__vr_ammo_insert_arm_follow = false
            rawset(_G, "__vr_iaf_insert_u", nil)
            if MR._iaf_entry_clear then
                pcall(MR._iaf_entry_clear)
            end
            -- Mag: always blend out like backup. skip_return is shell-only
            -- (grip-held shell insert holds end pose then snaps twohand).
            pcall(MR._iaf_begin_release)
        end
    else
        md._insert_arm_follow = false
        _G.__vr_ammo_insert_arm_follow = false
        rawset(_G, "__vr_iaf_insert_u", nil)
        if MR._iaf_entry_clear then
            pcall(MR._iaf_entry_clear)
        end
        pcall(MR._iaf_hard_clear)
    end
    local wp_now = md.weapon_name
    if type(wp_now) ~= "string" or wp_now == "" then
        wp_now = mr_resolve_edit_weapon_name() or ""
    end

    -- Shells/bullet insertion: add N shells, reseat, holster-grab again to continue.
    if MR.wcfg.shells_on(wp_now) and MR._shell and MR._shell.add_shells then
        if MR.wcfg.open_chamber_on(wp_now) then
            local allow = false
            if MR._chamber and MR._chamber.allows_shell_insert then
                local ok_a, v = pcall(MR._chamber.allows_shell_insert, wp_now)
                allow = ok_a and v == true
            end
            if not allow then
                md.last_result = "shell insert blocked: chamber closed"
                MR._iaf_twohand_hold = false
                if type(MR._iaf_flush_pending_twohand) == "function" then
                    pcall(MR._iaf_flush_pending_twohand)
                end
                return false
            end
        end
        -- In-hand chamber extract reinsert: restore prior load (no reserve consume).
        -- Holster-sourced insert still uses shells_per_insert / fill-to-max.
        local reinsert = md.from_chamber == true
        local restore_n = 0
        if reinsert and MR._chamber and MR._chamber.take_extract_saved_load then
            local ok_r, v = pcall(function()
                return MR._chamber.take_extract_saved_load(wp_now)
            end)
            if ok_r then restore_n = math.max(0, math.floor(tonumber(v) or 0)) end
        end
        local n = 1
        local ok = false
        local st = ""
        local load_before = -1
        local load_after = -1
        pcall(function()
            local snap = MR._shell.read_snapshot()
            if type(snap) == "table" then
                load_before = math.max(0, tonumber(snap.load) or 0)
            end
        end)
        if reinsert and restore_n > 0 then
            local set_ok = false
            pcall(function()
                local pg = get_player_gun()
                local wg = pg and get_weapon_gun_from(pg)
                if wg then
                    wg:call("set_loadNum(System.Int32)", restore_n)
                    set_ok = true
                end
            end)
            ok = set_ok
            n = restore_n
            st = string.format("chamber reinsert restore load=%d", restore_n)
            MR.ammo_last_test = st
            if ok and reload_slide and reload_slide.set_magazine_ammo then
                pcall(function()
                    reload_slide.set_magazine_ammo(wp_now, restore_n)
                end)
            end
            if ok and reload_slide and reload_slide.get_ammo_state then
                local ok_s, st_s = pcall(function()
                    return reload_slide.get_ammo_state(wp_now)
                end)
                if ok_s and st_s then
                    st_s.cached_dropped_ammo = 0
                end
            end
            md.saved_load = nil
            if type(MR._ammo_prev_load) ~= "nil" then
                MR._ammo_prev_load = restore_n
            end
        else
            if reinsert and MR._chamber and MR._chamber.clear_extract_saved_load then
                pcall(function() MR._chamber.clear_extract_saved_load(wp_now) end)
            end
            local cached = 0
            if reload_slide and reload_slide.get_ammo_state then
                local ok_c, st_c = pcall(function()
                    return reload_slide.get_ammo_state(wp_now)
                end)
                if ok_c and st_c then
                    cached = math.max(0, math.floor(tonumber(st_c.cached_dropped_ammo) or 0))
                end
            end
            if cached > 0 then
                ok = ammo_drop_commit_insert_ammo() == true
                n = cached
                pcall(function()
                    local snap = MR._shell.read_snapshot()
                    if type(snap) == "table" then
                        n = math.max(0, tonumber(snap.load) or n)
                    end
                end)
                st = string.format("force-extract topoff cached=%d load=%d", cached, n)
                MR.ammo_last_test = st
            else
                pcall(function() n = MR.wcfg.shells_per_insert(wp_now) end)
                -- 0 = fill to max capacity from inventory (clamped by free + reserve).
                if n == 0 then n = 9999 end
                pcall(function() ok = MR._shell.add_shells(n) == true end)
                pcall(function() st = MR._shell.last_status() or "" end)
                MR.ammo_last_test = st
            end
        end
        pcall(function()
            local snap = MR._shell.read_snapshot()
            if type(snap) == "table" then
                load_after = math.max(0, tonumber(snap.load) or 0)
            end
        end)
        local pump_armed = 0
        local pump_on = MR.wcfg.pump_on(wp_now) == true
        -- Chamber reinsert restores prior chambered load — do not arm pump/rack
        -- the way a fresh empty holster fill does.
        local skip_empty_arm = reinsert and restore_n > 0
        -- Extract zeros loadNum for dry-fire; that must not count as "empty reload".
        -- needs_rack only when extract started with no carried ammo (all used).
        local partial_extract = false
        if MR._chamber and MR._chamber.is_partial_extract then
            local ok_p, v_p = pcall(MR._chamber.is_partial_extract)
            partial_extract = ok_p and v_p == true
        end
        if partial_extract then
            skip_empty_arm = true
        end
        -- If slide rack was already pending (empty cycle, never racked), a
        -- second extract+insert is not a tactical top-off — keep rack armed
        -- and restore logical mag ammo so dock is not denied (no_chamber).
        local already_needs = rawget(_G, "__vr_needs_rack") == true
        if not already_needs and reload_slide and reload_slide.get_ammo_state then
            local ok_st, st_nr = pcall(function()
                return reload_slide.get_ammo_state(wp_now)
            end)
            if ok_st and st_nr and st_nr.needs_rack == true then
                already_needs = true
            end
        end
        if already_needs and pump_on ~= true then
            skip_empty_arm = false
        end
        -- Always publish live load to slide mag so rack_can_chamber can succeed.
        if ok and (tonumber(load_after) or 0) > 0
            and reload_slide and reload_slide.set_magazine_ammo then
            pcall(function()
                reload_slide.set_magazine_ammo(wp_now, load_after)
            end)
        end
        -- Empty insert must arm needs_pump so fire stays blocked until pump.
        if ok and pump_on and not skip_empty_arm
            and (tonumber(load_before) or -1) <= 0
            and (tonumber(load_after) or 0) > 0 then
            if MR._pump and MR._pump.arm then
                pcall(function() MR._pump.arm("shell_insert_empty") end)
                pump_armed = 1
            end
            if reload_slide and reload_slide.set_magazine_ammo then
                pcall(function()
                    reload_slide.set_magazine_ammo(wp_now, load_after)
                end)
            end
        end
        -- Do NOT defer_pump_until_grip_up after shell insert.
        -- Logs (empty-session): 2nd insert set deferred=true → pump_wait_grip_up
        -- stuck while grip held → no gesture_started / no wait_clear.
        -- mag_busy() already blocks pump during the insert itself.
        if ok and pump_on and reload_slide and reload_slide.clear_pump_insert_gate then
            pcall(function()
                reload_slide.clear_pump_insert_gate("shell_insert_done")
            end)
        end
        if ok and MR._chamber and MR._chamber.on_shell_inserted then
            pcall(function()
                MR._chamber.on_shell_inserted(wp_now)
            end)
        end
        -- Open chamber + suppress twohand + needs_rack: empty insert still needs
        -- rack — keep suppress so LH does not auto twohand before the rack.
        -- Partial reload (had ammo at extract) still releases suppress as before.
        local rack_on_cfg = MR.wcfg.get(wp_now, "needs_rack") == true
        local will_arm_rack = ok and rack_on_cfg and pump_on ~= true
            and not skip_empty_arm
            and (tonumber(load_before) or -1) <= 0
            and (tonumber(load_after) or 0) > 0
        local keep_suppress_for_rack = will_arm_rack
            and MR.wcfg.open_chamber_on(wp_now) == true
            and MR.wcfg.suppress_twohand_grip_on(wp_now) == true
        -- Force extract: dock insert closes chamber (B restored). Free twohand
        -- suppress only when rack is not still required.
        -- Shell IAF: defer arm/release until IAF hard_clear flush so tick cannot
        -- reinstall grip over the release blend (and pending survives to cleanup).
        -- Partial reload: chamber_close must NOT drop suppress during the release
        -- blend (do not drop suppress during release before flush).
        if ok and MR.wcfg.force_extract_on(wp_now) == true then
            local closed = false
            -- Grip-held insert: do not keep extract suppress through seat/close.
            -- Keeping it caused IAF → suppress_free_ik → twohand flicker.
            local hold_suppress_for_iaf = was_follow == true
                and MR.wcfg.suppress_twohand_grip_on(wp_now) == true
                and MR._iaf_finish_lh_held ~= true
            if keep_suppress_for_rack or hold_suppress_for_iaf then
                MR._keep_twohand_suppress_for_rack = true
            end
            if MR._chamber and MR._chamber.close_now then
                local ok_c, did = pcall(function()
                    return MR._chamber.close_now()
                end)
                closed = ok_c and did == true
            end
            MR._keep_twohand_suppress_for_rack = nil
            if was_follow == true then
                local restore_twohand = MR._iaf_finish_lh_held == true
                    and keep_suppress_for_rack ~= true
                MR._iaf_pending_twohand = {
                    wp = wp_now,
                    keep_for_rack = keep_suppress_for_rack == true,
                    restore_twohand = restore_twohand == true,
                }
                -- Always finish IAF after SEATED (suppress held through insert).
                MR._iaf_defer_hard_after_seat = true
            elseif keep_suppress_for_rack then
                if reload_slide and reload_slide.twohand_grip_arm then
                    pcall(function()
                        reload_slide.twohand_grip_arm(wp_now, "needs_rack_keep_suppress")
                    end)
                end
            elseif reload_slide and reload_slide.twohand_grip_release then
                pcall(function()
                    reload_slide.twohand_grip_release(wp_now, "force_extract_insert")
                end)
            end
        elseif was_follow == true then
            -- Shell IAF without force-extract: still end follow only after seat.
            MR._iaf_defer_hard_after_seat = true
            MR._iaf_pending_twohand = {
                wp = wp_now,
                keep_for_rack = false,
                restore_twohand = MR._iaf_finish_lh_held == true,
            }
        end
        -- Empty shell insert on needs_rack weapons: arm slide AFTER force-extract
        -- close so chamber_close paths cannot clear a just-armed rack.
        local rack_on = rack_on_cfg
        if ok and rack_on and pump_on ~= true and not skip_empty_arm
            and (tonumber(load_before) or -1) <= 0
            and (tonumber(load_after) or 0) > 0
            and reload_slide then
            if reload_slide.set_magazine_ammo then
                pcall(function()
                    reload_slide.set_magazine_ammo(wp_now, load_after)
                end)
            end
            if reload_slide.set_needs_rack then
                pcall(function()
                    reload_slide.set_needs_rack(true)
                end)
                
            elseif reload_slide.on_weapon_fire_empty then
                pcall(function()
                    reload_slide.on_weapon_fire_empty(wp_now)
                end)
            end
            if reload_slide.clear_slide_insert_gate then
                pcall(function()
                    reload_slide.clear_slide_insert_gate("shell_insert_keep_rack", wp_now)
                end)
            end
        end
        if ok and MR._chamber_vis and MR._chamber_vis.on_insert_done then
            pcall(function()
                MR._chamber_vis.on_insert_done(wp_now)
            end)
        end
        if managed_alive(md.joint) and md.saved_pos and md.saved_scale then
            local rx, ry, rz = md.saved_pos.x, md.saved_pos.y, md.saved_pos.z
            if md.insert_seat_valid == true then
                rx = tonumber(md.insert_seat_x) or rx
                ry = tonumber(md.insert_seat_y) or ry
                rz = tonumber(md.insert_seat_z) or rz
            elseif MR.wcfg.shells_insert_to_exit(wp_now) then
                local exit = get_mag_exit_entry(wp_now)
                rx = tonumber(exit.x) or rx
                ry = tonumber(exit.y) or ry
                rz = tonumber(exit.z) or rz
            end
            write_joint_local(md.joint, { x = rx, y = ry, z = rz }, md.saved_scale)
        end
        md.insert_seat_valid = false
        md.insert_via_exit = false
        md.state = "SEATED"
        md.ammo_seated = true
        md.ammo_dropped = false
        md.mag_is_dropped = false
        md.detached = false
        md.from_chamber = false
        md.chamber_reinsert_cleared = false
        md.hand_frozen_valid = false
        md.hand_hold_local_valid = false
        md.hand_hold_rot_local_valid = false
        md.fall.active = false
        md.physics_status = nil
        md.insert_t0 = 0.0
        -- Next shell can dock as soon as grab-grace allows (don't stack 0.45s).
        md.last_dock_t = 0.0
        pcall(function() ammo_drop_hand_mesh_despawn("shell insert done") end)
        if drop_physics and drop_physics.reset then
            pcall(function() drop_physics.reset("shell insert done") end)
        end
        do
            local aid = md.active_weapon_id or md.weapon_name
            if aid and aid ~= "" and type(md.weapon_states) == "table" then
                local stw = md.weapon_states[aid]
                if type(stw) == "table" then
                    stw.mag_is_dropped = false
                    stw.ammo_dropped = false
                    stw.ammo_seated = true
                    stw.state = "SEATED"
                    stw.hand_mesh_active = false
                    stw.mag_mesh_instance = nil
                end
            end
        end
        -- After SEATED: either hold insert end-pose through grace (skip-return)
        -- or begin release blend. Do not unwrap to free-IK mid-transition —
        -- logs showed insert→suppress_free_ik→restore_twohand as flicker.
        if MR._iaf_defer_hard_after_seat == true
            or MR._iaf_keep_follow_until_seat == true then
            MR._iaf_defer_hard_after_seat = nil
            MR._iaf_keep_follow_until_seat = nil
            local skip = MR._iaf_skip_return == true
            if skip then
                -- Grip held: keep final insert pose through grace, then restore
                -- twohand. Do NOT re-arm twohand-suppress during insert/grace.
                MR._iaf_releasing = false
                rawset(_G, "__vr_iaf_releasing", false)
                md._insert_arm_follow = true
                MR._iaf_grace_hold_pose = true
                rawset(_G, "__vr_iaf_insert_u", 1.0)
                _G.__vr_ammo_insert_arm_follow = true
                MR._iaf_suppress_grace_until = os.clock() + 0.22
            else
                md._insert_arm_follow = false
                _G.__vr_ammo_insert_arm_follow = false
                rawset(_G, "__vr_iaf_insert_u", nil)
                MR._iaf_grace_hold_pose = nil
                pcall(MR._iaf_begin_release)
                if MR._iaf_releasing ~= true then
                    pcall(MR._iaf_hard_clear)
                end
            end
            MR._iaf_skip_return = false
            MR._iaf_finish_lh_held = nil
            MR._iaf_insert_lh_held = nil
        end
        ammo_drop_publish_globals()
        -- publish clears insert flags on SEATED — restore grace ownership.
        if MR._iaf_grace_hold_pose == true then
            md._insert_arm_follow = true
            _G.__vr_ammo_insert_arm_follow = true
            _G.__vr_ammo_insert_active = true
            rawset(_G, "__vr_iaf_insert_u", 1.0)
            pcall(MR._ammo_drop_apply_insert_arm_follow)
        end
        md.last_result = string.format(
            "SHELL INSERT n=%d ok=%s pump_armed=%s | %s",
            n, tostring(ok), tostring(pump_armed == 1), st ~= "" and st or "(no status)")
            pcall(function() mr_haptic_right("insert") end)
        do
            local wpos = select(1, read_joint_world(md.joint))
            local insert_wp = md.weapon_name ~= "" and md.weapon_name or wp_now
            local insert_kind = "mag_insert"
            if MR.wcfg.manual_ammo_change_on(insert_wp) then
                insert_kind = "chamber_insert"
            end
            -- Latch dry-fire edge so tryAttack polls after insert cannot click
            -- until the right trigger is released then pressed again.
            _G.__vr_block_dry_was = true
            _G.__vr_pump_dry_was = true
            audio_manager.play(insert_kind, {
                wp = insert_wp,
                pos = wpos,
            })
        end
        return
    end

    local saved_for_pending = tonumber(md.saved_load)
    if saved_for_pending == nil then
        saved_for_pending = tonumber(MR.ammo_saved_load)
    end
    -- Tactical (dropped with rounds) must not start as pending rack.
    local tactical = (tonumber(saved_for_pending) or 0) > 0
    if reload_slide and reload_slide.get_ammo_state then
        local ok_s, st = pcall(function()
            return reload_slide.get_ammo_state(md.weapon_name)
        end)
        if ok_s and st then
            if st.chamber_has_round == true then tactical = true end
            if (tonumber(st.cached_dropped_ammo) or 0) > 0 then tactical = true end
        end
    end
    -- Dry: empty insert or already needs_rack → keep rack pending.
    local pending_rack = false
    if rawget(_G, "__vr_needs_rack") == true then
        pending_rack = true
    elseif reload_slide and reload_slide.should_defer_load_commit then
        local ok_d, d = pcall(function()
            return reload_slide.should_defer_load_commit(md.weapon_name)
        end)
        if ok_d and d == true then pending_rack = true end
    end
    if not pending_rack and not tactical and (tonumber(saved_for_pending) or 0) <= 0 then
        pending_rack = true
    end
    -- Non-empty dropped mag is always tactical: never force rack on insert.
    if tactical or (tonumber(saved_for_pending) or 0) > 0 then
        pending_rack = false
    end
    if managed_alive(md.joint) and md.saved_pos and md.saved_scale then
        write_joint_local(md.joint, md.saved_pos, md.saved_scale)
    end
    local commit_ok = ammo_drop_commit_insert_ammo()
    if commit_ok ~= true then
        -- No ammo to load: keep mag-out. Player must pick up ammo and reload again.
        md.state = "OUT"
        md.ammo_seated = false
        md.ammo_dropped = true
        md.mag_is_dropped = true
        md.detached = true
        md.insert_t0 = 0.0
        md._insert_arm_follow = false
        _G.__vr_ammo_insert_arm_follow = false
        rawset(_G, "__vr_iaf_insert_u", nil)
        pcall(MR._iaf_hard_clear)
        if managed_alive(md.joint) then
            ammo_drop_hide_joint_magwell()
        end
        do
            local aid = md.active_weapon_id or md.weapon_name
            if aid and aid ~= "" and type(md.weapon_states) == "table" then
                local st = md.weapon_states[aid]
                if type(st) == "table" then
                    st.mag_is_dropped = true
                    st.ammo_dropped = true
                    st.ammo_seated = false
                    st.state = "OUT"
                end
            end
        end
        ammo_drop_publish_globals()
        md.last_result = "INSERT aborted: out of ammo (mag stays out)"
        return
    end

    -- Live ammo already seated and chamber was not waiting → shootable, no rack.
    local defer_still = false
    if (tonumber(saved_for_pending) or 0) <= 0 and not tactical then
        if reload_slide and reload_slide.should_defer_load_commit then
            local ok_d, d = pcall(function()
                return reload_slide.should_defer_load_commit(md.weapon_name)
            end)
            defer_still = ok_d and d == true
        end
        if not defer_still and rawget(_G, "__vr_needs_rack") == true then
            defer_still = true
        end
    end
    local after_live = -1
    do
        local snap = read_ammo_snapshot()
        after_live = tonumber(snap.load_num) or -1
    end
    -- Dry empty insert: no tactical cache / non-empty drop. Same class as pump
    -- empty-tube shell insert — rack must stay armed after mag seats.
    local dry_empty_insert = (not tactical)
        and (tonumber(saved_for_pending) or 0) <= 0
    if defer_still then
        pending_rack = true
    elseif dry_empty_insert then
        -- Mirror pump empty-insert: filled mag into empty chamber still needs rack.
        -- after_live>0 alone used to clear pending and latch the slide closed.
        pending_rack = true
    elseif after_live > 0 or tactical or (tonumber(saved_for_pending) or 0) > 0 then
        pending_rack = false
    end


    md.state = "SEATED"
    md.ammo_seated = true
    md.ammo_dropped = false
    md.mag_is_dropped = false
    md.detached = false
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    md.fall.active = false
    md.physics_status = nil
    md.insert_t0 = 0.0
    pcall(function() ammo_drop_hand_mesh_despawn("insert done") end)
    if drop_physics and drop_physics.reset then
        pcall(function() drop_physics.reset("insert done") end)
    end
    -- Clear parked drop state for this weapon (insert reseated the mag).
    do
        local aid = md.active_weapon_id or md.weapon_name
        if aid and aid ~= "" and type(md.weapon_states) == "table" then
            local st = md.weapon_states[aid]
            if type(st) == "table" then
                st.mag_is_dropped = false
                st.ammo_dropped = false
                st.ammo_seated = true
                st.state = "SEATED"
                st.hand_mesh_active = false
                st.mag_mesh_instance = nil
            end
        end
    end
    ammo_drop_publish_globals()
    do
        local insert_wp = md.weapon_name
        if type(insert_wp) ~= "string" or insert_wp == "" then
            insert_wp = md.active_weapon_id or ""
        end
        if reload_slide and reload_slide.on_mag_insert_complete then
            pcall(function()
                reload_slide.on_mag_insert_complete(pending_rack, insert_wp)
            end)
        end
        -- Mirror pump clear_pump_insert_gate: re-latch slide after dry empty insert
        -- so latch_slide_closed / wiped sticky cannot block the rack gesture.
        if pending_rack and dry_empty_insert
            and reload_slide and reload_slide.clear_slide_insert_gate then
            pcall(function()
                reload_slide.clear_slide_insert_gate("mag_insert_dry", insert_wp)
            end)
        end
    end
    local after = read_ammo_snapshot()
    md.last_result = string.format(
        "INSERT done weapon=%s load=%s needs_rack=%s",
        md.weapon_name ~= "" and md.weapon_name or "?",
        tostring(after.load_num),
        tostring(pending_rack))
    pcall(function() mr_haptic_right("insert") end)
    do
        local wpos = select(1, read_joint_world(md.joint))
        audio_manager.play("mag_insert", {
            wp = md.weapon_name ~= "" and md.weapon_name or nil,
            pos = wpos,
        })
    end
end

local function ammo_drop_apply_insert_visual(u)
    local md = MR.ammo_drop
    if not managed_alive(md.joint) or not md.saved_pos or not md.saved_scale then
        return false
    end
    if u < 0.0 then u = 0.0 end
    if u > 1.0 then u = 1.0 end
    -- Shells can target exit pose instead of saved (bind) pose so the joint
    -- stops at the magazine well entry instead of deep inside the weapon.
    local targ_x, targ_y, targ_z = md.saved_pos.x, md.saved_pos.y, md.saved_pos.z
    local wp_now = md.weapon_name
    if type(wp_now) ~= "string" or wp_now == "" then
        wp_now = mr_resolve_edit_weapon_name() or ""
    end
    -- Chamber bullet vis: seat into next empty chamber node (parent-local).
    if md.insert_seat_valid == true then
        targ_x = tonumber(md.insert_seat_x) or targ_x
        targ_y = tonumber(md.insert_seat_y) or targ_y
        targ_z = tonumber(md.insert_seat_z) or targ_z
    elseif MR.wcfg.shells_on(wp_now) and MR.wcfg.shells_insert_to_exit(wp_now) then
        local exit = get_mag_exit_entry(wp_now)
        targ_x = tonumber(exit.x) or md.saved_pos.x
        targ_y = tonumber(exit.y) or md.saved_pos.y
        targ_z = tonumber(exit.z) or md.saved_pos.z
    end
    -- Two-leg: hand → mag-exit → seat when seat differs from exit meaningfully.
    local sy0 = md.insert_sy
    local sz0 = md.insert_sz
    local sx0 = md.insert_sx
    if md.insert_seat_valid == true and md.insert_via_exit == true
        and type(md.insert_exit_x) == "number" then
        local mid = 0.45
        if u <= mid then
            local t = (mid > 1e-6) and (u / mid) or 1.0
            local pos = {
                x = sx0 + (md.insert_exit_x - sx0) * t,
                y = sy0 + (md.insert_exit_y - sy0) * t,
                z = sz0 + (md.insert_exit_z - sz0) * t,
            }
            return write_joint_local(md.joint, pos, md.saved_scale)
        end
        local t = ((1.0 - mid) > 1e-6) and ((u - mid) / (1.0 - mid)) or 1.0
        local pos = {
            x = md.insert_exit_x + (targ_x - md.insert_exit_x) * t,
            y = md.insert_exit_y + (targ_y - md.insert_exit_y) * t,
            z = md.insert_exit_z + (targ_z - md.insert_exit_z) * t,
        }
        return write_joint_local(md.joint, pos, md.saved_scale)
    end
    -- Shell IAF: full XYZ lerp from live hand local → seat/exit so LH glued to
    -- joint travels the whole stroke. Mag keeps X-snap (in-axis magwell slide).
    if md.insert_xyz_lerp == true then
        local pos = {
            x = sx0 + (targ_x - sx0) * u,
            y = sy0 + (targ_y - sy0) * u,
            z = sz0 + (targ_z - sz0) * u,
        }
        return write_joint_local(md.joint, pos, md.saved_scale)
    end
    -- Y+Z only: X is snapped to magwell rest so the mag slides in-axis.
    local pos = {
        x = targ_x,
        y = md.insert_sy + (targ_y - md.insert_sy) * u,
        z = md.insert_sz + (targ_z - md.insert_sz) * u,
    }
    return write_joint_local(md.joint, pos, md.saved_scale)
end

-- Insert arm-follow helpers live on MR to avoid main-chunk 200-local limit.
-- Shell insert anim: when enable_shell_insert_anim, reuse the same IAF path
-- (tracks md.joint into loading gate / chamber seat), including chamber
-- extract→reinsert (from_chamber). Mag still uses insert_arm_follow and skips
-- chamber reinsert (native LH while holding extracted mag).
MR._ammo_drop_insert_arm_follow_wanted = function(md)
    if type(md) ~= "table" then return false end
    local wp = md.weapon_name
    if type(wp) ~= "string" or wp == "" then
        wp = mr_resolve_edit_weapon_name() or ""
    end
    if wp == "" then return false end
    local shells = MR.wcfg.shells_on(wp) == true
    if shells then
        return MR.wcfg.enable_shell_insert_anim_on(wp) == true
    end
    if md.from_chamber == true then
        return false
    end
    return MR.wcfg.insert_arm_follow_on(wp) == true
end

-- Pump-style entry continuity: latch free LH into mag-local, then softblend
-- authored offsets in. Soften Target rotation early so elbow plane stays stable.
MR._iaf_entry_clear = function()
    MR._iaf_entry_latched = false
    MR._iaf_entry_lx = nil
    MR._iaf_entry_ly = nil
    MR._iaf_entry_lz = nil
    MR._iaf_entry_rot = nil
    MR._iaf_entry_t0 = nil
end

MR._iaf_entry_latch_from_mag = function(joint)
    MR._iaf_entry_clear()
    if not managed_alive(joint) then return false end
    local mag_pos, mag_rot = read_joint_world(joint)
    if type(mag_pos) ~= "table" or type(mag_pos.x) ~= "number" then
        return false
    end
    local fp, fr = nil, nil
    if MR._iaf_sample_free_controller_lh then
        fp, fr = MR._iaf_sample_free_controller_lh()
    end
    if type(fp) ~= "table" or type(fp.x) ~= "number" then
        local r = re8vr
        if r == nil then r = rawget(_G, "re8vr") end
        pcall(function()
            if not r then return end
            if r.last_left_hand_position
                and type(r.last_left_hand_position.x) == "number" then
                local p = r.last_left_hand_position
                fp = { x = p.x, y = p.y, z = p.z }
                local q = r.last_left_hand_rotation
                if q and (type(q.w) == "number" or type(q.x) == "number") then
                    fr = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
                end
            end
            if type(fp) ~= "table" then
                local ik = r.left_hand_ik
                local tgt = ik and ik:get_field("Target")
                if not tgt then tgt = r.left_hand_ik_transform end
                local tp = tgt and tgt:call("get_Position")
                if tp then fp = { x = tp.x, y = tp.y, z = tp.z } end
                local tq = tgt and tgt:call("get_Rotation")
                if tq and (type(tq.w) == "number" or type(tq.x) == "number") then
                    fr = { w = tq.w or 1, x = tq.x or 0, y = tq.y or 0, z = tq.z or 0 }
                end
            end
        end)
    end
    if type(fp) ~= "table" or type(fp.x) ~= "number" then
        return false
    end
    local lx, ly, lz = fp.x - mag_pos.x, fp.y - mag_pos.y, fp.z - mag_pos.z
    if type(mag_rot) == "table" then
        lx, ly, lz = ammo_drop_quat_inv_rotate_vec(mag_rot, lx, ly, lz)
    end
    MR._iaf_entry_lx, MR._iaf_entry_ly, MR._iaf_entry_lz = lx, ly, lz
    if type(fr) == "table" then
        MR._iaf_entry_rot = {
            w = fr.w or 1, x = fr.x or 0, y = fr.y or 0, z = fr.z or 0,
        }
    end
    MR._iaf_entry_latched = true
    MR._iaf_entry_t0 = os.clock()
    return true
end

MR._iaf_entry_blend_t = function()
    if MR._iaf_entry_latched ~= true then return 1.0 end
    local sec = tonumber(MR._iaf_entry_sec) or 0.14
    if sec < 0.05 then sec = 0.05 end
    local age = os.clock() - (tonumber(MR._iaf_entry_t0) or os.clock())
    local u = age / sec
    if u < 0 then u = 0 elseif u > 1 then u = 1 end
    return u * u * (3.0 - 2.0 * u)
end

-- Returns pos, rot, rot_src ("free"|"nlerp"|"auth"|"none").
MR._iaf_entry_resolve = function(mag_pos, mag_rot, authored_pos, authored_rot)
    local t = MR._iaf_entry_blend_t()
    local pos = authored_pos
    local rot = authored_rot
    local rot_src = "auth"
    if MR._iaf_entry_latched == true
        and type(mag_pos) == "table" and type(authored_pos) == "table" then
        local lx = tonumber(MR._iaf_entry_lx) or 0
        local ly = tonumber(MR._iaf_entry_ly) or 0
        local lz = tonumber(MR._iaf_entry_lz) or 0
        local wx, wy, wz = lx, ly, lz
        if type(mag_rot) == "table" then
            wx, wy, wz = ammo_drop_quat_rotate_vec(mag_rot, lx, ly, lz)
        end
        local latch_pos = {
            x = mag_pos.x + wx,
            y = mag_pos.y + wy,
            z = mag_pos.z + wz,
        }
        pos = {
            x = latch_pos.x + (authored_pos.x - latch_pos.x) * t,
            y = latch_pos.y + (authored_pos.y - latch_pos.y) * t,
            z = latch_pos.z + (authored_pos.z - latch_pos.z) * t,
        }
        local free_rot = MR._iaf_entry_rot
        if type(free_rot) == "table" and type(authored_rot) == "table" then
            -- Position-led early: keep free wrist rot, then softblend to authored.
            if t < 0.45 then
                rot = {
                    w = free_rot.w or 1, x = free_rot.x or 0,
                    y = free_rot.y or 0, z = free_rot.z or 0,
                }
                rot_src = "free"
            elseif t < 0.999 then
                local rt = (t - 0.45) / 0.55
                rot = MR._iaf_quat_nlerp(free_rot, authored_rot, rt)
                rot_src = "nlerp"
            else
                rot = authored_rot
                rot_src = "auth"
            end
        elseif type(free_rot) == "table" and t < 0.99 then
            rot = {
                w = free_rot.w or 1, x = free_rot.x or 0,
                y = free_rot.y or 0, z = free_rot.z or 0,
            }
            rot_src = "free"
        elseif type(authored_rot) ~= "table" then
            rot = nil
            rot_src = "none"
        end
    end
    return pos, rot, rot_src, t
end

MR._ammo_drop_apply_insert_arm_follow = function()
    local md = MR.ammo_drop
    local grace_hold = MR._iaf_grace_hold_pose == true
    if md._insert_arm_follow ~= true then
        return false
    end
    if md.state ~= "INSERTING" and not grace_hold then
        return false
    end
    if not managed_alive(md.joint) then
        return false
    end

    -- Shell IAF: animation/engine periodically restores the joint to bind/seat
    -- between our writes (engine may snap joint back to bind/seat). Arm
    -- override then tracks that snap. Reassert insert visual from u before read
    -- so LH stays locked to the traveling insert path (mag-style glue).
    if md.insert_xyz_lerp == true then
        local u = tonumber(rawget(_G, "__vr_iaf_insert_u")) or 0.0
        if u < 0 then u = 0 elseif u > 1 then u = 1 end
        pcall(ammo_drop_apply_insert_visual, u)
    end

    local function quat_conj(q)
        if not q then return { w = 1.0, x = 0.0, y = 0.0, z = 0.0 } end
        return {
            w = tonumber(q.w) or 1.0,
            x = -(tonumber(q.x) or 0.0),
            y = -(tonumber(q.y) or 0.0),
            z = -(tonumber(q.z) or 0.0),
        }
    end

    local function hand_from_mag(mag_pos, mag_rot)
        if not mag_pos then return nil, nil end
        local wp = md.weapon_name
        local hold_a = MR._mag_hold_for_wp(wp)
        local hold_b = MR._mag_insert_hold_for_wp(wp)
        local u = tonumber(rawget(_G, "__vr_iaf_insert_u")) or 0.0
        if u < 0 then u = 0 elseif u > 1 then u = 1 end
        local t = u * u * (3.0 - 2.0 * u)
        local hold = hold_a
        if hold_b then
            hold = MR._blend_hold_offsets(hold_a, hold_b, t)
        end
        local ox = tonumber(hold.ox) or 0.0
        local oy = tonumber(hold.oy) or 0.0
        local oz = tonumber(hold.oz) or 0.0
        local hand_rot = mag_rot
        if mag_rot then
            local off_rot = ammo_drop_quat_from_ypr(hold.yaw, hold.pitch, hold.roll)
            hand_rot = ammo_drop_quat_mul(mag_rot, quat_conj(off_rot))
        end
        local wx, wy, wz = ox, oy, oz
        if hand_rot then
            wx, wy, wz = ammo_drop_quat_rotate_vec(hand_rot, ox, oy, oz)
        end
        return {
            x = mag_pos.x - wx,
            y = mag_pos.y - wy,
            z = mag_pos.z - wz,
        }, hand_rot
    end

    local function write_left_ik(pos, rot)
        if not pos then return false, "no_pos" end
        -- Prefer bare global (same as ammo_drop_resolve_hand_pose). rawget(_G)
        -- + type=="table" falsely failed with why=no_re8vr while follow was armed.
        local r = re8vr
        if r == nil then
            r = rawget(_G, "re8vr")
        end
        if not r then return false, "no_re8vr" end
        local ik = r.left_hand_ik
        if not ik then return false, "no_ik" end
        local target = nil
        pcall(function() target = ik:get_field("Target") end)
        if not target then
            target = r.left_hand_ik_transform
        end
        if not target then return false, "no_target" end
        local ok = false
        pcall(function()
            target:call("set_Position", Vector3f.new(pos.x, pos.y, pos.z))
            ok = true
        end)
        if rot and (type(rot.w) == "number" or type(rot.x) == "number") then
            pcall(function()
                target:call("set_Rotation",
                    Quaternion.new(rot.w or 1.0, rot.x or 0.0, rot.y or 0.0, rot.z or 0.0))
            end)
        end
        pcall(function() ik:set_field("Transition", 1.0) end)
        -- Match twohand apply_ik: force LH solve after Target write.
        pcall(function() ik:call("calc") end)
        -- Cache desired pose so slide_ext's IK2Bone hook can reassert.
        MR._iaf_last_pos = { x = pos.x, y = pos.y, z = pos.z }
        rawset(_G, "__vr_iaf_px", pos.x)
        rawset(_G, "__vr_iaf_py", pos.y)
        rawset(_G, "__vr_iaf_pz", pos.z)
        if rot then
            MR._iaf_last_rot = {
                w = rot.w or 1.0, x = rot.x or 0.0, y = rot.y or 0.0, z = rot.z or 0.0,
            }
            rawset(_G, "__vr_iaf_rw", rot.w or 1.0)
            rawset(_G, "__vr_iaf_rx", rot.x or 0.0)
            rawset(_G, "__vr_iaf_ry", rot.y or 0.0)
            rawset(_G, "__vr_iaf_rz", rot.z or 0.0)
        end
        rawset(_G, "__vr_iaf_reapply", MR._ammo_drop_apply_insert_arm_follow)
        return ok, ok and "ok" or "set_pos_fail"
    end

    local mag_pos, mag_rot = read_joint_world(md.joint)
    if not mag_pos then
        return false
    end
    local authored_pos, authored_rot = hand_from_mag(mag_pos, mag_rot)
    if not authored_pos then
        return false
    end
    local hand_pos, hand_rot, rot_src, entry_t =
        MR._iaf_entry_resolve(mag_pos, mag_rot, authored_pos, authored_rot)
    local ok = write_left_ik(hand_pos, hand_rot)
    return ok == true
end

-- Frame/LU Target writes are overwritten by app.IK2Bone.calc (controller solve).
-- Do NOT sdk.hook IK2Bone here — a second hook replaces slide_ext's proven one.
-- Arm-follow piggybacks slide_ext pre-LH / post-RH via __vr_iaf_* globals.
MR._iaf_ensure_ik_hook = function()
    rawset(_G, "__vr_iaf_reapply", MR._ammo_drop_apply_insert_arm_follow)
    if MR._iaf_ik_hooked == true then return true end
    MR._iaf_ik_hooked = true
    return true
end

-- Chain arm-ik override so LH pose is reasserted after free-controller solve.
MR._iaf_install_arm_override = function()
    if MR._iaf_override_wrapped == true then return true end
    local prev = rawget(_G, "__re7_arm_ik_update_override")
    MR._iaf_prev_arm_override = prev
    rawset(_G, "__re7_arm_ik_update_override", function()
        local follow = rawget(_G, "__vr_ammo_insert_arm_follow") == true
            or MR._iaf_grace_hold_pose == true
        local releasing = MR._iaf_releasing == true
            or rawget(_G, "__vr_iaf_releasing") == true
        local prev_fn = MR._iaf_prev_arm_override
        local shells = false
        pcall(function()
            local md = MR.ammo_drop
            shells = MR.wcfg.shells_on(md and md.weapon_name) == true
        end)
        if follow then
            -- Shells: exclusive follow (prev free-IK/twohand fights insert).
            -- Mag: backup path — run prev, then overlay authored follow.
            if shells == true then
                pcall(function()
                    local r = rawget(_G, "re8vr")
                    if r then r.was_gripping_weapon = false end
                end)
                pcall(MR._ammo_drop_apply_insert_arm_follow)
                return
            end
            if type(prev_fn) == "function" then
                pcall(prev_fn)
            end
            pcall(MR._ammo_drop_apply_insert_arm_follow)
            return
        end
        if releasing then
            -- Mag release (backup): sample free IK after prev solve when possible.
            if shells ~= true and type(prev_fn) == "function" then
                pcall(prev_fn)
            elseif shells == true then
                pcall(function()
                    local r = rawget(_G, "re8vr")
                    if r then r.was_gripping_weapon = false end
                end)
            end
            pcall(MR._iaf_cache_free_ik, false)
            pcall(MR._iaf_apply_release)
            return
        end
        if type(prev_fn) == "function" then
            pcall(prev_fn)
        end
    end)
    MR._iaf_override_wrapped = true
    return true
end

MR._iaf_restore_arm_override = function()
    if MR._iaf_override_wrapped ~= true then return end
    local good_prev = MR._iaf_prev_arm_override
    rawset(_G, "__re7_arm_ik_update_override", good_prev)
    MR._iaf_prev_arm_override = nil
    MR._iaf_override_wrapped = false
    -- Re-seat twohand only if still armed (never rewrite grip.prev to itself).
    if reload_slide and reload_slide.twohand_grip_reassert then
        pcall(reload_slide.twohand_grip_reassert)
    end
end

-- Shell insert anim: apply deferred twohand grip policy after IAF blend-out.
MR._iaf_flush_pending_twohand = function()
    local pend = MR._iaf_pending_twohand
    MR._iaf_pending_twohand = nil
    MR._iaf_twohand_hold = false
    local lh_held = false
    pcall(function()
        lh_held = select(1, ammo_drop_read_left_grip()) == true
    end)
    if type(pend) ~= "table" then return end
    local wp = pend.wp
    if type(wp) ~= "string" or wp == "" then return end
    if not reload_slide then return end
    if pend.keep_for_rack == true then
        if reload_slide.twohand_grip_arm then
            pcall(function()
                reload_slide.twohand_grip_arm(wp, "needs_rack_keep_suppress")
            end)
        end
        return
    end
    -- Live grip wins over stashed flag (player may release during blend).
    local want_restore = pend.restore_twohand == true and lh_held == true
    if reload_slide.twohand_grip_release then
        pcall(function()
            reload_slide.twohand_grip_release(wp,
                want_restore and "shell_iaf_restore_twohand" or "shell_insert_anim_done")
        end)
    end
    if want_restore then
        -- Drop suppress and snap back to weapon twohand — no one-hand return IK.
        pcall(function()
            local r = rawget(_G, "re8vr")
            if r then r.was_gripping_weapon = true end
        end)
        rawset(_G, "__vr_iaf_snap_twohand", true)
    end
end

MR._iaf_hard_clear = function()
    MR._iaf_suppress_grace_until = nil
    MR._iaf_grace_hold_pose = nil
    MR._iaf_releasing = false
    MR._iaf_release_t0 = nil
    MR._iaf_pending_capture = false
    MR._iaf_pending_t0 = nil
    MR._iaf_stable_free = nil
    if MR._iaf_entry_clear then
        pcall(MR._iaf_entry_clear)
    end
    MR._iaf_last_pos = nil
    MR._iaf_last_rot = nil
    MR._iaf_free_pos = nil
    MR._iaf_free_rot = nil
    MR._iaf_rel_dx = nil
    MR._iaf_rel_dy = nil
    MR._iaf_rel_dz = nil
    MR._iaf_rel_rot = nil
    rawset(_G, "__vr_iaf_releasing", false)
    rawset(_G, "__vr_iaf_release_w", 0)
    rawset(_G, "__vr_iaf_insert_u", nil)
    rawset(_G, "__vr_iaf_px", nil)
    rawset(_G, "__vr_iaf_py", nil)
    rawset(_G, "__vr_iaf_pz", nil)
    rawset(_G, "__vr_iaf_rw", nil)
    rawset(_G, "__vr_iaf_rx", nil)
    rawset(_G, "__vr_iaf_ry", nil)
    rawset(_G, "__vr_iaf_rz", nil)
    rawset(_G, "__vr_iaf_reapply", nil)
    rawset(_G, "__vr_iaf_cache_free", nil)
    local md = MR.ammo_drop
    if type(md) == "table" then
        md._insert_arm_follow = false
    end
    _G.__vr_ammo_insert_arm_follow = false
    -- Disarm suppress before restoring the under-hook. Otherwise reassert puts
    -- suppress_free_ik on top for one beat, then flush snaps twohand (flicker).
    do
        local pend = MR._iaf_pending_twohand
        if type(pend) == "table"
            and pend.restore_twohand == true
            and pend.keep_for_rack ~= true
            and reload_slide and reload_slide.twohand_grip_release then
            pcall(function()
                reload_slide.twohand_grip_release(
                    pend.wp, "iaf_pre_restore_disarm")
            end)
        end
    end
    pcall(MR._iaf_restore_arm_override)
    -- Always flush deferred shell-IAF grip policy (hold must not block cleanup).
    MR._iaf_twohand_hold = false
    pcall(MR._iaf_flush_pending_twohand)
end

-- Post-insert grace: hold final insert pose, then one-shot restore twohand.
MR._iaf_tick_suppress_grace = function()
    local until_t = tonumber(MR._iaf_suppress_grace_until)
    if type(until_t) ~= "number" then return end
    if MR._iaf_grace_hold_pose == true then
        pcall(MR._ammo_drop_apply_insert_arm_follow)
    end
    if os.clock() < until_t then return end
    MR._iaf_suppress_grace_until = nil
    pcall(MR._iaf_hard_clear)
end

MR._iaf_quat_dot = function(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return -2 end
    local aw, ax, ay, az = a.w or 1, a.x or 0, a.y or 0, a.z or 0
    local bw, bx, by, bz = b.w or 1, b.x or 0, b.y or 0, b.z or 0
    local d = aw * bw + ax * bx + ay * by + az * bz
    if d < 0 then d = -d end
    return d
end

MR._iaf_quat_mul = function(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return nil end
    local aw, ax, ay, az = a.w or 1, a.x or 0, a.y or 0, a.z or 0
    local bw, bx, by, bz = b.w or 1, b.x or 0, b.y or 0, b.z or 0
    return {
        w = aw * bw - ax * bx - ay * by - az * bz,
        x = aw * bx + ax * bw + ay * bz - az * by,
        y = aw * by - ax * bz + ay * bw + az * bx,
        z = aw * bz + ax * by - ay * bx + az * bw,
    }
end

MR._iaf_quat_normalize = function(q)
    if type(q) ~= "table" then return nil end
    local w, x, y, z = q.w or 1, q.x or 0, q.y or 0, q.z or 0
    local inv = 1.0 / math.sqrt(w * w + x * x + y * y + z * z + 1e-12)
    return { w = w * inv, x = x * inv, y = y * inv, z = z * inv }
end

MR._iaf_quat_nlerp = function(a, b, t)
    if type(a) ~= "table" or type(b) ~= "table" then return a or b end
    local aw, ax, ay, az = a.w or 1, a.x or 0, a.y or 0, a.z or 0
    local bw, bx, by, bz = b.w or 1, b.x or 0, b.y or 0, b.z or 0
    if (aw * bw + ax * bx + ay * by + az * bz) < 0 then
        bw, bx, by, bz = -bw, -bx, -by, -bz
    end
    return MR._iaf_quat_normalize({
        w = aw + (bw - aw) * t,
        x = ax + (bx - ax) * t,
        y = ay + (by - ay) * t,
        z = az + (bz - az) * t,
    })
end

-- Capture insert pose as offset from live free IK so loco carries the blend.
MR._iaf_capture_release_residual = function()
    local from = MR._iaf_last_pos
    local to = MR._iaf_free_pos
    MR._iaf_rel_dx, MR._iaf_rel_dy, MR._iaf_rel_dz = 0, 0, 0
    MR._iaf_rel_rot = nil
    -- Store position residual in free-hand local space so walking still tracks
    -- loco while in-place yaw does not leave a world-locked "forward" shove.
    local tr = MR._iaf_free_rot
    if type(from) == "table" and type(to) == "table"
        and type(from.x) == "number" and type(to.x) == "number" then
        local wx = from.x - to.x
        local wy = from.y - to.y
        local wz = from.z - to.z
        if type(tr) == "table" then
            local lx, ly, lz = ammo_drop_quat_inv_rotate_vec(tr, wx, wy, wz)
            MR._iaf_rel_dx, MR._iaf_rel_dy, MR._iaf_rel_dz = lx, ly, lz
        else
            MR._iaf_rel_dx, MR._iaf_rel_dy, MR._iaf_rel_dz = wx, wy, wz
        end
        -- Soft clamp: one-frame free IK teleports were baking 30cm+ residuals.
        local max_len = 0.16
        local len = math.sqrt(
            (MR._iaf_rel_dx or 0) ^ 2
                + (MR._iaf_rel_dy or 0) ^ 2
                + (MR._iaf_rel_dz or 0) ^ 2)
        if len > max_len and len > 1e-6 then
            local s = max_len / len
            MR._iaf_rel_dx = (MR._iaf_rel_dx or 0) * s
            MR._iaf_rel_dy = (MR._iaf_rel_dy or 0) * s
            MR._iaf_rel_dz = (MR._iaf_rel_dz or 0) * s
        end
    end
    local fr = MR._iaf_last_rot
    if type(fr) == "table" and type(tr) == "table" then
        local inv = {
            w = tr.w or 1,
            x = -(tr.x or 0),
            y = -(tr.y or 0),
            z = -(tr.z or 0),
        }
        MR._iaf_rel_rot = MR._iaf_quat_normalize(MR._iaf_quat_mul(fr, inv))
    end
end

-- Hold insert pose until free-controller sample stops teleporting, then capture.
MR._iaf_try_finish_pending_capture = function()
    if MR._iaf_pending_capture ~= true then return true end
    local to = MR._iaf_free_pos
    local to_rot = MR._iaf_free_rot
    if type(to) ~= "table" or type(to.x) ~= "number" then return false end
    local prev = MR._iaf_stable_free
    local dfree = -1
    local yaw_d = -1
    if type(prev) == "table" and type(prev.x) == "number" then
        local mx = to.x - prev.x
        local my = to.y - prev.y
        local mz = to.z - prev.z
        dfree = math.sqrt(mx * mx + my * my + mz * mz)
        if type(prev.rw) == "number" and type(to_rot) == "table" then
            local d = MR._iaf_quat_dot({
                w = prev.rw, x = prev.rx, y = prev.ry, z = prev.rz,
            }, to_rot)
            if d > 1 then d = 1 end
            if d < 0 then d = 0 end
            yaw_d = math.acos(d) * 2.0
        end
    end
    MR._iaf_stable_free = {
        x = to.x, y = to.y, z = to.z,
        rw = (to_rot and to_rot.w) or 1,
        rx = (to_rot and to_rot.x) or 0,
        ry = (to_rot and to_rot.y) or 0,
        rz = (to_rot and to_rot.z) or 0,
    }
    local waited = os.clock() - (tonumber(MR._iaf_pending_t0) or os.clock())
    local stable = type(prev) == "table" and dfree >= 0 and dfree < 0.045
        and (yaw_d < 0 or yaw_d < 0.18)
    local force = waited >= 0.06
    if not stable and not force then
        return false
    end
    MR._iaf_capture_release_residual()
    MR._iaf_pending_capture = false
    MR._iaf_release_t0 = os.clock()
    return true
end

MR._iaf_write_hold_insert_pose = function()
    local from = MR._iaf_last_pos
    if type(from) ~= "table" or type(from.x) ~= "number" then return false end
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    if not r or not r.left_hand_ik then return false end
    local ik = r.left_hand_ik
    local target = nil
    pcall(function() target = ik:get_field("Target") end)
    if not target then target = r.left_hand_ik_transform end
    if not target then return false end
    pcall(function()
        target:call("set_Position", Vector3f.new(from.x, from.y, from.z))
    end)
    local rot = MR._iaf_last_rot
    if type(rot) == "table" then
        pcall(function()
            target:call("set_Rotation",
                Quaternion.new(rot.w or 1, rot.x or 0, rot.y or 0, rot.z or 0))
        end)
        rawset(_G, "__vr_iaf_rw", rot.w or 1)
        rawset(_G, "__vr_iaf_rx", rot.x or 0)
        rawset(_G, "__vr_iaf_ry", rot.y or 0)
        rawset(_G, "__vr_iaf_rz", rot.z or 0)
    end
    pcall(function() ik:set_field("Transition", 1.0) end)
    rawset(_G, "__vr_iaf_px", from.x)
    rawset(_G, "__vr_iaf_py", from.y)
    rawset(_G, "__vr_iaf_pz", from.z)
    rawset(_G, "__vr_iaf_release_w", 1.0)
    rawset(_G, "__vr_iaf_reapply", MR._iaf_apply_release)
    return true
end

MR._iaf_sample_live_rots = function()
    local out = { last = nil, raw = nil, target = nil, free = nil }
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    if r and r.last_left_hand_rotation then
        local q = r.last_left_hand_rotation
        if type(q.w) == "number" or type(q.x) == "number" then
            out.last = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
        end
    end
    local rq = rawget(_G, "__vr_raw_lh_rot")
    if type(rq) == "table" and (type(rq.w) == "number" or type(rq.x) == "number") then
        out.raw = { w = rq.w or 1, x = rq.x or 0, y = rq.y or 0, z = rq.z or 0 }
    end
    if r then
        local ik = r.left_hand_ik
        local target = nil
        if ik then pcall(function() target = ik:get_field("Target") end) end
        if not target then target = r.left_hand_ik_transform end
        if target then
            local q = nil
            pcall(function() q = target:call("get_Rotation") end)
            if q and (type(q.w) == "number" or type(q.x) == "number") then
                out.target = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
            end
        end
    end
    local fp, fr = MR._iaf_sample_free_controller_lh()
    if fr then out.free = fr end
    out.free_pos = fp
    return out
end

-- Live free-controller LH pose (same math as ik_extension / twohand free IK).
-- last_left_hand_* stays stale during insert-follow, so release must not use it.
MR._iaf_sample_free_controller_lh = function()
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    local vm = rawget(_G, "vrmod")
    if not r or not vm then return nil, nil end
    local pos, rot = nil, nil
    local ok = pcall(function()
        if vm.is_hmd_active and not vm:is_hmd_active() then return end
        if vm.is_using_controllers and not vm:is_using_controllers() then return end
        local controllers = vm:get_controllers()
        if not controllers or not controllers[1] then return end
        local left_m = vm:get_transform(controllers[1])
        local hmd_m = vm:get_transform(0)
        local camera = sdk.get_primary_camera()
        if not left_m or not hmd_m or not camera then return end
        local cam_m = camera:call("get_WorldMatrix")
        if not cam_m or not cam_m[3] then return end
        local original_camera_rotation = cam_m:to_quat()
        local updated_camera_pos = Vector3f.new(cam_m[3].x, cam_m[3].y, cam_m[3].z)
        pcall(function()
            vm:apply_hmd_transform(original_camera_rotation, updated_camera_pos)
        end)
        local hmd_rotation = hmd_m:to_quat()
        original_camera_rotation = (original_camera_rotation * hmd_rotation:inverse()):normalized()
        local left_controller_rotation = left_m:to_quat()
        local left_controller_offset = Vector3f.new(
            left_m[3].x - hmd_m[3].x,
            left_m[3].y - hmd_m[3].y,
            left_m[3].z - hmd_m[3].z)
        local lh_roff = r.left_hand_rotation_offset
        local lh_poff = r.left_hand_position_offset
        if not lh_roff or not lh_poff then return end
        local lh_rotation = (original_camera_rotation * left_controller_rotation * lh_roff):normalized()
        local lh_basis = (original_camera_rotation * left_controller_rotation):normalized()
        local lh_pos = updated_camera_pos
            + (original_camera_rotation * left_controller_offset)
            + (lh_basis * Vector3f.new(lh_poff.x, lh_poff.y, lh_poff.z))
        if lh_pos and type(lh_pos.x) == "number" then
            pos = { x = lh_pos.x, y = lh_pos.y, z = lh_pos.z }
        end
        if lh_rotation and (type(lh_rotation.w) == "number" or type(lh_rotation.x) == "number") then
            local qw = lh_rotation.w or 1
            local qx = lh_rotation.x or 0
            local qy = lh_rotation.y or 0
            local qz = lh_rotation.z or 0
            local inv = 1.0 / math.sqrt(qw * qw + qx * qx + qy * qy + qz * qz + 1e-12)
            rot = { w = qw * inv, x = qx * inv, y = qy * inv, z = qz * inv }
        end
    end)
    if not ok then return nil, nil end
    return pos, rot
end

-- Cache the free-hand IK pose we should return to.
-- During release: live free-controller LH (not stale last_left_hand from insert).
MR._iaf_cache_free_ik = function(prefer_target)
    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    local src = "none"
    local pos, rot = nil, nil

    -- Release / normal return: always prefer live free-controller pose so the
    -- wrist aims at the real IK hand, independent of character yaw.
    if MR._iaf_releasing == true or prefer_target ~= true then
        local fp, fr = MR._iaf_sample_free_controller_lh()
        if fp and type(fp.x) == "number" then
            pos = fp
            rot = fr
            src = "free_ctrl"
        end
    end

    if (not pos) and prefer_target == true and r then
        local ik = r.left_hand_ik
        local target = nil
        if ik then
            pcall(function() target = ik:get_field("Target") end)
        end
        if not target then target = r.left_hand_ik_transform end
        if target then
            local p, q = nil, nil
            pcall(function() p = target:call("get_Position") end)
            pcall(function() q = target:call("get_Rotation") end)
            if p and type(p.x) == "number" then
                pos = { x = p.x, y = p.y, z = p.z }
                src = "target"
            end
            if q and (type(q.w) == "number" or type(q.x) == "number") then
                rot = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
            end
        end
    end

    if (not pos) and r and r.last_left_hand_position
        and type(r.last_left_hand_position.x) == "number" then
        local p = r.last_left_hand_position
        pos = { x = p.x, y = p.y, z = p.z }
        src = "last_lh"
        local q = r.last_left_hand_rotation
        if q and (type(q.w) == "number" or type(q.x) == "number") then
            rot = { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
        end
    end

    if not pos then
        local raw = rawget(_G, "__vr_raw_lh_pos")
        if type(raw) == "table" and type(raw.x) == "number" then
            pos = { x = raw.x, y = raw.y, z = raw.z }
            src = "raw"
            local rq = rawget(_G, "__vr_raw_lh_rot")
            if type(rq) == "table" then
                rot = {
                    w = rq.w or 1, x = rq.x or 0, y = rq.y or 0, z = rq.z or 0,
                }
            end
        end
    end

    if pos then
        MR._iaf_free_pos = pos
        if rot then MR._iaf_free_rot = rot end
    end
    return src
end

-- Smoothstep blend: residual offset from live free IK fades out (loco-safe).
MR._iaf_apply_release = function()
    if MR._iaf_releasing ~= true then return false end

    -- Refresh live free pose so player loco is tracked (world-frozen from lagged).
    MR._iaf_cache_free_ik(false)
    local to = MR._iaf_free_pos
    if type(to) ~= "table" or type(to.x) ~= "number" then
        MR._iaf_hard_clear()
        return false
    end

    -- Wait out free-controller teleports before capturing residual / starting timer.
    if MR._iaf_pending_capture == true then
        if MR._iaf_try_finish_pending_capture() ~= true then
            return MR._iaf_write_hold_insert_pose()
        end
    end

    local sec = tonumber(MR._iaf_release_sec) or 0.28
    if sec < 0.05 then sec = 0.05 end
    local age = os.clock() - (tonumber(MR._iaf_release_t0) or os.clock())
    local u = age / sec
    if u >= 1.0 then
        MR._iaf_hard_clear()
        return false
    end
    -- Smoothstep toward free IK (0=follow residual, 1=free hand).
    local t = u * u * (3.0 - 2.0 * u)
    local follow_w = 1.0 - t

    local ldx = tonumber(MR._iaf_rel_dx) or 0
    local ldy = tonumber(MR._iaf_rel_dy) or 0
    local ldz = tonumber(MR._iaf_rel_dz) or 0
    local rot = nil
    local wrote_rot = false
    local to_rot = MR._iaf_free_rot
    local rel = MR._iaf_rel_rot
    local wx, wy, wz = ldx * follow_w, ldy * follow_w, ldz * follow_w
    if type(to_rot) == "table" then
        wx, wy, wz = ammo_drop_quat_rotate_vec(to_rot, ldx * follow_w, ldy * follow_w, ldz * follow_w)
    end
    local pos = {
        x = to.x + wx,
        y = to.y + wy,
        z = to.z + wz,
    }
    if type(to_rot) == "table" and type(rel) == "table" then
        local from_live = MR._iaf_quat_mul(rel, to_rot)
        rot = MR._iaf_quat_nlerp(from_live, to_rot, t)
    elseif type(to_rot) == "table" then
        rot = {
            w = to_rot.w or 1, x = to_rot.x or 0,
            y = to_rot.y or 0, z = to_rot.z or 0,
        }
    elseif type(MR._iaf_last_rot) == "table" and follow_w > 0.5 then
        local from_rot = MR._iaf_last_rot
        rot = {
            w = from_rot.w or 1, x = from_rot.x or 0,
            y = from_rot.y or 0, z = from_rot.z or 0,
        }
    end

    local r = re8vr
    if r == nil then r = rawget(_G, "re8vr") end
    if not r or not r.left_hand_ik then return false end
    local ik = r.left_hand_ik
    local target = nil
    pcall(function() target = ik:get_field("Target") end)
    if not target then target = r.left_hand_ik_transform end
    if not target then return false end
    pcall(function()
        target:call("set_Position", Vector3f.new(pos.x, pos.y, pos.z))
    end)
    if type(rot) == "table" then
        pcall(function()
            target:call("set_Rotation",
                Quaternion.new(rot.w or 1, rot.x or 0, rot.y or 0, rot.z or 0))
        end)
        wrote_rot = true
    end
    pcall(function() ik:set_field("Transition", 1.0) end)

    rawset(_G, "__vr_iaf_px", pos.x)
    rawset(_G, "__vr_iaf_py", pos.y)
    rawset(_G, "__vr_iaf_pz", pos.z)
    if wrote_rot and type(rot) == "table" then
        rawset(_G, "__vr_iaf_rw", rot.w or 1)
        rawset(_G, "__vr_iaf_rx", rot.x or 0)
        rawset(_G, "__vr_iaf_ry", rot.y or 0)
        rawset(_G, "__vr_iaf_rz", rot.z or 0)
    else
        rawset(_G, "__vr_iaf_rw", nil)
        rawset(_G, "__vr_iaf_rx", nil)
        rawset(_G, "__vr_iaf_ry", nil)
        rawset(_G, "__vr_iaf_rz", nil)
    end
    rawset(_G, "__vr_iaf_release_w", follow_w)
    rawset(_G, "__vr_iaf_reapply", MR._iaf_apply_release)
    return true
end

MR._iaf_begin_release = function()
    local from = MR._iaf_last_pos
    if type(from) ~= "table" or type(from.x) ~= "number" then
        MR._iaf_hard_clear()
        return false
    end
    MR._iaf_releasing = true
    -- Delay residual capture until free-controller pose stops teleporting.
    MR._iaf_pending_capture = true
    MR._iaf_pending_t0 = os.clock()
    MR._iaf_release_t0 = nil
    MR._iaf_stable_free = nil
    MR._iaf_rel_dx, MR._iaf_rel_dy, MR._iaf_rel_dz = 0, 0, 0
    MR._iaf_rel_rot = nil
    if type(MR._iaf_release_sec) ~= "number" then
        MR._iaf_release_sec = 0.28
    end
    -- Seed live free-controller destination; residual captured after stabilize.
    local src = MR._iaf_cache_free_ik(false)
    rawset(_G, "__vr_iaf_releasing", true)
    rawset(_G, "__vr_iaf_release_w", 1.0)
    rawset(_G, "__vr_iaf_reapply", MR._iaf_apply_release)
    rawset(_G, "__vr_iaf_cache_free", MR._iaf_cache_free_ik)
    if MR._iaf_override_wrapped ~= true then
        pcall(MR._iaf_install_arm_override)
    end
    pcall(MR._iaf_apply_release)
    return true
end

local function ammo_drop_begin_insert()
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or not managed_alive(md.joint) then return false end
    if not md.saved_pos or not md.saved_scale then
        md.last_result = "insert failed: missing bind pose"
        return false
    end

    -- Insert ownership BEFORE any hand/IK writes. With LH grip held, do NOT arm
    -- twohand-suppress during the insert stroke (IAF owns LH). Suppress is only
    -- armed when grip is up so free-hand twohand cannot steal the anim.
    do
        local wp_pre = md.weapon_name or ""
        local shells = false
        local want_sup = false
        local want_follow = MR._ammo_drop_insert_arm_follow_wanted(md) == true
        local lh_held = false
        pcall(function() shells = MR.wcfg.shells_on(wp_pre) == true end)
        pcall(function()
            lh_held = select(1, ammo_drop_read_left_grip()) == true
        end)
        pcall(function()
            want_sup = shells
                and MR.wcfg.suppress_twohand_grip_on(wp_pre) == true
                and lh_held ~= true
        end)
        md.state = "INSERTING"
        md._insert_arm_follow = want_follow
        MR._iaf_insert_lh_held = lh_held == true
        _G.__vr_ammo_insert_active = true
        _G.__vr_ammo_insert_arm_follow = want_follow == true
        rawset(_G, "__vr_iaf_insert_u", 0.0)
        if want_sup and reload_slide and reload_slide.twohand_grip_arm then
            pcall(function()
                reload_slide.twohand_grip_arm(wp_pre, "shell_iaf_pre")
            end)
        end
        -- Grip-held release of extract suppress happens after IAF install below.
        MR._iaf_release_sup_after_iaf = shells == true and lh_held == true
    end

    -- Snap current hand pose into joint local so slide starts from where it is.
    local hand_pos, hand_rot = ammo_drop_resolve_hand_pose()
    if hand_pos then
        pcall(function() ammo_drop_apply_hand_pose(hand_pos, hand_rot) end)
    end
    local cur = select(1, read_joint_local(md.joint))
    local exit = get_mag_exit_entry(md.weapon_name)
    local sy = cur and cur.y or (tonumber(exit.y) or -0.08)
    local sz = cur and cur.z or (tonumber(exit.z) or 0.0)
    -- Mag: align to magwell X immediately; animate only Y/Z into rest.
    -- Shell IAF: keep live hand local X so joint+arm travel together (no exit X snap).
    local sx = md.saved_pos.x
    local shell_iaf = false
    do
        local wp0 = md.weapon_name
        if type(wp0) == "string" and wp0 ~= "" then
            pcall(function()
                shell_iaf = MR.wcfg.shells_on(wp0) == true
                    and MR.wcfg.enable_shell_insert_anim_on(wp0) == true
            end)
        end
    end
    if shell_iaf and cur and type(cur.x) == "number" then
        sx = cur.x
    end

    md.insert_sx, md.insert_sy, md.insert_sz = sx, sy, sz
    md.insert_xyz_lerp = shell_iaf == true
    md.insert_seat_valid = false
    md.insert_via_exit = false
    md.insert_seat_x, md.insert_seat_y, md.insert_seat_z = nil, nil, nil
    md.insert_exit_x, md.insert_exit_y, md.insert_exit_z = nil, nil, nil

    -- Chamber bullet vis: resolve next empty seat into ammo-joint parent local.
    do
        local wp_ins = md.weapon_name
        if type(wp_ins) ~= "string" or wp_ins == "" then
            wp_ins = mr_resolve_edit_weapon_name() or ""
        end
        local cv = MR._chamber_vis
        if cv and MR.wcfg.chamber_bullet_vis_on(wp_ins)
            and MR.chamber_vis_nodes(wp_ins) and cv.begin_insert then
            local slot = nil
            pcall(function() slot = cv.begin_insert(wp_ins) end)
            slot = tonumber(slot)
            if slot and cv.get_seat_world then
                local parent_tf = ammo_joint_parent_tf(md.joint)
                if not parent_tf then parent_tf = ammo_drop_weapon_xform() end
                local seat_local = nil
                if parent_tf and world_pose_to_parent_local then
                    local wpos = select(1, cv.get_seat_world(wp_ins, slot))
                    if wpos then
                        seat_local = select(1, world_pose_to_parent_local(parent_tf, wpos, nil))
                    end
                end
                if seat_local then
                    md.insert_seat_valid = true
                    md.insert_seat_x = tonumber(seat_local.x) or sx
                    md.insert_seat_y = tonumber(seat_local.y) or sy
                    md.insert_seat_z = tonumber(seat_local.z) or sz
                    local ex = tonumber(exit.x) or 0.0
                    local ey = tonumber(exit.y) or -0.08
                    local ez = tonumber(exit.z) or 0.0
                    local dx = md.insert_seat_x - ex
                    local dy = md.insert_seat_y - ey
                    local dz = md.insert_seat_z - ez
                    local dist = math.sqrt(dx * dx + dy * dy + dz * dz)
                    if dist > 0.012 then
                        md.insert_via_exit = true
                        md.insert_exit_x = ex
                        md.insert_exit_y = ey
                        md.insert_exit_z = ez
                    end
                end
            end
        end
    end

    md.insert_t0 = os.clock()
    md.hand_frozen_valid = false
    md.hand_hold_local_valid = false
    md.hand_hold_rot_local_valid = false
    -- state / follow already set in pre_arm above
    if MR._iaf_releasing == true then
        -- New insert owns the arm; abort prior return blend cleanly (no sticky override).
        -- Flush grip policy before clearing pending so suppress cannot stick.
        MR._iaf_twohand_hold = false
        MR._iaf_suppress_grace_until = nil
        MR._iaf_grace_hold_pose = nil
        pcall(MR._iaf_hard_clear)
        MR._iaf_pending_twohand = nil
        -- Re-arm after hard_clear only when grip is NOT held (suppress path).
        do
            local wp_iaf = md.weapon_name or ""
            local want_sup = false
            local lh_held = MR._iaf_insert_lh_held == true
            pcall(function()
                want_sup = MR.wcfg.shells_on(wp_iaf) == true
                    and MR.wcfg.suppress_twohand_grip_on(wp_iaf) == true
                    and lh_held ~= true
            end)
            if want_sup and reload_slide and reload_slide.twohand_grip_arm then
                pcall(function()
                    reload_slide.twohand_grip_arm(wp_iaf, "shell_iaf_pre")
                end)
            end
            _G.__vr_ammo_insert_active = true
            _G.__vr_ammo_insert_arm_follow = md._insert_arm_follow == true
        end
    elseif type(MR._iaf_suppress_grace_until) == "number" then
        -- New insert during post-seat grace: cancel delayed restore flush.
        MR._iaf_suppress_grace_until = nil
        MR._iaf_grace_hold_pose = nil
        MR._iaf_pending_twohand = nil
    end
    if md._insert_arm_follow == true then
        -- Suppress only when LH grip is up; grip-held insert uses IAF alone.
        do
            local wp_iaf = md.weapon_name or ""
            local shells = false
            local want_sup = false
            local lh_held = MR._iaf_insert_lh_held == true
            pcall(function() shells = MR.wcfg.shells_on(wp_iaf) == true end)
            pcall(function()
                want_sup = shells
                    and MR.wcfg.suppress_twohand_grip_on(wp_iaf) == true
                    and lh_held ~= true
            end)
            if want_sup and reload_slide and reload_slide.twohand_grip_arm then
                pcall(function()
                    reload_slide.twohand_grip_arm(wp_iaf, "shell_iaf_hold")
                end)
            end
        end
        pcall(MR._iaf_ensure_ik_hook)
        pcall(MR._iaf_install_arm_override)
        -- After IAF owns LH: drop extract suppress when grip is held so suppress
        -- does not stay active through the insert stroke.
        if MR._iaf_release_sup_after_iaf == true
            and reload_slide and reload_slide.twohand_grip_release then
            local wp_rel = md.weapon_name or ""
            pcall(function()
                reload_slide.twohand_grip_release(wp_rel, "shell_iaf_grip_held")
            end)
        end
        MR._iaf_release_sup_after_iaf = nil
        -- Shell IAF: ammo is already in-hand on md.joint. Free-controller entry
        -- softblend desyncs LH from the joint (esp. with chamber suppress). Mag
        -- stays glued because free IK already matches hold — skip latch for shells.
        do
            local wp_iaf = md.weapon_name or ""
            local shells = false
            pcall(function() shells = MR.wcfg.shells_on(wp_iaf) == true end)
            if shells then
                if MR._iaf_entry_clear then
                    pcall(MR._iaf_entry_clear)
                end
            else
                -- Mag backup path: no entry softblend latch; prev+overlay owns LH.
                if MR._iaf_entry_clear then
                    pcall(MR._iaf_entry_clear)
                end
            end
        end
    end
    md.ammo_seated = false
    md.ammo_dropped = true
    md.detached = false
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("insert_begin") end)
    end
    ammo_drop_stop_motion()
    pcall(function() ammo_drop_hand_mesh_despawn("begin insert") end)
    ammo_drop_apply_insert_visual(0.0)
    if md._insert_arm_follow == true then
        pcall(MR._ammo_drop_apply_insert_arm_follow)
    end
    ammo_drop_publish_globals()
    md.last_result = string.format(
        "INSERTING %s dock=%.3f",
        md.weapon_name ~= "" and md.weapon_name or "?",
        tonumber(md.last_dock_dist) or -1.0)
    bump_counter("ammo_drop#insert")
    return true
end

local function ammo_drop_try_insert_dock()
    local md = MR.ammo_drop
    if MR.mag_insert_enabled == false then return false end
    if md.state ~= "IN_HAND" or not managed_alive(md.joint) then return false end
    if not md.saved_pos then return false end
    -- Chamber-sourced round: allow dock only while prior load is cached for restore.
    -- Floor-dropped extract clears the cache; holster ammo uses the normal path.
    if md.from_chamber == true then
        local saved = 0
        if MR._chamber and MR._chamber.peek_extract_saved_load then
            local ok_p, v = pcall(MR._chamber.peek_extract_saved_load)
            if ok_p then saved = math.max(0, math.floor(tonumber(v) or 0)) end
        end
        if saved <= 0 then
            return false
        end
    end

    local wp_ins = md.weapon_name
    local shells_mode = false
    local force_extract = false
    if type(wp_ins) == "string" and wp_ins ~= "" then
        pcall(function() shells_mode = MR.wcfg.shells_on(wp_ins) == true end)
        pcall(function() force_extract = MR.wcfg.force_extract_on(wp_ins) == true end)
    end

    local dist = ammo_drop_get_dock_local_distance()
    if dist == nil then return false end
    local thr = get_mag_dock_dist(md.weapon_name)
    if type(thr) ~= "number" or thr < 0.08 then
        thr = 0.08
    end
    if shells_mode then
        thr = thr * 1.20
    else
        -- Mag: slightly generous lip so quick magwell approaches register reliably.
        thr = thr * 1.15
    end
    local near_magwell = dist <= thr

    -- Force-extract / chamber reinsert: must leave the exit/dock before the same
    -- round can seat again (prevents instant accidental reinsert at pull commit).
    if md.from_chamber == true and force_extract == true then
        local clear_thr = thr * 1.55
        if clear_thr < (thr + 0.045) then
            clear_thr = thr + 0.045
        end
        -- Prefer calibrated pull distance when larger (weapon-tuned feel).
        do
            local c = MR.chamber
            local pull = tonumber(c and c.force_extract_pull_m) or 0.0
            if type(wp_ins) == "string" and wp_ins ~= ""
                and type(c) == "table" and type(c.force_extract_by_wp) == "table" then
                local e = c.force_extract_by_wp[wp_ins]
                if type(e) == "table" then
                    local p2 = tonumber(e.pull_m)
                    if p2 and p2 > pull then pull = p2 end
                end
            end
            if pull > 0 then
                local from_pull = thr + math.max(0.04, pull * 0.85)
                if from_pull > clear_thr then clear_thr = from_pull end
            end
        end
        if md.chamber_reinsert_cleared ~= true then
            if dist > clear_thr then
                md.chamber_reinsert_cleared = true
            end
            return false
        end
    end

    -- Block insert at hip holster unless already at magwell. Once near the gun,
    -- skip the long post-grab grace so tension reloads feel immediate.
    local in_holster_zone = rawget(_G, "__vr_in_ammo_holster_zone") == true
    if in_holster_zone and not near_magwell then
        return false
    end
    local since = tonumber(md.in_hand_since) or 0.0
    local grab_grace = shells_mode and 0.12 or 0.20
    if since > 0.0 and (os.clock() - since) < grab_grace and not near_magwell then
        return false
    end

    -- Same weapon must still be equipped.
    local cur_addr = 0
    pcall(function()
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        local go = wg and get_weapon_go_from_gun(wg)
        if go then cur_addr = go:get_address() or 0 end
    end)
    local cached = tonumber(md.weapon_addr) or 0
    if cached ~= 0 and cur_addr ~= 0 and cur_addr ~= cached then
        return false
    end
    if cached ~= 0 and cur_addr == 0 then
        return false
    end

    if not near_magwell then
        return false
    end

    local now = os.clock()
    -- Short anti-double-dock; mag no longer uses 0.45s (blocked quick re-insert).
    local dock_cd = shells_mode and 0.12 or 0.18
    if (now - (md.last_dock_t or 0.0)) < dock_cd then
        return false
    end
    md.last_dock_t = now
    return ammo_drop_begin_insert() == true
end

local function ammo_drop_tick_insert()
    local md = MR.ammo_drop
    if md.state ~= "INSERTING" then return end
    if not managed_alive(md.joint) then
        ammo_drop_reset_session("insert aborted: joint lost")
            return
    end
    local anim = MR.anim or {}
    local dur = tonumber(anim.insert_sec) or 0.18
    -- Shells without IAF: snappy seat. With shell IAF: keep a full seat stroke so
    -- glued LH+joint travel is visible (mag-style). 0.10 clamp made it a snap.
    do
        local wp_t = md.weapon_name
        local shells_mode = false
        local shell_iaf = false
        if type(wp_t) == "string" and wp_t ~= "" then
            pcall(function() shells_mode = MR.wcfg.shells_on(wp_t) == true end)
            pcall(function()
                shell_iaf = MR.wcfg.enable_shell_insert_anim_on(wp_t) == true
            end)
        end
        if shells_mode and shell_iaf == true then
            if dur < 0.26 then dur = 0.26 end
        elseif shells_mode then
            dur = math.min(dur, 0.10)
        end
    end
    if dur < 0.01 then dur = 0.01 end
    local u = (os.clock() - (md.insert_t0 or 0.0)) / dur
    if u >= 1.0 then
        rawset(_G, "__vr_iaf_insert_u", 1.0)
        ammo_drop_finish_insert()
        return
    end
    rawset(_G, "__vr_iaf_insert_u", u)
end

local function ammo_drop_hold_pose(tag)
    tick_mag_exit_preview()
    local md = MR.ammo_drop
    if md.state == "DROPPING" then
        local dur = tonumber(md.slide_duration) or 0.18
        if dur < 0.01 then dur = 0.01 end
        local u = (os.clock() - (md.slide_t0 or 0.0)) / dur
        if u > 1.0 then u = 1.0 end
        ammo_drop_apply_visual(u, false)
    elseif md.state == "INSERTING" then
        local anim = MR.anim or {}
        local dur = tonumber(anim.insert_sec) or 0.18
        do
            local wp_t = md.weapon_name
            local shells_mode = false
            local shell_iaf = false
            if type(wp_t) == "string" and wp_t ~= "" then
                pcall(function() shells_mode = MR.wcfg.shells_on(wp_t) == true end)
                pcall(function()
                    shell_iaf = MR.wcfg.enable_shell_insert_anim_on(wp_t) == true
                end)
            end
            if shells_mode and shell_iaf == true then
                if dur < 0.26 then dur = 0.26 end
            elseif shells_mode then
                dur = math.min(dur, 0.10)
            end
        end
        if dur < 0.01 then dur = 0.01 end
        local u = (os.clock() - (md.insert_t0 or 0.0)) / dur
        if u > 1.0 then u = 1.0 end
        rawset(_G, "__vr_iaf_insert_u", u)
        ammo_drop_apply_insert_visual(u)
        if md._insert_arm_follow == true then
            pcall(MR._ammo_drop_apply_insert_arm_follow)
        end
    elseif md.state == "OUT" then
        -- Freeze with physics while active (FALLING/BOUNCING/RESTING). Resting
        -- must keep apply_pose or the mag joint follows the weapon again.
        local phys_active = drop_physics and drop_physics.is_active
            and drop_physics.is_active() == true
        if phys_active then
            ammo_drop_keep_scale_visible()
            pcall(function() drop_physics.apply_pose(md.joint) end)
        elseif md.fall.active == true then
            ammo_drop_tick_legacy_fall()
        else
            -- No physics ownership (parked/swapped): pin world mesh only; hide joint.
            local id = md.active_weapon_id or md.weapon_name
            if id and id ~= "" then
                if drop_mesh and drop_mesh.force_visible then
                    pcall(function() drop_mesh.force_visible(id) end)
                end
                weapon_drop.freeze_floor_mesh(id)
            end
            ammo_drop_hide_joint_magwell()
        end
    elseif md.state == "IN_HAND" then
        -- apply_mag_hand_transform every LateUpdate, then apply_mag_frozen_pose.
        -- Sample throw vel once per frame (LU only) — UM/PR reentry spiked dt.
        if tag == "LU" then
            ammo_throw.sample()
        end
        local pos, rot = ammo_drop_resolve_hand_pose()
        if pos then
            ammo_drop_apply_hand_pose(pos, rot)
        end
        if md.hand_frozen_valid == true then
            ammo_drop_apply_hand_frozen()
        end
        -- Visibility: brief burst after grab only. Ongoing vis_force after
        -- extract kept FPS lower while IN_HAND / chamber open.
        if tag == "LU" then
            local now = os.clock()
            local since_grab = now - (md._vis_enforce_t or 0)
            if since_grab < 0.25 then
                MR._vis_force_throttled(md.joint, 0.12)
            end
            -- from_chamber / after burst: no periodic mesh walk.
        end
    elseif md.state == "SEATED" and tag == "LU" then
        -- Keep spent shell parked at mag-exit while extract is needed.
        -- Skip when force-extract pull / same-joint owns the transform (was
        -- fighting pull visuals + calling vis_force every LateUpdate).
        local ch = MR._chamber
        if ch and ch.needs_extract and managed_alive(md.joint)
            and md.saved_pos and md.saved_scale then
            local wp_p = md.weapon_name
            if type(wp_p) ~= "string" or wp_p == "" then
                wp_p = mr_resolve_edit_weapon_name() or ""
            end
            local needs = false
            pcall(function() needs = ch.needs_extract(wp_p) == true end)
            if needs then
                local pull_active = false
                if ch.is_extract_pull_active then
                    local ok_pa, v_pa = pcall(ch.is_extract_pull_active)
                    pull_active = ok_pa and v_pa == true
                end
                local force_on = MR.wcfg.force_extract_on(wp_p) == true
                local ammo_jname = ""
                if ammo_joint and ammo_joint.get_name then
                    ammo_jname = tostring(ammo_joint.get_name(wp_p) or "")
                end
                local chamber_jname = ""
                do
                    local c = MR.chamber
                    if type(c) == "table" and type(c.joint_by_wp) == "table" then
                        chamber_jname = tostring(c.joint_by_wp[wp_p] or "")
                    end
                end
                local same_joint = (ammo_jname ~= "" and ammo_jname == chamber_jname)
                if not pull_active and not (force_on and same_joint) then
                    local exit = get_mag_exit_entry(wp_p)
                    write_joint_local(md.joint, {
                        x = tonumber(exit.x) or 0.0,
                        y = tonumber(exit.y) or -0.08,
                        z = tonumber(exit.z) or 0.0,
                    }, md.saved_scale)
                    ammo_drop_apply_exit_local_rot(md.joint, wp_p, 1.0)
                    MR._vis_force_throttled(md.joint, 0.40)
                end
            end
        end
    end
end

-- ---------------------------------------------------------------------------
-- Per-weapon mag-drop park/bind (weapon_drop early table).
-- md.* remains the ACTIVE working set; weapon_states[id] parks other guns.
-- ---------------------------------------------------------------------------
function weapon_drop.states()
    local md = MR.ammo_drop
    md.weapon_states = md.weapon_states or {}
    return md.weapon_states
end

function weapon_drop.ensure(id)
    if type(id) ~= "string" or id == "" then return nil end
    local by = weapon_drop.states()
    local st = by[id]
    if type(st) ~= "table" then
        st = {
            mag_is_dropped = false,
            state = "SEATED",
            ammo_dropped = false,
            ammo_seated = true,
            cached_dropped_ammo = 0,
            joint = nil,
            saved_pos = nil,
            saved_scale = nil,
            saved_load = nil,
            weapon_name = id,
            weapon_addr = 0,
            weapon_mesh = nil,
            hand_mesh_active = false,
            mag_mesh_instance = nil,
            fall_active = false,
            floor_settled = false,
            -- Cached world pose of the floor mag GO (never relative to player).
            dropped_mag_transform = nil,
        }
        by[id] = st
    end
    return st
end

function weapon_drop.id_from_gun(weapon_gun)
    if not managed_alive(weapon_gun) then return nil end
    local go = get_weapon_go_from_gun(weapon_gun)
    if not go then return nil end
    local wname = ""
    pcall(function() wname = read_system_string(go:call("get_Name")) or "" end)
    if wname == "" then return nil end
    return wname
end

function weapon_drop.active_id()
    local md = MR.ammo_drop
    if type(md.active_weapon_id) == "string" and md.active_weapon_id ~= "" then
        return md.active_weapon_id
    end
    if type(md.weapon_name) == "string" and md.weapon_name ~= "" then
        return md.weapon_name
    end
    return nil
end

function weapon_drop.addr_from_gun(weapon_gun)
    local go = get_weapon_go_from_gun(weapon_gun)
    local addr = 0
    if go then pcall(function() addr = go:get_address() or 0 end) end
    return addr
end

-- Cache floor-mag world pose into weapon_states (from mesh GO, else explicit pose).
function weapon_drop.cache_floor_transform(id, pose)
    if type(id) ~= "string" or id == "" then return nil end
    local st = weapon_drop.ensure(id)
    local p = pose
    if type(p) ~= "table" or type(p.x) ~= "number" then
        p = nil
        if drop_mesh and drop_mesh.get_world_pose then
            pcall(function() p = drop_mesh.get_world_pose(id) end)
        end
    end
    if type(p) ~= "table" or type(p.x) ~= "number" then return nil end
    st.dropped_mag_transform = {
        x = p.x, y = p.y, z = p.z,
        rw = p.rw or 1.0, rx = p.rx or 0.0, ry = p.ry or 0.0, rz = p.rz or 0.0,
    }
    st.floor_settled = true
    st.mag_mesh_instance = id
    st.hand_mesh_active = true
    return st.dropped_mag_transform
end

-- Re-pin existing floor mag at cached world pose. Does not spawn or move to player.
function weapon_drop.freeze_floor_mesh(id)
    if type(id) ~= "string" or id == "" then return false end
    local st = weapon_drop.ensure(id)
    local pose = st.dropped_mag_transform
    if type(pose) ~= "table" or type(pose.x) ~= "number" then
        if drop_mesh and drop_mesh.get_world_pose then
            pcall(function() pose = drop_mesh.get_world_pose(id) end)
        end
        if type(pose) == "table" and type(pose.x) == "number" then
            weapon_drop.cache_floor_transform(id, pose)
        else
            return false
        end
    end
    if drop_mesh and drop_mesh.freeze_world_pose then
        local ok = false
        pcall(function() ok = drop_mesh.freeze_world_pose(id, st.dropped_mag_transform) == true end)
        return ok == true
    end
    return false
end

-- Snapshot ACTIVE md fields into weapon_states[id] (no joint restore).
function weapon_drop.park(id)
    if type(id) ~= "string" or id == "" then return end
    local md = MR.ammo_drop
    local st = weapon_drop.ensure(id)
    st.state = md.state or "SEATED"
    st.ammo_dropped = md.ammo_dropped == true
    st.ammo_seated = md.ammo_seated == true
    st.mag_is_dropped = md.mag_is_dropped == true
        or md.ammo_dropped == true
        or (st.state ~= "SEATED")
    st.joint = md.joint
    st.saved_pos = md.saved_pos
    st.saved_scale = md.saved_scale
    st.saved_load = md.saved_load
    st.weapon_name = md.weapon_name or id
    st.weapon_addr = tonumber(md.weapon_addr) or 0
    st.weapon_mesh = md.weapon_mesh
    st.hand_mesh_active = md.hand_mesh_active == true
    st.mag_mesh_instance = md.mag_mesh_instance or id
    st.fall_active = md.fall and md.fall.active == true
    st.cached_dropped_ammo = tonumber(md.saved_load) or st.cached_dropped_ammo or 0
    -- Pin floor mag world pose BEFORE killing physics (mesh must stay put).
    if st.mag_is_dropped == true or st.state == "OUT" or st.state == "DROPPING" then
        weapon_drop.cache_floor_transform(id)
        if drop_mesh and drop_mesh.force_visible then
            pcall(function() drop_mesh.force_visible(id) end)
        end
        weapon_drop.freeze_floor_mesh(id)
        st.floor_settled = true
    end
    -- Stop physics ownership so the next weapon can use the singleton physics.
    if drop_physics and drop_physics.reset then
        pcall(function() drop_physics.reset("park weapon " .. id) end)
    end
    if md.fall then
        md.fall.active = false
        -- Clear fall seed so hold_pose cannot re-teleport the mag joint to player.
        md.fall.has_get_pos = false
        md.fall.sx, md.fall.sy, md.fall.sz = nil, nil, nil
    end
end

-- Sync ACTIVE md into its weapon_states entry (lightweight, every publish).
function weapon_drop.sync_active()
    local id = weapon_drop.active_id()
    if not id then return end
    local md = MR.ammo_drop
    local st = weapon_drop.ensure(id)
    st.state = md.state or st.state
    st.ammo_dropped = md.ammo_dropped == true
    st.ammo_seated = md.ammo_seated ~= false
    st.mag_is_dropped = md.mag_is_dropped == true
        or md.ammo_dropped == true
        or (md.state ~= nil and md.state ~= "SEATED")
    st.joint = md.joint
    st.saved_pos = md.saved_pos
    st.saved_scale = md.saved_scale
    st.saved_load = md.saved_load
    st.weapon_name = md.weapon_name or id
    st.weapon_addr = tonumber(md.weapon_addr) or 0
    st.weapon_mesh = md.weapon_mesh
    st.hand_mesh_active = md.hand_mesh_active == true
    st.mag_mesh_instance = md.mag_mesh_instance
    if type(md.dropped_mag_transform) == "table" then
        st.dropped_mag_transform = md.dropped_mag_transform
    end
end

-- Hide mag joint if dropped; leave seated joint alone if not dropped.
function weapon_drop.apply_visual(st, weapon_gun)
    if type(st) ~= "table" then return end
    local joint = st.joint
    if not managed_alive(joint) and managed_alive(weapon_gun) then
        joint = ammo_joint.resolve(weapon_gun)
        st.joint = joint
    end
    if not managed_alive(joint) then return end
    if st.mag_is_dropped == true or st.state == "OUT" or st.state == "DROPPING"
        or st.state == "IN_HAND" or st.state == "INSERTING" then
        local pos = st.saved_pos
        if not pos then
            pos = select(1, read_joint_local(joint))
            st.saved_pos = pos
        end
        if not st.saved_scale then
            st.saved_scale = select(2, read_joint_local(joint))
        end
        if pos then
            write_joint_local(joint, pos, { x = 0.0, y = 0.0, z = 0.0 })
        end
    elseif st.saved_pos and st.saved_scale then
        write_joint_local(joint, st.saved_pos, st.saved_scale)
    end
end

-- Bind weapon_states[id] into ACTIVE md working set.
function weapon_drop.bind(id, weapon_gun)
    local md = MR.ammo_drop
    local st = weapon_drop.ensure(id)
    md.active_weapon_id = id
    md.detached = false
    md.state = st.state or "SEATED"
    md.ammo_dropped = st.ammo_dropped == true or st.mag_is_dropped == true
    md.mag_is_dropped = st.mag_is_dropped == true or md.ammo_dropped
    md.ammo_seated = st.ammo_seated == true and not md.ammo_dropped
    md.joint = st.joint
    md.saved_pos = st.saved_pos
    md.saved_scale = st.saved_scale
    md.saved_load = st.saved_load
    md.weapon_name = st.weapon_name or id
    md.weapon_addr = tonumber(st.weapon_addr) or 0
    md.weapon_mesh = st.weapon_mesh
    md.hand_mesh_active = st.hand_mesh_active == true
    md.mag_mesh_instance = st.mag_mesh_instance
    md.dropped_mag_transform = st.dropped_mag_transform
    -- Never resume fall/physics for a parked floor mag — leave world mesh alone.
    if md.fall then
        md.fall.active = false
        md.fall.has_get_pos = false
        md.fall.sx, md.fall.sy, md.fall.sz = nil, nil, nil
    end
    md.physics_status = nil

    if managed_alive(weapon_gun) then
        local addr = weapon_drop.addr_from_gun(weapon_gun)
        if addr ~= 0 then md.weapon_addr = addr; st.weapon_addr = addr end
        if not managed_alive(md.weapon_mesh) then
            md.weapon_mesh = resolve_weapon_render_mesh(weapon_gun)
            st.weapon_mesh = md.weapon_mesh
        end
        local live = ammo_joint.resolve(weapon_gun)
        if managed_alive(live) then
            md.joint = live
            st.joint = live
        end
    end

    if drop_mesh and drop_mesh.set_context then
        pcall(function() drop_mesh.set_context(id) end)
    end
    -- Floor mesh: re-pin at cached world pose only. Do NOT spawn at gun/joint.
    if drop_mesh and drop_mesh.is_active then
        local mesh_on = false
        pcall(function() mesh_on = drop_mesh.is_active(id) == true end)
        md.hand_mesh_active = mesh_on
        if mesh_on then
            md.mag_mesh_instance = id
            if md.mag_is_dropped == true or md.state == "OUT" or md.state == "DROPPING" then
                weapon_drop.freeze_floor_mesh(id)
            end
        end
    end

    -- Magwell visibility only — never move the world floor entity.
    weapon_drop.apply_visual(st, weapon_gun)

    if md.mag_is_dropped == true and md.state == "SEATED" then
        md.state = "OUT"
        md.ammo_seated = false
        md.ammo_dropped = true
        st.state = "OUT"
    end
    if md.mag_is_dropped ~= true and (md.state == "OUT" or md.state == "DROPPING") then
        md.state = "SEATED"
        md.ammo_seated = true
        md.ammo_dropped = false
    end
end

function weapon_drop.on_swapped(old_id, new_id, weapon_gun)
    if old_id and old_id ~= "" and old_id ~= new_id then
        weapon_drop.park(old_id)
        -- Never restore old mag joint — leave mag_is_dropped as parked.
    end
    if new_id and new_id ~= "" then
        weapon_drop.bind(new_id, weapon_gun)
    else
        local md = MR.ammo_drop
        md.active_weapon_id = ""
        md.state = "SEATED"
        md.ammo_dropped = false
        md.mag_is_dropped = false
        md.ammo_seated = true
        md.joint = nil
        md.weapon_addr = 0
        md.weapon_name = ""
        if md.fall then md.fall.active = false end
    end
    if MR._chamber and MR._chamber.on_weapon_swapped then
        pcall(function()
            MR._chamber.on_weapon_swapped(old_id, new_id)
        end)
    end
    if MR._chamber_vis and MR._chamber_vis.on_weapon_swapped then
        pcall(function()
            MR._chamber_vis.on_weapon_swapped(old_id, new_id)
        end)
    end
    -- Shell IAF / keep_rack can leave twohand suppress armed on the old gun.
    -- slide_ext swap may lag or miss; FE then cannot twohand-snap (native aim).
    MR._keep_twohand_suppress_for_rack = nil
    MR._iaf_pending_twohand = nil
    MR._iaf_twohand_hold = false
    if reload_slide and reload_slide.twohand_grip_release then
        pcall(function()
            reload_slide.twohand_grip_release(old_id, "weapon_drop_swap")
        end)
    end
    ammo_drop_publish_globals()
end

local function ammo_drop_watch_weapon_change()
    local md = MR.ammo_drop
    -- Active in-hand / insert: abort only if THIS weapon's joint died.
    if md.state == "IN_HAND" or md.state == "INSERTING" then
        if not managed_alive(md.joint) then
            ammo_drop_reset_session(
                md.state == "INSERTING" and "insert aborted: joint lost" or "grab aborted: joint lost")
                end
        return
    end

    local player_gun = get_player_gun()
    local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
    local new_id = weapon_gun and weapon_drop.id_from_gun(weapon_gun) or nil
    local old_id = weapon_drop.active_id()

    -- First bind / no prior active.
    if (not old_id or old_id == "") and new_id then
        weapon_drop.bind(new_id, weapon_gun)
        ammo_drop_publish_globals()
        return
    end

    if not weapon_gun or not new_id then
        -- Unequipped: park active if it had a dropped mag; do not restore.
        if old_id and old_id ~= "" then
            local st = weapon_drop.ensure(old_id)
            if md.ammo_dropped == true or md.mag_is_dropped == true or md.state ~= "SEATED" then
                weapon_drop.park(old_id)
                md.last_result = "parked: no weapon (ammo left on floor for " .. old_id .. ")"
            else
                weapon_drop.park(old_id)
            end
            md.active_weapon_id = ""
            md.state = "SEATED"
            md.ammo_dropped = false
            md.mag_is_dropped = false
            md.ammo_seated = true
            md.joint = nil
            md.weapon_addr = 0
            md.weapon_name = ""
            if md.fall then md.fall.active = false end
            ammo_drop_clear_globals()
                end
        return
    end

    if new_id ~= old_id then
        weapon_drop.on_swapped(old_id, new_id, weapon_gun)
        md.last_result = string.format(
            "swap bind %s -> %s (mag_dropped=%s)",
            tostring(old_id), tostring(new_id), tostring(md.mag_is_dropped == true))
            return
    end

    -- Same weapon id: refresh addr / joint if needed while mag-out.
    local addr = weapon_drop.addr_from_gun(weapon_gun)
    if addr ~= 0 and addr ~= (tonumber(md.weapon_addr) or 0) then
        md.weapon_addr = addr
        if md.mag_is_dropped == true or md.ammo_dropped == true then
            weapon_drop.apply_visual(weapon_drop.ensure(new_id), weapon_gun)
        end
    end
end

local function ammo_drop_on_frame()
    local md = MR.ammo_drop
    local b_down = is_vr_reload_b_down()
    local b_edge = b_down and not md.b_prev
    md.b_prev = b_down
    md.b_down = b_down
    if b_edge then
        md.edge_count = (md.edge_count or 0) + 1
        bump_counter("ammo_drop#b_edge")
    end

    -- Ammo-type change may fill clip after pre-hook; finish rack clear here.
    if mode_chg.tick then mode_chg.tick() end

    local blocked = false
    do
        local fn = rawget(_G, "__vr_is_interaction_blocked")
        if type(fn) == "function" then
            local ok_b, v_b = pcall(fn)
            blocked = ok_b and v_b == true
        end
    end

    -- Chamber B-toggle is independent of mag-drop enable.
    -- Latch until B releases so OpenXR B flicker cannot spam open SFX.
    local chamber_b = false
    if md.chamber_b_latched == true then
        if not b_down then
            md.chamber_b_latched = false
        end
    elseif b_edge and not blocked then
        local wp_b = mr_get_weapon_go_name_for_lhp() or mr_resolve_edit_weapon_name()
        if MR.wcfg.open_chamber_on(wp_b)
            and MR._chamber and MR._chamber.handle_b_edge then
            local ok_b, did = pcall(MR._chamber.handle_b_edge)
            if ok_b and did == true then
                chamber_b = true
                md.chamber_b_latched = true
            end
        end
    end

    if md.enabled ~= true then
        if md.state ~= "SEATED" or md.ammo_dropped == true then
            ammo_drop_reset_session("session cleared: feature disabled")
                else
            ammo_drop_clear_globals()
        end
        return
    end

    ammo_drop_watch_weapon_change()

    -- Menu/cinematic: no new drop/dock/extract; keep mid-UX ticks until rising-edge abort.
    if blocked then
        if md.state == "IN_HAND" then
            ammo_drop_tick_in_hand_release("on_frame")
            ammo_drop_tick_animation()
        elseif md.state == "INSERTING" or md.state == "DROPPING"
            or (md.fall and md.fall.active == true) then
            ammo_drop_tick_animation()
            ammo_drop_tick_insert()
            ammo_drop_tick_fall()
        end
        ammo_drop_publish_globals()
        return
    end

    -- Release must not depend only on holster ordering.
    if md.state == "IN_HAND" then
        ammo_drop_tick_in_hand_release("on_frame")
        ammo_drop_try_insert_dock()
    end

    if MR._tick_chamber_extract then
        pcall(MR._tick_chamber_extract)
    end

    if b_edge and not chamber_b then
        local do_trigger = true
        if md.state == "IN_HAND" then
            md.last_result = "drop ignored: ammo in left hand"
            do_trigger = false
        end
        if md.state == "INSERTING" then
            md.last_result = "drop ignored: mag inserting"
            do_trigger = false
        end
        -- Per-weapon: only block re-drop if THIS active gun is already mag-out.
        if do_trigger and (md.mag_is_dropped == true or md.ammo_dropped == true)
            and md.state ~= "SEATED" then
            md.last_result = "drop ignored: ammo already out for this weapon"
            do_trigger = false
        end
        if do_trigger then
            trigger_ammo_drop()
        end
    end

    ammo_drop_tick_animation()
    ammo_drop_tick_insert()
    -- Release blend is driven by arm-override + IK2Bone (not on_frame):
    -- on_frame would re-read Target after we wrote it and collapse the path.
    ammo_drop_tick_fall()
    ammo_drop_publish_globals()
end

local function motion_on_go(go)
    if not go or not motion_type then return nil end
    local mc = nil
    pcall(function() mc = go:call("getComponent(System.Type)", motion_type) end)
    if managed_alive(mc) then return mc end
    return nil
end

local function component_on_go(go, type_name)
    if not go then return nil end
    local comp = nil
    pcall(function()
        local td = sdk.find_type_definition(type_name)
        if not td then return end
        local rt = td:get_runtime_type()
        if not rt then return end
        comp = go:call("getComponent(System.Type)", rt)
    end)
    if managed_alive(comp) then return comp end
    return nil
end

-- RE7 transforms use get_Child / get_Next linked list, not indexed children.
local function collect_motions(go, out, depth)
    if not go or (depth or 0) > 5 then return end
    local mc = motion_on_go(go)
    if mc then out[#out + 1] = mc end
    local wmc = component_on_go(go, "app.WeaponMotionController")
    if wmc then
        local fsm = nil
        pcall(function() fsm = wmc:get_field("MotionFsm") end)
        if managed_alive(fsm) then
            local fsm_mot = nil
            pcall(function() fsm_mot = fsm:call("get_Motion") end)
            if managed_alive(fsm_mot) then out[#out + 1] = fsm_mot end
        end
    end
    local seq = component_on_go(go, "app.SequenceController")
    if seq then
        local sm = nil
        pcall(function() sm = seq:get_field("Motion") end)
        if managed_alive(sm) then out[#out + 1] = sm end
    end
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    if not tf then return end
    local child = nil
    pcall(function() child = tf:call("get_Child") end)
    local guard = 0
    while child and guard < 40 do
        guard = guard + 1
        local child_go = nil
        pcall(function() child_go = child:call("get_GameObject") end)
        if child_go then collect_motions(child_go, out, (depth or 0) + 1) end
        local next_c = nil
        pcall(function() next_c = child:call("get_Next") end)
        child = next_c
    end
end

local function collect_weapon_motion_components()
    local out = {}
    local player_gun = get_player_gun()
    local weapon_gun = player_gun and get_weapon_gun_from(player_gun)
    if not weapon_gun then return out end
    local go = nil
    pcall(function() go = weapon_gun:call("get_GameObject") end)
    if not go then return out end
    local list = {}
    collect_motions(go, list, 0)
    for _, entry in ipairs(list) do
        if managed_alive(entry) then
            out[#out + 1] = entry
        end
    end
    return out
end

local function motion_name_is_aimshoot_pump(name)
    if type(name) ~= "string" or name == "" then return false end
    local lower = string.lower(name)
    if lower:find("aimshoot", 1, true) then return true end
    if lower:find("shotgunp", 1, true) and lower:find("shoot", 1, true) then return true end
    return false
end

local function kill_motion_node(layer, node)
    if not layer or not node then return end
    pcall(function()
        local ef = node:call("get_EndFrame")
        if ef then node:call("set_Frame", ef) end
        node:call("set_Weight", 0.0)
    end)
    pcall(function()
        local lef = layer:call("get_EndFrame")
        if lef then layer:call("set_Frame", lef) end
        layer:call("set_Weight", 0.0)
        layer:call("set_Speed", 100.0)
    end)
end

-- Player body: park AimShoot at end frame. Never leave layer/node speed at 0
-- (that locked weapon swap + haptics after scrub). Never zero layer weight
-- (that caused hand flicker).
local scrub_touch = { layers = {}, active = false }

local function scrub_touch_note(layer)
    if not layer then return end
    local addr = 0
    pcall(function() addr = layer:get_address() or 0 end)
    if addr ~= 0 then scrub_touch.layers[addr] = layer end
end

local function restore_scrub_touched_layers(reason)
    local n = 0
    for addr, layer in pairs(scrub_touch.layers) do
        if managed_alive(layer) then
            pcall(function() layer:call("set_Speed", 1.0) end)
            n = n + 1
        end
        scrub_touch.layers[addr] = nil
    end
    scrub_touch.layers = {}
    if scrub_touch.active or n > 0 then
        scrub_touch.active = false
    end
end

local function sticky_scrub_aimshoot(layer, node)
    if not node then return end
    pcall(function()
        local ef = tonumber(node:call("get_EndFrame")) or 0.0
        if ef > 0.0 then node:call("set_Frame", ef) end
        node:call("set_Weight", 0.0)
    end)
    if not layer then return end
    scrub_touch_note(layer)
    pcall(function()
        local lef = tonumber(layer:call("get_EndFrame")) or 0.0
        if lef > 0.0 then layer:call("set_Frame", lef) end
        layer:call("set_Speed", 1.0)
    end)
end

local function scrub_aimshoot_on_component(mc, soft_node_only)
    if not managed_alive(mc) then return 0 end
    local killed = 0
    for li = 0, 11 do
        pcall(function()
            local layer = mc:call("getLayer", li)
            if not layer then return end
            local node = layer:call("get_HighestWeightMotionNode")
            if not node then return end
            local name = node:call("get_MotionName")
            if type(name) ~= "string" then name = read_system_string(name) end
            if not motion_name_is_aimshoot_pump(name) then return end
            local weight = tonumber(node:call("get_Weight")) or 0.0
            local frame = tonumber(node:call("get_Frame")) or 0.0
            local ef = tonumber(node:call("get_EndFrame")) or 0.0
            if ef > 0 and (frame / ef) < 0.12 then return end
            if soft_node_only then
                sticky_scrub_aimshoot(layer, node)
            else
                if weight < 0.05 then return end
                kill_motion_node(layer, node)
                scrub_touch_note(layer)
            end
            killed = killed + 1
        end)
    end
    return killed
end

local function scrub_post_fire_pump()
    if not MR.pack_active() then
        restore_scrub_touched_layers("mr_disabled")
        return
    end
    if not combat_flag("block_native_pump") then
        restore_scrub_touched_layers("pump_off")
        return
    end
    if os.clock() >= MR.pump_scrub_until then
        restore_scrub_touched_layers("window_ended")
        return
    end
    scrub_touch.active = true
    local n = 0
    local n_player = 0
    for _, mc in ipairs(collect_weapon_motion_components()) do
        n = n + scrub_aimshoot_on_component(mc, false)
    end
    if re8vr and re8vr.player then
        n_player = scrub_aimshoot_on_component(motion_on_go(re8vr.player), true)
        n = n + n_player
    end
    if n > 0 then
        MR.scrub_count = (MR.scrub_count or 0) + n
        bump_counter("AimShoot#scrubbed")
    end
end

-- tryAttack polls every frame while aiming; dry_fire must be trigger-rise only.
-- On MR to avoid a main-chunk local (Lua 200-limit).
MR._right_trigger_down = function()
    local trig = false
    pcall(function()
        if not vrmod then return end
        local rj = vrmod:get_right_joystick()
        if not rj then return end
        local action = nil
        pcall(function() action = vrmod:get_action_trigger() end)
        if action then
            local ok_a, v = pcall(function()
                return vrmod:is_action_active(action, rj)
            end)
            if ok_a and v == true then trig = true end
        end
        if not trig then
            local axis = nil
            pcall(function()
                if vrmod.get_action_trigger_axis then
                    axis = vrmod:get_action_trigger_axis(rj)
                elseif vrmod.get_trigger_axis then
                    axis = vrmod:get_trigger_axis(rj)
                end
            end)
            if type(axis) == "number" and axis >= 0.55 then
                trig = true
            end
        end
    end)
    return trig
end

MR._play_dry_fire_on_trig_edge = function(wp, src)
    local trig = MR._right_trigger_down() == true
    local was = rawget(_G, "__vr_block_dry_was") == true
        or rawget(_G, "__vr_pump_dry_was") == true
    _G.__vr_block_dry_was = trig
    _G.__vr_pump_dry_was = trig
    if trig and not was then
        audio_manager.play("dry_fire", { wp = wp })
        return true
    end
    return false
end

local function should_block(family)
    if family == "try_reload" then
        -- Master off: never block native reload (LHP capture during game anim).
        if not MR.pack_active() then return false end
        -- Allow intentional ammo commit from insert/rack state machine.
        if rawget(_G, "__vr_mag_ammo_commit_bypass") == true then return false end
        -- LHP capture helper: briefly allow native tryReload animation.
        if (tonumber(MR._native_reload_helper_until) or 0) > os.clock() then
            return false
        end
        local wp_sb = mr_resolve_edit_weapon_name() or ""
        local manual = MR.wcfg.manual_on(wp_sb) == true
        -- Mag/shell drop state must not block native reload on manual-off guns.
        if manual then
            if ammo_drop_is_blocking_reload() then return true end
            if MR.ammo_drop.state == "IN_HAND" then return true end
        end
        -- Linked to per-weapon Manual Reload enable.
        return combat_flag("block_try_reload") == true
    end
    if family == "fire" then
        if not MR.pack_active() then return false end
        local wp = mr_resolve_edit_weapon_name() or ""
        if MR._chamber and MR._chamber.should_block_fire
            and MR._chamber.should_block_fire(wp) == true then
            return true
        end
        if rawget(_G, "__vr_chamber_open") == true
            and MR.wcfg.open_chamber_on(wp) then
            return true
        end
        if MR._pump and MR._pump.should_block
            and MR._pump.should_block(wp) == true then
            return true
        end
        if rawget(_G, "__vr_needs_rack") == true then
            local load_n = mr_read_load_num()
            if type(load_n) == "number" and load_n > 0 then
                return true
            end
        end
        return false
    end
    if not MR.pack_active() then return false end
    return false
end

local function note_event(spec, this_obj, blocked, extra)
    if spec.family == "try_reload" then
        if not blocked then return end
        bump_counter(spec.key)
        bump_counter(spec.key .. "#blocked")
        return
    end
    if spec.family == "fire" then
        bump_counter(spec.key)
        return
    end
    bump_counter(spec.key)
    if blocked then
        bump_counter(spec.key .. "#blocked")
    end
end

local function install_hook_for_spec(spec)
    local td = sdk.find_type_definition(spec.type_name)
    if not td then
        log_warn("missing type " .. spec.type_name)
        return false
    end

    local method = td:get_method(spec.method_name)
    if not method then
        log_warn("missing method " .. spec.key)
        return false
    end

    local gen = MR.generation
    local ok = pcall(function()
        sdk.hook(method,
            function(args)
                if gen ~= MR.generation then return end
                if not MR.pack_active() then return end

                local this_obj = nil
                pcall(function() this_obj = sdk.to_managed_object(args[2]) end)

                if spec.capture_trigger_id then
                    local id = read_wwise_trigger_id(args)
                    if type(id) ~= "number" then return end
                    local pump_on = combat_flag("block_native_pump") == true
                    local in_scrub = pump_on and os.clock() < (MR.pump_scrub_until or 0)

                    -- Discover which trigger IDs fire during pump window (rate-limited).
                    if in_scrub then
                        MR._sfx_seen = MR._sfx_seen or {}
                        if MR._sfx_seen[id] ~= true then
                            MR._sfx_seen[id] = true
                        end
                    end

                    -- RequestInfo / object string hint (CARTRIDGE / PUMP / COCK).
                    local name_hint = false
                    if pump_on then
                        for ai = 3, 5 do
                            local obj = nil
                            pcall(function() obj = sdk.to_managed_object(args[ai]) end)
                            if obj then
                                local s = nil
                                pcall(function()
                                    s = obj:call("ToString")
                                end)
                                if type(s) ~= "string" then
                                    pcall(function()
                                        local n = obj:call("get_Name") or obj:get_field("Name")
                                        s = read_system_string(n)
                                    end)
                                end
                                if type(s) == "string" then
                                    local u = string.upper(s)
                                    if u:find("CARTRIDGE", 1, true) or u:find("PUMP", 1, true)
                                        or u:find("COCK", 1, true) then
                                        name_hint = true
                                        break
                                    end
                                end
                            end
                        end
                    end

                    local known = is_pump_sfx_id(id) or name_hint
                    if not known then return end
                    bump_counter("pump_sfx#seen")
                    local blk = pump_on
                    note_event(spec, this_obj, blk, "trig=" .. tostring(id))
                    if blk then
                        return sdk.PreHookResult.SKIP_ORIGINAL
                    end
                    return
                end

                if spec.on_fire then
                    local wp = mr_current_weapon_name()
                    local method_name = spec.method_name or ""
                    -- Pump gate (tryAttack early suppress).
                    if MR._pump and MR._pump.on_fire_pre then
                        local pr = MR._pump.on_fire_pre(method_name, wp)
                        if pr == "skip" then
                            note_event(spec, this_obj, true, "needs_pump")
                            -- tryAttack is polled every frame while aiming.
                            MR._play_dry_fire_on_trig_edge(wp, "pump_gate_trig_edge")
                            return sdk.PreHookResult.SKIP_ORIGINAL
                        end
                    end
                    -- Hard-block empty / needs_rack shots (no dry-fire chamber consume).
                    if should_block("fire") then
                        if MR._pump and MR._pump.cancel_pending then
                            pcall(MR._pump.cancel_pending)
                        end
                        note_event(spec, this_obj, true, "needs_rack_or_empty")
                        -- Same edge gate as pump: needs_rack after shell insert must
                        -- not spam dry_fire every tryAttack poll.
                        MR._play_dry_fire_on_trig_edge(wp, "should_block_fire")
                        return sdk.PreHookResult.SKIP_ORIGINAL
                    end
                    -- Snapshot load before the shot for empty-edge detection in post.
                    MR._ammo_prev_load = mr_read_load_num()
                    if combat_flag("block_native_pump", wp) == true then
                        -- Empty clicks must not open scrub window (keeps layers locked).
                        local load_n = MR._ammo_prev_load
                        if type(load_n) == "number" and load_n > 0 then
                            MR.pump_scrub_until = os.clock() + 2.5
                        else
                            MR.pump_scrub_until = 0.0
                            restore_scrub_touched_layers("empty_fire")
                        end
                    end
                    note_event(spec, this_obj, false, "")
                    return
                end

                if spec.on_change_mode then
                    -- tryChangeMode is polled every frame while aiming.
                    -- Never restore on those polls — that would slam an open
                    -- chamber closed. Real type-change is detected in
                    -- mode_chg.tick (bullet id).
                    local is_try = spec.key == "PlayerGun.tryChangeMode"
                    local wp_now = mr_current_weapon_name() or ""
                    if is_try then
                        bump_counter(spec.key)
                        return
                    end
                    -- Opt-in per weapon: leave native type-change alone when off.
                    if combat_flag("ammo_type_vr", wp_now) ~= true
                        and MR.wcfg.open_chamber_on(wp_now) ~= true then
                        bump_counter(spec.key)
                        return
                    end
                    -- Restore all VR manual-reload state so native changeMode
                    -- is not fighting an open chamber / extract / rack / IAF.
                    if mode_chg.restore_manual then
                        pcall(function()
                            mode_chg.restore_manual(spec.key)
                        end)
                    else
                        local mag_out = ammo_drop_mag_out_for_mode_change()
                        if mag_out then
                            pcall(function()
                                ammo_drop_restore_magwell_for_mode_change(spec.key)
                            end)
                        end
                    end
                    -- Inline clear via early mode_chg table (chunk-local helpers were nil here).
                    do
                        -- Hard clear first: set_needs_rack(false) latches slide closed.
                        local ok_sr, err_sr = pcall(function()
                            if reload_slide and reload_slide.set_needs_rack then
                                reload_slide.set_needs_rack(false)
                            end
                        end)
                        local ok_c, err_c = pcall(function()
                            if mode_chg.sync then
                                mode_chg.sync(spec.key, true)
                            elseif reload_slide and reload_slide.on_ammo_type_changed then
                                reload_slide.on_ammo_type_changed(
                                    mr_current_weapon_name(),
                                    mr_read_load_num(),
                                    true)
                            end
                        end)
                    end
                    if mode_chg.arm then mode_chg.arm(spec.key) end
                    bump_counter(spec.key)
                    return
                end

                local blocked = should_block(spec.family)
                note_event(spec, this_obj, blocked, "")
                if blocked then
                    return sdk.PreHookResult.SKIP_ORIGINAL
                end
            end,
            function(retval)
                if gen ~= MR.generation then return retval end
                if not MR.pack_active() then return retval end
                if spec.on_change_mode then
                    local is_try = spec.key == "PlayerGun.tryChangeMode"
                    local wp_now = mr_current_weapon_name() or ""
                    if is_try then
                        return retval
                    end
                    if combat_flag("ammo_type_vr", wp_now) == true
                        or MR.wcfg.open_chamber_on(wp_now) == true then
                        pcall(function()
                            if mode_chg.sync then
                                mode_chg.sync(spec.key, true)
                            end
                        end)
                        if mode_chg.arm then mode_chg.arm(spec.key) end
                    end
                    return retval
                end
                if spec.on_fire then
                    local wp = mr_current_weapon_name()
                    local method_name = spec.method_name or ""
                    local forced = nil
                    if MR._pump and MR._pump.on_fire_post then
                        forced = MR._pump.on_fire_post(method_name, wp)
                    end
                    -- Last-round edge: arm needs_rack for slide weapons (not pump).
                    local prev = tonumber(MR._ammo_prev_load)
                    local now_load = mr_read_load_num()
                    MR._ammo_prev_load = now_load
                    if MR._chamber and MR._chamber.track_spent_after_fire then
                        pcall(function()
                            local armed = MR._chamber.track_spent_after_fire(wp, prev, now_load)
                        end)
                    end
                    if MR._chamber_vis and MR._chamber_vis.on_fire then
                        pcall(function()
                            MR._chamber_vis.on_fire(wp, now_load)
                        end)
                    end
                    if type(prev) == "number" and prev > 0
                        and type(now_load) == "number" and now_load <= 0 then
                        if MR.wcfg.pump_on(wp) ~= true
                            and reload_slide and reload_slide.on_weapon_fire_empty then
                            pcall(function()
                                reload_slide.on_weapon_fire_empty(wp)
                            end)
                        end
                    end
                    if forced ~= nil then
                        return forced
                    end
                    if spec.post_bool_false and should_block("fire") then
                        return false
                    end
                    return retval
                end
                if spec.post_bool_false and should_block(spec.family) then
                    return false
                end
                return retval
            end)
    end)

    if ok then
        log_info("hooked " .. spec.key)
        return true
    end
    log_warn("failed hooking " .. spec.key)
    return false
end

local JOINT_GUARD_METHODS = {
    "set_LocalPosition",
    "set_LocalRotation",
    "set_LocalScale",
    "set_Position",
    "set_Rotation",
}

local function ammo_drop_joint_is_held_target(joint)
    local md = MR.ammo_drop
    if md.state ~= "IN_HAND" or md._pose_write == true then return false end
    if not managed_alive(md.joint) or not joint then return false end
    local ta, oa = 0, 0
    pcall(function() ta = md.joint:get_address() or 0 end)
    pcall(function() oa = joint:get_address() or 0 end)
    return ta ~= 0 and ta == oa
end

local function install_ammo_joint_guard_hooks()
    local gen = MR.generation
    local n = 0
    local type_names = { "via.Joint", "via.motion.Joint" }
    for _, tname in ipairs(type_names) do
        local td = sdk.find_type_definition(tname)
        if not td then goto continue_type end
        for _, mname in ipairs(JOINT_GUARD_METHODS) do
            local method = td:get_method(mname)
            if method then
                local ok = pcall(function()
                    sdk.hook(method,
                        function(args)
                            if gen ~= MR.generation then return end
                            local obj = nil
                            pcall(function() obj = sdk.to_managed_object(args[2]) end)
                            if ammo_drop_joint_is_held_target(obj) then
                                return sdk.PreHookResult.SKIP_ORIGINAL
                            end
                        end,
                        function(retval) return retval end)
                end)
                if ok then
                    n = n + 1
                    log_info("hooked ammo joint guard " .. tname .. "." .. mname)
                end
            end
        end
        ::continue_type::
    end
    return n
end

local function install_hooks()
    if MR.hooks_installed then return end
    refresh_pump_sfx_ids()
    local total = 0
    for _, spec in ipairs(HOOK_SPECS) do
        if install_hook_for_spec(spec) then
            total = total + 1
        end
    end
    total = total + install_ammo_joint_guard_hooks()
    -- Ammo visibility hooks: block native set_DrawSelf + setPartsEnable hide
    -- calls while ammo is IN_HAND.
    pcall(function()
        local go_td = sdk.find_type_definition("via.GameObject")
        local m = go_td and go_td:get_method("set_DrawSelf")
        if m then
            sdk.hook(m, function(args)
                if MR.ammo_drop.state ~= "IN_HAND" then return end
                local visible = sdk.to_int64(args[3]) ~= 0
                if not visible then sdk.to_int64(args[3], 1) end
            end, function(retval) return retval end)
            total = total + 1
        end
    end)
    pcall(function()
        local wp_td = sdk.find_type_definition("app.Weapon")
        local m = wp_td and wp_td:get_method("setPartsEnable")
        if m then
            sdk.hook(m, function(args)
                if MR.ammo_drop.state ~= "IN_HAND" then return end
                local visible = sdk.to_int64(args[3]) ~= 0
                if not visible then sdk.to_int64(args[3], 1) end
            end, function(retval) return retval end)
            total = total + 1
        end
    end)
    MR.hook_count = total
    MR.hooks_installed = total > 0
    log_info(string.format("hooks_ready (%d/%d)", total, #HOOK_SPECS))
end

local function reset_counters()
    MR.counters = {}
    MR.pump_scrub_until = 0.0
    MR.scrub_count = 0
    pcall(function() restore_scrub_touched_layers("reset_counters") end)
end

local function draw_ui_gameplay_ammo()
    local prev_md = MR.ammo_drop.enabled == true
    _, MR.ammo_drop.enabled = imgui.checkbox(
        "Enable B ammo drop",
        MR.ammo_drop.enabled == true)
    if prev_md and MR.ammo_drop.enabled ~= true then
        ammo_drop_reset_session("session cleared: feature disabled")
        end
    if prev_md ~= (MR.ammo_drop.enabled == true) then mr_save_user_cfg() end
    local c_hgrab
    c_hgrab, MR.ammo_drop.holster_grab_enabled = imgui.checkbox(
        "Enable left-hip grab/hold (requires holster ammo zone)",
        MR.ammo_drop.holster_grab_enabled == true)
    if c_hgrab then mr_save_user_cfg() end

    do
        local h = MR.haptics or {}
        MR.haptics = h
        local c0, v0 = imgui.checkbox(
            "Reload haptics (right controller)##hap_en", h.enabled ~= false)
        if c0 then
            h.enabled = v0
            mr_save_reload_json()
        end
        if h.enabled ~= false then
            local c1, v1 = imgui.checkbox("  Pulse on mag insert##hap_ins", h.insert ~= false)
            if c1 then h.insert = v1; mr_save_reload_json() end
            local c2, v2 = imgui.checkbox("  Pulse on slide pull##hap_pull", h.slide_pull ~= false)
            if c2 then h.slide_pull = v2; mr_save_reload_json() end
            local c3, v3 = imgui.checkbox(
                "  Pulse on slide release/push##hap_done", h.slide_complete ~= false)
            if c3 then h.slide_complete = v3; mr_save_reload_json() end
        end
    end

    local use_phys = MR.ammo_drop.fall_mode == "raycast_physics"
    local changed_mode = false
    changed_mode, use_phys = imgui.checkbox(
        "Use raycast physics (opt-in)",
        use_phys == true)
    if changed_mode then
        MR.ammo_drop.fall_mode = use_phys and "raycast_physics" or "legacy"
        ammo_drop_sync_physics_cfg()
        mr_save_user_cfg()
        end
    imgui.text(string.format("fall_mode=%s physics_mod=%s",
        tostring(MR.ammo_drop.fall_mode),
        tostring(drop_physics ~= nil)))
    do
        local thr = MR.ammo_drop.throw
        if type(thr) ~= "table" then
            thr = { enabled = true, vel_scale = 0.58, max_speed = 4.0, up_scale = 0.82, vel_smooth = 0.35 }
            MR.ammo_drop.throw = thr
        end
        local cte, vte = imgui.checkbox(
            "Throw ammo on grip release (hand velocity)##ammo_throw_en",
            thr.enabled ~= false)
        if cte then
            thr.enabled = vte == true
            mr_save_user_cfg()
        end
        if thr.enabled ~= false then
            local c1, v1 = imgui.drag_float(
                "  Throw velocity scale##ammo_tvs", tonumber(thr.vel_scale) or 0.58, 0.01, 0.1, 1.5, "%.2f")
            if c1 then thr.vel_scale = v1; mr_save_user_cfg() end
            local c2, v2 = imgui.drag_float(
                "  Throw max speed (m/s)##ammo_tmax", tonumber(thr.max_speed) or 4.0, 0.05, 0.5, 12.0, "%.2f")
            if c2 then thr.max_speed = v2; mr_save_user_cfg() end
            local c3, v3 = imgui.drag_float(
                "  Throw upward scale##ammo_tup", tonumber(thr.up_scale) or 0.82, 0.01, 0.1, 1.5, "%.2f")
            if c3 then thr.up_scale = v3; mr_save_user_cfg() end
            local c4, v4 = imgui.drag_float(
                "  Throw vel smooth (0-1)##ammo_tsm", tonumber(thr.vel_smooth) or 0.35, 0.01, 0.05, 1.0, "%.2f")
            if c4 then thr.vel_smooth = v4; mr_save_user_cfg() end
            imgui.text_colored("Holster grab + chamber extract both use LH controller velocity", 0xFFAAAAAA)
        end
    end

    imgui.text(string.format(
        "state=%s seated=%s dropped=%s active=%s joint=%s",
        tostring(MR.ammo_drop.state),
        tostring(MR.ammo_drop.ammo_seated),
        tostring(MR.ammo_drop.mag_is_dropped or MR.ammo_drop.ammo_dropped),
        tostring(MR.ammo_drop.active_weapon_id or MR.ammo_drop.weapon_name),
        tostring(MR.ammo_drop.ammo_joint_name)))
    do
        local wp = mr_resolve_edit_weapon_name()
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg) or nil
        local allow, why = false, "no gun"
        if wg then allow, why = ammo_joint.allows(wg) end
        imgui.text(string.format(
            "drop allow=%s (%s) resolved=%s",
            tostring(allow), tostring(why),
            tostring(ammo_joint.get_name(wp))))
    end
    imgui.text(string.format(
        "left hand=%s holster zone=%s grab=%s holster_mod=%s",
        tostring(_G.__vr_ammo_in_left_hand == true),
        tostring(_G.__vr_in_ammo_holster_zone == true),
        tostring(MR.ammo_drop.holster_grab_enabled == true),
        tostring(ammo_holster ~= nil)))
    if ammo_holster and ammo_holster.status then
        local hs = nil
        pcall(function() hs = ammo_holster.status() end)
        if type(hs) == "table" then
            imgui.text(string.format(
                "holster last=%s denial=%s v=(%.2f,%.2f,%.2f)",
                tostring(hs.last_reason or ""),
                tostring(hs.last_denial or ""),
                tonumber(hs.vx) or 0.0,
                tonumber(hs.vy) or 0.0,
                tonumber(hs.vz) or 0.0))
        end
    end
    imgui.text(string.format(
        "B live=%s edges=%d vrmod=%s",
        tostring(MR.ammo_drop.b_down),
        MR.ammo_drop.edge_count or 0,
        tostring(vrmod ~= nil)))
    local f = MR.ammo_drop.fall
    imgui.text(string.format(
        "timed fall active=%s get=%s set=%s t=%.2f",
        tostring(f.active), tostring(f.has_get_pos),
        tostring(f.has_set_pos), tonumber(f.last_t) or 0.0))

    ammo_drop_refresh_physics_status()
    local ps = MR.ammo_drop.physics_status
    if type(ps) == "table" then
        imgui.text(string.format(
            "phys state=%s ready=%s bounces=%d age=%.2f",
            tostring(ps.state), tostring(ps.ready),
            tonumber(ps.bounce_count) or 0,
            tonumber(ps.age) or 0.0))
        imgui.text(string.format(
            "floor layer=%s dist=%.3f ny=%.2f hits=%d fails=%d",
            tostring(ps.floor_layer ~= "" and ps.floor_layer or "?"),
            tonumber(ps.floor_dist) or -1.0,
            tonumber(ps.floor_ny) or 0.0,
            tonumber(ps.cast_hits) or 0,
            tonumber(ps.cast_fails) or 0))
        imgui.text(string.format(
            "speed=%.3f ang=%.3f tilt=%.2f rest=%s",
            tonumber(ps.speed) or 0.0,
            tonumber(ps.ang_speed) or 0.0,
            tonumber(ps.release_tilt) or 0.0,
            ps.rest_reason ~= "" and tostring(ps.rest_reason) or "-"))
    end
    if MR.ammo_drop.physics_fallback ~= "" then
        imgui.text("physics fallback: " .. MR.ammo_drop.physics_fallback)
    end

    if imgui.tree_node("Physics tuning##mr_phys") then
        local P = MR.ammo_drop.physics
        local c, v
        c, v = imgui.drag_float("Gravity", P.gravity or 9.81, 0.05, 1.0, 20.0)
        if c and type(v) == "number" then P.gravity = v end
        c, v = imgui.drag_float("Restitution", P.restitution or 0.28, 0.01, 0.0, 0.8)
        if c and type(v) == "number" then P.restitution = v end
        c, v = imgui.drag_float("Friction", P.friction or 0.42, 0.01, 0.0, 0.95)
        if c and type(v) == "number" then P.friction = v end
        c, v = imgui.drag_float("Clearance (m)", P.clearance or 0.025, 0.001, 0.005, 0.08)
        if c and type(v) == "number" then P.clearance = v end
        c, v = imgui.drag_float("Release lateral", P.release_lateral or 0.18, 0.01, 0.0, 1.0)
        if c and type(v) == "number" then P.release_lateral = v end
        c, v = imgui.drag_float("Release spin", P.release_spin or 4.5, 0.1, 0.0, 20.0)
        if c and type(v) == "number" then P.release_spin = v end
        c, v = imgui.drag_float("Upright spin", P.upright_spin or 0.35, 0.05, 0.0, 4.0)
        if c and type(v) == "number" then P.upright_spin = v end
        c, v = imgui.drag_float("Impact tumble", P.impact_tumble or 1.15, 0.05, 0.0, 4.0)
        if c and type(v) == "number" then P.impact_tumble = v end
        c, v = imgui.drag_float("Surface align", P.surface_align or 8.0, 0.25, 0.0, 20.0)
        if c and type(v) == "number" then P.surface_align = v end
        c, v = imgui.drag_float("Rest flatness", P.rest_flatness or 0.96, 0.01, 0.0, 1.0)
        if c and type(v) == "number" then P.rest_flatness = v end
        c, v = imgui.drag_float("Settle lin speed", P.settle_lin or 0.12, 0.01, 0.02, 1.0)
        if c and type(v) == "number" then P.settle_lin = v end
        c, v = imgui.drag_float("Max lifetime (s)", P.max_lifetime or 4.5, 0.1, 1.0, 12.0)
        if c and type(v) == "number" then P.max_lifetime = v end
        if imgui.button("Apply physics tuning") then
            ammo_drop_sync_physics_cfg()
                end
        imgui.tree_pop()
    end

    if imgui.button("Force drop now (test)") then
        trigger_ammo_drop(true)
    end
    if MR.ammo_drop.last_result ~= "" then
        imgui.text("Last drop: " .. MR.ammo_drop.last_result)
    end
end

local function draw_ui_weapon_cfg(wp)
    if not wp then
        imgui.text("Equip a weapon to edit configuration.")
        return
    end
    local cfg = MR.wcfg.ensure(wp)
    if not cfg then return end

    local function toggle(label, key, help)
        local c, v = imgui.checkbox(label, cfg[key] == true)
        if c then
            MR.wcfg.set(wp, key, v)
            mr_save_user_cfg()
            if key == "needs_rack" or key == "needs_pump" then
                pcall(mr_save_reload_json)
            end
        end
        if help then
            imgui.text_colored(help, 0xFFAAAAAA)
        end
    end

    imgui.text("Weapon configuration")
    toggle("Ammo-type VR##wcfg_atype", "ammo_type_vr",
        "Restore magwell + clear rack on native ammo-type change")
    toggle("Mag reload##wcfg_mag", "mag_reload",
        "VR magazine drop / insert / holster grab for this weapon")
    if cfg.mag_reload == true then
        toggle("  Insert arm follow##wcfg_ins_arm", "insert_arm_follow",
            "LH IK + ammo pose ride the mag joint during insert (uses grab-hold offset)")
    end
    toggle("Needs rack##wcfg_rack", "needs_rack",
        "Slide rack after empty / empty insert; OK with open chamber + force extract (exclusive with pump)")
    toggle("Needs pump##wcfg_pump", "needs_pump",
        "Manual pump fire-block + native AimShoot/SFX suppress")
    toggle("Open chamber / cylinder##wcfg_chamber", "open_chamber",
        "B toggles open/close joint pose; disables mag B-drop (compatible with needs_rack / pump)")
    toggle("Suppress twohand grip on reload B##wcfg_2h", "suppress_twohand_grip",
        "Free LH IK after B chamber-open / mag-drop until rack done or non-pending insert")
    if cfg.suppress_twohand_grip == true then
        local c_fe, v_fe = imgui.checkbox(
            "  Force extract (pull while gripping)##wcfg_force_ext",
            cfg.force_extract == true)
        if c_fe then
            MR.wcfg.set(wp, "force_extract", v_fe == true)
            mr_save_user_cfg()
        end
        imgui.text_colored(
            "Optional: grip near open chamber and pull to extract (requires Manual ammo change)",
            0xFFAAAAAA)
    end
    toggle("Shells/bullet insertion##wcfg_shells", "shells_insertion",
        "Holster-grab ammo → dock insert; mutually exclusive with Mag reload")
    if cfg.shells_insertion == true then
        local per = MR.wcfg.shells_per_insert(wp)
        local idx = 1
        if per == 2 then
            idx = 2
        elseif per == 0 then
            idx = 3
        end
        local c_per, new_idx = imgui.combo(
            "Shells per insert##wcfg_shells_n", idx,
            { "1 shell", "2 shells", "Fill to max (inventory)" })
        if c_per and type(new_idx) == "number" then
            local want = 1
            if new_idx == 2 then
                want = 2
            elseif new_idx == 3 then
                want = 0
            end
            MR.wcfg.set_shells_per_insert(wp, want)
            mr_save_user_cfg()
        end
        if per == 0 then
            imgui.text_colored(
                "One dock fills free capacity from reserve (mag-style)",
                0xFFAAAAAA)
        else
            imgui.text("VR: grip ammo holster → dock into weapon → grab again to continue")
        end
        local c_exit, v_exit = imgui.checkbox(
            "  Insert to mag exit pose (stops at magazine well)##wcfg_shells_exit",
            MR.wcfg.shells_insert_to_exit(wp) == true)
        if c_exit then
            MR.wcfg.ensure(wp).shells_insert_to_exit = v_exit
            mr_save_user_cfg()
        end
        local c_sia, v_sia = imgui.checkbox(
            "  Shell/Bullet Insert Left Arm Anim##wcfg_shell_iaf",
            MR.wcfg.enable_shell_insert_anim_on(wp) == true)
        if c_sia then
            MR.wcfg.ensure(wp).enable_shell_insert_anim = v_sia == true
            mr_save_user_cfg()
        end
        imgui.text_colored(
            "LH IK follows ammo joint into loading gate (uses insert hold offsets)",
            0xFFAAAAAA)
        local mac_on = cfg.open_chamber == true
        local c_mac, v_mac = imgui.checkbox(
            "  Manual ammo change (extract spent → holster insert)##wcfg_mac",
            cfg.manual_ammo_change == true and mac_on)
        if c_mac then
            if v_mac and not mac_on then
                MR.wcfg.set(wp, "open_chamber", true)
            end
            MR.wcfg.set(wp, "manual_ammo_change", v_mac == true)
            mr_save_user_cfg()
        end
        if mac_on then
            imgui.text_colored(
                "Open chamber (B) → LH grip spent at exit → release drop → holster insert → close",
                0xFFAAAAAA)
        else
            imgui.text_colored(
                "Requires Open chamber / cylinder for extract flow",
                0xFF8888AA)
        end
        local cbv_on = cfg.open_chamber == true
        local c_cbv, v_cbv = imgui.checkbox(
            "  Chamber bullet slots (hide by load / insert to next node)##wcfg_cbv",
            cfg.chamber_bullet_vis == true and cbv_on)
        if c_cbv then
            if v_cbv and not cbv_on then
                MR.wcfg.set(wp, "open_chamber", true)
            end
            MR.wcfg.set(wp, "chamber_bullet_vis", v_cbv == true)
            mr_save_user_cfg()
        end
        if cbv_on then
            imgui.text_colored(
                "Mutually exclusive with Manual ammo change. Bind ordered slot joints below.",
                0xFFAAAAAA)
        else
            imgui.text_colored(
                "Requires Open chamber / cylinder",
                0xFF8888AA)
        end
    end
    if cfg.open_chamber == true and MR._chamber and MR._chamber.draw_ui then
        imgui.separator()
        imgui.text("Chamber / cylinder open-close")
        if reload_support.wp_copy and reload_support.wp_copy.draw_row then
            pcall(function() reload_support.wp_copy.draw_row("chamber") end)
        end
        local ok_ch, err_ch = pcall(function() MR._chamber.draw_ui(wp) end)
        if not ok_ch then
            imgui.text_colored("Chamber UI error:", 0xFF4040FF)
            imgui.text(tostring(err_ch))
        end
    end
    if cfg.chamber_bullet_vis == true and MR._chamber_vis and MR._chamber_vis.draw_ui then
        imgui.separator()
        imgui.text("Chamber bullet slot joints")
        if reload_support.wp_copy and reload_support.wp_copy.draw_row then
            pcall(function() reload_support.wp_copy.draw_row("chamber_vis") end)
        end
        local ok_cv, err_cv = pcall(function() MR._chamber_vis.draw_ui(wp) end)
        if not ok_cv then
            imgui.text_colored("Chamber vis UI error:", 0xFF4040FF)
            imgui.text(tostring(err_cv))
        end
    end

    imgui.separator()
    local st = nil
    if MR._pump and MR._pump.status then
        pcall(function() st = MR._pump.status() end)
    end
    imgui.text(string.format(
        "Live: manual=%s | tryReload block=%s | native pump scrub=%s",
        tostring(cfg.manual_reload == true),
        tostring(combat_flag("block_try_reload", wp)),
        tostring(combat_flag("block_native_pump", wp))))
    imgui.text(string.format(
        "needs_pump live=%s | __vr_needs_pump=%s | chamber_open=%s | last=%s",
        tostring(st and st.needs_pump),
        tostring(rawget(_G, "__vr_needs_pump") == true),
        tostring(rawget(_G, "__vr_chamber_open") == true),
        tostring(st and st.last_event or "(none)")))
    if imgui.button("Simulate Pump##wcfg_sim_pump") then
        if MR._pump and MR._pump.complete then
            pcall(MR._pump.complete)
        end
    end
    imgui.same_line()
    if imgui.button("Force Arm Pump##wcfg_arm_pump") then
        if MR._pump and MR._pump.arm then
            pcall(function() MR._pump.arm("force_ui") end)
        end
    end
    imgui.text(string.format("Scrubs: %d | SFX seen: %d",
        MR.scrub_count or 0,
        MR.counters["pump_sfx#seen"] or 0))
end

local function draw_ui_ammo_hold_offset()
    local md = MR.ammo_drop
    local in_hand = md.state == "IN_HAND"
    imgui.text("Ammo in hand — hold offset (left hand local)")
    if in_hand then
        imgui.text_colored("Live: ammo in left hand — sliders apply immediately", 0xFF88FF88)
    else
        imgui.text("Grab ammo from holster to preview hold offset live")
    end
    local hh = ensure_mag_hand_hold_entry()
    local edit_wp = mr_resolve_edit_weapon_name() or "?"
    imgui.text(string.format("Editing: %s / default", tostring(edit_wp)))

    local function live_reapply()
        if not in_hand then return end
        md.hand_hold_local_valid = false
        md.hand_hold_rot_local_valid = false
        local pos, rot = ammo_drop_resolve_hand_pose()
        if pos then
            pcall(function() ammo_drop_apply_hand_pose(pos, rot) end)
        end
        mr_save_reload_json()
    end

    local hox = tonumber(hh.ox) or 0.0
    local hoy = tonumber(hh.oy) or 0.0
    local hoz = tonumber(hh.oz) or 0.0
    local hyaw = tonumber(hh.yaw) or 0.0
    local hpitch = tonumber(hh.pitch) or 0.0
    local hroll = tonumber(hh.roll) or 0.0
    local chx, nhx = imgui.drag_float("Hold offset X##mag_hand_ox", hox, 0.001, -0.25, 0.25, "%.4f")
    if chx then hh.ox = nhx; live_reapply() end
    local chy, nhy = imgui.drag_float("Hold offset Y##mag_hand_oy", hoy, 0.001, -0.25, 0.25, "%.4f")
    if chy then hh.oy = nhy; live_reapply() end
    local chz, nhz = imgui.drag_float("Hold offset Z##mag_hand_oz", hoz, 0.001, -0.25, 0.25, "%.4f")
    if chz then hh.oz = nhz; live_reapply() end
    local chyw, nhyw = imgui.drag_float("Hold yaw (deg)##mag_hand_yaw", hyaw, 0.5, -180.0, 180.0, "%.1f")
    if chyw then hh.yaw = nhyw; live_reapply() end
    local chp, nhp = imgui.drag_float("Hold pitch (deg)##mag_hand_pitch", hpitch, 0.5, -180.0, 180.0, "%.1f")
    if chp then hh.pitch = nhp; live_reapply() end
    local chr, nhr = imgui.drag_float("Hold roll (deg)##mag_hand_roll", hroll, 0.5, -180.0, 180.0, "%.1f")
    if chr then hh.roll = nhr; live_reapply() end

    if imgui.button("Reset hold offset##mag_hand_reset") then
        hh.ox, hh.oy, hh.oz = 0.0, -0.03, 0.05
        hh.yaw, hh.pitch, hh.roll = 0.0, 0.0, 0.0
        live_reapply()
        if not in_hand then mr_save_reload_json() end
    end

    imgui.separator()
    imgui.text("Insert hold offset (optional — insert arm-follow only)")
    imgui.text("Unset = keep ammo hold for the whole insert. Configure per weapon.")
    local edit_wp2 = mr_resolve_edit_weapon_name()
    local has_ins = type(edit_wp2) == "string" and edit_wp2 ~= ""
        and MR._mag_insert_hold_for_wp(edit_wp2) ~= nil
    imgui.text(has_ins and "Status: custom insert hold ON"
        or "Status: using default ammo hold (no insert hold)")
    if imgui.button("Enable / edit insert hold##mag_ins_hold_en") then
        local ih = MR._ensure_mag_insert_hold(edit_wp2)
        if ih then mr_save_reload_json() end
        has_ins = MR._mag_insert_hold_for_wp(edit_wp2) ~= nil
    end
    imgui.same_line()
    if imgui.button("Copy from ammo hold##mag_ins_hold_copy") then
        local ih = MR._ensure_mag_insert_hold(edit_wp2)
        local src = ensure_mag_hand_hold_entry()
        if ih and src then
            ih.ox, ih.oy, ih.oz = src.ox, src.oy, src.oz
            ih.yaw, ih.pitch, ih.roll = src.yaw, src.pitch, src.roll
            mr_save_reload_json()
        end
        has_ins = true
    end
    imgui.same_line()
    if imgui.button("Clear insert hold##mag_ins_hold_clr") then
        MR._clear_mag_insert_hold(edit_wp2)
        rawset(_G, "__vr_iaf_preview_insert", false)
        MR._iaf_preview_insert = false
        mr_save_reload_json()
        has_ins = false
    end

    -- Live preview: hold mag in left hand, scrub blend, tune insert offsets.
    local preview_on = MR._iaf_preview_insert == true
        or rawget(_G, "__vr_iaf_preview_insert") == true
    if not in_hand and preview_on then
        MR._iaf_preview_insert = false
        rawset(_G, "__vr_iaf_preview_insert", false)
        preview_on = false
    end
    local cprev, vprev = imgui.checkbox(
        "Live preview insert hold (ammo in hand)##mag_ins_prev", preview_on)
    if cprev then
        MR._iaf_preview_insert = vprev == true
        rawset(_G, "__vr_iaf_preview_insert", vprev == true)
        if vprev then
            if not has_ins then
                MR._ensure_mag_insert_hold(edit_wp2)
                has_ins = true
            end
            local u0 = tonumber(MR._iaf_preview_u) or 1.0
            MR._iaf_preview_u = u0
            rawset(_G, "__vr_iaf_insert_u", u0)
        else
            if md.state ~= "INSERTING" then
                rawset(_G, "__vr_iaf_insert_u", nil)
            end
        end
        live_reapply()
    end
    if preview_on then
        if in_hand then
            imgui.text_colored(
                "Preview ON — drag blend + insert offsets; mag follows live",
                0xFF88FF88)
        else
            imgui.text_colored("Grab ammo from holster to preview live", 0xFF8888FF)
        end
        local pu = tonumber(MR._iaf_preview_u) or 1.0
        local cpu, npu = imgui.drag_float(
            "Preview blend (0=ammo hold, 1=insert)##mag_ins_prev_u",
            pu, 0.01, 0.0, 1.0, "%.2f")
        if cpu then
            MR._iaf_preview_u = npu
            rawset(_G, "__vr_iaf_insert_u", npu)
            live_reapply()
        elseif in_hand then
            rawset(_G, "__vr_iaf_insert_u", pu)
        end
        imgui.text("Tip: Left hand pose → Ammo insert + Preview for fingers.")
    end

    if has_ins then
        local ih = MR._mag_insert_hold_for_wp(edit_wp2) or MR._ensure_mag_insert_hold(edit_wp2)
        if ih then
            local function live_ih()
                mr_save_reload_json()
                if preview_on or in_hand then
                    live_reapply()
                end
            end
            local iox = tonumber(ih.ox) or 0.0
            local ioy = tonumber(ih.oy) or 0.0
            local ioz = tonumber(ih.oz) or 0.0
            local iyaw = tonumber(ih.yaw) or 0.0
            local ipitch = tonumber(ih.pitch) or 0.0
            local iroll = tonumber(ih.roll) or 0.0
            local cix, nix = imgui.drag_float("Insert hold X##mag_ins_ox", iox, 0.001, -0.25, 0.25, "%.4f")
            if cix then ih.ox = nix; live_ih() end
            local ciy, niy = imgui.drag_float("Insert hold Y##mag_ins_oy", ioy, 0.001, -0.25, 0.25, "%.4f")
            if ciy then ih.oy = niy; live_ih() end
            local ciz, niz = imgui.drag_float("Insert hold Z##mag_ins_oz", ioz, 0.001, -0.25, 0.25, "%.4f")
            if ciz then ih.oz = niz; live_ih() end
            local ciyw, niyw = imgui.drag_float("Insert hold yaw##mag_ins_yaw", iyaw, 0.5, -180.0, 180.0, "%.1f")
            if ciyw then ih.yaw = niyw; live_ih() end
            local cip, nip = imgui.drag_float("Insert hold pitch##mag_ins_pitch", ipitch, 0.5, -180.0, 180.0, "%.1f")
            if cip then ih.pitch = nip; live_ih() end
            local cir, nir = imgui.drag_float("Insert hold roll##mag_ins_roll", iroll, 0.5, -180.0, 180.0, "%.1f")
            if cir then ih.roll = nir; live_ih() end
        end
    end
end

function ammo_joint.draw_ui()
    local md = MR.ammo_drop
    md.ammo_joint_by_wp = md.ammo_joint_by_wp or {}
    if type(md.ammo_joint_default) ~= "string" or md.ammo_joint_default == "" then
        md.ammo_joint_default = "_04"
    end

    imgui.text("Ammo / mag joint (per weapon)")
    imgui.text("Handguns default to _04. Other guns: pick a joint here to enable B-drop.")

    local ui = MR._ammo_joint_ui
    if type(ui) ~= "table" then
        ui = { follow_equipped = true, joint_names = nil, joint_labels = nil, joint_scan_wp = nil }
        MR._ammo_joint_ui = ui
    end

    local cfol, vfol = imgui.checkbox("Follow equipped##ammo_joint_follow", ui.follow_equipped ~= false)
    if cfol then ui.follow_equipped = vfol end

    local equipped = mr_resolve_edit_weapon_name()
    if ui.follow_equipped ~= false and equipped then
        ui.edit_wp = equipped
    end
    if not ui.edit_wp then
        ui.edit_wp = equipped or "default"
    end

    local edit_wp = tostring(ui.edit_wp or "?")
    imgui.text(string.format("Editing: %s", edit_wp))

    local node = md.ammo_joint_by_wp[edit_wp]
    if type(node) ~= "string" then node = "" end
    local cnode, nnode = imgui.input_text("Ammo joint##ammo_joint_name", node)
    if cnode then
        if type(nnode) == "string" and nnode ~= "" then
            md.ammo_joint_by_wp[edit_wp] = nnode
        else
            md.ammo_joint_by_wp[edit_wp] = nil
        end
        md.ammo_joint_name = ammo_joint.get_name(edit_wp)
        mr_save_reload_json()
    end

    local cdef, ndef = imgui.input_text("Default joint##ammo_joint_def", md.ammo_joint_default or "_04")
    if cdef and type(ndef) == "string" and ndef ~= "" then
        md.ammo_joint_default = ndef
        mr_save_reload_json()
    end

    imgui.text("Quick pick")
    local candidates = ammo_joint.COMMON
    local labels = { "(default)" }
    local cur_idx = 1
    local cur = md.ammo_joint_by_wp[edit_wp] or ""
    for i, cand in ipairs(candidates) do
        labels[#labels + 1] = cand
        if cand == cur then cur_idx = i + 1 end
    end
    local cqp, idx = imgui.combo("##ammo_joint_qp", cur_idx, labels)
    if cqp and type(idx) == "number" then
        if idx <= 1 then
            md.ammo_joint_by_wp[edit_wp] = nil
        else
            md.ammo_joint_by_wp[edit_wp] = candidates[idx - 1]
        end
        md.ammo_joint_name = ammo_joint.get_name(edit_wp)
        mr_save_reload_json()
    end

    local pg = get_player_gun()
    local wg = pg and get_weapon_gun_from(pg) or nil
    local go = wg and get_weapon_go_from_gun(wg) or nil
    if go and (ui.joint_scan_wp ~= edit_wp or not ui.joint_names) then
        ui.joint_names = ammo_joint.scan(go)
        ui.joint_labels = { "(scan joints)" }
        for _, nm in ipairs(ui.joint_names) do
            ui.joint_labels[#ui.joint_labels + 1] = nm
        end
        ui.joint_scan_wp = edit_wp
    end
    if ui.joint_labels and #ui.joint_labels > 1 then
        local cscan, sidx = imgui.combo("From weapon joints##ammo_joint_scan", 1, ui.joint_labels)
        if cscan and type(sidx) == "number" and sidx > 1 and ui.joint_names[sidx - 1] then
            md.ammo_joint_by_wp[edit_wp] = ui.joint_names[sidx - 1]
            md.ammo_joint_name = ammo_joint.get_name(edit_wp)
            mr_save_reload_json()
        end
    elseif go then
        imgui.text("(no joints scanned)")
    else
        imgui.text("Equip a weapon to scan joints")
    end

    local live = ammo_joint.get_name(edit_wp)
    local allow_txt = "handgun default"
    if ammo_joint.is_explicit(edit_wp) then
        allow_txt = "explicit"
    elseif equipped and wg and not is_handgun_weapon(wg) then
        allow_txt = "needs joint assignment"
    end
    imgui.text(string.format("Resolved joint=%s (%s)", tostring(live), allow_txt))
    if imgui.button("Clear per-weapon joint##ammo_joint_clear") then
        md.ammo_joint_by_wp[edit_wp] = nil
        md.ammo_joint_name = ammo_joint.get_name(edit_wp)
        mr_save_reload_json()
    end
end

local function draw_ui_mag_exit_pose()
    local md = MR.ammo_drop
    local pv = MR.mag_exit_preview
    if type(pv) ~= "table" then
        pv = {
            active = false,
            until_t = 0.0,
            follow_equipped = true,
            edit_wp = nil,
            status = nil,
        }
        MR.mag_exit_preview = pv
    end

    imgui.text("Mag exit — slide-out end pose (parent local)")
    imgui.text("Same pose is the future insert dock start.")

    local cuse, vuse = imgui.checkbox(
        "Use mag exit pose for slide-out##mag_exit_use",
        MR.use_mag_exit_pose ~= false)
    if cuse then
        MR.use_mag_exit_pose = vuse
        mr_save_reload_json()
    end
    if MR.use_mag_exit_pose == false then
        imgui.text("Off = fixed slide_offset delta")
    end

    local cfol, vfol = imgui.checkbox(
        "Follow equipped weapon##mag_exit_follow",
        pv.follow_equipped ~= false)
    if cfol then pv.follow_equipped = vfol end

    local equipped = mr_resolve_edit_weapon_name()
    if pv.follow_equipped ~= false then
        pv.edit_wp = equipped
    elseif not pv.edit_wp then
        pv.edit_wp = equipped
    end
    local edit_wp = pv.edit_wp or equipped
    imgui.text(string.format("Editing: %s", tostring(edit_wp or "?")))
    imgui.text(string.format("State: %s | Preview: %s",
        tostring(md.state or "?"),
        pv.active == true and "ON" or "off"))

    local entry = ensure_mag_exit_entry(edit_wp)
    local seated = md.state == "SEATED"

    local function live_preview_extend()
        if seated and edit_wp then
            extend_mag_exit_preview(edit_wp)
        end
        mr_save_reload_json()
    end

    local ex = tonumber(entry.x) or 0.0
    local ey = tonumber(entry.y) or -0.08
    local ez = tonumber(entry.z) or 0.0
    local ep = tonumber(entry.pitch) or 0.0
    local eyaw = tonumber(entry.yaw) or 0.0
    local er = tonumber(entry.roll) or 0.0

    local chx, nx = imgui.drag_float("Exit X##mag_exit_x", ex, 0.001, -0.5, 0.5, "%.4f")
    if chx then entry.x = nx; live_preview_extend() end
    local chy, ny = imgui.drag_float("Exit Y##mag_exit_y", ey, 0.001, -0.5, 0.5, "%.4f")
    if chy then entry.y = ny; live_preview_extend() end
    local chz, nz = imgui.drag_float("Exit Z##mag_exit_z", ez, 0.001, -0.5, 0.5, "%.4f")
    if chz then entry.z = nz; live_preview_extend() end
    local chp, np = imgui.drag_float("Exit pitch (deg)##mag_exit_pitch", ep, 0.5, -180.0, 180.0, "%.1f")
    if chp then entry.pitch = np; live_preview_extend() end
    local chyw, nyaw = imgui.drag_float("Exit yaw (deg)##mag_exit_yaw", eyaw, 0.5, -180.0, 180.0, "%.1f")
    if chyw then entry.yaw = nyaw; live_preview_extend() end
    local chr, nr = imgui.drag_float("Exit roll (deg)##mag_exit_roll", er, 0.5, -180.0, 180.0, "%.1f")
    if chr then entry.roll = nr; live_preview_extend() end

    MR.anim = MR.anim or { drop_sec = 0.18, insert_sec = 0.18 }
    local drop_sec = tonumber(MR.anim.drop_sec) or 0.18
    local cds, nds = imgui.drag_float("Slide sec (drop)##mag_exit_drop_sec", drop_sec, 0.01, 0.05, 1.0, "%.2f")
    if cds then
        if nds < 0.01 then nds = 0.01 end
        MR.anim.drop_sec = nds
        md.slide_duration = nds
        mr_save_reload_json()
    end

    local insert_sec = tonumber(MR.anim.insert_sec) or 0.18
    local cis, nis = imgui.drag_float("Insert sec##mag_exit_insert_sec", insert_sec, 0.01, 0.05, 1.0, "%.2f")
    if cis then
        if nis < 0.01 then nis = 0.01 end
        MR.anim.insert_sec = nis
        mr_save_reload_json()
    end

    local cins, vins = imgui.checkbox(
        "Mag insert dock enabled##mag_insert_en",
        MR.mag_insert_enabled ~= false)
    if cins then
        MR.mag_insert_enabled = vins
        mr_save_reload_json()
    end

    local dock_def = tonumber(MR.mag_dock_default) or 0.12
    if dock_def < 0.08 then dock_def = 0.08 end
    local cdd, ndd = imgui.drag_float("Dock dist default##mag_dock_def", dock_def, 0.005, 0.08, 0.6, "%.3f")
    if cdd then
        if ndd < 0.08 then ndd = 0.08 end
        MR.mag_dock_default = ndd
        mr_save_reload_json()
    end
    if edit_wp then
        local dock_wp = ensure_mag_dock_dist(edit_wp)
        if dock_wp < 0.08 then dock_wp = 0.08 end
        local cdw, ndw = imgui.drag_float(
            "Dock dist (this weapon)##mag_dock_wp", dock_wp, 0.005, 0.08, 0.6, "%.3f")
        if cdw then
            if ndw < 0.08 then ndw = 0.08 end
            MR.mag_dock_by_wp[edit_wp] = ndw
            mr_save_reload_json()
        end
    end

    if md.state == "IN_HAND" then
        local d = ammo_drop_get_dock_local_distance()
        local thr = get_mag_dock_dist(md.weapon_name ~= "" and md.weapon_name or edit_wp)
        if d ~= nil then
            local col = (d <= thr) and 0xFF88FF88 or 0xFF88FFFF
            imgui.text_colored(string.format("Dock dist: %.3f / thr %.3f", d, thr), col)
        else
            imgui.text("Dock dist: (unavailable)")
        end
    elseif md.state == "INSERTING" then
        imgui.text_colored("INSERTING — sliding to magwell", 0xFF88FF88)
    end

    local psec = tonumber(MR.mag_exit_preview_sec) or 6.0
    local cps, nps = imgui.drag_float("Preview sec##mag_exit_prev_sec", psec, 0.1, 1.0, 30.0, "%.1f")
    if cps then
        MR.mag_exit_preview_sec = nps
        mr_save_reload_json()
    end

    if imgui.button("Preview mag exit##mag_exit_prev") then
        if not extend_mag_exit_preview(edit_wp) and pv.status then
            -- status set by extend
        end
    end
    imgui.same_line()
    if imgui.button("Stop preview##mag_exit_stop") then
        cancel_mag_exit_preview(true)
        pv.status = nil
    end

    if pv.active == true then
        local left = (pv.until_t or 0.0) - os.clock()
        if left < 0.0 then left = 0.0 end
        imgui.text_colored(string.format("Preview live — %.1fs left", left), 0xFF88FF88)
    elseif not seated then
        imgui.text("SEATED required for live preview (mag must be in gun)")
    end
    if pv.status and pv.status ~= "" then
        imgui.text_colored(tostring(pv.status), 0xFF4040FF)
    end

    if imgui.button("Reset exit to default##mag_exit_reset") then
        local def = MR.mag_exit_default or {}
        entry.x = tonumber(def.x) or 0.0
        entry.y = tonumber(def.y) or -0.08
        entry.z = tonumber(def.z) or 0.0
        entry.pitch = tonumber(def.pitch) or 0.0
        entry.yaw = tonumber(def.yaw) or 0.0
        entry.roll = tonumber(def.roll) or 0.0
        live_preview_extend()
    end
end

local function draw_mr_ui()
    if not imgui.tree_node("Manual Reload") then return end
    local c, v = imgui.checkbox("Enable Manual Reload Mod##mr_en", MR.enabled == true)
    if c then
        MR.enabled = v
        if not v then
            _G.__vr_needs_pump = false
            _G.__vr_chamber_open = false
            if MR._pump and MR._pump.clear then pcall(function() MR._pump.clear("master_off") end) end
            if MR._chamber and MR._chamber.clear then pcall(function() MR._chamber.clear("master_off") end) end
            if MR._chamber_vis and MR._chamber_vis.clear then pcall(function() MR._chamber_vis.clear("master_off") end) end
            if reload_slide and reload_slide.twohand_grip_release then
                pcall(function() reload_slide.twohand_grip_release(nil, "master_off") end)
            end
            MR._iaf_twohand_hold = false
            MR._iaf_pending_twohand = nil
        end
        mr_save_user_cfg()
        mr_save_reload_json()
    end
    MR.haptics = MR.haptics or {}
    c, v = imgui.checkbox("Global Reload Haptics Feedback##mr_hap", MR.haptics.enabled ~= false)
    if c then
        MR.haptics.enabled = v
        mr_save_user_cfg()
        mr_save_reload_json()
    end
    do
        local wp = mr_current_weapon_name() or ""
        if wp ~= "" then
            local disabled = MR.wcfg.manual_on(wp) ~= true
            c, v = imgui.checkbox("Disable Manual Reload (Current Weapon)##mr_wp_off", disabled)
            if c then
                MR.wcfg.set(wp, "manual_reload", v ~= true)
                mr_save_user_cfg()
                mr_save_reload_json()
            end
            local pump_ok = MR.wcfg.pump_on(wp) == true
            if pump_ok then
                local per = MR.wcfg.shells_per_insert(wp)
                local idx = (per == 2) and 2 or 1
                local cc, ni = imgui.combo("Shells Per Insert##mr_spi", idx, { "1:1", "1:2" })
                if cc and type(ni) == "number" then
                    MR.wcfg.set_shells_per_insert(wp, (ni == 2) and 2 or 1)
                    mr_save_user_cfg()
                    mr_save_reload_json()
                end
                local pump_on = MR.wcfg.pump_on(wp) == true
                c, v = imgui.checkbox("Manual Pump##mr_pump", pump_on)
                if c then
                    MR.wcfg.set(wp, "needs_pump", v == true)
                    mr_save_user_cfg()
                    mr_save_reload_json()
                end
            end
        end
    end
    imgui.tree_pop()
end

local function ensure_ui_master()
    _G.__vr_ui_callbacks = _G.__vr_ui_callbacks or {}
    local already = false
    for _, cb in ipairs(_G.__vr_ui_callbacks) do
        if cb and cb.fn == draw_mr_ui then
            already = true
            break
        end
    end
    if not already then
        table.insert(_G.__vr_ui_callbacks, { order = 900, fn = draw_mr_ui })
    end

    if not _G.__vr_ui_master_installed then
        _G.__vr_ui_master_installed = true
        re.on_draw_ui(function()
            if not _G.__vr_ui_callbacks then return end
            table.sort(_G.__vr_ui_callbacks, function(a, b)
                return (a.order or 0) < (b.order or 0)
            end)
            for _, cb in ipairs(_G.__vr_ui_callbacks) do
                if cb.fn then pcall(cb.fn) end
            end
        end)
    end
end

install_hooks()
ensure_ui_master()
mr_load_user_cfg()
mr_load_reload_json()
mr_init_wp_copy()
mr_init_lhp()
mr_init_audio()
mr_init_slide()
mr_init_pump()
mr_init_chamber()
mr_init_chamber_vis()
ammo_drop_sync_physics_cfg()

rawset(_G, "__re7_mr_holster_grab_inline", true)
rawset(_G, "__re7_ammo_drop_publish_globals", function()
    ammo_drop_publish_globals()
end)
rawset(_G, "__re7_ammo_drop_mag_blocks_holster", function()
    return ammo_drop_mag_blocks_weapon_holster() == true
end)
rawset(_G, "__re7_ammo_drop_tick_holster_grab", function(in_zone)
    ammo_drop_tick_holster_grab(in_zone)
end)
rawset(_G, "__re7_ammo_drop_api", {
    is_enabled = function()
        -- Match Backup 7.26: feature flags only (wcfg does not disable grab API).
        local md = MR.ammo_drop
        return md.enabled == true and md.holster_grab_enabled == true
    end,
    get_state = function()
        return MR.ammo_drop.state
    end,
    active_mag_is_dropped = function()
        local md = MR.ammo_drop
        return md.mag_is_dropped == true or md.ammo_dropped == true
            or md.state == "OUT" or md.state == "DROPPING"
            or md.state == "IN_HAND" or md.state == "INSERTING"
    end,
    can_holster_grab = function()
        return ammo_drop_can_grab() == true
    end,
    can_grab = function()
        return ammo_drop_can_grab() == true
    end,
    get_mag_world_pos = function()
        local md = MR.ammo_drop
        if not managed_alive(md.joint) then return nil end
        if drop_physics and drop_physics.is_active and drop_physics.is_active() then
            local ps = md.physics_status
            if type(ps) == "table" and type(ps.px) == "number" then
                return { x = ps.px, y = ps.py, z = ps.pz }
            end
            pcall(function() drop_physics.apply_pose(md.joint) end)
        end
        local pos = select(1, read_joint_world(md.joint))
        return pos
    end,
    can_grab = function()
        return ammo_drop_can_grab() == true
    end,
    grab_to_hand = function()
        return ammo_drop_grab_to_hand() == true
    end,
    release_from_hand = function(vx, vy, vz)
        return ammo_drop_release_from_hand(vx, vy, vz) == true
    end,
    apply_hand_pose = function(pos, rot)
        return ammo_drop_apply_hand_pose(pos, rot) == true
    end,
})

if ammo_holster then
    rawset(_G, "__re7_ammo_holster_mod", ammo_holster)
end
log_info(string.format(
    "ammo holster mod=%s api=%s",
    tostring(ammo_holster ~= nil),
    tostring(rawget(_G, "__re7_ammo_drop_api") ~= nil)))

log_info(string.format(
    "parsed — tryReload + native pump + ammo drop + lhp + slide + shell + chamber (physics=%s lhp=%s slide=%s shell=%s chamber=%s)",
    tostring(drop_physics ~= nil),
    tostring(reload_support.lhp ~= nil),
    tostring(reload_slide ~= nil),
    tostring(MR._shell ~= nil),
    tostring(MR._chamber ~= nil)))

-- True left VR controller in game world (not docked IK hand). Used by pump travel.
-- Assigned on MR (not local) to stay under Lua's 200-local main-chunk limit.
MR.publish_raw_lh_controller = function()
    -- Preserve IK sample separately for any consumer that still wants docked/IK hand.
    pcall(function()
        local fn = rawget(_G, "__re7_holster_get_left_hand_world_pose")
        if type(fn) ~= "function" then return end
        local pos = select(1, fn())
        if pos and type(pos.x) == "number" then
            _G.__vr_lh_ik_pos = { x = pos.x, y = pos.y, z = pos.z }
        end
    end)
    if not vrmod then return end
    local ok_vr = true
    pcall(function()
        if vrmod.is_hmd_active and not vrmod:is_hmd_active() then ok_vr = false end
        if vrmod.is_using_controllers and not vrmod:is_using_controllers() then ok_vr = false end
    end)
    if not ok_vr then return end
    local controllers = nil
    pcall(function() controllers = vrmod:get_controllers() end)
    if not controllers or controllers[1] == nil then return end
    local left_m, hmd_m = nil, nil
    pcall(function()
        left_m = vrmod:get_transform(controllers[1])
        hmd_m = vrmod:get_transform(0)
    end)
    if not left_m or not hmd_m or not left_m[3] or not hmd_m[3] then return end
    local camera = nil
    pcall(function() camera = sdk.get_primary_camera() end)
    if not camera then return end
    local cam_m = nil
    pcall(function() cam_m = camera:call("get_WorldMatrix") end)
    if not cam_m or not cam_m[3] then return end
    local cam_rot = cam_m:to_quat()
    local cam_pos = Vector3f.new(cam_m[3].x, cam_m[3].y, cam_m[3].z)
    pcall(function()
        vrmod:apply_hmd_transform(cam_rot, cam_pos)
    end)
    local hmd_rot = hmd_m:to_quat()
    cam_rot = (cam_rot * hmd_rot:inverse()):normalized()
    local lh_off = Vector3f.new(
        left_m[3].x - hmd_m[3].x,
        left_m[3].y - hmd_m[3].y,
        left_m[3].z - hmd_m[3].z)
    local lh_pos = cam_pos + (cam_rot * lh_off)
    if lh_pos and type(lh_pos.x) == "number" then
        _G.__vr_raw_lh_pos = { x = lh_pos.x, y = lh_pos.y, z = lh_pos.z }
    end
    pcall(function()
        local lq = left_m:to_quat()
        if not lq then return end
        local rq = (cam_rot * (hmd_rot:inverse() * lq)):normalized()
        if rq and (type(rq.w) == "number" or type(rq.x) == "number") then
            _G.__vr_raw_lh_rot = {
                w = rq.w or 1.0,
                x = rq.x or 0.0,
                y = rq.y or 0.0,
                z = rq.z or 0.0,
            }
        end
    end)
end

MR._iaf_release_stall_watchdog = function()
    local releasing = MR._iaf_releasing == true
        or rawget(_G, "__vr_iaf_releasing") == true
    if not releasing then return end
    local now = os.clock()
    local t0 = tonumber(MR._iaf_release_t0)
    local pend_t0 = tonumber(MR._iaf_pending_t0)
    local start = t0 or pend_t0
    if type(start) == "number" and (now - start) > 1.25 then
        pcall(MR._iaf_hard_clear)
    end
end

-- Rising-edge menu/cinematic abort: tear down mid reload UX once, not every paused frame.
MR._ui_gate_abort_mid_ux = function()
    local gate = rawget(_G, "__vr_interaction_gate")
    if type(gate) ~= "table" then return end
    if type(gate.tick) == "function" then
        pcall(gate.tick)
    end
    if type(gate.rising_edge) ~= "function" or gate.rising_edge() ~= true then
        return
    end
    local mid = false
    local md = MR.ammo_drop
    if md then
        if md.state == "IN_HAND" or md.state == "INSERTING" or md.state == "DROPPING" then
            mid = true
        elseif md.fall and md.fall.active == true then
            mid = true
        end
    end
    if rawget(_G, "__vr_slide_rack_active") == true then mid = true end
    if rawget(_G, "__vr_slide_dock_owned_block") == true then mid = true end
    do
        local dock_t = tonumber(rawget(_G, "__vr_slide_hand_dock_target")) or 0
        if dock_t > 0.001 then mid = true end
    end
    if rawget(_G, "__vr_chamber_extracted") == true then mid = true end
    if MR._chamber and MR._chamber.is_extract_pull_active then
        local ok_p, pull = pcall(MR._chamber.is_extract_pull_active)
        if ok_p and pull == true then mid = true end
    end
    if not mid then return end
    if MR.reset_mod_session_state then
        pcall(function()
            MR.reset_mod_session_state("ui_cinematic_block", true)
        end)
        return
    end
    pcall(function() ammo_drop_reset_session("ui_cinematic_block") end)
    if reload_slide and reload_slide.clear_dock then
        pcall(function() reload_slide.clear_dock("ui_cinematic_block") end)
    end
    if MR._chamber then
        if MR._chamber.clear_extract_pull then
            pcall(function() MR._chamber.clear_extract_pull() end)
        end
        if MR._chamber.clear then
            pcall(function() MR._chamber.clear("ui_cinematic_block") end)
        end
    end
end

re.on_frame(function()
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("reload.on_frame") end

    if not MR.hooks_installed then
        install_hooks()
    end
    if MR._session_watch_tick then
        pcall(MR._session_watch_tick)
    end
    if MR._scene_loading == true then
        if _on then _p.finish("reload.on_frame") end
        return
    end
    pcall(function()
        if drop_physics and drop_physics.note_vr_frame then
            drop_physics.note_vr_frame()
        end
    end)
    -- Title / main menu: skip gameplay reload work (stops getComponent spam).
    if not mr_in_gameplay() then
        if _on then _p.finish("reload.on_frame") end
        return
    end
    if not MR.pack_active() then
        if MR._pack_was_active then
            MR._pack_was_active = false
            MR.pump_scrub_until = 0.0
            pcall(function() restore_scrub_touched_layers("pack_off") end)
            if MR._pump and MR._pump.clear then
                pcall(function() MR._pump.clear("pack_off") end)
            end
            if MR._chamber and MR._chamber.clear then
                pcall(function() MR._chamber.clear("pack_off") end)
            end
            if reload_slide and reload_slide.twohand_grip_release then
                pcall(function() reload_slide.twohand_grip_release(nil, "pack_off") end)
            end
            log_info("pack inactive — native reload/pump unblocked")
        end
        if _on then _p.finish("reload.on_frame") end
        return
    end
    MR._pack_was_active = true
    if MR._ui_gate_abort_mid_ux then
        pcall(MR._ui_gate_abort_mid_ux)
    end
    if next(MR.pump_sfx_ids) == nil then
        pcall(refresh_pump_sfx_ids)
    end
    pcall(scrub_post_fire_pump)
    pcall(ammo_drop_on_frame)
    pcall(MR._iaf_tick_suppress_grace)
    pcall(MR._iaf_release_stall_watchdog)
    -- Cache weapon name every frame so LHP capture during ImGui has a key.
    pcall(function()
        local n = mr_get_weapon_go_name_for_lhp()
        if n and n ~= "" then MR._lhp_last_wp = n end
    end)
    audio_manager.update_listener()
    -- Raw LH controller BEFORE slide so pump travel uses same-frame sample.
    pcall(MR.publish_raw_lh_controller)
    -- Slide ext runs before pump sync so pump can read cleared globals.
    if reload_slide and reload_slide.on_frame then
        pcall(reload_slide.on_frame)
    end
    if MR._pump and MR._pump.on_frame then
        MR._pump.on_frame()
    end
    if MR._chamber and MR._chamber.on_frame then
        pcall(MR._chamber.on_frame)
    end
    if _on then _p.finish("reload.on_frame") end
end)

-- Weapon animation overwrites _04; re-apply mag hand/frozen pose on this stack.
-- Keep UM + LU + PR only; _vis_force runs on LateUpdate alone.
local function ammo_drop_hold_pose_entry(tag)
    pcall(function() ammo_drop_hold_pose(tag) end)
end

-- Pulse RELOAD during HID so the game sees a real reload press (not silent reload()).
re.on_application_entry("UpdateHID", function()
    if MR._scene_loading == true then return end
    if not mr_in_gameplay() then return end
    if not MR.pack_active() then return end
    if MR._pulse_native_reload_input then
        pcall(MR._pulse_native_reload_input)
    end
end)

re.on_application_entry("UpdateMotion", function()
    if MR._scene_loading == true then return end
    if not mr_in_gameplay() then return end
    if not MR.pack_active() then return end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("reload.pose_um") end
    ammo_drop_hold_pose_entry("UM")
    if _on then _p.finish("reload.pose_um") end
end)

re.on_application_entry("LateUpdateBehavior", function()
    if MR._scene_loading == true then return end
    if not mr_in_gameplay() then return end
    if not MR.pack_active() then return end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("reload.pose_lu") end
    ammo_drop_hold_pose_entry("LU")
    if reload_support.lhp and reload_support.lhp.on_late_update then
        pcall(reload_support.lhp.on_late_update)
    end
    if reload_slide and reload_slide.on_late_update then
        pcall(reload_slide.on_late_update)
    end
    if MR._chamber and MR._chamber.on_late_update then
        pcall(MR._chamber.on_late_update)
    end
    if MR._chamber_vis and MR._chamber_vis.on_late_update then
        pcall(MR._chamber_vis.on_late_update)
    end
    if _on then _p.finish("reload.pose_lu") end
end)

re.on_application_entry("PrepareRendering", function()
    if MR._scene_loading == true then return end
    if not mr_in_gameplay() then return end
    if not MR.pack_active() then return end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("reload.pose_pr") end
    ammo_drop_hold_pose_entry("PR")
    if reload_support.lhp and reload_support.lhp.on_prepare_rendering then
        pcall(reload_support.lhp.on_prepare_rendering)
    end
    if _on then _p.finish("reload.pose_pr") end
end)

re.on_application_entry("UpdateJointExpression", function()
    if MR._scene_loading == true then return end
    if not mr_in_gameplay() then return end
    if not MR.pack_active() then return end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("reload.pose_uje") end
    if reload_support.lhp and reload_support.lhp.on_joint_expression then
        pcall(reload_support.lhp.on_joint_expression)
    elseif reload_support.lhp and reload_support.lhp.on_prepare_rendering then
        pcall(reload_support.lhp.on_prepare_rendering)
    end
    if reload_slide and reload_slide.on_joint_expression then
        pcall(reload_slide.on_joint_expression)
    end
    if _on then _p.finish("reload.pose_uje") end
end)

-- ---------------------------------------------------------------------------
-- Session / save / checkpoint reload: purge sticky VR reload state and
-- re-sync needs_rack from freshly loaded weapon clip memory.
-- One table local (methods as fields) — do-block locals still count toward
-- the main chunk's 200-local limit.
-- ---------------------------------------------------------------------------
do
    local session = {
        was_loading = false,
        cool_until = 0.0,
        hooks_ok = false,
        need_resync = false,
        resync_deadline = 0.0,
        post_load_until = 0.0,
        last_resync_wp = "",
    }

    function session.read_live_weapon_ammo()
        local live = -1
        local wp = ""
        local pg = get_player_gun()
        local wg = pg and get_weapon_gun_from(pg)
        if wg then
            pcall(function() live = tonumber(wg:call("get_loadNum")) or -1 end)
            local go = get_weapon_go_from_gun(wg)
            if go then
                pcall(function()
                    wp = read_system_string(go:call("get_Name")) or ""
                end)
            end
        end
        if (not wp or wp == "") and MR.ammo_drop then
            wp = tostring(MR.ammo_drop.weapon_name or "")
        end
        return live, wp
    end

    function session.reset_mod_session_state(reason, force)
        local now = os.clock()
        if not force and now < (session.cool_until or 0) then
            return
        end
        session.cool_until = now + 0.75

        local live, wp = session.read_live_weapon_ammo()

        -- Release mag-drop / holster interaction first (no slide wipe yet).
        cancel_mag_exit_preview(false)
        do
            local md = MR.ammo_drop
            md.fall.active = false
            if drop_physics and drop_physics.reset then
                pcall(function() drop_physics.reset(reason or "") end)
            end
            ammo_drop_hand_mesh_despawn("session")
            ammo_drop_restore_visual()
            md.state = "SEATED"
            md.ammo_seated = true
            md.ammo_dropped = false
            md.mag_is_dropped = false
            md.detached = false
            md.joint = nil
            md.weapon_mesh = nil
    md._parts_cache = nil
            md.saved_pos = nil
            md.saved_scale = nil
            md.slide_t0 = 0.0
            md.weapon_name = ""
            md.weapon_addr = 0
            md.active_weapon_id = ""
            md.weapon_states = {}
            md.saved_load = nil
            md.physics_fallback = ""
            md.physics_status = nil
            md.hand_frozen_valid = false
            md.hand_hold_local_valid = false
            md.hand_hold_rot_local_valid = false
            md.lh_joint = nil
            md.lh_joint_name = ""
            md.last_result = tostring(reason or "session reset")
            if ammo_holster and ammo_holster.reset then
                pcall(function() ammo_holster.reset(reason or "") end)
            end
            ammo_drop_clear_globals()
        end

        if reload_slide and reload_slide.reset_mod_session_state then
            pcall(function()
                reload_slide.reset_mod_session_state(reason, live, wp)
            end)
        elseif reload_slide and reload_slide.clear_dock then
            pcall(function() reload_slide.clear_dock("full_reset") end)
        end

        if MR._chamber and MR._chamber.clear then
            pcall(function() MR._chamber.clear(reason or "session") end)
        end
        if MR._chamber_vis and MR._chamber_vis.clear then
            pcall(function() MR._chamber_vis.clear(reason or "session") end)
        end

        -- Clear pump fire-block across save/scene loads so empty-tube sticky
        -- state cannot survive into the next session (script_reset equivalent).
        if MR._pump and MR._pump.clear then
            pcall(function() MR._pump.clear(reason or "session") end)
        end

        if type(live) ~= "number" or live < 0 then
            -- Weapon not ready yet (common mid-load); retry briefly.
            session.need_resync = true
            session.resync_deadline = now + 3.0
        else
            session.need_resync = false
        end
        -- After a load, re-sync once more when the equipped weapon changes
        -- (load often ends on a different gun than the empty pump shotgun).
        session.post_load_until = now + 6.0
        session.last_resync_wp = tostring(wp or "")
    end

    function session.watch_tick()
        local now = os.clock()
        local gm = nil
        pcall(function() gm = sdk.get_managed_singleton("app.GameManager") end)
        local loading = false
        if gm then
            pcall(function()
                loading = gm:call("get_IsSceneLoading") == true
            end)
        end
        if loading and not session.was_loading then
            session._defer_clear_dock = true
            session.need_resync = true
            session.resync_deadline = now + 3.0
        end
        if session.was_loading and not loading then
            if session._defer_clear_dock then
                session._defer_clear_dock = false
                if reload_slide and reload_slide.clear_dock then
                    pcall(function() reload_slide.clear_dock("load_end") end)
                end
            end
            session.reset_mod_session_state("scene_load_end")
        end
        session.was_loading = loading == true
        MR._scene_loading = loading == true
        if loading then
            return
        end

        if session.need_resync then
            if now > (session.resync_deadline or 0) then
                session.need_resync = false
            else
                local live = select(1, session.read_live_weapon_ammo())
                if type(live) == "number" and live >= 0 then
                    session.need_resync = false
                    session.reset_mod_session_state("deferred_resync", true)
                end
            end
        end

        -- Equipped weapon can appear after scene_load_end — re-reset for that gun.
        if now < (session.post_load_until or 0) then
            local live, wp = session.read_live_weapon_ammo()
            local wp_s = tostring(wp or "")
            if wp_s ~= "" and wp_s ~= tostring(session.last_resync_wp or "")
                and type(live) == "number" and live >= 0 then
                session.last_resync_wp = wp_s
                session.reset_mod_session_state("post_load_weapon", true)
            end
        end
    end

    function session.install_hooks()
        if session.hooks_ok then return end
        local td = sdk.find_type_definition("app.GameManager")
        if not td then return end
        local m_end = td:get_method("sceneLoadAllEnd")
        if m_end then
            pcall(function()
                sdk.hook(m_end,
                    function(_args) end,
                    function(retval)
                        pcall(function()
                            session.was_loading = true
                            session.post_load_until = os.clock() + 6.0
                            session.need_resync = true
                            session.resync_deadline = os.clock() + 3.0
                        end)
                        return retval
                    end)
            end)
        end
        local m_init = td:get_method("loadInit")
        if m_init then
            pcall(function()
                sdk.hook(m_init,
                    function(_args)
                        session.was_loading = true
                        MR._scene_loading = true
                        session._defer_clear_dock = true
                    end,
                    function(retval) return retval end)
            end)
        end
        session.hooks_ok = true
    end

    session.install_hooks()

    -- Expose for script_reset / manual calls without adding chunk locals.
    MR.reset_mod_session_state = session.reset_mod_session_state
    MR._session_watch_tick = session.watch_tick
end

re.on_script_reset(function()
    pcall(function() restore_scrub_touched_layers("script_reset") end)
    if MR.reset_mod_session_state then
        pcall(function() MR.reset_mod_session_state("script_reset") end)
    else
        pcall(function() ammo_drop_reset_session("script reset") end)
        if reload_slide and reload_slide.clear_dock then
            pcall(function() reload_slide.clear_dock("full_reset") end)
        end
    end
    MR.generation = MR.generation + 1
    MR.hooks_installed = false
    MR.hook_count = 0
    MR.ammo_tests_armed = false
    MR.ammo_saved_load = nil
    MR.ammo_last_test = ""
    MR.ammo = nil
    MR.ammo_drop.b_prev = false
    MR.ammo_drop.b_down = false
    MR.ammo_drop.chamber_b_latched = false
    MR.ammo_drop.edge_count = 0
    MR.ammo_drop.fall.active = false
    MR.ammo_drop.physics_fallback = ""
    MR.ammo_drop.physics_status = nil
    MR.ammo_drop.last_result = ""
    MR.pump_scrub_until = 0.0
    mr_load_user_cfg()
    mr_load_reload_json()
    reset_counters()
end)

if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
    rawset(_G, "__re7_vr_overlay_bind", {})
end
rawget(_G, "__re7_vr_overlay_bind").reload = {
    push = function(api)
        api.set_bool("reload.enabled", MR.enabled == true, false)
        api.set_bool("reload.haptics", (MR.haptics and MR.haptics.enabled) ~= false, false)
        do
            local wp = mr_current_weapon_name() or ""
            local has_wp = wp ~= ""
            local pump_ok = has_wp and MR.wcfg.pump_on(wp) == true
            local manual_on = has_wp and MR.wcfg.manual_on(wp) == true
            api.set_bool("reload.weapon_disabled", has_wp and manual_on ~= true, false)
            api.set_bool("reload.weapon_ok", has_wp == true, false)
            api.set_bool("reload.pump_ok", pump_ok == true, false)
            api.set_bool("reload.shells_ok", pump_ok == true, false)
            api.set_bool("reload.needs_pump", pump_ok and MR.wcfg.pump_on(wp) == true, false)
            local per = 1.0
            if pump_ok then
                local n = MR.wcfg.shells_per_insert(wp)
                if n == 2 then per = 2.0 end
            end
            api.set_float("reload.shells_per", per, 1.0, 2.0, false)
        end
    end,
    pull = function(api)
        MR.enabled = api.get_bool("reload.enabled", MR.enabled == true)
        MR.haptics = MR.haptics or {}
        MR.haptics.enabled = api.get_bool("reload.haptics", MR.haptics.enabled ~= false)
        do
            local wp = mr_current_weapon_name() or ""
            if wp ~= "" then
                local disabled = api.get_bool("reload.weapon_disabled", false)
                MR.wcfg.set(wp, "manual_reload", disabled ~= true)
                if api.get_bool("reload.pump_ok", false) then
                    local pump = api.get_bool("reload.needs_pump", true)
                    MR.wcfg.set(wp, "needs_pump", pump == true)
                    if pump == true then
                        local per = api.get_float("reload.shells_per", 1.0)
                        MR.wcfg.set_shells_per_insert(wp, (per >= 1.5) and 2 or 1)
                    end
                end
            end
        end
        mr_save_user_cfg()
        mr_save_reload_json()
    end,
}

return {}
