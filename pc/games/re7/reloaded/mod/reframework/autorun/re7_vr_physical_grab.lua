-- RE7 VR physical grab.
-- Scans world pickables, tracks hand proximity, and holds the real item
-- GameObject to a hand while grip is held. Release in the upper-body zone
-- simulates confirm (A) for native pickup.
-- Does not modify holster / reload / IK scripts.
--
-- Deferred init: autorun may load before VR runtime sets re8vr / vrmod.

if reframework:get_game_name() ~= "re7" then
    return {}
end

local GRAB_CFG_PATH = "re7_vr/re7_vr_physical_grab.json"

local grab = {
    cfg = {
        enabled = true,
        grab_radius = 0.45,
        -- Vertical allowance for standing grabs (cylinder reach with grab_radius).
        grab_reach_y = 0.90,
        palm_aim_min = 0.35,
        -- Hand must extend toward the item (not tucked near the torso).
        arm_reach_min = 0.32,
        arm_reach_closer = 0.10,
        -- Softer along-body projection when reaching down to floor/low items.
        arm_reach_floor_min = 0.16,
        -- When native A prompt is gone (moved items), allow cylinder proximity grab.
        prox_fallback = true,
        -- Soft continuous haptic when empty hand is in reach of a floor item.
        grab_haptic_enabled = true,
        grab_haptic_duration = 0.15,
        grab_haptic_frequency = 59.0,
        grab_haptic_amplitude = 0.05,
        grab_haptic_frames = 3,
        grab_haptic_interval_s = 0.12,
        scan_interval_s = 0.35,
        max_items = 64,
        list_show_n = 12,
        prefer_items_only = true,
        filter_player_body = true,
        grip_axis_on = 0.65,
        grip_release_debounce_s = 0.03,
        depth_always_on_top = true,
        palm_attach = true,
        attach_body_hand = true,
        grab_lerp_s = 0.18,
        fall_on_release = true,
        -- Play native get-item SE (same as A / inventory insert) on first floor bounce.
        fall_getitem_sfx = true,
        throw_vel_scale = 0.58,
        throw_max_speed = 4.0,
        throw_up_scale = 0.82,
        throw_vel_smooth = 0.35,
        hold_off_right = 0.0,
        hold_off_up = 0.0,
        hold_off_forward = 0.04,
        hold_yaw = 0.0,
        hold_pitch = 0.0,
        hold_roll = 0.0,
        finger_pose_enabled = true,
        finger_blend_sec = 0.12,
        -- Match hand-gestures L/R mirror axis flips.
        finger_mirror_negate_x = false,
        finger_mirror_negate_y = true,
        finger_mirror_negate_z = true,
        -- Hold-offset Lâ†’R (LH-canonical store). Defaults match prior right/yaw flip.
        hold_mirror_negate_right = true,
        hold_mirror_negate_up = false,
        hold_mirror_negate_forward = false,
        hold_mirror_negate_yaw = true,
        hold_mirror_negate_pitch = true,
        hold_mirror_negate_roll = false,
        -- Upper-body inventory pocket (release grip while in zone â†’ confirm A).
        pocket_enabled = true,
        pocket_trigger_m = 0.22,
        pocket_release_m = 0.30,
        pocket_off_right = 0.0,
        pocket_off_up = 0.0,
        pocket_off_forward = 0.05,
        pocket_haptic_enabled = true,
        pocket_haptic_duration = 0.15,
        pocket_haptic_frequency = 59.0,
        pocket_haptic_amplitude = 0.05,
        pocket_haptic_frames = 3,
        -- Grab rules
        block_rh_when_weapon = true,
        -- While one hand holds an item, the other cannot proximity-grab.
        block_other_hand_when_holding = true,
        -- Holster / flashlight / medicine / ammo zones beat world-item grab.
        holster_priority_over_grab = true,
        -- Block VR grab/inspect until native IsEnable / IsInteractOk permit (coin tins, picture locks, etc.).
        require_native_unlock = true,
        -- Custom grab clip via REAudio (reframework/data/custom_sfx/grab/).
        grab_sfx_enabled = true,
        grab_sfx_file = "",
        grab_sfx_volume = 1.0,
        grab_sfx_spatial = true,
        name_blacklist = { "ethan", "leg", "player", "pl_", "body" },
    },
    -- Per ItemDataID pose (LH-canonical). RH gets auto-mirrored at apply time.
    -- item_poses[id] = { pose = {right,up,forward,yaw,pitch,roll} }
    item_poses = {},
    -- Per ItemDataID finger poses (LH-canonical pl0000 bones). RH applies mirrored.
    -- item_finger_poses[id] = { apply_enabled=true, pose={bone={x,y,z}}, emv={} }
    item_finger_poses = {},
    finger_blend = {
        lh = 0.0,
        rh = 0.0,
        last_t = 0.0,
    },
    clipboard = nil,
    finger_clipboard = nil,
    -- Unified transfer clipboard: hold / fingers / all.
    -- { kind="hold"|"fingers"|"all", from_id=, hold_pose=, fingers={apply_enabled,pose,emv} }
    item_clipboard = nil,
    ui = {
        edit_item_id = "",
        last_save_status = "",
        finger_status = "",
        finger_last_n = 0,
        transfer_status = "",
        pocket_status = "",
    },
    pocket = {
        lh = { in_zone = false, was_in_zone = false, haptic_pending_frames = 0, dist = -1.0, joint = "" },
        rh = { in_zone = false, was_in_zone = false, haptic_pending_frames = 0, dist = -1.0, joint = "" },
        zone_pos = nil,
        zone_src = "none",
        pending_despawn = nil,
        despawn_ban = {},
        banned_interact_addr = {},
    },
    hands = {
        lh_pos = nil,
        rh_pos = nil,
        lh_rot = nil,
        rh_rot = nil,
        lh_src = "none",
        rh_src = "none",
        lh_attach_src = "none",
        rh_attach_src = "none",
        lh_prev_pos = nil,
        rh_prev_pos = nil,
        lh_vel = nil,
        rh_vel = nil,
        last_t = 0,
    },
    -- Independent fall sims (from re7_vr_drop_physics.create).
    fall_phys = {
        lh = nil,
        rh = nil,
    },
    fall = {
        lh = { active = false, drive_tf = nil, drive_go = nil, go = nil, tf = nil, mesh = nil,
               interact = nil, interact_was_enabled = nil, mesh_ignore_before = nil,
               item = nil, item_id = nil, visual_src = "", key = nil, name = "",
               state = "", last_err = "", floor_se_played = false },
        rh = { active = false, drive_tf = nil, drive_go = nil, go = nil, tf = nil, mesh = nil,
               interact = nil, interact_was_enabled = nil, mesh_ignore_before = nil,
               item = nil, item_id = nil, visual_src = "", key = nil, name = "",
               state = "", last_err = "", floor_se_played = false },
    },
    scan = {
        items = {},
        count = 0,
        last_scan_t = 0,
        last_error = "",
        source_counts = { interact = 0, scene_item = 0 },
    },
    nearest = {
        lh = nil,
        rh = nil,
        overall = nil,
    },
    prox_haptic = {
        lh = { was_in = false, frames = 0, last_pulse_t = 0.0 },
        rh = { was_in = false, frames = 0, last_pulse_t = 0.0 },
        gate_ok = false,
        gate_t = 0.0,
    },
    -- Fail-closed until session watch sees a stable non-loading play state.
    _scene_loading = true,
    _prox_block_until = 1e9,
    input = {
        lh = { down = false, prev = false, pressed = false, released = false, axis = -1, src = "none", up_since = 0 },
        rh = { down = false, prev = false, pressed = false, released = false, axis = -1, src = "none", up_since = 0 },
    },
    hold = {
        lh = { active = false, go = nil, tf = nil, drive_go = nil, drive_tf = nil, mesh = nil,
               visual_src = "", item = nil, name = "", key = nil, interact = nil,
               interact_was_enabled = nil, mesh_ignore_before = nil,
               sticky = false, sticky_drop_armed = false,
               grab_pos = nil, grab_rot = nil, hand_pos0 = nil, hand_rot0 = nil,
               start_pos = nil, start_rot = nil, grab_t0 = 0,
               rel_pos = nil, rel_rot = nil, last_err = "" },
        rh = { active = false, go = nil, tf = nil, drive_go = nil, drive_tf = nil, mesh = nil,
               visual_src = "", item = nil, name = "", key = nil, interact = nil,
               interact_was_enabled = nil, mesh_ignore_before = nil,
               sticky = false, sticky_drop_armed = false,
               grab_pos = nil, grab_rot = nil, hand_pos0 = nil, hand_rot0 = nil,
               start_pos = nil, start_rot = nil, grab_t0 = 0,
               rel_pos = nil, rel_rot = nil, last_err = "" },
    },
    status = "waiting_deps",
    ready = false,
    -- World items we unparented/moved; purged on session/scene reload.
    moved = {},
    -- Temporary drops created by pose spawn.
    spawned = {},
    spawn_ui = {
        source = "itembox", -- "itembox" | "catalog"
        filter = "",
        list = {},
        page = 0,
        page_size = 40,
        catalog_cache = nil, -- plain Lua string array
        catalog_building = false,
        catalog_build_i = 0,
        catalog_build_n = 0,
        catalog_names_obj = nil,
        last_err = "",
        last_spawn = "",
    },
    audio = {
        save_fn = nil,
        can_play_fn = nil,
        last_t = 0.0,
        last_play = { ok = false, reason = "idle", path = "", file = "" },
        file_cache = { t = 0.0, names = nil },
        listen_t = 0,
    },
}

function grab.audio._audio_api()
    for _, name in ipairs({ "re_audio", "my_audio" }) do
        local api = rawget(_G, name)
        if type(api) == "table" and type(api.play_path) == "function" then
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

function grab.audio._glob_rel_paths(pattern)
    if fs == nil or type(fs.glob) ~= "function" then return {} end
    local ok, results = pcall(fs.glob, pattern)
    if not ok or type(results) ~= "table" then return {} end
    local paths = {}
    for _, rel in pairs(results) do
        if type(rel) == "string" and rel ~= "" then
            paths[#paths + 1] = rel:gsub("\\", "/")
        end
    end
    table.sort(paths)
    return paths
end

function grab.audio._list_files()
    local A = grab.audio
    local now = os.clock()
    if A.file_cache.names and (now - A.file_cache.t) < 2.0 then
        return A.file_cache.names
    end
    local names = {}
    local seen = {}
    for _, rel in ipairs(A._glob_rel_paths("custom_sfx[\\\\/].*\\.(ogg|wav)")) do
        local folder, name = rel:match("^custom_sfx/([^/]+)/([^/]+)$")
        if name and (folder == "grab" or folder == "common") then
            local low = name:lower()
            if (low:sub(-4) == ".wav" or low:sub(-4) == ".ogg") and not seen[name] then
                seen[name] = true
                names[#names + 1] = name
            end
        end
    end
    table.sort(names)
    A.file_cache.names = names
    A.file_cache.t = now
    return names
end

function grab.audio._assigned_file()
    local f = grab.cfg and grab.cfg.grab_sfx_file
    if type(f) == "string" then return f end
    return ""
end

function grab.audio._resolve_play_path(filename)
    if type(filename) ~= "string" or filename == "" then return nil end
    filename = filename:gsub("\\", "/")
    if filename:find("/", 1, true) then
        return filename
    end
    return "grab/" .. filename
end

function grab.audio._vec3_from_vrmod(index)
    local vrmod = rawget(_G, "vrmod")
    if vrmod == nil or type(vrmod.get_position) ~= "function" then return nil end
    local ok, v = pcall(vrmod.get_position, vrmod, index)
    if not ok or v == nil then return nil end
    local x, y, z = nil, nil, nil
    pcall(function() x = v.x; y = v.y; z = v.z end)
    if type(x) == "number" then
        return { x = x, y = y or 0, z = z or 0 }
    end
    return nil
end

function grab.audio._mark_dirty()
    local fn = grab.audio.save_fn
    if type(fn) == "function" then
        pcall(fn)
    end
end

function grab.audio.init(deps)
    if type(deps) ~= "table" then return end
    if type(deps.save) == "function" then grab.audio.save_fn = deps.save end
    if type(deps.can_play) == "function" then grab.audio.can_play_fn = deps.can_play end
end

function grab.audio.update_listener()
    local cfg = grab.cfg
    if not cfg or cfg.grab_sfx_enabled == false then return end
    if cfg.grab_sfx_spatial == false then return end
    local api = grab.audio._audio_api()
    if api == nil or type(api.set_listener) ~= "function" then return end
    local now = os.clock()
    if (now - (grab.audio.listen_t or 0)) < 0.10 then return end
    grab.audio.listen_t = now
    local hmd = grab.audio._vec3_from_vrmod(0)
    if hmd == nil then return end
    pcall(api.set_listener, {
        pos = hmd,
        forward = { x = 0.0, y = 0.0, z = 1.0 },
        up = { x = 0.0, y = 1.0, z = 0.0 },
    })
end

function grab.audio.play(hand_key, opts)
    local A = grab.audio
    local cfg = grab.cfg
    if not cfg or cfg.grab_sfx_enabled == false then
        A.last_play = { ok = false, reason = "disabled", path = "", file = "" }
        return false
    end
    local force = type(opts) == "table" and opts.force == true
    if (not force) and type(A.can_play_fn) == "function" then
        local ok_g, allow = pcall(A.can_play_fn)
        if ok_g and allow == false then
            A.last_play = { ok = false, reason = "not_gameplay", path = "", file = "" }
            return false
        end
    end
    local api = A._audio_api()
    if api == nil then
        A.last_play = { ok = false, reason = "no_plugin", path = "", file = "" }
        return false
    end
    local now = os.clock()
    if (now - A.last_t) < 0.12 then
        A.last_play = { ok = false, reason = "debounced", path = "", file = A._assigned_file() }
        return false
    end

    local filename = A._assigned_file()
    if filename == "" then
        local names = A._list_files()
        if #names == 1 then filename = names[1] end
    end
    if filename == "" then
        A.last_play = { ok = false, reason = "no_assignment", path = "", file = "" }
        return false
    end

    local path = A._resolve_play_path(filename)
    local vol = tonumber(cfg.grab_sfx_volume) or 1.0
    if vol < 0.0 then vol = 0.0 elseif vol > 2.0 then vol = 2.0 end
    local play_opts = {
        volume = vol,
        spatial = cfg.grab_sfx_spatial ~= false,
    }
    if play_opts.spatial then
        local idx = (hand_key == "rh") and 2 or 1
        local pos = A._vec3_from_vrmod(idx) or A._vec3_from_vrmod(0)
        if pos ~= nil then play_opts.pos = pos end
    end

    local ok, result = pcall(api.play_path, path, play_opts)
    local played = ok and result == true
    if (not played) and path and path:sub(1, 5) == "grab/" then
        local alt = "common/" .. filename
        ok, result = pcall(api.play_path, alt, play_opts)
        played = ok and result == true
        if played then path = alt end
    end
    A.last_t = now
    A.last_play = {
        ok = played,
        reason = played and "ok" or "api_error",
        path = path or "",
        file = filename,
    }
    return played
end

function grab.audio.draw_ui()
    if not imgui then return end
    local cfg = grab.cfg
    if not cfg then return end
    if not imgui.tree_node("Grab SFX (REAudio)") then return end
    local A = grab.audio

    local plugin_ok = A._audio_api() ~= nil
    if not plugin_ok then
        imgui.text_colored(
            "REAudio not active â€” put REAudio.dll in reframework/plugins/",
            0xFF8888FF)
        imgui.text("Restart the game after copying the DLL.")
    end

    local c_en, v_en = imgui.checkbox("Enabled##grab_sfx_en", cfg.grab_sfx_enabled ~= false)
    if c_en then
        cfg.grab_sfx_enabled = v_en == true
        A._mark_dirty()
    end

    local vol = tonumber(cfg.grab_sfx_volume) or 1.0
    local c_vol, n_vol = imgui.drag_float("Volume##grab_sfx_vol", vol, 0.01, 0.0, 2.0)
    if c_vol then
        cfg.grab_sfx_volume = n_vol
        A._mark_dirty()
    end

    local c_sp, v_sp = imgui.checkbox("Spatial##grab_sfx_sp", cfg.grab_sfx_spatial ~= false)
    if c_sp then
        cfg.grab_sfx_spatial = v_sp == true
        A._mark_dirty()
    end

    imgui.text("Folder: reframework/data/custom_sfx/grab/")
    imgui.text("Same plugin as Reload SFX. One clip for every item grab.")

    local names = A._list_files()
    if A._assigned_file() == "" and #names == 1 then
        cfg.grab_sfx_file = names[1]
        A._mark_dirty()
    end
    local labels = { "(none)" }
    local cur = 1
    local assigned = A._assigned_file()
    for i = 1, #names do
        labels[#labels + 1] = names[i]
        if names[i] == assigned then cur = i + 1 end
    end
    local c_combo, idx = imgui.combo("Sound file##grab_sfx_file", cur, labels)
    if c_combo then
        if type(idx) ~= "number" or idx <= 1 then
            cfg.grab_sfx_file = ""
        else
            cfg.grab_sfx_file = names[idx - 1] or ""
        end
        A._mark_dirty()
    end

    if imgui.button("Refresh files##grab_sfx_ref") then
        A.file_cache.names = nil
        A.file_cache.t = 0
    end
    imgui.same_line()
    if imgui.button("Test play##grab_sfx_test") then
        A.play("rh", { force = true })
    end

    imgui.text(string.format("last: %s  %s  %s",
        tostring(A.last_play.reason),
        tostring(A.last_play.file),
        tostring(A.last_play.path)))
    imgui.text(string.format("files found: %d", #names))
    if #names == 0 then
        imgui.text("No WAV/OGG found yet. Add one under custom_sfx/grab/")
    end
    imgui.tree_pop()
end

local drop_physics = nil
pcall(function() drop_physics = require("re7_vr_drop_physics") end)

local grab_poser = nil
pcall(function() grab_poser = require("re7_vr_hand_poser") end)

local function grab_safe_call(obj, method, ...)
    if not obj then return nil end
    local ok, val = pcall(function(...)
        return obj:call(method, ...)
    end, ...)
    if ok then return val end
    return nil
end

local function grab_get_player_tf_for_poser()
    local player = nil
    local re8 = nil
    pcall(function() re8 = rawget(_G, "re8vr") end)
    if re8 and re8.player then player = re8.player end
    if not player then
        local om = nil
        pcall(function() om = sdk.get_managed_singleton("app.ObjectManager") end)
        if om then pcall(function() player = om:get_field("PlayerObj") end) end
    end
    if not player then return nil end
    return grab_safe_call(player, "get_Transform")
end

local function grab_collect_tfs_for_poser()
    local holster_list = nil
    pcall(function()
        local fn = rawget(_G, "__re7_holster_collect_transforms")
        if type(fn) == "function" then holster_list = fn() end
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
    add(grab_get_player_tf_for_poser(), "player")
    local re8 = nil
    pcall(function() re8 = rawget(_G, "re8vr") end)
    if re8 and re8.player then
        pcall(function() add(re8.player:call("get_Transform"), "player_go") end)
    end
    return out
end

if grab_poser and grab_poser.init then
    pcall(function()
        grab_poser.init({
            sc = grab_safe_call,
            collect_transforms = grab_collect_tfs_for_poser,
        })
    end)
end

local function ensure_fall_phys(hand_key)
    local fp = grab.fall_phys
    if fp[hand_key] ~= nil then return fp[hand_key] end
    if drop_physics and drop_physics.create then
        local ok, inst = pcall(function() return drop_physics.create() end)
        if ok and inst then
            fp[hand_key] = inst
            return inst
        end
    end
    return nil
end


------------------------------------------------------------
-- Shared helpers
------------------------------------------------------------

local function safe_call(obj, method_name, ...)
    if not obj then return nil end
    local ok, a, b, c = pcall(function(...)
        return obj:call(method_name, ...)
    end, ...)
    if not ok then return nil end
    return a, b, c
end

local function is_vec3(v)
    return v ~= nil and type(v.x) == "number" and type(v.y) == "number" and type(v.z) == "number"
end

local function is_quat(q)
    return q ~= nil and type(q.w) == "number" and type(q.x) == "number"
end

local function matrix_col(m, idx)
    if not m then return nil end
    local c = m[idx]
    if c and type(c.x) == "number" then return c end
    return nil
end

local function vec3_normalize(v)
    if not is_vec3(v) then return nil end
    local len = math.sqrt(v.x * v.x + v.y * v.y + v.z * v.z)
    if len < 1e-6 then return nil end
    return { x = v.x / len, y = v.y / len, z = v.z / len }
end

local function vec3_dist(a, b)
    if not is_vec3(a) or not is_vec3(b) then return nil end
    local dx = a.x - b.x
    local dy = a.y - b.y
    local dz = a.z - b.z
    return math.sqrt(dx * dx + dy * dy + dz * dz)
end

-- Standing-friendly reach: horizontal radius + vertical allowance (cylinder).
-- Returns in_reach, horiz_dist (horiz may be nil). Uses squared compare for reach.
local function hand_item_reach(hand_pos, item_pos, radius, reach_y)
    if not is_vec3(hand_pos) or not is_vec3(item_pos) then return false, nil end
    local r = radius or 0.45
    local ry = reach_y or 0.90
    local dx = hand_pos.x - item_pos.x
    local dy = hand_pos.y - item_pos.y
    local dz = hand_pos.z - item_pos.z
    if dy > ry or dy < -ry then
        return false, math.sqrt(dx * dx + dz * dz)
    end
    local hd2 = dx * dx + dz * dz
    local r2 = r * r
    if hd2 > r2 then
        return false, math.sqrt(hd2)
    end
    return true, math.sqrt(hd2)
end

local function copy_vec3(v)
    if not is_vec3(v) then return nil end
    return { x = v.x, y = v.y, z = v.z }
end

local function copy_quat(q)
    if not is_quat(q) then return nil end
    return { w = q.w, x = q.x or 0.0, y = q.y or 0.0, z = q.z or 0.0 }
end

local function fmt_vec3(v)
    if not is_vec3(v) then return "(nil)" end
    return string.format("%.3f, %.3f, %.3f", v.x, v.y, v.z)
end

local function now_s()
    return os.clock()
end

local function get_re8vr()
    return rawget(_G, "re8vr")
end

local function get_vrmod()
    return rawget(_G, "vrmod")
end

local function managed_alive(obj)
    if not obj then return false end
    local ok, valid = pcall(function()
        if obj.get_Valid then return obj:get_Valid() end
        if obj.call then return obj:call("get_Valid") end
        return true
    end)
    if ok and valid == false then return false end
    local ok2, addr = pcall(function() return obj:get_address() end)
    if ok2 and (addr == nil or addr == 0) then return false end
    return true
end

local function ctrl_idx(side)
    local vrmod = get_vrmod()
    local idx = (side == "left") and 1 or 2
    if not vrmod then return idx end
    pcall(function()
        local controllers = vrmod:get_controllers()
        if side == "left" then
            if controllers and controllers[1] ~= nil then idx = controllers[1] end
        else
            if controllers and controllers[2] ~= nil then idx = controllers[2] end
        end
    end)
    return idx
end

local function get_joystick(side)
    local vrmod = get_vrmod()
    if not vrmod then return nil end
    local j = nil
    pcall(function()
        if side == "left" then
            j = vrmod:get_left_joystick()
        else
            j = vrmod:get_right_joystick()
        end
    end)
    return j
end

local function get_player_transform()
    local re8vr = get_re8vr()
    if re8vr and re8vr.transform then return re8vr.transform end
    if re8vr and re8vr.player then
        return safe_call(re8vr.player, "get_Transform")
    end
    local om = nil
    pcall(function() om = sdk.get_managed_singleton("app.ObjectManager") end)
    if not om then return nil end
    local player = nil
    pcall(function() player = om:get_field("PlayerObj") end)
    if not player then return nil end
    return safe_call(player, "get_Transform")
end

local function get_current_scene()
    local scene = nil
    pcall(function()
        local sm = sdk.get_native_singleton("via.SceneManager")
        local td = sdk.find_type_definition("via.SceneManager")
        if sm and td then
            scene = sdk.call_native_func(sm, td, "get_CurrentScene")
        end
    end)
    return scene
end

local function get_item_manager()
    local im = nil
    pcall(function() im = sdk.get_managed_singleton("app.ItemManager") end)
    return im
end

local function get_player_go()
    if re8vr and re8vr.player then return re8vr.player end
    local om = nil
    pcall(function() om = sdk.get_managed_singleton("app.ObjectManager") end)
    if om then
        local player = nil
        pcall(function() player = om:get_field("PlayerObj") end)
        if player then return player end
    end
    local gm = nil
    pcall(function() gm = sdk.get_managed_singleton("app.GameManager") end)
    if gm then
        local player = nil
        pcall(function() player = gm:call("getPlayer") end)
        if player then return player end
    end
    return nil
end

local function get_player_inventory()
    local player = get_player_go()
    if not player then return nil end
    local inv = nil
    pcall(function()
        local td = sdk.typeof("app.Inventory")
        if td then inv = player:call("getComponent(System.Type)", td) end
    end)
    return inv
end

------------------------------------------------------------
-- Grab rules (extend here).
------------------------------------------------------------

local function get_equip_manager()
    local em = nil
    pcall(function() em = sdk.get_managed_singleton("app.EquipManager") end)
    if em and managed_alive(em) then return em end
    local player = get_player_go()
    if not player then return nil end
    pcall(function()
        local td = sdk.typeof("app.EquipManager")
        if td then em = player:call("getComponent(System.Type)", td) end
    end)
    if em and managed_alive(em) then return em end
    return nil
end

-- True when a real weapon (gun/melee/other) is in the right hand â€” not bare Hand.
local function is_right_weapon_equipped()
    local em = get_equip_manager()
    if em then
        local none = nil
        pcall(function() none = em:call("get_isNoneEquipped") end)
        if none == true then return false end
        local gun, melee, others = nil, nil, nil
        pcall(function() gun = em:call("get_isGunEquipped") end)
        pcall(function() melee = em:call("get_isMeleeEquipped") end)
        pcall(function() others = em:call("get_isOthersEquipped") end)
        if gun == true or melee == true or others == true then return true end
        local w = nil
        pcall(function() w = em:call("get_equipWeaponRight") end)
        if w and managed_alive(w) then return true end
    end
    local re8vr = get_re8vr()
    if re8vr and re8vr.weapon and managed_alive(re8vr.weapon) then
        return true
    end
    return false
end

-- Holster / gesture zones own the grip for that hand (flashlight, mag,
-- medicine, weapon draw, inventory open). Do not steal with item grab.
-- Stored on grab{} to avoid Lua main-chunk 200-local limit.
grab.holster_zone_blocks_grab = function(hand_key)
    if grab.cfg.holster_priority_over_grab == false then return nil end
    if hand_key == "lh" then
        if rawget(_G, "__vr_in_head_flashlight_zone") == true then
            return "flashlight_zone"
        end
        if rawget(_G, "__vr_in_medicine_zone") == true then
            return "medicine_zone"
        end
        if rawget(_G, "__vr_in_ammo_holster_zone") == true then
            return "ammo_holster_zone"
        end
        return nil
    end
    -- Weapon holsters + inventory gesture use the right hand.
    if rawget(_G, "__vr_in_holster_zone") == true then
        return "holster_zone"
    end
    if rawget(_G, "__vr_in_inventory_gesture_zone") == true then
        return "inventory_gesture"
    end
    return nil
end

-- Title / intro / cutscene / menu: do not start holds or grab SFX.
grab.gameplay_blocks_grab = function()
    if grab._scene_loading == true then return "loading" end
    if now_s() < (tonumber(grab._prox_block_until) or 0) then return "post_load" end
    local re8vr = get_re8vr()
    if not re8vr then return "no_re8vr" end
    if re8vr.can_use_hands ~= true then return "no_hands" end
    if re8vr.is_in_cutscene == true then return "cutscene" end
    if re8vr.is_motion_play == true then return "motion_play" end
    if re8vr.is_arm_jacked == true then return "arm_jacked" end
    local player = re8vr.player
    local inv = re8vr.inventory
    if not (player and managed_alive(player) and inv and managed_alive(inv)) then
        return "no_player"
    end
    local cin_fn = rawget(_G, "__vr_is_cinematic_blocking")
    if type(cin_fn) == "function" then
        local ok, v = pcall(cin_fn)
        if ok and v then return "cinematic" end
    end
    local menu_fn = rawget(_G, "__vr_is_menu_blocking")
    if type(menu_fn) == "function" then
        local ok, v = pcall(menu_fn)
        if ok and v then return "menu" end
    else
        return "menu_gate_missing"
    end
    if grab.padlock_ui_active then
        local hit, why = grab.padlock_ui_active()
        if hit then return tostring(why or "padlock_ui") end
    end
    return nil
end

-- Returns a short reason string if this hand may not start a grab, else nil.
grab.blocked_reason = function(hand_key)
    if grab.cfg.enabled == false then
        return "disabled"
    end
    local session = grab.gameplay_blocks_grab()
    if session then return session end
    if hand_key == "rh" and grab.cfg.block_rh_when_weapon ~= false then
        if is_right_weapon_equipped() then
            return "weapon_equipped"
        end
    end
    if grab.cfg.block_other_hand_when_holding ~= false then
        local other = (hand_key == "lh") and grab.hold.rh or grab.hold.lh
        if other and other.active == true then
            return "other_hand_holding"
        end
    end
    local hz = grab.holster_zone_blocks_grab(hand_key)
    if hz then return hz end
    return nil
end

local function get_item_box_data()
    local inv = get_player_inventory()
    if not inv then return nil end
    local box = nil
    pcall(function() box = inv:call("get_ItemBoxData") end)
    if not box then
        pcall(function() box = inv:get_field("<ItemBoxData>k__BackingField") end)
    end
    if not box then
        pcall(function() box = inv:get_field("ItemBoxData") end)
    end
    return box
end


-- Full catalog uses a static Lua ID table (plain strings only).
-- Avoid iterating live ItemManager string lists from Lua.
local CATALOG_ITEM_IDS = {
    "Bar", "ChainSaw", "CircularSaw", "HandAxe", "Knife", "MiaKnife", "Burner", "GrenadeLauncher", "Handgun_Albert",
    "Handgun_Albert_Reward", "Handgun_G17", "Handgun_M19", "Handgun_MPM", "MachineGun", "Magnum", "Shotgun_DB",
    "Shotgun_M37", "BlueBlaster", "HyperBlaster", "RedBlaster", "LiquidBomb", "UnlimitedAmmo", "AcidBulletS",
    "AcidBulletL", "BurnerBullet", "FlameBulletS", "HandgunBullet", "HandgunBulletL", "MachineGunBullet", "MagnumBullet",
    "ShotgunBullet", "EyeDrops", "Herb", "RemedyL", "RemedyM", "AlphaGrass", "BookDefence01", "BookDefence02",
    "Depressant", "Stimulant", "EasyBoots", "Coin", "GoodLuckCoinA", "GoodLuckCoinB", "GoodLuckCoinC",
    "GoodLuckCoinD", "GoodLuckCoinE", "PowerUpCoin01A", "PowerUpCoin01B", "Alcohol", "AlloyClay", "ChemicalL",
    "ChemicalM", "ChemicalS", "Flower", "Gunpowder", "Magnesium", "RepairKit", "MailMia", "MiaDriversLicense",
    "ProposalBookFf", "3CrestKeyA", "3CrestKeyB", "3CrestKeyC", "CabinKey", "CylinderKey", "EntranceHallKey",
    "EthanCarKey", "FloorDoorKey", "LucasCardKey", "LucasCardKey2", "MasterKey", "MorgueKey", "SpareKey",
    "TalismanKey", "WorkroomKey", "TreasureMap01", "TreasureMap02", "TreasureMap03", "Battery", "BrokenHandgun_M19",
    "BrokenShotgun_DB", "BurnerPartsA", "BurnerPartsB", "ChainCutter", "Crank", "DummyAxe", "EvCable", "EvelynRadar1",
    "EvelynRadar2", "EvelynRadar3", "EvelynRadar4", "EvOpener", "Fuse", "FuseCh4", "Lantern", "PendulumClock",
    "SerumComplete", "SerumMaterialA", "SerumMaterialB", "SerumTypeE", "SilhouettePazzlePiece",
    "SilhouettePazzlePieceOldHouse", "Timebomb", "ToyShotgun", "EthanLeg", "HandCutOff", "Balloonbomb", "Candle",
    "Glasses", "ScrewFinger", "Quill", "Valve", "SpringCoil", "SaveTape", "SupplyBoxA", "SupplyBoxOpenedA",
    "SupplyBoxB", "SupplyBoxOpenedB", "SupplyBoxC", "SupplyBoxOpenedC", "FoundFootage000", "FoundFootage010",
    "FoundFootage020", "FoundFootage030", "FoundFootage040", "FoundFootage050",
}

local function managed_list_count(list)
    if not list then return 0 end
    local n = 0
    pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
    if n < 0 then n = 0 end
    if n > 2000 then n = 2000 end
    return n
end

local function managed_list_get(list, index)
    if not list or type(index) ~= "number" then return nil end
    local idx = math.floor(index)
    local v = nil
    pcall(function() v = list:call("get_Item", idx) end)
    return v
end

local function to_plain_string(v)
    local s = nil
    if type(v) == "string" then
        s = v
    elseif v ~= nil then
        pcall(function() s = tostring(v) end)
    end
    if type(s) ~= "string" or s == "" or #s > 128 then return nil end
    if string.sub(s, 1, 4) == "sol." then return nil end
    -- Force a Lua-owned copy (avoid REF managed-string proxies going dangling).
    return s .. ""
end

local function spawn_filter_match(id, filter)
    if type(id) ~= "string" or id == "" then return false end
    if type(filter) ~= "string" or filter == "" then return true end
    local a = string.lower(id)
    local b = string.lower(filter)
    return string.find(a, b, 1, true) ~= nil
end

local function ensure_static_catalog_cache()
    local su = grab.spawn_ui
    if type(su.catalog_cache) == "table" and #su.catalog_cache > 0 then
        return
    end
    local cache = {}
    for i = 1, #CATALOG_ITEM_IDS do
        local id = to_plain_string(CATALOG_ITEM_IDS[i])
        if id then
            cache[#cache + 1] = id
        end
    end
    su.catalog_cache = cache
    su.catalog_building = false
    su.catalog_names_obj = nil
end

-- Kept as no-op so tick call sites stay valid; catalog is static now.
local function step_catalog_cache_build()
end

local function refresh_spawn_list()
    local su = grab.spawn_ui
    su.list = {}
    su.last_err = ""
    su.page = 0
    local filter = su.filter or ""
    local source = su.source or "itembox"
    local out = su.list
    local cap = 1000

    if source == "catalog" then
        ensure_static_catalog_cache()
        local cache = su.catalog_cache or {}
        for i = 1, #cache do
            if #out >= cap then break end
            local id = cache[i]
            if spawn_filter_match(id, filter) then
                out[#out + 1] = { id = id, num = nil }
            end
        end
        return
    end

    local box = get_item_box_data()
    if not box then
        su.last_err = "no_itembox"
        return
    end
    local items = nil
    pcall(function() items = box:call("get_Items") end)
    if not items then
        su.last_err = "no_itembox_items"
        return
    end
    local n = managed_list_count(items)
    for i = 0, n - 1 do
        if #out >= cap then break end
        local param = managed_list_get(items, i)
        if param then
            local id = nil
            local num = 0
            pcall(function() id = param:get_field("ItemDataID") end)
            if id == nil then
                pcall(function() id = param:call("get_ItemDataID") end)
            end
            id = to_plain_string(id)
            pcall(function() num = tonumber(param:get_field("Num")) or 0 end)
            if id and spawn_filter_match(id, filter) then
                out[#out + 1] = { id = id, num = num }
            end
        end
    end
end

local function go_name(go)
    if not go then return "" end
    local name = safe_call(go, "get_Name")
    if type(name) == "string" then return name end
    return ""
end

local function go_key(go)
    if not go then return nil end
    local ok, addr = pcall(function() return go:get_address() end)
    if ok and addr then return tostring(addr) end
    return nil
end

local function read_go_pos(go)
    if not go then return nil, nil end
    local tf = safe_call(go, "get_Transform")
    if not tf then return nil, nil end
    local pos = safe_call(tf, "get_Position")
    if is_vec3(pos) then return copy_vec3(pos), tf end
    return nil, tf
end

local function read_go_rot(tf)
    if not tf then return nil end
    local rot = safe_call(tf, "get_Rotation")
    if is_quat(rot) then return copy_quat(rot) end
    return nil
end

------------------------------------------------------------
-- Quaternion helpers (sticky hold offset)
------------------------------------------------------------

local function quat_rotate_vec(q, vx, vy, vz)
    if not is_quat(q) then return vx, vy, vz end
    local ox, oy, oz = vx, vy, vz
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local world_off = hq * Vector3f.new(vx, vy, vz)
        ox, oy, oz = world_off.x, world_off.y, world_off.z
    end)
    return ox, oy, oz
end

local function quat_inv_rotate_vec(q, vx, vy, vz)
    if not is_quat(q) then return vx, vy, vz end
    local ox, oy, oz = vx, vy, vz
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local inv = hq:conjugate()
        local local_off = inv * Vector3f.new(vx, vy, vz)
        ox, oy, oz = local_off.x, local_off.y, local_off.z
    end)
    return ox, oy, oz
end

local function quat_mul(a, b)
    local out = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    if not is_quat(a) or not is_quat(b) then return out end
    pcall(function()
        local qa = Quaternion.new(a.w or 1.0, a.x or 0.0, a.y or 0.0, a.z or 0.0)
        local qb = Quaternion.new(b.w or 1.0, b.x or 0.0, b.y or 0.0, b.z or 0.0)
        local t = qa * qb
        out = { w = t.w, x = t.x, y = t.y, z = t.z }
    end)
    return out
end

local function quat_inv(q)
    if not is_quat(q) then return { w = 1.0, x = 0.0, y = 0.0, z = 0.0 } end
    local out = { w = q.w, x = -(q.x or 0), y = -(q.y or 0), z = -(q.z or 0) }
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local inv = hq:conjugate()
        out = { w = inv.w, x = inv.x, y = inv.y, z = inv.z }
    end)
    return out
end

local function quat_from_ypr(yaw_deg, pitch_deg, roll_deg)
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

local function to_engine_quat(q)
    if not is_quat(q) then return nil end
    local out = nil
    pcall(function()
        out = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
    end)
    return out or q
end

------------------------------------------------------------
-- Hand world poses (holster IK conventions)
------------------------------------------------------------

local function cam_project_hand(side)
    local vrmod = get_vrmod()
    if not vrmod then return nil end
    local cam = nil
    pcall(function() cam = sdk.get_primary_camera() end)
    local wm = nil
    pcall(function()
        if cam then
            local go = cam:call("get_GameObject")
            local xf = go and go:call("get_Transform")
            if xf then wm = xf:call("get_WorldMatrix") end
        end
    end)
    local ctrl = nil
    local hmd = nil
    pcall(function() ctrl = vrmod:get_position(ctrl_idx(side)) end)
    pcall(function() hmd = vrmod:get_position(0) end)
    if not wm or not is_vec3(ctrl) or not is_vec3(hmd) then return nil end
    local dx, dy, dz = ctrl.x - hmd.x, ctrl.y - hmd.y, ctrl.z - hmd.z
    local r = vec3_normalize(matrix_col(wm, 0))
    local u = vec3_normalize(matrix_col(wm, 1))
    local f = vec3_normalize(matrix_col(wm, 2))
    local c = matrix_col(wm, 3)
    if not r or not u or not f or not c then return nil end
    return {
        x = c.x + dx * r.x + dy * u.x + dz * f.x,
        y = c.y + dx * r.y + dy * u.y + dz * f.y,
        z = c.z + dx * r.z + dy * u.z + dz * f.z,
    }
end

local function read_hand_rot(side)
    local re8vr = get_re8vr()
    local rot = nil
    if re8vr then
        local tf = (side == "left") and re8vr.left_hand_ik_transform or re8vr.right_hand_ik_transform
        if tf then
            pcall(function() rot = tf:call("get_Rotation") end)
        end
        if not is_quat(rot) then
            rot = (side == "left") and re8vr.last_left_hand_rotation or re8vr.last_right_hand_rotation
        end
    end
    if is_quat(rot) then return copy_quat(rot) end
    local vrmod = get_vrmod()
    if vrmod then
        pcall(function() rot = vrmod:get_rotation(ctrl_idx(side)) end)
    end
    if is_quat(rot) then return copy_quat(rot) end
    return nil
end

-- Character mesh hand/wrist joints (respects arm clamp). Controller IK can extend past arms.
local BODY_HAND_JOINT_NAMES = {
    left = { "L_Hand", "L_Palm", "l_arm_wrist", "L_Hand_s" },
    right = { "R_Hand", "R_Palm", "r_arm_wrist", "R_Hand_s" },
}

local body_hand_cache = {
    left = { joint = nil, name = "", last_t = 0.0 },
    right = { joint = nil, name = "", last_t = 0.0 },
}

local function joint_alive_grab(j)
    if not j then return false end
    local ok = false
    pcall(function()
        if j.get_address then ok = (j:get_address() or 0) ~= 0 else ok = true end
    end)
    return ok
end

local function find_joint_by_names_on_tf(tf, names)
    if not tf or type(names) ~= "table" then return nil, "" end
    for i = 1, #names do
        local name = names[i]
        local j = nil
        pcall(function() j = tf:call("getJointByName", name) end)
        if j then return j, name end
    end
    return nil, ""
end

local function resolve_body_hand_joint(side)
    local cache = (side == "left") and body_hand_cache.left or body_hand_cache.right
    local now = now_s()
    if cache.joint and joint_alive_grab(cache.joint) and (now - (cache.last_t or 0)) < 0.35 then
        return cache.joint, cache.name
    end

    local names = BODY_HAND_JOINT_NAMES[side] or BODY_HAND_JOINT_NAMES.right
    local best_j, best_name = nil, ""

    local ptf = get_player_transform()
    if ptf then
        best_j, best_name = find_joint_by_names_on_tf(ptf, names)
    end

    if not best_j then
        local list = nil
        pcall(function() list = grab_collect_tfs_for_poser() end)
        if type(list) == "table" then
            local prefer = {
                UpperBodyMesh = 100,
                player = 90,
                player_go = 90,
                LArmMesh = (side == "left") and 80 or 20,
                RArmMesh = (side == "right") and 80 or 20,
            }
            local best_pri = -1
            for i = 1, #list do
                local entry = list[i]
                local tf = entry and entry.tf
                if tf then
                    local j, nm = find_joint_by_names_on_tf(tf, names)
                    if j then
                        local pri = prefer[tostring(entry.src or "")] or 10
                        if pri > best_pri then
                            best_pri = pri
                            best_j = j
                            best_name = nm
                        end
                    end
                end
            end
        end
    end

    cache.joint = best_j
    cache.name = best_name or ""
    cache.last_t = now
    return best_j, cache.name
end

local function read_body_hand_world(side)
    local joint, jname = resolve_body_hand_joint(side)
    if not joint then return nil, nil, "none" end
    local pos, rot = nil, nil
    pcall(function() pos = joint:call("get_Position") end)
    pcall(function() rot = joint:call("get_Rotation") end)
    if not is_vec3(pos) then return nil, nil, "none" end
    local src = "body:" .. tostring(jname or "?")
    if not is_quat(rot) then
        rot = read_hand_rot(side)
        if is_quat(rot) then src = src .. "+ctrl_rot" end
    end
    return copy_vec3(pos), (is_quat(rot) and copy_quat(rot) or nil), src
end

-- Pose used to parent held items. Prefer body hand so items stay with clamped arms.
local function get_hold_attach_pose(hand_key)
    local side = (hand_key == "lh") and "left" or "right"
    if grab.cfg.attach_body_hand ~= false then
        local pos, rot, src = read_body_hand_world(side)
        if is_vec3(pos) then
            if hand_key == "lh" then
                grab.hands.lh_attach_src = src
            else
                grab.hands.rh_attach_src = src
            end
            if not is_quat(rot) then
                rot = (hand_key == "lh") and grab.hands.lh_rot or grab.hands.rh_rot
            end
            return pos, rot, src
        end
    end
    local pos = (hand_key == "lh") and grab.hands.lh_pos or grab.hands.rh_pos
    local rot = (hand_key == "lh") and grab.hands.lh_rot or grab.hands.rh_rot
    local src = "ctrl:" .. tostring((hand_key == "lh") and grab.hands.lh_src or grab.hands.rh_src)
    if hand_key == "lh" then
        grab.hands.lh_attach_src = src
    else
        grab.hands.rh_attach_src = src
    end
    return pos, rot, src
end

local function read_hand_world(side)
    local re8vr = get_re8vr()
    local pos, src = nil, "none"

    if re8vr then
        local tf = (side == "left") and re8vr.left_hand_ik_transform or re8vr.right_hand_ik_transform
        if tf then
            pcall(function() pos = tf:call("get_Position") end)
            if is_vec3(pos) then src = "ik_transform" end
        end
    end

    if not is_vec3(pos) and re8vr then
        local last = (side == "left") and re8vr.last_left_hand_position or re8vr.last_right_hand_position
        if is_vec3(last) then
            pos = last
            src = "re8vr_last"
        end
    end

    if not is_vec3(pos) and side == "left" then
        local fn = rawget(_G, "__re7_holster_get_left_hand_world_pose")
        if type(fn) == "function" then
            local ok, p, _, s = pcall(fn)
            if ok and is_vec3(p) then
                pos = p
                src = "holster_pose:" .. tostring(s or "?")
            end
        end
        if not is_vec3(pos) then
            fn = rawget(_G, "__re7_holster_get_left_hand_world")
            if type(fn) == "function" then
                local ok, p, s = pcall(fn)
                if ok and is_vec3(p) then
                    pos = p
                    src = "holster_world:" .. tostring(s or "?")
                end
            end
        end
    end

    if not is_vec3(pos) then
        local gname = (side == "left") and "__vr_lh_world" or "__vr_rh_world"
        local w = rawget(_G, gname)
        if is_vec3(w) then
            pos = w
            src = "global_world"
        end
    end

    if not is_vec3(pos) then
        local ptf = get_player_transform()
        if ptf then
            local joint = nil
            if side == "left" then
                pcall(function() joint = ptf:call("getJointByName", "L_Hand") end)
                if not joint then
                    pcall(function() joint = ptf:call("getJointByName", "l_arm_wrist") end)
                end
            else
                pcall(function() joint = ptf:call("getJointByName", "r_arm_wrist") end)
            end
            if joint then
                pcall(function() pos = joint:call("get_Position") end)
                if is_vec3(pos) then src = "wrist_joint" end
            end
        end
    end

    if not is_vec3(pos) then
        pos = cam_project_hand(side)
        if is_vec3(pos) then src = "cam_project" end
    end

    if is_vec3(pos) then
        return copy_vec3(pos), src
    end
    return nil, src
end

local function update_hands()
    local h = grab.hands
    local t = now_s()
    local dt = t - (tonumber(h.last_t) or t)
    if dt < 1e-4 then dt = 1e-4 end
    if dt > 0.1 then dt = 0.1 end

    local lp, ls = read_hand_world("left")
    local rp, rs = read_hand_world("right")

    if is_vec3(lp) and is_vec3(h.lh_prev_pos) then
        local raw = {
            x = (lp.x - h.lh_prev_pos.x) / dt,
            y = (lp.y - h.lh_prev_pos.y) / dt,
            z = (lp.z - h.lh_prev_pos.z) / dt,
        }
        local a = tonumber(grab.cfg.throw_vel_smooth) or 0.35
        if a < 0.05 then a = 0.05 end
        if a > 1.0 then a = 1.0 end
        if is_vec3(h.lh_vel) then
            h.lh_vel = {
                x = a * raw.x + (1.0 - a) * h.lh_vel.x,
                y = a * raw.y + (1.0 - a) * h.lh_vel.y,
                z = a * raw.z + (1.0 - a) * h.lh_vel.z,
            }
        else
            h.lh_vel = raw
        end
    end
    if is_vec3(rp) and is_vec3(h.rh_prev_pos) then
        local raw = {
            x = (rp.x - h.rh_prev_pos.x) / dt,
            y = (rp.y - h.rh_prev_pos.y) / dt,
            z = (rp.z - h.rh_prev_pos.z) / dt,
        }
        local a = tonumber(grab.cfg.throw_vel_smooth) or 0.35
        if a < 0.05 then a = 0.05 end
        if a > 1.0 then a = 1.0 end
        if is_vec3(h.rh_vel) then
            h.rh_vel = {
                x = a * raw.x + (1.0 - a) * h.rh_vel.x,
                y = a * raw.y + (1.0 - a) * h.rh_vel.y,
                z = a * raw.z + (1.0 - a) * h.rh_vel.z,
            }
        else
            h.rh_vel = raw
        end
    end

    h.lh_prev_pos = copy_vec3(lp)
    h.rh_prev_pos = copy_vec3(rp)
    h.lh_pos = lp
    h.rh_pos = rp
    h.lh_src = ls
    h.rh_src = rs
    h.lh_rot = read_hand_rot("left")
    h.rh_rot = read_hand_rot("right")
    h.last_t = t
end

------------------------------------------------------------
-- Candidate filtering (Ethanleg / body noise)
------------------------------------------------------------

local function item_state_blocked(state)
    if state == nil then return false end
    local s = string.upper(tostring(state))
    local map = grab._itemstate_names
    if type(map) == "table" then
        local mapped = map[tostring(state)]
        if type(mapped) == "string" and mapped ~= "" then
            s = string.upper(mapped)
        end
    end
    if s:find("EQUIP_MAIN", 1, true) then return true end
    if s:find("EQUIP_SUB", 1, true) then return true end
    if s:find("INVENTRY_IN", 1, true) then return true end
    if s:find("INVENTORY_IN", 1, true) then return true end
    if s:find("CHARA_HOLD", 1, true) then return true end
    return false
end

local function name_blacklisted(name)
    if grab.cfg.filter_player_body ~= true then return false end
    local n = string.lower(tostring(name or ""))
    if n == "" then return false end
    local list = grab.cfg.name_blacklist
    if type(list) ~= "table" then return false end
    for i = 1, #list do
        local pat = list[i]
        if type(pat) == "string" and pat ~= "" and n:find(string.lower(pat), 1, true) then
            return true
        end
    end
    return false
end

-- Coins / standalone DetailSearchItem: physical hold, chest insert, then inspect+collect.
-- Nested pot inners/outers are excluded (those stay native-only).
grab.is_inspect_collect_pickup = function(entry, interact)
    if entry and entry.nested_cached == true then
        if entry.nested_why then return false end
    elseif grab.nested_item_reason then
        local why = grab.nested_item_reason(interact, entry)
        if entry then
            entry.nested_why = why
            entry.nested_cached = true
            entry.nested_interact = interact
        end
        if why then return false end
    end
    local nm = ""
    if entry and entry.name then nm = tostring(entry.name) end
    if nm == "Coin"
        or nm:find("GoodLuckCoin", 1, true)
        or nm:find("PowerUpCoin", 1, true)
    then
        return true
    end
    local function detail_search_item_free()
        if grab.lock_container_parent_go then
            local cgo = select(1, grab.lock_container_parent_go(entry))
            if cgo then return false end
        end
        return true
    end
    if nm:find("DetailSearchItem", 1, true) then
        return detail_search_item_free()
    end
    if entry and entry.go then
        local gnm = go_name(entry.go)
        if gnm:find("DetailSearchItem", 1, true) then
            return detail_search_item_free()
        end
        if gnm:find("Coin01", 1, true) and not gnm:find("CoinBox", 1, true) then
            return true
        end
    end
    if entry and entry.item_data_id then
        local id = tostring(entry.item_data_id)
        if id == "Coin"
            or id:find("GoodLuckCoin", 1, true)
            or id:find("PowerUpCoin", 1, true)
        then
            return true
        end
    end
    if not interact or not managed_alive(interact) then return false end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    if tn:find("DetailSearchCoin", 1, true) or tn:find("SearchCoin", 1, true) then
        return true
    end
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    local sn = go_name(sgo)
    if sn:find("DetailSearchItem", 1, true) then
        return detail_search_item_free()
    end
    return false
end

-- Unique nested OUTER: InteractDetailSearch whose SearchEvent wires
-- InteractObjComp / InteractObjObj to an inner, or a child DetailSearchItem.
-- Coins / DetailSearchItem pickups are NOT outers.
grab.nested_outer_reason = function(interact, entry)
    if not interact or not managed_alive(interact) then
        return nil
    end
    local isa = false
    pcall(function()
        isa = interact:get_type_definition():is_a("app.InteractDetailSearch") == true
    end)
    if not isa then return nil end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    if tn:find("DetailSearchCoin", 1, true) or tn:find("SearchCoin", 1, true) then
        return nil
    end
    local sn = ""
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    sn = go_name(sgo)
    if sn:find("DetailSearchItem", 1, true) then return nil end
    local sub = nil
    pcall(function() sub = interact:get_field("SubInteractComp") end)
    if sub and managed_alive(sub) then return "sub_interact_comp" end
    local ev = nil
    pcall(function() ev = interact:get_field("_SearchEvent") end)
    local n = 0
    if ev then pcall(function() n = tonumber(ev:call("get_Count")) or 0 end) end
    local i = 0
    while i < n and i < 8 do
        local p = nil
        pcall(function() p = ev:call("get_Item", i) end)
        i = i + 1
        if p then
            local comp = nil
            local obj = nil
            pcall(function() comp = p:get_field("InteractObjComp") end)
            pcall(function() obj = p:get_field("InteractObjObj") end)
            if comp and managed_alive(comp) then return "ev_interact_comp" end
            if obj and managed_alive(obj) then return "ev_interact_obj" end
        end
    end
    if sgo then
        local stf = nil
        pcall(function() stf = sgo:call("get_Transform") end)
        local function child_has_ds_item(tf, depth)
            if not tf or depth > 6 then return false end
            local child = nil
            pcall(function() child = tf:call("get_Child") end)
            while child do
                local cgo = nil
                pcall(function() cgo = child:call("get_GameObject") end)
                local cnm = go_name(cgo)
                if cnm:find("DetailSearchItem", 1, true) then return true end
                if child_has_ds_item(child, depth + 1) then return true end
                local nxt = nil
                pcall(function() nxt = child:call("get_Next") end)
                child = nxt
            end
            return false
        end
        if child_has_ds_item(stf, 0) then return "child_ds_item" end
    end
    return nil
end

grab.interact_is_inner_collectible = function(interact, entry)
    if entry then
        local nm = tostring(entry.name or "")
        if nm:find("DetailSearchItem", 1, true) then return true end
        if entry.go then
            local gnm = go_name(entry.go)
            if gnm:find("DetailSearchItem", 1, true) then return true end
        end
    end
    if not interact or not managed_alive(interact) then return false end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_name() or "" end)
    if tn:find("Coin", 1, true) then return false end
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    local sn = go_name(sgo)
    if sn:find("DetailSearchItem", 1, true) then return true end
    return false
end

-- Inner of a nested container: DetailSearchItem parented under an outer
-- InteractDetailSearch that has InteractObjComp / child inner.
-- Free coins stay grabable (ancestor is not a nested outer).
grab.nested_inner_reason = function(interact, entry)
    local go = nil
    if entry then go = entry.go end
    if (not go) and interact then
        pcall(function() go = interact:call("get_GameObject") end)
        if not go then
            pcall(function() go = interact:call("get_SearchObject") end)
        end
    end
    local self_nm = go_name(go)
    local looks_inner = self_nm:find("DetailSearchItem", 1, true) == true
    if entry then
        local en = tostring(entry.name or "")
        if en:find("DetailSearchItem", 1, true) then looks_inner = true end
    end
    if interact then
        local tn = ""
        pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
        if tn:find("DetailSearchCoin", 1, true) or tn:find("SearchCoin", 1, true) then
            return nil
        end
        local sgo = nil
        pcall(function() sgo = interact:call("get_SearchObject") end)
        if go_name(sgo):find("DetailSearchItem", 1, true) then looks_inner = true end
        if not go then go = sgo end
    end
    if not looks_inner or not go then return nil end
    local function go_outer_why(pgo)
        if not pgo then return nil end
        local comps = nil
        pcall(function() comps = pgo:call("get_Components") end)
        local cn = 0
        if comps then pcall(function() cn = tonumber(comps:call("get_Count")) or 0 end) end
        local ci = 0
        while ci < cn do
            local comp = nil
            pcall(function() comp = comps:call("get_Item", ci) end)
            ci = ci + 1
            local why = grab.nested_outer_reason(comp, nil)
            if why then return why end
        end
        return nil
    end
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    local parent = nil
    pcall(function() parent = tf and tf:call("get_Parent") end)
    tf = parent
    local n = 0
    while tf and n < 10 do
        n = n + 1
        local pgo = nil
        pcall(function() pgo = tf:call("get_GameObject") end)
        local pnm = go_name(pgo)
        if pgo and not pnm:find("DetailSearchItem", 1, true) then
            local why = go_outer_why(pgo)
            if why then return "inner_under_outer:" .. why end
            local child = nil
            pcall(function() child = tf:call("get_Child") end)
            local hops = 0
            while child and hops < 16 do
                hops = hops + 1
                local cgo = nil
                pcall(function() cgo = child:call("get_GameObject") end)
                local cnm = go_name(cgo)
                if cgo and not cnm:find("DetailSearchItem", 1, true) then
                    why = go_outer_why(cgo)
                    if why then return "inner_under_sibling:" .. why end
                end
                local nxtc = nil
                pcall(function() nxtc = child:call("get_Next") end)
                child = nxtc
            end
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return nil
end

grab.nested_item_reason = function(interact, entry)
    local key = nil
    if entry and entry.key then
        key = entry.key
    elseif entry and entry.go then
        key = go_key(entry.go)
    end
    local cache = grab._nested_key_cache
    if type(cache) ~= "table" then
        cache = {}
        grab._nested_key_cache = cache
    end
    local now = now_s()
    if key then
        local hit = cache[key]
        if hit and type(hit.t) == "number" and (now - hit.t) < 8.0 then
            return hit.why
        end
    end
    local outer = grab.nested_outer_reason(interact, entry)
    if outer then
        if key then cache[key] = { why = outer, t = now } end
        return outer
    end
    local inner = grab.nested_inner_reason(interact, entry)
    if inner then
        if key then cache[key] = { why = inner, t = now } end
        return inner
    end
    local igapi = rawget(_G, "__vr_inspect_grab_api")
    local inspect_hold = igapi and igapi.hold_active and igapi.hold_active() == true
    if inspect_hold and grab.interact_is_inner_collectible(interact, entry) then
        return "inner_while_inspect"
    end
    if key then cache[key] = { why = nil, t = now } end
    return nil
end

-- Floor coins stay grabable. Nested pot inners sit under a DetailSearch parent.
grab.item_is_coin_like = function(item_comp, go)
    local id = ""
    if item_comp then
        pcall(function() id = tostring(item_comp:get_field("ItemDataID") or "") end)
        if id == "" then
            pcall(function() id = tostring(item_comp:call("getItemDataId", false) or "") end)
        end
    end
    if id == "Coin" or id:find("GoodLuckCoin", 1, true) or id:find("PowerUpCoin", 1, true) then
        return true
    end
    local nm = go_name(go)
    if nm == "Coin" or nm:find("GoodLuckCoin", 1, true) or nm:find("PowerUpCoin", 1, true) then
        return true
    end
    if nm:find("Coin01", 1, true) and not nm:find("CoinBox", 1, true) then
        return true
    end
    return false
end

-- Doors, drawers, switches, FSM props are never physical floor grabs.
-- InteractDetailSearch is used by both pots AND floor herbs/ammo/files;
-- nested skip (not this fixture check) decides those.
grab.interact_is_world_fixture = function(interact)
    if not interact then return false end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    if tn:find("DetailSearchCoin", 1, true) or tn:find("SearchCoin", 1, true) then
        return false
    end
    if tn:find("FileItem", 1, true) then return false end
    if tn:find("InteractSendFsm", 1, true) then return true end
    if tn:find("InteractAutoSendFsm", 1, true) then return true end
    if tn:find("InteractDoor", 1, true) then return true end
    if tn:find("InteractDrawer", 1, true) then return true end
    if tn:find("InteractSwitch", 1, true) then return true end
    return false
end

grab.skip_nested_world_item = function(interact, go, tf, item_comp, key)
    local now = now_s()
    local cache = grab._skip_world_cache
    if type(cache) ~= "table" then
        cache = {}
        grab._skip_world_cache = cache
    end
    if key then
        local hit = cache[key]
        if hit and type(hit.t) == "number" and (now - hit.t) < 8.0 then
            return hit.skip == true
        end
    end
    local skip = false
    if grab.item_is_coin_like and grab.item_is_coin_like(item_comp, go) then
        skip = false
    else
        local id = ""
        if item_comp then
            pcall(function() id = tostring(item_comp:get_field("ItemDataID") or "") end)
        end
        local nm = go_name(go)
        if (type(id) == "string" and id:lower():find("bomb", 1, true))
            or (type(nm) == "string" and nm:lower():find("bomb", 1, true)) then
            skip = false
        elseif interact and grab.interact_is_world_fixture and grab.interact_is_world_fixture(interact) then
            skip = true
        else
            local probe = { go = go, tf = tf, interact = interact, key = key, name = go_name(go) }
            if grab.nested_item_reason and grab.nested_item_reason(interact, probe) then
                skip = true
            end
        end
    end
    if key then cache[key] = { skip = skip, t = now } end
    return skip
end

local function is_grab_candidate(e)
    if not e then return false end
    if not (e.has_item == true or e.drop_or_scene == true) then return false end
    local id = tostring(e.item_data_id or e.name or "")
    local is_bomb = id:lower():find("bomb", 1, true) ~= nil
    if item_state_blocked(e.state) and not is_bomb then return false end
    if name_blacklisted(e.name) then return false end
    if e.native_locked == true and not is_bomb then return false end
    local interact = e.interact
    -- Hot path: reuse scan-time interact + nested cache. Do not rescan ListObj.
    local nested_why = e.nested_why
    if e.nested_cached ~= true then
        if (not interact) and grab.attach_entry_interact then
            interact = grab.attach_entry_interact(e)
        end
        if (not interact) and grab.find_item_interact then
            interact = grab.find_item_interact(e)
            if interact then e.interact = interact end
        end
        if (not interact) and grab.find_search_interact then
            interact = select(1, grab.find_search_interact(e))
            if interact then e.interact = interact end
        end
        nested_why = grab.nested_item_reason(interact, e)
        e.nested_why = nested_why
        e.nested_cached = true
        e.nested_interact = interact
    end
    if nested_why and not is_bomb then
        return false
    end
    local igapi = rawget(_G, "__vr_inspect_grab_api")
    if igapi and igapi.hold_active and igapi.hold_active() == true then
        if grab.interact_is_inner_collectible(interact, e) then
            return false
        end
    end
    return true
end

local function entry_near_hand_for_lock(e, lh_pos, rh_pos, near_r)
    if not e or not is_vec3(e.pos) then return false end
    if near_r == nil or near_r < 0.05 then near_r = 0.9 end
    local r2 = near_r * near_r
    local px, py, pz = e.pos.x or 0, e.pos.y or 0, e.pos.z or 0
    local function near(hp)
        if not is_vec3(hp) then return false end
        local dx = (hp.x or 0) - px
        local dy = (hp.y or 0) - py
        local dz = (hp.z or 0) - pz
        return (dx * dx + dy * dy + dz * dz) <= r2
    end
    return near(lh_pos) or near(rh_pos)
end

------------------------------------------------------------
-- Item entry builders / scanning
------------------------------------------------------------

local function read_item_fields(item_comp)
    local out = {
        item_data_id = "",
        stack = nil,
        state = nil,
        drop_or_scene = nil,
    }
    if not item_comp then return out end
    pcall(function()
        out.item_data_id = item_comp:get_field("ItemDataID") or ""
    end)
    if out.item_data_id == "" then
        pcall(function()
            out.item_data_id = tostring(item_comp:call("getItemDataId", false) or "")
        end)
    end
    pcall(function() out.stack = item_comp:call("getStackNum") end)
    pcall(function() out.state = item_comp:call("getItemState") end)
    pcall(function() out.drop_or_scene = item_comp:call("isDropOrSceneSet") end)
    return out
end

local function make_entry(go, tf, pos, src, interact, item_comp, flags)
    local fields = read_item_fields(item_comp)
    local name = fields.item_data_id
    if name == "" then name = go_name(go) end
    if name == "" then name = "(unnamed)" end
    local interact_type = nil
    local interact_cat = nil
    local enabled = true
    local valid = true
    if interact then
        pcall(function() enabled = interact:call("get_Enabled") == true end)
        pcall(function() valid = interact:call("get_Valid") == true end)
        pcall(function() interact_type = interact:call("get_InteractType") end)
        pcall(function() interact_cat = interact:call("get_InteractCategory") end)
    elseif item_comp then
        pcall(function() enabled = item_comp:call("get_Enabled") ~= false end)
        pcall(function() valid = item_comp:call("get_Valid") ~= false end)
    end
    return {
        key = go_key(go) or (src .. ":" .. name),
        name = name,
        go = go,
        tf = tf,
        pos = pos,
        src = src,
        has_item = item_comp ~= nil,
        item = item_comp,
        interact = interact,
        enabled = enabled,
        valid = valid,
        item_data_id = fields.item_data_id,
        stack = fields.stack,
        state = fields.state,
        drop_or_scene = fields.drop_or_scene,
        interact_type = interact_type,
        interact_category = interact_cat,
        dist_lh = nil,
        dist_rh = nil,
        in_radius_lh = false,
        in_radius_rh = false,
        flags = flags or "",
        grab_ok = false,
        lock_search = false,
        lock_search_nm = "",
        lock_coin = false,
        lock_coin_nm = "",
        native_locked = false,
        native_lock_why = "",
        native_lock_t = 0,
        item_interact = nil,
        box_interact = nil,
        box_interact_nm = "",
        nested_why = nil,
        nested_cached = false,
        nested_interact = nil,
    }
end

local function list_count(list)
    local n = 0
    if not list then return 0 end
    pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
    if n == 0 then
        pcall(function() n = tonumber(list:get_size()) or 0 end)
    end
    return n or 0
end

local function list_item(list, i)
    local item = nil
    pcall(function() item = list:call("get_Item", i) end)
    if item == nil then
        pcall(function() item = list[i] end)
    end
    return item
end

local function scan_interact_manager(out, seen, max_items, prefer_items)
    local mgr = nil
    pcall(function() mgr = sdk.get_managed_singleton("app.InteractManager") end)
    if not mgr then return 0 end
    local list = nil
    pcall(function() list = mgr:get_field("ListObj") end)
    if not list then
        pcall(function() list = mgr:call("getInteractAutoObjectList") end)
    end
    local n = list_count(list)
    local added = 0
    local i = 0
    while i < n and #out < max_items do
        local interact = list_item(list, i)
        i = i + 1
        if interact then
            if grab.interact_is_world_fixture and grab.interact_is_world_fixture(interact) then
                -- Door/drawer/FSM props are not physical grab targets.
            else
            local enabled = true
            local valid = true
            pcall(function() enabled = interact:call("get_Enabled") == true end)
            pcall(function() valid = interact:call("get_Valid") == true end)
            if grab.interact_should_block_grab(interact) then
                enabled = false
            end
            if enabled and valid then
                local item_comp = nil
                pcall(function() item_comp = interact:call("findItemBehavior") end)
                if not item_comp then
                    pcall(function() item_comp = interact:get_field("ItemBase") end)
                end
                local pending = grab.pocket.pending_despawn
                if pending and pending.wait_inspect_close == true and item_comp then
                    local pid = pending.item_id or ""
                    if pid ~= "" then
                        local fields = read_item_fields(item_comp)
                        if fields.item_data_id == pid then
                            enabled = false
                        end
                    end
                end
                if (not prefer_items) or item_comp then
                    local go = safe_call(interact, "get_GameObject")
                    local key = go_key(go)
                    local banned = false
                    if key and type(grab.pocket.despawn_ban) == "table" then
                        banned = grab.pocket.despawn_ban[key] == true
                    end
                    if go and key and not seen[key] and not banned then
                        local pos, tf = read_go_pos(go)
                        if is_vec3(pos) then
                            seen[key] = true
                            if not (grab.skip_nested_world_item
                                and grab.skip_nested_world_item(interact, go, tf, item_comp, key))
                            then
                                local e = make_entry(go, tf, pos, "interact", interact, item_comp, "")
                                e.nested_why = nil
                                e.nested_cached = true
                                e.nested_interact = interact
                                out[#out + 1] = e
                                added = added + 1
                            end
                        end
                    end
                end
            end
            end
        end
    end
    return added
end

local function scan_scene_items(out, seen, max_items)
    -- Do not keep findComponents arrays between scans; scene streaming frees them.
    local scene = get_current_scene()
    if not scene then return 0 end
    local typeof_item = nil
    pcall(function() typeof_item = sdk.typeof("app.Item") end)
    if not typeof_item then return 0 end
    local arr = nil
    pcall(function() arr = scene:call("findComponents(System.Type)", typeof_item) end)
    if not arr then return 0 end
    local elems = nil
    pcall(function()
        if arr.get_elements then elems = arr:get_elements() end
    end)
    local n = 0
    local use_index = false
    if type(elems) == "table" and #elems > 0 then
        n = #elems
    else
        elems = nil
        use_index = true
        pcall(function() n = tonumber(arr:call("get_Count")) or 0 end)
        if n == 0 then
            pcall(function() n = tonumber(arr:get_size()) or 0 end)
        end
    end
    local body = grab._scan_body_pos
    local max_r2 = 9.0
    local added = 0
    local function consider(item_comp)
        if not item_comp or #out >= max_items then return end
        local drop_ok = false
        pcall(function() drop_ok = item_comp:call("isDropOrSceneSet") == true end)
        if not drop_ok then return end
        local enabled = true
        pcall(function() enabled = item_comp:call("get_Enabled") ~= false end)
        if not enabled then return end
        local go = safe_call(item_comp, "get_GameObject")
        local key = go_key(go)
        if not go or not key or seen[key] then return end
        if type(grab.pocket.despawn_ban) == "table" and grab.pocket.despawn_ban[key] == true then
            return
        end
        local pos, tf = read_go_pos(go)
        if not is_vec3(pos) then return end
        if is_vec3(body) then
            local dx = (pos.x or 0) - (body.x or 0)
            local dy = (pos.y or 0) - (body.y or 0)
            local dz = (pos.z or 0) - (body.z or 0)
            if (dx * dx + dy * dy + dz * dz) > max_r2 then
                return
            end
        end
        if grab.skip_nested_world_item
            and grab.skip_nested_world_item(nil, go, tf, item_comp, key)
        then
            seen[key] = true
            return
        end
        seen[key] = true
        local e = make_entry(go, tf, pos, "scene_item", nil, item_comp, "drop_or_scene")
        if grab.attach_entry_interact then
            grab.attach_entry_interact(e)
        end
        if grab.nested_item_reason then
            e.nested_why = grab.nested_item_reason(e.interact, e)
            e.nested_cached = true
            e.nested_interact = e.interact
            if e.nested_why then
                return
            end
        else
            e.nested_why = nil
            e.nested_cached = true
            e.nested_interact = e.interact
        end
        out[#out + 1] = e
        added = added + 1
    end
    if type(elems) == "table" then
        for _, comp in ipairs(elems) do
            consider(comp)
            if #out >= max_items then break end
        end
    elseif use_index == true and n > 0 then
        local i = 0
        while i < n and #out < max_items do
            local comp = nil
            pcall(function() comp = arr:call("get_Item", i) end)
            if not comp then pcall(function() comp = arr[i] end) end
            consider(comp)
            i = i + 1
        end
    end
    return added
end

local function run_scan()
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("grab.scan") end

    local cfg = grab.cfg
    local out = {}
    local seen = {}
    local max_items = tonumber(cfg.max_items) or 64
    if max_items < 1 then max_items = 1 end
    if max_items > 256 then max_items = 256 end
    grab._scan_body_pos = nil
    do
        local ptf = get_player_transform()
        if ptf then
            pcall(function()
                grab._scan_body_pos = copy_vec3(ptf:call("get_Position"))
            end)
        end
    end

    local ok, err = pcall(function()
        local n_interact = scan_interact_manager(out, seen, max_items, cfg.prefer_items_only == true)
        local n_scene = 0
        if #out < max_items then
            n_scene = scan_scene_items(out, seen, max_items)
        end
        grab.scan.source_counts.interact = n_interact
        grab.scan.source_counts.scene_item = n_scene
    end)

    if not ok then
        grab.scan.last_error = tostring(err)
        grab.status = "scan_error"
    else
        grab.scan.last_error = ""
        if grab.ready then
            grab.status = "ok"
        end
    end

    grab.scan.last_scan_t = now_s()
    for i = 1, #out do
        local e = out[i]
        if e.nested_cached ~= true then
            local interact = e.interact
            if interact then
                e.interact = interact
            end
            e.nested_why = grab.nested_item_reason(interact, e)
            e.nested_cached = true
            e.nested_interact = interact
        end
    end
    local kept = {}
    for i = 1, #out do
        local e = out[i]
        if not e.nested_why then
            kept[#kept + 1] = e
        end
    end
    if grab.refresh_entry_native_lock then
        for i = 1, #kept do
            local e = kept[i]
            -- Force only first time we see an entry; later scans honor 0.30s TTL.
            local force_new = e._lock_inited ~= true
            e._lock_inited = true
            grab.refresh_entry_native_lock(e, force_new)
        end
    end
    grab.scan.items = kept
    grab.scan.count = #kept
    if _on then _p.finish("grab.scan") end
end

local function is_falling_key(key)
    if not key then return false end
    local fl = grab.fall.lh
    local fr = grab.fall.rh
    if fl.active and fl.key == key then return true end
    if fr.active and fr.key == key then return true end
    return false
end

local function is_held_key(key)
    if not key then return false end
    local lh = grab.hold.lh
    local rh = grab.hold.rh
    if lh.active and lh.key == key then return true end
    if rh.active and rh.key == key then return true end
    return is_falling_key(key)
end

local function refresh_item_positions()
    local items = grab.scan.items
    if type(items) ~= "table" or #items == 0 then
        return
    end
    -- 45Hz is enough for reach gates; grip uses live hand transforms separately.
    local now = now_s()
    if (now - (grab._pos_refresh_t or 0)) < 0.022 then
        return
    end
    grab._pos_refresh_t = now
    for i = 1, #items do
        local e = items[i]
        if e and not is_held_key(e.key) then
            if e.tf then
                local pos = nil
                pcall(function() pos = e.tf:call("get_Position") end)
                if is_vec3(pos) then
                    e.pos = copy_vec3(pos)
                elseif e.go then
                    local p2, tf2 = read_go_pos(e.go)
                    if is_vec3(p2) then
                        e.pos = p2
                        e.tf = tf2
                    end
                end
            elseif e.go then
                local p2, tf2 = read_go_pos(e.go)
                if is_vec3(p2) then
                    e.pos = p2
                    e.tf = tf2
                end
            end
        end
    end
end

------------------------------------------------------------
-- Distance / nearest (prompt + palm)
------------------------------------------------------------

grab.interact_prompt_ready = function(interact)
    if not interact then
        return false
    end
    local isen = true
    pcall(function() isen = interact:get_field("IsEnable") end)
    if isen == false then
        return false
    end
    local sel = grab._sel_interact
    if sel == nil then
        return false
    end
    if sel == interact then
        return true
    end
    local ia = nil
    pcall(function() ia = interact:get_address() end)
    return grab._sel_addr ~= nil and ia ~= nil and ia == grab._sel_addr
end

grab.player_in_native_item_range = function(item_pos, interact)
    local ptf = get_player_transform()
    local ppos = nil
    if ptf then
        pcall(function() ppos = ptf:call("get_Position") end)
    end
    if not is_vec3(ppos) or not is_vec3(item_pos) then
        return false
    end
    local maxd = 2.0
    if interact then
        pcall(function()
            local d = interact:get_field("CameraInDistMax")
            if type(d) == "number" and d > 0.1 then
                maxd = d
            end
        end)
        local mgr = nil
        pcall(function() mgr = sdk.get_managed_singleton("app.InteractManager") end)
        if mgr then
            local ok_len, res = pcall(function()
                return mgr:call("lengthCheck", interact, Vector3f.new(ppos.x, ppos.y, ppos.z), maxd)
            end)
            if ok_len and type(res) == "boolean" then
                return res
            end
        end
    end
    local dx = (ppos.x or 0) - (item_pos.x or 0)
    local dy = (ppos.y or 0) - (item_pos.y or 0)
    local dz = (ppos.z or 0) - (item_pos.z or 0)
    return (dx * dx + dy * dy + dz * dz) <= (maxd * maxd)
end

grab.entry_prompt_ready = function(e)
    if not e or grab._sel_interact == nil or not e.interact then
        return false
    end
    if e.nested_why or e.native_locked then
        return false
    end
    if e.interact == grab._sel_interact then
        return true
    end
    local ia = nil
    pcall(function() ia = e.interact:get_address() end)
    return grab._sel_addr ~= nil and ia ~= nil and ia == grab._sel_addr
end

-- True when the hand is stretched toward the item (blocks tucked-arm palm aims).
-- Floor items (standing): require the hand near the item. Do NOT use
-- "hand closer than body" â€” player root sits on the floor next to loot.
grab.arm_reach_ok = function(hand_pos, body_pos, item_pos)
    if not is_vec3(hand_pos) or not is_vec3(body_pos) or not is_vec3(item_pos) then
        return false
    end
    local bx, by, bz = body_pos.x or 0, body_pos.y or 0, body_pos.z or 0
    local ix = (item_pos.x or 0) - bx
    local iy = (item_pos.y or 0) - by
    local iz = (item_pos.z or 0) - bz
    local hx = (hand_pos.x or 0) - bx
    local hy = (hand_pos.y or 0) - by
    local hz = (hand_pos.z or 0) - bz
    local item_y = item_pos.y or 0
    local hand_y = hand_pos.y or 0
    local hand_above_item = hand_y - item_y
    local is_floor = (iy < -0.35) or (item_y <= by + 0.45 and hand_above_item < 0.75)
    if is_floor then
        local r = tonumber(grab.cfg.grab_radius) or 0.45
        if r < 0.40 then r = 0.45 end
        local ry = tonumber(grab.cfg.grab_reach_y) or 0.90
        local dx = (hand_pos.x or 0) - (item_pos.x or 0)
        local dz = (hand_pos.z or 0) - (item_pos.z or 0)
        local horiz = math.sqrt(dx * dx + dz * dz)
        if horiz > r then
            return false
        end
        if math.abs(hand_above_item) > ry then
            return false
        end
        if hand_above_item > 0.55 then
            return false
        end
        return true
    end
    local min_along = tonumber(grab.cfg.arm_reach_min) or 0.32
    local closer = tonumber(grab.cfg.arm_reach_closer) or 0.10
    local il_xz = math.sqrt(ix * ix + iz * iz)
    local along = 0
    if il_xz >= 1e-4 then
        along = (hx * ix + hz * iz) / il_xz
    else
        along = math.sqrt(hx * hx + hz * hz)
    end
    if along < min_along then
        return false
    end
    local dhx = (hand_pos.x or 0) - (item_pos.x or 0)
    local dhy = hand_above_item
    local dhz = (hand_pos.z or 0) - (item_pos.z or 0)
    local dbx = bx - (item_pos.x or 0)
    local dby = by - item_y
    local dbz = bz - (item_pos.z or 0)
    local dh = math.sqrt(dhx * dhx + dhy * dhy + dhz * dhz)
    local db = math.sqrt(dbx * dbx + dby * dby + dbz * dbz)
    return dh + closer <= db
end

grab.palm_aim_score = function(palm_pos, rot, item_pos)
    if not is_vec3(palm_pos) or not is_quat(rot) or not is_vec3(item_pos) then
        return -1
    end
    local dx = (item_pos.x or 0) - (palm_pos.x or 0)
    local dy = (item_pos.y or 0) - (palm_pos.y or 0)
    local dz = (item_pos.z or 0) - (palm_pos.z or 0)
    local len = math.sqrt(dx * dx + dy * dy + dz * dz)
    if len < 1e-6 then
        return -1
    end
    dx, dy, dz = dx / len, dy / len, dz / len
    local yx, yy, yz = quat_rotate_vec(rot, 0, -1, 0)
    local yl = math.sqrt(yx * yx + yy * yy + yz * yz)
    local score_y = -2
    if yl > 1e-6 then
        score_y = (yx / yl) * dx + (yy / yl) * dy + (yz / yl) * dz
    end
    local zx, zy, zz = quat_rotate_vec(rot, 0, 0, 1)
    local zl = math.sqrt(zx * zx + zy * zy + zz * zz)
    local score_z = -2
    if zl > 1e-6 then
        score_z = (zx / zl) * dx + (zy / zl) * dy + (zz / zl) * dz
    end
    if score_z > score_y then
        return score_z
    end
    return score_y
end

local function update_distances()
    local items = grab.scan.items
    if type(items) ~= "table" or #items == 0 then
        grab._sel_interact = nil
        grab._sel_addr = nil
        grab.nearest.lh = nil
        grab.nearest.rh = nil
        grab.nearest.overall = nil
        return
    end
    grab._sel_interact = nil
    grab._sel_addr = nil
    pcall(function()
        local mgr = sdk.get_managed_singleton("app.InteractManager")
        if not mgr then return end
        local sel = mgr:get_field("SelectedInteractObject")
        if sel == nil then sel = mgr:call("get_selectedInteractObject") end
        grab._sel_interact = sel
        if sel then grab._sel_addr = sel:get_address() end
    end)
    local cfg = grab.cfg
    local min_aim = tonumber(cfg.palm_aim_min) or 0.35
    local radius = tonumber(cfg.grab_radius) or 0.45
    local reach_y = tonumber(cfg.grab_reach_y) or 0.90
    local prox_on = cfg.prox_fallback ~= false
    local h = grab.hands
    local lh_pos = h.lh_pos
    local rh_pos = h.rh_pos
    local lh_rot = h.lh_rot
    local rh_rot = h.rh_rot
    local body_pos = nil
    local ptf = get_player_transform()
    if ptf then
        pcall(function() body_pos = ptf:call("get_Position") end)
    end
    local best_lh, best_rh, best_all = nil, nil, nil
    local best_lh_s, best_rh_s, best_all_s = -2, -2, -2

    for i = 1, #items do
        local e = items[i]
        if e.nested_why and not (tostring(e.item_data_id or e.name or ""):lower():find("bomb", 1, true)) then
            e.grab_ok = false
            e.in_radius_lh = false
            e.in_radius_rh = false
        else
        local prompt = grab.entry_prompt_ready(e)
        local sl = grab.palm_aim_score(lh_pos, lh_rot, e.pos)
        local sr = grab.palm_aim_score(rh_pos, rh_rot, e.pos)
        e.aim_lh = sl
        e.aim_rh = sr
        local rl = grab.arm_reach_ok(lh_pos, body_pos, e.pos)
        local rr = grab.arm_reach_ok(rh_pos, body_pos, e.pos)
        e.reach_lh = rl
        e.reach_rh = rr
        local near_l = select(1, hand_item_reach(lh_pos, e.pos, radius, reach_y)) == true
        local near_r = select(1, hand_item_reach(rh_pos, e.pos, radius, reach_y)) == true
        e.prox_lh = near_l
        e.prox_rh = near_r
        -- Force native-lock only on rising edge of near; otherwise use 0.30s TTL cache.
        -- Passing near as force previously re-probed every frame while in range (spike source).
        if grab.refresh_entry_native_lock then
            local is_near = near_l or near_r
            local was_near = e._was_near == true
            e._was_near = is_near
            grab.refresh_entry_native_lock(e, is_near and not was_near)
        end
        e.grab_ok = is_grab_candidate(e)
        local hd_lh, hd_rh = nil, nil
        if is_vec3(lh_pos) and is_vec3(e.pos) then
            local dx = lh_pos.x - e.pos.x
            local dz = lh_pos.z - e.pos.z
            hd_lh = math.sqrt(dx * dx + dz * dz)
        end
        if is_vec3(rh_pos) and is_vec3(e.pos) then
            local dx = rh_pos.x - e.pos.x
            local dz = rh_pos.z - e.pos.z
            hd_rh = math.sqrt(dx * dx + dz * dz)
        end
        e.dist_lh = hd_lh
        e.dist_rh = hd_rh
        e.dist_h_lh = hd_lh
        e.dist_h_rh = hd_rh
        -- Hybrid: native A selection OR close hand proximity (moved items lose prompt).
        local gate_l = prompt == true or (prox_on and near_l)
        local gate_r = prompt == true or (prox_on and near_r)
        local in_lh = gate_l and e.grab_ok == true and sl >= min_aim and rl == true
        local in_rh = gate_r and e.grab_ok == true and sr >= min_aim and rr == true
        e.in_radius_lh = in_lh
        e.in_radius_rh = in_rh
        e.grab_mode = (prompt and "prompt") or ((near_l or near_r) and "prox") or "none"

        if e.grab_ok then
            if in_lh and sl > best_lh_s then
                best_lh_s = sl
                best_lh = e
            end
            if in_rh and sr > best_rh_s then
                best_rh_s = sr
                best_rh = e
            end
            local mind = nil
            if in_lh and in_rh then
                mind = (sl > sr) and sl or sr
            else
                mind = in_lh and sl or (in_rh and sr or nil)
            end
            if mind ~= nil and mind > best_all_s then
                best_all_s = mind
                best_all = e
            end
        end
        end
    end

    grab.nearest.lh = best_lh
    grab.nearest.rh = best_rh
    grab.nearest.overall = best_all
end

------------------------------------------------------------
-- Grip input
------------------------------------------------------------

local function read_side_grip(side)
    local cfg = grab.cfg
    local thresh = tonumber(cfg.grip_axis_on) or 0.65
    local down = false
    local axis = -1
    local src = "none"
    local vrmod = get_vrmod()
    local joy = get_joystick(side)

    if joy and vrmod then
        local action = nil
        pcall(function() action = vrmod:get_action_grip() end)
        if action then
            local ok, v = pcall(function() return vrmod:is_action_active(action, joy) end)
            if ok and v == true then
                down = true
                src = "vrmod_action"
            end
        end
        pcall(function()
            if vrmod.get_action_grip_axis then
                axis = vrmod:get_action_grip_axis(joy)
            elseif vrmod.get_grip_axis then
                axis = vrmod:get_grip_axis(joy)
            end
        end)
        if type(axis) == "number" and axis >= thresh then
            down = true
            if src == "none" then src = "vrmod_axis" end
        end
    end

    if side == "left" and not down then
        local fn = rawget(_G, "__re7_holster_get_left_grip")
        if type(fn) == "function" then
            local ok, v = pcall(fn)
            if ok and v == true then
                down = true
                src = "holster_export"
            end
        end
        if not down then
            local re8vr = get_re8vr()
            if re8vr and re8vr.is_holding_left_grip == true then
                down = true
                src = "re8vr_flag"
            end
        end
    end

    if not down then
        local vrc = rawget(_G, "vrc_manager")
        if vrc and vrc.has_controllers and vrc:has_controllers() then
            local list = vrc.controllers_list
            local c = list and ((side == "left") and list[1] or list[2])
            if c and vrc.Actions and vrc.Actions.GRIP then
                local ok, v = pcall(function() return c:is_action_active(vrc.Actions.GRIP) end)
                if ok and v == true then
                    down = true
                    src = "vrc"
                end
                pcall(function()
                    if c.get_axis then axis = c:get_axis(vrc.Actions.GRIP) end
                end)
                if type(axis) == "number" and axis >= thresh then
                    down = true
                    if src == "none" then src = "vrc_axis" end
                end
            end
        end
    end

    return down, axis, src
end

local function update_grip_input()
    local sides = { { key = "lh", side = "left" }, { key = "rh", side = "right" } }
    local t = now_s()
    for i = 1, #sides do
        local s = sides[i]
        local slot = grab.input[s.key]
        local down, axis, src = read_side_grip(s.side)
        slot.prev = slot.down == true
        slot.down = down == true
        slot.pressed = slot.down and not slot.prev
        slot.released = (not slot.down) and slot.prev
        slot.axis = axis
        slot.src = src
        if slot.down then
            slot.up_since = 0
        elseif slot.released or (not slot.down and (slot.up_since or 0) == 0) then
            if slot.released then slot.up_since = t end
        end
    end
end

------------------------------------------------------------
-- Hold state (grip grab / follow / release)
------------------------------------------------------------

grab._chris_item_use_real_depth = function()
    local key = nil
    pcall(function()
        local vr_char = rawget(_G, "__vr_re7_character")
        local r = get_re8vr()
        if vr_char and vr_char.get_active_profile_key then
            key = vr_char.get_active_profile_key(r and r.player or nil)
        end
    end)
    if key == "chris" then return true end
    local n = ""
    pcall(function()
        local r = get_re8vr()
        if r and r.player then
            local go = r.player:call("get_GameObject")
            if go then n = tostring(go:call("get_Name") or "") end
        end
    end)
    n = string.lower(n)
    return n:find("pl1000", 1, true) ~= nil
end

local function set_mesh_ignore_depth(mesh, ignore)
    if not mesh then return nil, nil end
    local before, after = nil, nil
    pcall(function() before = mesh:call("get_IgnoreDepth") end)
    pcall(function() mesh:call("set_Enabled", true) end)
    pcall(function() mesh:call("set_DrawDefault", true) end)
    pcall(function() mesh:call("set_IgnoreDepth", ignore == true) end)
    pcall(function() mesh:call("set_IgnoreDepthTransparentCorrection", ignore == true) end)
    pcall(function() mesh:call("set_IgnoreDepthStencilValueWrite", false) end)
    pcall(function() mesh:call("set_MaskIgnoreDepthMesh", false) end)
    pcall(function() after = mesh:call("get_IgnoreDepth") end)
    return before == true, after == true
end

grab._chris_fix_arm_depth = function()
    local r = get_re8vr()
    if not r or not r.player then return end
    local mc = nil
    pcall(function()
        local go = r.player:call("get_GameObject")
        local td = sdk.typeof("app.PlayerMeshController")
        if go and td then
            mc = go:call("getComponent(System.Type)", td)
        end
    end)
    if not mc then return end
    local rarm, larm = nil, nil
    pcall(function() rarm = mc:get_field("RArmMesh") end)
    pcall(function() larm = mc:get_field("LArmMesh") end)
    if rarm then set_mesh_ignore_depth(rarm, false) end
    if larm then set_mesh_ignore_depth(larm, false) end
end

-- Hide floating pick-button / key-help UI while grabbing (not the item mesh).
local function find_comp_on_go(go, type_name)
    if not go or not type_name then return nil end
    local c = nil
    pcall(function()
        local td = sdk.typeof(type_name)
        if td then c = go:call("getComponent(System.Type)", td) end
    end)
    if c then return c end
    local comps = nil
    pcall(function() comps = go:call("get_Components") end)
    if not comps then return nil end
    local n = 0
    pcall(function() n = comps:call("get_Count") or 0 end)
    if type(n) == "number" and n > 0 then
        for i = 0, n - 1 do
            local comp = nil
            pcall(function() comp = comps:call("get_Item", i) end)
            if comp then
                local ok, isa = pcall(function()
                    return comp:get_type_definition():is_a(type_name)
                end)
                if ok and isa then return comp end
            end
        end
    end
    return nil
end

local function get_interact_manager()
    local mgr = nil
    pcall(function() mgr = sdk.get_managed_singleton("app.InteractManager") end)
    return mgr
end

local function resolve_interact_comp(nearest, visual)
    if nearest and grab.attach_entry_interact then
        grab.attach_entry_interact(nearest)
    end
    if nearest and nearest.interact then return nearest.interact end
    local item = nearest and nearest.item or nil
    local gos = {
        visual and visual.item_go,
        visual and visual.drive_go,
        visual and visual.interact_go,
        nearest and nearest.go,
    }
    for i = 1, #gos do
        local c = find_comp_on_go(gos[i], "app.InteractObjectBase")
        if c then return c end
    end
    local mgr = get_interact_manager()
    if not mgr then return nil end
    local lists = { nil, nil }
    pcall(function() lists[1] = mgr:get_field("ListObj") end)
    pcall(function() lists[2] = mgr:get_field("ListObjInteractAuto") end)
    for li = 1, 2 do
        local list = lists[li]
        local n = list_count(list)
        for i = 0, n - 1 do
            local interact = list_item(list, i)
            if interact then
                local igo, ibase = nil, nil
                pcall(function() igo = interact:call("get_GameObject") end)
                pcall(function()
                    ibase = interact:get_field("ItemBase")
                    if ibase == nil then ibase = interact:get_field("_WeaponItem") end
                    if ibase == nil then ibase = interact:call("findItemBehavior") end
                end)
                -- Prefer ItemBase match: drive_go / mesh GO often differs from interact GO.
                if item and ibase and ibase == item then return interact end
                for g = 1, #gos do
                    if gos[g] and igo and igo == gos[g] then return interact end
                end
            end
        end
    end
    return nil
end

local function clear_interact_manager_keyhelp()
    local mgr = get_interact_manager()
    if not mgr then return false, nil, nil end
    local before, after = nil, nil
    pcall(function() before = mgr:get_field("IsNowDispKeyHelp") end)
    -- Soft clear: stop KeyHelp display without nuking selection permanently.
    pcall(function() mgr:set_field("IsNowDispKeyHelp", false) end)
    pcall(function() mgr:set_field("IsNowDispKeyHelpType", nil) end)
    pcall(function() after = mgr:get_field("IsNowDispKeyHelp") end)
    return true, before, after
end

local function close_menu_ui(comp)
    if not comp then return false end
    local ok = false
    -- Soft close only: never disable the menu / VrGui permanently (that freezes native scale).
    pcall(function() comp:call("autoDispEnd"); ok = true end)
    pcall(function() comp:call("requestImmediateClose"); ok = true end)
    pcall(function() comp:call("set_RequestClose", true) end)
    pcall(function() comp:call("close") end)
    pcall(function() comp:call("fadeout") end)
    pcall(function() comp:call("setDraw", false) end)
    return ok
end

local function heal_prompt_menus()
    local healed = 0
    local scene = get_current_scene()
    if not scene then return 0 end
    local types = {
        "app.KeyHelpPlayable",
        "app.GuideIconVR",
        "app.GuideIcon",
        "app.ItemHereIcon",
        "app.InteractPointGuide",
        "app.InteractPointGuideFarIcon",
    }
    for t = 1, #types do
        local arr = nil
        pcall(function()
            local td = sdk.typeof(types[t])
            if td then arr = scene:call("findComponents(System.Type)", td) end
        end)
        if arr then
            local n = 0
            pcall(function() n = arr:call("get_Count") or 0 end)
            if type(n) ~= "number" then n = 0 end
            for i = 0, n - 1 do
                local comp = nil
                pcall(function() comp = arr:call("get_Item", i) end)
                if comp then
                    local en = true
                    pcall(function() en = comp:call("get_Enabled") == true end)
                    if not en then
                        pcall(function() comp:call("set_Enabled", true) end)
                        healed = healed + 1
                    end
                    pcall(function()
                        local vr = comp:call("get_VrGuiBehavior")
                        if vr then
                            local ven = true
                            pcall(function() ven = vr:call("get_Enabled") == true end)
                            if not ven then
                                vr:call("set_Enabled", true)
                                healed = healed + 1
                            end
                        end
                    end)
                    pcall(function()
                        local gui = comp:get_field("GUIControl")
                        if gui then
                            local gen = true
                            pcall(function() gen = gui:call("get_Enabled") == true end)
                            if not gen then
                                gui:call("set_Enabled", true)
                                healed = healed + 1
                            end
                        end
                    end)
                    pcall(function()
                        local go = comp:call("get_GameObject")
                        if go then go:call("set_DrawSelf", true) end
                    end)
                end
            end
        end
    end
    return healed
end

local function hide_open_menus_of_type(type_name)
    local closed, open_seen = 0, 0
    local scene = get_current_scene()
    if not scene then return 0, 0 end
    local arr = nil
    pcall(function()
        local td = sdk.typeof(type_name)
        if td then arr = scene:call("findComponents(System.Type)", td) end
    end)
    if not arr then return 0, 0 end
    local n = 0
    pcall(function() n = arr:call("get_Count") or 0 end)
    if type(n) ~= "number" then n = 0 end
    for i = 0, n - 1 do
        local comp = nil
        pcall(function() comp = arr:call("get_Item", i) end)
        if comp then
            local is_open = false
            pcall(function() is_open = comp:call("get_IsOpen") == true end)
            if is_open then
                open_seen = open_seen + 1
                if close_menu_ui(comp) then closed = closed + 1 end
            end
        end
    end
    return closed, open_seen
end

local function suppress_hold_guide_prompts()
    -- VR pick button is often InteractPointGuide / GuideIconVR, not only KeyHelp.
    hide_open_menus_of_type("app.InteractPointGuide")
    hide_open_menus_of_type("app.InteractPointGuideFarIcon")
    hide_open_menus_of_type("app.GuideIconVR")
    hide_open_menus_of_type("app.GuideIcon")
    hide_open_menus_of_type("app.ItemHereIcon")
end

-- Soft close is not enough: while holding, nearby items (GetItemDataID) reopen
-- KeyHelpPlayable every frame. Hard-disable item-linked KeyHelp until release.
local function hard_suppress_item_keyhelp_while_holding()
    local scene = get_current_scene()
    if not scene then return 0 end
    local arr = nil
    pcall(function()
        local td = sdk.typeof("app.KeyHelpPlayable")
        if td then arr = scene:call("findComponents(System.Type)", td) end
    end)
    if not arr then return 0 end
    local n = 0
    pcall(function() n = arr:call("get_Count") or 0 end)
    if type(n) ~= "number" then n = 0 end
    local disabled = 0
    if type(grab._kh_hard_off) ~= "table" then grab._kh_hard_off = {} end
    local tracked = grab._kh_hard_off
    for i = 0, n - 1 do
        local comp = nil
        pcall(function() comp = arr:call("get_Item", i) end)
        if comp then
            local linked = nil
            pcall(function() linked = comp:get_field("_ItemBehevior") end)
            -- Only item pickup KeyHelp (has Item) â€” leave drawer/door KeyHelp alone.
            if linked ~= nil then
                local is_open = false
                pcall(function() is_open = comp:call("get_IsOpen") == true end)
                close_menu_ui(comp)
                local en = true
                pcall(function() en = comp:call("get_Enabled") == true end)
                if en then
                    pcall(function() comp:call("set_Enabled", false) end)
                    tracked[#tracked + 1] = comp
                    disabled = disabled + 1
                elseif is_open then
                    disabled = disabled + 1
                end
                pcall(function()
                    local go = comp:call("get_GameObject")
                    if go then go:call("set_DrawSelf", false) end
                end)
            end
        end
    end
    clear_interact_manager_keyhelp()
    return disabled
end

local function restore_hard_suppressed_keyhelp()
    local tracked = grab._kh_hard_off
    if type(tracked) == "table" then
        for i = 1, #tracked do
            local comp = tracked[i]
            if comp then
                pcall(function() comp:call("set_Enabled", true) end)
                pcall(function()
                    local go = comp:call("get_GameObject")
                    if go then go:call("set_DrawSelf", true) end
                end)
            end
        end
    end
    grab._kh_hard_off = nil
    heal_prompt_menus()
end

local function hide_keyhelp_menus_for_item(item, force_all_open)
    -- Close KeyHelpPlayable menus linked to this Item (_ItemBehevior), or all open
    -- when force_all_open. Item-matched close avoids killing drawer/door prompts.
    local closed, open_seen, matched = 0, 0, 0
    local scene = get_current_scene()
    if not scene then return 0, 0, 0 end
    local arr = nil
    pcall(function()
        local td = sdk.typeof("app.KeyHelpPlayable")
        if td then arr = scene:call("findComponents(System.Type)", td) end
    end)
    if not arr then return 0, 0, 0 end
    local n = 0
    pcall(function() n = arr:call("get_Count") or 0 end)
    if type(n) ~= "number" then n = 0 end
    for i = 0, n - 1 do
        local comp = nil
        pcall(function() comp = arr:call("get_Item", i) end)
        if comp then
            local is_open = false
            pcall(function() is_open = comp:call("get_IsOpen") == true end)
            if is_open then
                open_seen = open_seen + 1
                local linked = nil
                pcall(function() linked = comp:get_field("_ItemBehevior") end)
                local take = force_all_open == true
                if not take and item ~= nil then
                    take = (linked ~= nil and linked == item)
                end
                if take then
                    if linked ~= nil and item ~= nil and linked == item then
                        matched = matched + 1
                    end
                    if close_menu_ui(comp) then closed = closed + 1 end
                end
            end
        end
    end
    return closed, open_seen, matched
end

local function hide_itemhere_icons(item, visual)
    local closed = 0
    local icon = (visual and visual.megu_icon) or nil
    if not icon and item then
        pcall(function() icon = item:get_field("MeguIcon") end)
    end
    if icon then
        if close_menu_ui(icon) then closed = closed + 1 end
    end
    closed = closed + select(1, hide_open_menus_of_type("app.ItemHereIcon"))
    closed = closed + select(1, hide_open_menus_of_type("app.GuideIconVR"))
    closed = closed + select(1, hide_open_menus_of_type("app.GuideIcon"))
    closed = closed + select(1, hide_open_menus_of_type("app.InteractPointGuide"))
    closed = closed + select(1, hide_open_menus_of_type("app.InteractPointGuideFarIcon"))
    return closed
end

local function hide_pick_button_ui(owner, visual, drive_go, interact, item)
    if not owner then return end
    if type(owner.ui_hidden) ~= "table" then owner.ui_hidden = {} end
    local list = owner.ui_hidden

    local function already(go)
        for i = 1, #list do
            if list[i] and list[i].go == go then return true end
        end
        return false
    end

    local function add_hide(go, is_megu)
        if not go or go == drive_go then return end
        if already(go) then
            pcall(function() go:call("set_DrawSelf", false) end)
            return
        end
        local draw_before = nil
        pcall(function() draw_before = go:call("get_DrawSelf") end)
        pcall(function() go:call("set_DrawSelf", false) end)
        if is_megu then
            pcall(function() go:call("set_UpdateSelf", false) end)
        end
        local mesh = nil
        local mesh_en = nil
        if not is_megu then
            pcall(function()
                local td = sdk.typeof("via.render.Mesh")
                if td then mesh = go:call("getComponent(System.Type)", td) end
            end)
            if mesh then
                pcall(function() mesh_en = mesh:call("get_Enabled") end)
                pcall(function() mesh:call("set_Enabled", false) end)
                pcall(function() mesh:call("set_DrawSelf", false) end)
            end
        end
        list[#list + 1] = {
            go = go,
            draw_before = draw_before,
            mesh = mesh,
            mesh_en = mesh_en,
            is_megu = is_megu == true,
        }
    end

    if visual then
        add_hide(visual.megu_go, true)
        if visual.interact_go and visual.interact_go ~= visual.drive_go
            and visual.interact_go ~= visual.item_go then
            add_hide(visual.interact_go, false)
        end
    end

    local megu_go = visual and visual.megu_go or nil
    local megu_icon = visual and visual.megu_icon or nil
    if item then
        if not megu_go then
            pcall(function() megu_go = item:get_field("MeguObj") end)
        end
        if not megu_icon then
            pcall(function() megu_icon = item:get_field("MeguIcon") end)
        end
        pcall(function() item:call("itemMegusuriDisp", false) end)
    end
    if megu_icon then
        close_menu_ui(megu_icon)
    end
    if megu_go then
        add_hide(megu_go, true)
    end
    owner.megu_go = megu_go
    owner.megu_icon = megu_icon

    -- Held item only: suppress its KeyHelp flag + flat Megu/ItemHere marker.
    -- Do not mass-close every open KeyHelp (nearby drawer/door prompts).
    local keyhelp_before = nil
    if interact then
        pcall(function() keyhelp_before = interact:get_field("IsDispTargetKeyHelp") end)
        owner.keyhelp_was_disp = keyhelp_before
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
        owner.interact = interact
    end

    clear_interact_manager_keyhelp()
    suppress_hold_guide_prompts()
    hard_suppress_item_keyhelp_while_holding()
    -- Always close KeyHelp linked to this held item (do not wait for selection match).
    hide_keyhelp_menus_for_item(item, false)
    owner.kh_force_hide = true
    owner.held_item = item
end

local function restore_pick_button_ui(owner, skip_heal)
    if not owner then return end
    if type(owner.ui_hidden) == "table" then
        local list = owner.ui_hidden
        for i = 1, #list do
            local e = list[i]
            -- Do not restore flat megu markers â€” they should stay off if item
            -- was pocketed/destroyed; restoring them leaves stuck indicators.
            if e and e.go and e.is_megu ~= true then
                if e.draw_before ~= nil then
                    pcall(function() e.go:call("set_DrawSelf", e.draw_before == true) end)
                else
                    pcall(function() e.go:call("set_DrawSelf", true) end)
                end
                if e.mesh then
                    if e.mesh_en ~= nil then
                        pcall(function() e.mesh:call("set_Enabled", e.mesh_en == true) end)
                    else
                        pcall(function() e.mesh:call("set_Enabled", true) end)
                    end
                    pcall(function() e.mesh:call("set_DrawSelf", true) end)
                end
            elseif e and e.go and e.is_megu == true then
                pcall(function() e.go:call("set_DrawSelf", false) end)
            end
        end
    end
    owner.ui_hidden = nil
    if owner.interact and owner.keyhelp_was_disp ~= nil then
        pcall(function() owner.interact:set_field("IsDispTargetKeyHelp", owner.keyhelp_was_disp == true) end)
    end
    owner.keyhelp_was_disp = nil
    owner.kh_force_hide = nil
    owner.held_item = nil
    owner.megu_go = nil
    owner.megu_icon = nil
    -- Skip heal after pocket clear_hold â€” re-enabling KeyHelp mid-pocket leaves
    -- the next grab fighting an already-open prompt.
    if skip_heal ~= true then
        restore_hard_suppressed_keyhelp()
    else
        grab._kh_hard_off = nil
    end
end

grab._prompt_guide_names = {
    "app.InteractPointGuide",
    "app.InteractPointGuideFarIcon",
    "app.GuideIconVR",
    "app.GuideIcon",
    "app.ItemHereIcon",
}

grab._prompt_refresh = function()
    local scene = get_current_scene()
    local kh, g = {}, {}
    if scene then
        local function collect(type_name, dest)
            local arr = nil
            pcall(function()
                local td = sdk.typeof(type_name)
                if td then arr = scene:call("findComponents(System.Type)", td) end
            end)
            if not arr then return end
            local n = 0
            pcall(function() n = arr:call("get_Count") or 0 end)
            if type(n) ~= "number" then n = 0 end
            for i = 0, n - 1 do
                local comp = nil
                pcall(function() comp = arr:call("get_Item", i) end)
                if comp then dest[#dest + 1] = comp end
            end
        end
        collect("app.KeyHelpPlayable", kh)
        local names = grab._prompt_guide_names
        for i = 1, #names do
            collect(names[i], g)
        end
    end
    grab._prompt_lists = { kh = kh, g = g }
    local tracked = {}
    for i = 1, #kh do
        local comp = kh[i]
        local linked = nil
        if comp then
            pcall(function() linked = comp:get_field("_ItemBehevior") end)
        end
        if linked ~= nil then
            tracked[#tracked + 1] = comp
        end
    end
    grab._kh_hard_off = tracked
end

grab._prompt_hide_cached = function(held_item)
    local lists = grab._prompt_lists
    if type(lists) ~= "table" then return end
    local kh = lists.kh
    if type(kh) == "table" then
        for i = 1, #kh do
            local comp = kh[i]
            if comp then
                local linked = nil
                pcall(function() linked = comp:get_field("_ItemBehevior") end)
                if linked ~= nil then
                    close_menu_ui(comp)
                    pcall(function() comp:call("set_Enabled", false) end)
                    pcall(function()
                        local go = comp:call("get_GameObject")
                        if go then go:call("set_DrawSelf", false) end
                    end)
                end
            end
        end
    end
    local guides = lists.g
    if type(guides) == "table" then
        for i = 1, #guides do
            local comp = guides[i]
            if comp then
                local is_open = false
                pcall(function() is_open = comp:call("get_IsOpen") == true end)
                if is_open then close_menu_ui(comp) end
            end
        end
    end
end

local function keep_pick_button_ui_hidden(owner, phase)
    if not owner then return end
    -- Suppress held item's KeyHelp flag + flat indicator GOs.
    -- Re-disable Enabled while held (game can turn it back on â†’ prompt on wrong hand),
    -- but never during pocket A-confirm (grab._pocket_busy).
    if owner.interact and managed_alive(owner.interact) then
        pcall(function() owner.interact:set_field("IsDispTargetKeyHelp", false) end)
        if grab._pocket_busy ~= true then
            pcall(function() owner.interact:call("set_Enabled", false) end)
        end
    end
    if owner.held_item and managed_alive(owner.held_item) then
        pcall(function() owner.held_item:call("itemMegusuriDisp", false) end)
    end
    if owner.megu_go and managed_alive(owner.megu_go) then
        pcall(function() owner.megu_go:call("set_DrawSelf", false) end)
    end
    if owner.megu_icon then
        close_menu_ui(owner.megu_icon)
    end
    -- While holding: fight KeyHelp for OUR item and nearby item prompts that
    -- soft-close cannot keep down (game reopens KeyHelp every frame).
    -- Expensive findComponents only once per frame (on_frame / PrepareRendering).
    if owner.kh_force_hide == true then
        local do_scan = (phase == nil or phase == "on_frame" or phase == "PrepareRendering")
        if do_scan then
            local nowc = os.clock()
            if type(grab._prompt_lists) ~= "table" or (nowc - (tonumber(grab._kh_scan_t) or 0)) >= 0.20 then
                grab._kh_scan_t = nowc
                if grab._prompt_refresh then grab._prompt_refresh() end
            end
            if grab._prompt_hide_cached then
                grab._prompt_hide_cached(owner.held_item)
            end
            clear_interact_manager_keyhelp()
        elseif grab._prompt_hide_cached then
            grab._prompt_hide_cached(owner.held_item)
        end
    end
    local list = owner.ui_hidden
    if type(list) == "table" then
        for i = 1, #list do
            local e = list[i]
            if e and e.go then
                pcall(function() e.go:call("set_DrawSelf", false) end)
                if e.mesh then
                    pcall(function() e.mesh:call("set_Enabled", false) end)
                    pcall(function() e.mesh:call("set_DrawSelf", false) end)
                end
            end
        end
    end
end

local function restore_hold_side_effects(slot, skip_heal)
    if slot.mesh and slot.mesh_ignore_before ~= nil then
        set_mesh_ignore_depth(slot.mesh, slot.mesh_ignore_before == true)
    end
    restore_pick_button_ui(slot, skip_heal == true)
    if slot.interact and slot.interact_was_enabled ~= nil then
        pcall(function() slot.interact:call("set_Enabled", slot.interact_was_enabled == true) end)
    end
    slot.mesh_ignore_before = nil
    slot.interact_was_enabled = nil
    slot.interact = nil
end

------------------------------------------------------------
-- Upper-body inventory pocket (release grip in chest zone â†’ confirm A).
------------------------------------------------------------

local POCKET_JOINT_NAMES = { "Chest", "Stomach", "Waist" }

local function pocket_find_torso_joint()
    local best_j, best_name = nil, ""
    local ptf = get_player_transform()
    if ptf then
        best_j, best_name = find_joint_by_names_on_tf(ptf, POCKET_JOINT_NAMES)
    end
    if best_j then return best_j, best_name end

    local list = nil
    pcall(function() list = grab_collect_tfs_for_poser() end)
    if type(list) ~= "table" then return nil, "" end
    local prefer = { UpperBodyMesh = 100, player = 90, player_go = 90 }
    local best_pri = -1
    for i = 1, #list do
        local entry = list[i]
        local tf = entry and entry.tf
        if tf then
            local j, nm = find_joint_by_names_on_tf(tf, POCKET_JOINT_NAMES)
            if j then
                local pri = prefer[tostring(entry.src or "")] or 10
                if pri > best_pri then
                    best_pri = pri
                    best_j = j
                    best_name = nm
                end
            end
        end
    end
    return best_j, best_name or ""
end

local function pocket_yaw_axes()
    local ptf = get_player_transform()
    local fwd = nil
    if ptf then
        local az = nil
        pcall(function() az = ptf:call("get_AxisZ") end)
        if is_vec3(az) then
            fwd = vec3_normalize({ x = az.x, y = 0.0, z = az.z })
        end
    end
    if not fwd then
        local j = select(1, pocket_find_torso_joint())
        if j then
            local az = nil
            pcall(function() az = j:call("get_AxisZ") end)
            if is_vec3(az) then
                fwd = vec3_normalize({ x = az.x, y = 0.0, z = az.z })
            end
        end
    end
    fwd = fwd or { x = 0.0, y = 0.0, z = 1.0 }
    local up = { x = 0.0, y = 1.0, z = 0.0 }
    local right = vec3_normalize({
        x = up.y * fwd.z - up.z * fwd.y,
        y = up.z * fwd.x - up.x * fwd.z,
        z = up.x * fwd.y - up.y * fwd.x,
    }) or { x = 1.0, y = 0.0, z = 0.0 }
    return right, up, fwd
end

local function pocket_zone_center()
    local joint, jname = pocket_find_torso_joint()
    if not joint then
        grab.pocket.zone_pos = nil
        grab.pocket.zone_src = "none"
        return nil, "none"
    end
    local origin = nil
    pcall(function() origin = joint:call("get_Position") end)
    if not is_vec3(origin) then
        grab.pocket.zone_pos = nil
        grab.pocket.zone_src = "none"
        return nil, "none"
    end
    local br, bu, bf = pocket_yaw_axes()
    local cfg = grab.cfg
    local ox = tonumber(cfg.pocket_off_right) or 0.0
    local oy = tonumber(cfg.pocket_off_up) or 0.0
    local oz = tonumber(cfg.pocket_off_forward) or 0.05
    local pos = {
        x = origin.x + ox * br.x + oy * bu.x + oz * bf.x,
        y = origin.y + ox * br.y + oy * bu.y + oz * bf.y,
        z = origin.z + ox * br.z + oy * bu.z + oz * bf.z,
    }
    local src = tostring(jname or "?")
    grab.pocket.zone_pos = pos
    grab.pocket.zone_src = src
    return pos, src
end

local function pocket_haptic_pulse(hand_key, duration, frequency, amplitude)
    if grab.cfg.pocket_haptic_enabled == false then return end
    local side = (hand_key == "lh") and "left" or "right"
    local joy = get_joystick(side)
    local vrmod = get_vrmod()
    if not joy or not vrmod then return end
    pcall(function()
        vrmod:trigger_haptic_vibration(
            0.0,
            tonumber(duration) or 0.15,
            tonumber(frequency) or 59.0,
            tonumber(amplitude) or 0.05,
            joy)
    end)
end

local function pocket_zone_haptic(hand_key)
    local dur = tonumber(grab.cfg.pocket_haptic_duration) or 0.15
    local freq = tonumber(grab.cfg.pocket_haptic_frequency) or 59.0
    local amp = tonumber(grab.cfg.pocket_haptic_amplitude) or 0.05
    pocket_haptic_pulse(hand_key, dur, freq, amp)
end

-- Soft continuous haptic for empty-hand floor-item reach (separate from pocket).
local function tick_grab_proximity_haptic()
    local ph_root = grab.prox_haptic
    if grab.cfg.grab_haptic_enabled == false then
        ph_root.lh.was_in = false
        ph_root.lh.frames = 0
        ph_root.rh.was_in = false
        ph_root.rh.frames = 0
        ph_root.gate_ok = false
        return
    end

    local now = now_s()
    -- Cheap every-frame hard blocks (loading / post-load grace). Do not cache these.
    if grab._scene_loading == true or now < (tonumber(grab._prox_block_until) or 0) then
        ph_root.lh.was_in = false
        ph_root.lh.frames = 0
        ph_root.rh.was_in = false
        ph_root.rh.frames = 0
        ph_root.gate_ok = false
        return
    end

    -- Cache menu/session gate; menu probes are expensive every frame.
    local gate_ok = ph_root.gate_ok == true
    if (now - (ph_root.gate_t or 0)) >= 0.20 then
        ph_root.gate_t = now
        gate_ok = false
        local re8vr = get_re8vr()
        if re8vr
            and re8vr.can_use_hands == true
            and not re8vr.is_in_cutscene
            and not re8vr.is_motion_play
            and not re8vr.is_arm_jacked
        then
            local player = re8vr.player
            local inv = re8vr.inventory
            -- Require living player + inventory so title/load shells stay quiet.
            if player and managed_alive(player) and inv and managed_alive(inv) then
                local blocked = false
                local cin_fn = rawget(_G, "__vr_is_cinematic_blocking")
                if type(cin_fn) == "function" then
                    local ok, v = pcall(cin_fn)
                    if ok and v then blocked = true end
                end
                if not blocked then
                    local menu_fn = rawget(_G, "__vr_is_menu_blocking")
                    if type(menu_fn) == "function" then
                        local ok, v = pcall(menu_fn)
                        if ok and v then blocked = true end
                    else
                        blocked = true
                    end
                end
                gate_ok = not blocked
            end
        end
        ph_root.gate_ok = gate_ok
    end

    if not gate_ok then
        ph_root.lh.was_in = false
        ph_root.lh.frames = 0
        ph_root.rh.was_in = false
        ph_root.rh.frames = 0
        return
    end

    -- Cheap RH weapon gate (full EquipManager probe is for grab start only).
    local rh_weapon = false
    if grab.cfg.block_rh_when_weapon ~= false then
        local re8vr = get_re8vr()
        if re8vr and re8vr.weapon and managed_alive(re8vr.weapon) then
            rh_weapon = true
        end
    end

    local vrmod = get_vrmod()
    local dur = tonumber(grab.cfg.grab_haptic_duration) or 0.15
    local freq = tonumber(grab.cfg.grab_haptic_frequency) or 59.0
    local amp = tonumber(grab.cfg.grab_haptic_amplitude) or 0.05
    -- Time throttle: avoid OpenXR haptic spam (was every ~3 frames).
    local pulse_every = tonumber(grab.cfg.grab_haptic_interval_s) or 0.12
    if pulse_every < 0.05 then pulse_every = 0.05 end

    local sides = { "lh", "rh" }
    for i = 1, #sides do
        local hand = sides[i]
        local ph = ph_root[hand]
        local in_reach = false
        local slot = grab.hold[hand]
        local fall = grab.fall[hand]
        local hand_busy = (slot and slot.active) or (fall and fall.active)
        local other = (hand == "lh") and grab.hold.rh or grab.hold.lh
        local other_holding = grab.cfg.block_other_hand_when_holding ~= false
            and other
            and other.active == true
        local holster_busy = grab.holster_zone_blocks_grab(hand) ~= nil
        local inspect_busy = false
        if grab.search_inspect_active then
            inspect_busy = select(1, grab.search_inspect_active()) == true
        end
        if not inspect_busy and grab.padlock_ui_active then
            inspect_busy = select(1, grab.padlock_ui_active()) == true
        end
        if not hand_busy and not other_holding and not holster_busy and not inspect_busy
            and not (hand == "rh" and rh_weapon)
        then
            local e = grab.nearest[hand]
            local box_item = e ~= nil and e.lock_search == true
            if e
                and e.grab_ok
                and e.drop_or_scene == true
                and not is_held_key(e.key)
                and not box_item
            then
                if hand == "lh" then
                    in_reach = e.in_radius_lh == true
                else
                    in_reach = e.in_radius_rh == true
                end
            end
        end

        local was = ph.was_in == true
        ph.was_in = in_reach
        if in_reach then
            local due = ((not was) or ((now - (ph.last_pulse_t or 0)) >= pulse_every))
            if due and vrmod then
                ph.last_pulse_t = now
                local side = (hand == "lh") and "left" or "right"
                local joy = get_joystick(side)
                if joy then
                    pcall(function()
                        vrmod:trigger_haptic_vibration(0.0, dur, freq, amp, joy)
                    end)
                end
            end
        else
            ph.frames = 0
        end
    end
end

local function pocket_haptic(hand_key)
    pocket_haptic_pulse(hand_key, 0.08, 180.0, 0.4)
end

local function pocket_full_haptic(hand_key)
    pocket_haptic(hand_key)
    grab.pocket.full_haptic = {
        hand = hand_key,
        due_t = now_s() + 0.10,
    }
end

local function tick_pocket_full_haptic()
    local fh = grab.pocket.full_haptic
    if type(fh) ~= "table" then return end
    if now_s() < (tonumber(fh.due_t) or 0) then return end
    grab.pocket.full_haptic = nil
    pocket_haptic(fh.hand or "rh")
end

local function pocket_inventory_is_full(interact, item)
    local mgr = get_interact_manager()
    if mgr and interact and managed_alive(interact) then
        local full = false
        local ok = pcall(function()
            full = mgr:call("isItemFull", interact) == true
        end)
        if ok and full then return true end
    end

    local inv = get_player_inventory()
    if inv and item and managed_alive(item) then
        local can = nil
        pcall(function() can = inv:call("isCanAddItem", item) end)
        if can == false then return true end
        local result = nil
        pcall(function() result = inv:call("isAddItem", item) end)
        if result ~= nil then
            local s = tostring(result)
            if s:find("LimitOver", 1, true) or s:find("NoPut", 1, true) then
                return true
            end
        end
    end
    return false
end

local function reset_pocket_hand(hand_key)
    local pz = grab.pocket[hand_key]
    if not pz then return end
    pz.in_zone = false
    pz.was_in_zone = false
    pz.dist = -1.0
    pz.joint = ""
    pz.haptic_pending_frames = 0
end

local function update_pocket_for_hand(hand_key)
    local pz = grab.pocket[hand_key]
    if not pz then return false end
    local slot = grab.hold[hand_key]
    -- Pocket zone / haptic / insert only for the hand that is actually holding.
    if grab.cfg.pocket_enabled == false or not slot or not slot.active then
        reset_pocket_hand(hand_key)
        return false
    end

    local zone, zsrc = pocket_zone_center()
    -- Use controller pose for zone tests (not body hand). Body hands stay near
    -- the chest and made the empty other hand feel like it owned the pocket zone.
    local hand_pos = (hand_key == "lh") and grab.hands.lh_pos or grab.hands.rh_pos
    if not is_vec3(hand_pos) then
        hand_pos = select(1, get_hold_attach_pose(hand_key))
    end
    if not is_vec3(zone) or not is_vec3(hand_pos) then
        pz.was_in_zone = pz.in_zone
        pz.in_zone = false
        pz.dist = -1.0
        pz.joint = tostring(zsrc or "")
        pz.haptic_pending_frames = 0
        return false
    end

    local d = vec3_dist(hand_pos, zone)
    pz.dist = (type(d) == "number") and d or -1.0
    pz.joint = tostring(zsrc or "")

    local trig = tonumber(grab.cfg.pocket_trigger_m) or 0.22
    local rel = tonumber(grab.cfg.pocket_release_m) or 0.30
    if rel < trig then rel = trig + 0.06 end

    local was = pz.in_zone == true
    local now_in = was
    if type(d) == "number" then
        if was then
            now_in = (d <= rel)
        else
            now_in = (d <= trig)
        end
    else
        now_in = false
    end
    pz.was_in_zone = was
    pz.in_zone = now_in

    if now_in then
        if not was then
            pz.haptic_pending_frames = 0
            pocket_zone_haptic(hand_key)
        else
            local every = tonumber(grab.cfg.pocket_haptic_frames) or 3
            if every < 1 then every = 1 end
            pz.haptic_pending_frames = (tonumber(pz.haptic_pending_frames) or 0) + 1
            if pz.haptic_pending_frames >= every then
                pz.haptic_pending_frames = 0
                pocket_zone_haptic(hand_key)
            end
        end
    else
        pz.haptic_pending_frames = 0
    end
    return now_in
end

local function clear_hold(slot, skip_heal)
    -- Drop the hold flag first so a restore error cannot leave a ghost hold
    -- that permanently blocks both hands (other_hand_holding / already_holding).
    slot.active = false
    pcall(function()
        restore_hold_side_effects(slot, skip_heal == true)
    end)
    slot.go = nil
    slot.tf = nil
    slot.drive_go = nil
    slot.drive_tf = nil
    slot.mesh = nil
    slot.visual_src = ""
    slot.item = nil
    slot.name = ""
    slot.key = nil
    slot.item_id = nil
    slot.sticky = false
    slot.sticky_drop_armed = false
    slot.grab_pos = nil
    slot.grab_rot = nil
    slot.hand_pos0 = nil
    slot.hand_rot0 = nil
    slot.start_pos = nil
    slot.start_rot = nil
    slot.grab_t0 = 0
    slot.rel_pos = nil
    slot.rel_rot = nil
    slot.inspect_collect = false
    slot.parent_tf = nil
    slot.origin_local_pos = nil
    slot.origin_local_rot = nil
end

local function clear_fall(hand_key, restore)
    local fall = grab.fall[hand_key]
    if not fall then return end
    local phys = grab.fall_phys[hand_key]
    if phys and phys.reset then
        pcall(function() phys.reset("cleared") end)
    end
    if restore == true then
        if fall.mesh and fall.mesh_ignore_before ~= nil then
            set_mesh_ignore_depth(fall.mesh, fall.mesh_ignore_before == true)
        end
        restore_pick_button_ui(fall)
        if fall.interact and fall.interact_was_enabled ~= nil then
            pcall(function() fall.interact:call("set_Enabled", fall.interact_was_enabled == true) end)
        end
    else
        fall.ui_hidden = nil
    end
    fall.active = false
    fall.drive_tf = nil
    fall.drive_go = nil
    fall.go = nil
    fall.tf = nil
    fall.mesh = nil
    fall.interact = nil
    fall.interact_was_enabled = nil
    fall.mesh_ignore_before = nil
    fall.item = nil
    fall.item_id = nil
    fall.visual_src = ""
    fall.ui_hidden = nil
    fall.keyhelp_was_disp = nil
    fall.kh_force_hide = nil
    fall.held_item = nil
    fall.key = nil
    fall.name = ""
    fall.state = ""
    fall.last_err = ""
    fall.floor_se_played = false
end

-- Release grip: start ammo-drop-style fall on the held item transform (no floor mag / reserve).
local function begin_release_fall(hand_key)
    local slot = grab.hold[hand_key]
    if not slot or not slot.active then return false end

    if grab.cfg.fall_on_release ~= true then
        clear_hold(slot)
        slot.last_err = "released"
        return false
    end

    local tf = slot.drive_tf
    if not managed_alive(tf) then
        clear_hold(slot)
        slot.last_err = "released_no_tf"
        return false
    end

    local phys = ensure_fall_phys(hand_key)
    if not phys or not phys.begin then
        clear_hold(slot)
        slot.last_err = "released_no_phys"
        return false
    end

    local wpos = nil
    pcall(function() wpos = tf:call("get_Position") end)
    if not is_vec3(wpos) then
        wpos = copy_vec3(slot.start_pos)
    end
    local wrot = read_go_rot(tf)
    if not is_vec3(wpos) then
        clear_hold(slot)
        slot.last_err = "released_no_pos"
        return false
    end

    local vel = (hand_key == "lh") and grab.hands.lh_vel or grab.hands.rh_vel
    local vx = (vel and vel.x) or 0.0
    local vy = (vel and vel.y) or 0.0
    local vz = (vel and vel.z) or 0.0
    local scale = tonumber(grab.cfg.throw_vel_scale) or 0.58
    local up_scale = tonumber(grab.cfg.throw_up_scale) or 0.82
    local max_spd = tonumber(grab.cfg.throw_max_speed) or 4.0
    if scale < 0.05 then scale = 0.05 end
    if up_scale < 0.05 then up_scale = 0.05 end
    if max_spd < 0.5 then max_spd = 0.5 end
    vx = vx * scale
    vy = vy * scale
    vz = vz * scale
    -- Upward tosses feel especially hot in VR tracking; damp positive Y more.
    if vy > 0.0 then
        vy = vy * up_scale
    end
    local spd = math.sqrt(vx * vx + vy * vy + vz * vz)
    if spd > max_spd and spd > 1e-6 then
        local f = max_spd / spd
        vx = vx * f
        vy = vy * f
        vz = vz * f
    end
    local opts = {
        from_hand = true,
        vx = vx,
        vy = vy,
        vz = vz,
    }

    -- Cancel any previous fall on this hand.
    clear_fall(hand_key, true)

    local ok, err = phys.begin(tf, wpos, wrot, opts)
    if not ok then
        clear_hold(slot)
        slot.last_err = "released_phys_fail"
        return false
    end

    -- Start motion this frame so release does not feel lagged.
    pcall(function()
        phys.tick(1.0 / 90.0)
        phys.apply_pose(tf)
    end)

    local fall = grab.fall[hand_key]
    fall.active = true
    fall.drive_tf = tf
    fall.drive_go = slot.drive_go
    fall.go = slot.go
    fall.tf = slot.tf
    fall.mesh = slot.mesh
    fall.visual_src = slot.visual_src or ""
    fall.interact = slot.interact
    fall.interact_was_enabled = slot.interact_was_enabled
    fall.mesh_ignore_before = slot.mesh_ignore_before
    fall.ui_hidden = slot.ui_hidden
    fall.keyhelp_was_disp = slot.keyhelp_was_disp
    fall.kh_force_hide = slot.kh_force_hide
    fall.held_item = slot.held_item
    fall.item = slot.item
    fall.item_id = slot.item_id
    fall.key = slot.key
    fall.name = slot.name or ""
    fall.state = "FALLING"
    fall.last_err = ""
    fall.floor_se_played = false

    -- Detach hold without restoring interact/depth/UI yet (still falling).
    slot.ui_hidden = nil
    slot.keyhelp_was_disp = nil
    slot.kh_force_hide = nil
    slot.held_item = nil
    slot.interact = nil
    slot.interact_was_enabled = nil
    slot.mesh_ignore_before = nil
    slot.active = false
    slot.go = nil
    slot.tf = nil
    slot.drive_go = nil
    slot.drive_tf = nil
    slot.mesh = nil
    slot.visual_src = ""
    slot.item = nil
    slot.name = ""
    slot.key = nil
    slot.item_id = nil
    slot.grab_pos = nil
    slot.grab_rot = nil
    slot.hand_pos0 = nil
    slot.hand_rot0 = nil
    slot.start_pos = nil
    slot.start_rot = nil
    slot.grab_t0 = 0
    slot.rel_pos = nil
    slot.rel_rot = nil
    slot.last_err = "falling"
    return true
end

local try_catch_fall -- defined after unparent_tf / hold helpers
local begin_hold_on_entry -- shared force-hold path (scan + spawn)

local function apply_fall_pose(hand_key)
    local fall = grab.fall[hand_key]
    if not fall or not fall.active then return end
    local phys = grab.fall_phys[hand_key]
    if not phys or not phys.apply_pose then return end
    if not managed_alive(fall.drive_tf) then
        clear_fall(hand_key, true)
        return
    end
    pcall(function() phys.apply_pose(fall.drive_tf) end)
    -- Keep scan distances fresh while falling (enables UI + catch radius checks).
    if fall.key then
        local items = grab.scan.items
        for i = 1, #items do
            local e = items[i]
            if e and e.key == fall.key then
                local pos = nil
                pcall(function() pos = fall.drive_tf:call("get_Position") end)
                if is_vec3(pos) then
                    e.pos = copy_vec3(pos)
                    e.tf = fall.drive_tf
                end
                break
            end
        end
    end
    keep_pick_button_ui_hidden(fall)
end

local function tick_fall_side(hand_key, dt)
    local fall = grab.fall[hand_key]
    if not fall or not fall.active then return end
    local phys = grab.fall_phys[hand_key]
    if not phys then
        clear_fall(hand_key, true)
        return
    end
    if not managed_alive(fall.drive_tf) then
        clear_fall(hand_key, true)
        return
    end

    local state = nil
    pcall(function() state = phys.tick(dt) end)
    fall.state = tostring(state or "")
    apply_fall_pose(hand_key)

    -- First floor contact: reuse native get-item SE (same as A / inventory insert).
    if grab.cfg.fall_getitem_sfx ~= false and fall.floor_se_played ~= true then
        local st = nil
        pcall(function() st = phys.status and phys.status() end)
        local bounces = (type(st) == "table" and tonumber(st.bounce_count)) or 0
        if bounces >= 1 then
            fall.floor_se_played = true
            local id = fall.item_id
            if (type(id) ~= "string" or id == "") and fall.item and managed_alive(fall.item) then
                pcall(function() id = fall.item:get_field("ItemDataID") end)
                if type(id) ~= "string" or id == "" then
                    pcall(function() id = tostring(fall.item:call("getItemDataId", false) or "") end)
                end
            end
            if type(id) ~= "string" or id == "" then
                id = fall.name
            end
            if type(id) == "string" and id ~= "" and not id:find(":", 1, true) then
                local mgr = get_interact_manager()
                if mgr then
                    pcall(function() mgr:call("ItemGetSeCall", id) end)
                end
            end
        end
    end

    local resting = false
    pcall(function() resting = phys.is_resting and phys.is_resting() == true end)
    if resting then
        -- Leave item at settled pose; re-enable interact / restore depth.
        clear_fall(hand_key, true)
    end
end

local function tick_falls(dt)
    tick_fall_side("lh", dt)
    tick_fall_side("rh", dt)
end

local function apply_all_falls()
    apply_fall_pose("lh")
    apply_fall_pose("rh")
end

local function unparent_tf(tf)
    if not tf then return end
    pcall(function() tf:call("set_Parent", nil) end)
    pcall(function() tf:call("setParent", nil, false) end)
    pcall(function() tf:call("setParentDirect", nil) end)
end

local function read_tf_parent(tf)
    if not tf then return nil end
    local parent = nil
    pcall(function() parent = tf:call("get_Parent") end)
    return parent
end

-- Remember unparented/moved world items so session reload can destroy orphans.
local function track_moved_item(entry)
    if type(entry) ~= "table" then return end
    local drive_go = entry.drive_go
    if not drive_go then return end
    if type(grab.moved) ~= "table" then
        grab.moved = {}
    end
    local list = grab.moved
    for i = 1, #list do
        local e = list[i]
        if e and e.drive_go == drive_go then
            e.go = entry.go or e.go
            e.item = entry.item or e.item
            e.key = entry.key or e.key
            e.name = entry.name or e.name
            e.item_id = entry.item_id or e.item_id
            if entry.parent_tf ~= nil then e.parent_tf = entry.parent_tf end
            if entry.origin_pos ~= nil then e.origin_pos = entry.origin_pos end
            if entry.origin_rot ~= nil then e.origin_rot = entry.origin_rot end
            return
        end
    end
    list[#list + 1] = {
        drive_go = drive_go,
        go = entry.go,
        item = entry.item,
        key = entry.key,
        name = entry.name or "",
        item_id = entry.item_id,
        parent_tf = entry.parent_tf,
        origin_pos = entry.origin_pos,
        origin_rot = entry.origin_rot,
    }
end

local function destroy_moved_go(go)
    if not go then return false end
    local ok = false
    pcall(function()
        go:call("destroy", go)
        ok = true
    end)
    if not ok then
        pcall(function()
            go:call("set_DrawSelf", false)
            go:call("set_UpdateSelf", false)
            ok = true
        end)
    end
    return ok
end

local function untrack_moved_go(go)
    if not go then return end
    local list = grab.moved
    if type(list) ~= "table" then return end
    for i = #list, 1, -1 do
        local e = list[i]
        if e and (e.drive_go == go or e.go == go) then
            table.remove(list, i)
        end
    end
end

-- Pocket confirm: force camera/ray gates + briefly place the item on the
-- look ray, then simulate Xbox A. Avoid insertInventry / addItem / destroy.
local pocket_pad = {
    button = nil,
    frames = 0,
    press_left = 0,
    edge = false,
    hooked = false,
    gate_hooked = false,
    interact = nil,
    relax = nil,
    drive_tf = nil,
    drive_go = nil,
    saved_pos = nil,
    saved_rot = nil,
    moved_to_cam = false,
    draw_was = nil,
    item = nil,
    go = nil,
    did_press = false,
    hand_key = "rh",
    inv_full = false,
    a_clean = false,
    rivals = nil,
    gate_block = false,
}

-- Pocket helpers live on one table so they do not burn main-chunk locals.
local PK = {}

-- True when the item is still parented under a native search container
-- (cookie tin / drawer / hung box). Do not physical-grab those contents.
grab.search_box_parent_go = function(entry)
    if not entry then return nil, "" end
    local tf = entry.tf
    if not tf and entry.go then
        pcall(function() tf = entry.go:call("get_Transform") end)
    end
    if not tf then return nil, "" end
    local parent = nil
    pcall(function() parent = tf:call("get_Parent") end)
    tf = parent
    local n = 0
    while tf and n < 8 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        local nm = ""
        if go then pcall(function() nm = tostring(go:call("get_Name") or "") end) end
        if nm:find("InteractSearch", 1, true)
            or nm:find("Search", 1, true)
            or (nm:find("DetailSearch", 1, true) and not nm:find("DetailSearchItem", 1, true))
        then
            if not nm:find("Coin", 1, true) then
                return go, nm
            end
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return nil, ""
end

grab.search_inspect_active = function()
    local mgr = get_interact_manager()
    if not mgr then return false, "" end
    local why = ""
    local hit = false
    pcall(function()
        if mgr:call("get_IsNowDetailSearch") == true then
            hit = true
            why = "IsNowDetailSearch"
            return
        end
        if mgr:call("isDetailSearch") == true then
            hit = true
            why = "isDetailSearch"
        end
    end)
    return hit, why
end

grab.padlock_ui_active = function()
    local t = now_s()
    if type(grab._pad_ui_t) == "number" and (t - grab._pad_ui_t) < 0.15 then
        return grab._pad_ui_hit == true, grab._pad_ui_why or ""
    end
    local mgr = get_interact_manager()
    if not mgr then
        grab._pad_ui_t = t
        grab._pad_ui_hit = false
        grab._pad_ui_why = ""
        return false, ""
    end
    local why = ""
    local hit = false
    pcall(function()
        if mgr:call("get_IsNowInteract") ~= true then return end
        local cur = nil
        pcall(function() cur = mgr:call("get_NowInteractObject") end)
        if not cur then pcall(function() cur = mgr:get_field("SelectedInteractObject") end) end
        if not cur then return end
        local tn = ""
        pcall(function() tn = cur:get_type_definition():get_full_name() or "" end)
        if tn:find("Padlock", 1, true) or tn:find("NumberLock", 1, true) then
            hit = true
            why = "padlock_ui:" .. tn
        end
    end)
    grab._pad_ui_t = t
    grab._pad_ui_hit = hit == true
    grab._pad_ui_why = why
    return hit, why
end

grab.tick_search_lock = function()
    if grab._search_lock ~= true then return end
    local lh = grab.input.lh
    local rh = grab.input.rh
    if (lh and lh.down) or (rh and rh.down) then return end
    local until_t = tonumber(grab._search_lock_until) or 0
    if now_s() < until_t then return end
    grab._search_lock = false
end

grab.each_interact_on_go = function(go, fn)
    if not go or type(fn) ~= "function" then return end
    local comps = nil
    pcall(function() comps = go:call("get_Components") end)
    local n = 0
    if comps then
        pcall(function() n = tonumber(comps:call("get_Count")) or 0 end)
    end
    if type(n) == "number" and n > 0 then
        local i = 0
        while i < n do
            local comp = nil
            pcall(function() comp = comps:call("get_Item", i) end)
            i = i + 1
            if comp then
                local isa = false
                pcall(function()
                    isa = comp:get_type_definition():is_a("app.InteractObjectBase") == true
                end)
                if isa then fn(comp) end
            end
        end
        return
    end
    local c = find_comp_on_go(go, "app.InteractObjectBase")
    if c then fn(c) end
end

-- Self + direct children. Locker SendFsm lives on a child of the Gimmick GO.
grab.each_interact_under_go = function(go, fn)
    if not go or type(fn) ~= "function" then return end
    grab.each_interact_on_go(go, fn)
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    local child = nil
    if tf then pcall(function() child = tf:call("get_Child") end) end
    local hops = 0
    while child and hops < 16 do
        hops = hops + 1
        local cgo = nil
        pcall(function() cgo = child:call("get_GameObject") end)
        grab.each_interact_on_go(cgo, fn)
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
end

-- Closed locker / hung-box / gimmick mesh. Not SendFsm (that is the interact).
grab.is_lock_container_name = function(nm)
    if type(nm) ~= "string" or nm == "" then return false end
    if nm:find("Gimmick", 1, true) then return true end
    if nm:find("ItemBox", 1, true) then return true end
    if nm:find("HungBox", 1, true) then return true end
    if nm:find("Cylinderlock", 1, true) then return true end
    if nm:find("Padlock", 1, true) then return true end
    if nm:find("OpenClose", 1, true) then return true end
    return false
end

grab.lock_interact_priority = function(tn)
    if type(tn) ~= "string" or tn == "" then return 99 end
    if tn:find("SendFsm", 1, true) then return 1 end
    if tn:find("InteractPadlock", 1, true) then return 2 end
    if tn:find("InteractNumberLock", 1, true) then return 2 end
    return 99
end

grab.is_container_lock_interact = function(interact)
    if not interact or not managed_alive(interact) then return false end
    if select(1, grab.interact_is_native_get(interact)) then return false end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    return grab.lock_interact_priority(tn) < 99
end

-- One-shot native get / cinematic pickup. Container opens are not gets.
-- World herbs/ammo live under sm*_Get parents; that name alone is NOT native-get.
-- Oilcan-style uses InteractPoint_Get and/or DeactivateAtEnd with non-direct inventry.
grab.interact_is_native_get = function(interact)
    if not interact or not managed_alive(interact) then return false, "" end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    if tn:find("InteractWeapon", 1, true) then
        return true, "InteractWeapon"
    end
    local go = nil
    pcall(function() go = interact:call("get_GameObject") end)
    local nm = go_name(go)
    if nm:find("InteractPoint_Get", 1, true)
        or (nm:find("InteractPoint", 1, true) and nm:find("_Get", 1, true))
    then
        return true, "InteractPoint_Get"
    end
    local deact = false
    local direct = true
    pcall(function() deact = interact:get_field("_IsDeactivateAtInteractEnd") == true end)
    pcall(function() direct = interact:get_field("IsDirectInventryIn") ~= false end)
    if deact and direct == false then
        return true, "DeactivateAtEnd_notDirect"
    end
    return false, ""
end

grab.entry_has_native_get_parent = function(entry)
    if not entry then return false, "" end
    local tf = entry.tf
    if not tf and entry.go then
        pcall(function() tf = entry.go:call("get_Transform") end)
    end
    if not tf then return false, "" end
    local n = 0
    while tf and n < 12 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        local nm = go_name(go)
        if nm:find("InteractPoint_Get", 1, true)
            or (nm:find("InteractPoint", 1, true) and nm:find("_Get", 1, true))
        then
            return true, nm
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return false, ""
end

grab.lock_container_parent_go = function(entry)
    if not entry then return nil, "" end
    local tf = entry.tf
    if not tf and entry.go then
        pcall(function() tf = entry.go:call("get_Transform") end)
    end
    if not tf then return nil, "" end
    local parent = nil
    pcall(function() parent = tf:call("get_Parent") end)
    tf = parent
    local n = 0
    while tf and n < 12 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        local nm = go_name(go)
        if grab.is_lock_container_name(nm) then
            return go, nm
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return nil, ""
end

grab.find_container_send_fsm = function(container_go)
    if not container_go then return nil end
    local best, best_pri = nil, 99
    grab.each_interact_under_go(container_go, function(comp)
        if not comp then return end
        if select(1, grab.interact_is_native_get(comp)) then return end
        local tn = ""
        pcall(function() tn = comp:get_type_definition():get_full_name() or "" end)
        local pri = grab.lock_interact_priority(tn)
        if pri < best_pri then
            best_pri = pri
            best = comp
        end
    end)
    return best
end

grab.container_fsm_is_open = function(interact)
    if not interact or not managed_alive(interact) then return false end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    local is_pad = tn:find("Padlock", 1, true) ~= nil or tn:find("NumberLock", 1, true) ~= nil
    local n = 0
    local state_s = ""
    local ret_ok = false
    pcall(function() n = tonumber(interact:get_field("InteractSuccessCount")) or 0 end)
    pcall(function() state_s = tostring(interact:get_field("NowState") or "") end)
    pcall(function() ret_ok = interact:get_field("ReturnSuccess") == true end)
    local by_count = (not is_pad) and (n > 0)
    local by_exact = state_s == "Success"
        or state_s == "SuccessWait"
        or state_s:find("Success (", 1, true) == 1
        or state_s:find("SuccessWait (", 1, true) == 1
    local by_substr = false
    if (not by_exact) and state_s:find("Success", 1, true) and not state_s:find("NotSuccess", 1, true) then
        by_substr = true
    end
    local ok = nil
    pcall(function() ok = interact:call("successCheck") end)
    local by_return = is_pad and ret_ok
    local open = by_return or by_count or by_exact or by_substr or (ok == true)
    if by_return then return true end
    if by_count then return true end
    if by_exact then return true end
    if by_substr then return true end
    if ok == true then return true end
    return false
end

-- Unopened container FSM. Do not use IsInteractOk (look-angle / range in VR).
grab.container_fsm_locked = function(interact)
    if not interact or not managed_alive(interact) then return false, "" end
    if select(1, grab.interact_is_native_get(interact)) then return false, "" end
    if grab.container_fsm_is_open(interact) then return false, "" end
    local tn = ""
    pcall(function() tn = interact:get_type_definition():get_full_name() or "" end)
    local need_sib = tn:find("SendFsm", 1, true)
        or tn:find("Padlock", 1, true)
        or tn:find("NumberLock", 1, true)
    if need_sib then
        local root_go = nil
        pcall(function() root_go = interact:call("get_GameObject") end)
        if root_go then
            local tf = nil
            pcall(function() tf = root_go:call("get_Transform") end)
            local ptf = nil
            if tf then pcall(function() ptf = tf:call("get_Parent") end) end
            local pgo = nil
            if ptf then pcall(function() pgo = ptf:call("get_GameObject") end) end
            local scan = pgo or root_go
            local sibling_open = false
            grab.each_interact_under_go(scan, function(comp)
                if sibling_open or not comp or comp == interact then return end
                if not grab.is_container_lock_interact(comp) then return end
                if grab.container_fsm_is_open(comp) then
                    sibling_open = true
                end
            end)
            if sibling_open then
                return false, ""
            end
        end
    end
    local hard, why = grab.probe_interact_hard_lock(interact)
    if hard then return true, why or "hard" end
    return true, "fsm_not_success"
end

grab.entry_lock_container = function(entry)
    if not entry then return nil, "", nil end
    if entry.box_interact and managed_alive(entry.box_interact) then
        local go = nil
        pcall(function() go = entry.box_interact:call("get_GameObject") end)
        return go, entry.box_interact_nm or "", entry.box_interact
    end
    local pgo, pnm = grab.lock_container_parent_go(entry)
    if not pgo then
        return nil, "", nil
    end
    local fsm = grab.find_container_send_fsm(pgo)
    if fsm then
        entry.box_interact = fsm
        entry.box_interact_nm = tostring(pnm)
        return pgo, pnm, fsm
    end
    return nil, "", nil
end

grab.find_native_get_interact = function(entry)
    if not entry then return nil end
    local tf = entry.tf
    if not tf and entry.go then
        pcall(function() tf = entry.go:call("get_Transform") end)
    end
    local best = nil
    local function consider(comp)
        if best or not comp then return end
        if select(1, grab.interact_is_native_get(comp)) then
            best = comp
        end
    end
    if entry.go then grab.each_interact_under_go(entry.go, consider) end
    local n = 0
    while tf and n < 10 and not best do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        if go and go ~= entry.go then
            grab.each_interact_under_go(go, consider)
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return best
end

grab.entry_requires_native_get = function(entry, interact)
    local i = interact
    if (not i) and entry then i = entry.interact end
    local hit, why = grab.interact_is_native_get(i)
    if hit then return true, why end
    if entry then
        local gi = grab.find_native_get_interact(entry)
        if gi then
            hit, why = grab.interact_is_native_get(gi)
            if hit then
                if not entry.interact then entry.interact = gi end
                return true, why
            end
        end
        local parent_get, pnm = grab.entry_has_native_get_parent(entry)
        if parent_get then
            return true, "parent_Get:" .. tostring(pnm)
        end
    end
    return false, ""
end

grab.attach_entry_interact = function(entry, want_native_get)
    if not entry then return nil end
    if entry.interact and managed_alive(entry.interact) then
        return entry.interact
    end
    local item_i = nil
    if grab.find_item_interact then
        item_i = grab.find_item_interact(entry)
    end
    if item_i then
        entry.interact = item_i
        return item_i
    end
    if want_native_get == true then
        local get_i = grab.find_native_get_interact(entry)
        if get_i then
            entry.interact = get_i
            return get_i
        end
    end
    return nil
end

grab.find_search_interact = function(entry)
    local pgo, pnm = grab.search_box_parent_go(entry)
    if not pgo then return nil, "" end
    local best, best_pri = nil, 99
    local names = {}
    local function consider(comp)
        if not comp then return end
        local tn = ""
        pcall(function() tn = comp:get_type_definition():get_full_name() or "" end)
        names[#names + 1] = tn
        local pri = 3
        if tn:find("DetailSearch", 1, true) then
            pri = 1
        elseif tn:find("SendFsm", 1, true) then
            pri = 2
        end
        if pri < best_pri then
            best_pri = pri
            best = comp
        end
    end
    grab.each_interact_on_go(pgo, consider)
    local ptf = nil
    pcall(function() ptf = pgo:call("get_Transform") end)
    local child = nil
    if ptf then pcall(function() child = ptf:call("get_Child") end) end
    local hops = 0
    while child and hops < 16 do
        hops = hops + 1
        local cgo = nil
        pcall(function() cgo = child:call("get_GameObject") end)
        grab.each_interact_on_go(cgo, consider)
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
    grab._search_found = table.concat(names, ",")
    if best then return best, pnm end
    local mgr = get_interact_manager()
    if not mgr then return nil, pnm end
    local lists = { nil, nil }
    pcall(function() lists[1] = mgr:get_field("ListObj") end)
    pcall(function() lists[2] = mgr:get_field("ListObjInteractAuto") end)
    local item = entry.item
    local best, best_d = nil, 1e9
    local epos = entry.pos
    for li = 1, 2 do
        local list = lists[li]
        local n = list_count(list)
        local i = 0
        while i < n do
            local interact = list_item(list, i)
            i = i + 1
            if interact then
                local igo, ibase = nil, nil
                pcall(function() igo = interact:call("get_GameObject") end)
                pcall(function()
                    ibase = interact:get_field("ItemBase")
                    if ibase == nil then ibase = interact:get_field("_WeaponItem") end
                    if ibase == nil then ibase = interact:call("findItemBehavior") end
                end)
                if item and ibase and ibase == item then
                    return interact, pnm
                end
                if igo and igo == pgo then
                    return interact, pnm
                end
                local iname = ""
                if igo then pcall(function() iname = tostring(igo:call("get_Name") or "") end) end
                if iname:find("InteractSearch", 1, true)
                    or (iname:find("DetailSearch", 1, true) and not iname:find("DetailSearchItem", 1, true))
                then
                    local ipos = nil
                    pcall(function()
                        local itf = igo:call("get_Transform")
                        if itf then ipos = itf:call("get_Position") end
                    end)
                    if epos and ipos then
                        local dx = (ipos.x or 0) - (epos.x or 0)
                        local dy = (ipos.y or 0) - (epos.y or 0)
                        local dz = (ipos.z or 0) - (epos.z or 0)
                        local d2 = dx * dx + dy * dy + dz * dz
                        if d2 < best_d and d2 < 4.0 then
                            best_d = d2
                            best = interact
                        end
                    end
                end
            end
        end
    end
    return best, pnm
end

grab.find_puzzle_container_interact = function(entry)
    local pgo, pnm = grab.puzzle_container_parent_go(entry)
    if not pgo then return nil, "" end
    local best, best_pri = nil, 99
    local function consider(comp)
        if not comp then return end
        local tn = ""
        pcall(function() tn = comp:get_type_definition():get_full_name() or "" end)
        local pri = 3
        if tn:find("DetailSearch", 1, true) then
            pri = 1
        elseif tn:find("SendFsm", 1, true) then
            pri = 2
        end
        if pri < best_pri then
            best_pri = pri
            best = comp
        end
    end
    grab.each_interact_on_go(pgo, consider)
    local ptf = nil
    pcall(function() ptf = pgo:call("get_Transform") end)
    local child = nil
    if ptf then pcall(function() child = ptf:call("get_Child") end) end
    local hops = 0
    while child and hops < 16 do
        hops = hops + 1
        local cgo = nil
        pcall(function() cgo = child:call("get_GameObject") end)
        grab.each_interact_on_go(cgo, consider)
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
    if best then return best, pnm end
    local mgr = get_interact_manager()
    if not mgr then return nil, pnm end
    local lists = { nil, nil }
    pcall(function() lists[1] = mgr:get_field("ListObj") end)
    pcall(function() lists[2] = mgr:get_field("ListObjInteractAuto") end)
    local item = entry.item
    local near, near_d = nil, 1e9
    local epos = entry.pos
    for li = 1, 2 do
        local list = lists[li]
        local n = list_count(list)
        local i = 0
        while i < n do
            local interact = list_item(list, i)
            i = i + 1
            if interact then
                local igo, ibase = nil, nil
                pcall(function() igo = interact:call("get_GameObject") end)
                pcall(function()
                    ibase = interact:get_field("ItemBase")
                    if ibase == nil then ibase = interact:get_field("_WeaponItem") end
                    if ibase == nil then ibase = interact:call("findItemBehavior") end
                end)
                if item and ibase and ibase == item then
                    return interact, pnm
                end
                if igo and igo == pgo then
                    return interact, pnm
                end
                local iname = ""
                if igo then pcall(function() iname = tostring(igo:call("get_Name") or "") end) end
                if grab.is_puzzle_context_name(iname) then
                    local ipos = nil
                    pcall(function()
                        local itf = igo:call("get_Transform")
                        if itf then ipos = itf:call("get_Position") end
                    end)
                    if epos and ipos then
                        local dx = (ipos.x or 0) - (epos.x or 0)
                        local dy = (ipos.y or 0) - (epos.y or 0)
                        local dz = (ipos.z or 0) - (epos.z or 0)
                        local d2 = dx * dx + dy * dy + dz * dz
                        if d2 < near_d and d2 < 6.0 then
                            near_d = d2
                            near = interact
                        end
                    end
                end
            end
        end
    end
    return near, pnm
end

-- Native puzzle / coin / key lock gate. Separate from post-collect pocket ghost blocking.
grab.is_puzzle_context_name = function(nm)
    if type(nm) ~= "string" or nm == "" then return false end
    if nm:find("InteractSearch", 1, true) then return true end
    if nm:find("DetailSearch", 1, true) then return true end
    if nm:find("HungBox", 1, true) then return true end
    if nm:find("ItemBox", 1, true) then return true end
    if nm:find("Cylinderlock", 1, true) then return true end
    if nm:find("Padlock", 1, true) then return true end
    if nm:find("SendFsm", 1, true) then return true end
    if nm:find("Gimmick", 1, true) then return true end
    if nm:find("PowerUp", 1, true) then return true end
    if nm:find("Coin", 1, true) then return true end
    if nm:find("Treasure", 1, true) then return true end
    if nm:find("Stabil", 1, true) then return true end
    return false
end


grab.is_coin_machine_context_name = function(nm)
    if type(nm) ~= "string" or nm == "" then return false end
    if nm:find("CoinBox", 1, true) then return true end
    if nm:find("PowerUp", 1, true) then return true end
    if nm:find("CoinMachine", 1, true) then return true end
    if nm:find("Stabil", 1, true) then return true end
    return false
end

grab.entry_in_coin_machine_context = function(entry)
    local start_go = entry and (entry.go or entry.drive_go or entry.search_go) or nil
    if not start_go then return false, "" end
    local tf = nil
    pcall(function() tf = start_go:call("get_Transform") end)
    if not tf then return false, "" end
    local n = 0
    while tf and n < 16 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        if go then
            local nm = go_name(go)
            if grab.is_coin_machine_context_name(nm) then
                return true, nm
            end
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return false, ""
end

-- Hard lock only (ignore IsInteractOk â€” that is focus/range dependent in VR).
grab.probe_interact_hard_lock = function(interact)
    if not interact or not managed_alive(interact) then
        return false, "no_interact"
    end
    local isen, wfsm, subpause = nil, nil, nil
    pcall(function() isen = interact:get_field("IsEnable") end)
    if isen == false then return true, "IsEnable" end
    pcall(function() wfsm = interact:get_field("WaitFsmExecuteOff") == true end)
    if wfsm then return true, "WaitFsm" end
    pcall(function() subpause = interact:get_field("SubInteractPause") == true end)
    if subpause then return true, "SubInteractPause" end
    return false, ""
end

-- Coin/PowerUp vend gate: physical grab must not bypass the machine FSM.
-- Unlocked pickup still works via native/pocket collect (will_collect handoff).
grab.entry_coin_vended_locked = function(entry, _probe_i)
    if not entry then return false, "" end
    local in_coin, ctx = entry.lock_coin == true, entry.lock_coin_nm or ""
    if not in_coin then
        in_coin, ctx = grab.entry_in_coin_machine_context(entry)
    end
    if not in_coin then return false, "" end
    if ctx == nil or ctx == "" then ctx = entry.lock_coin_nm or "" end
    local box_i, box_nm = entry.box_interact, entry.box_interact_nm
    if not box_i or not managed_alive(box_i) then
        box_i, box_nm = nil, tostring(ctx)
        if grab.find_puzzle_container_interact then
            box_i, box_nm = grab.find_puzzle_container_interact(entry)
        end
        entry.box_interact = box_i
        entry.box_interact_nm = tostring(box_nm or ctx)
    else
        box_nm = entry.box_interact_nm or tostring(ctx)
    end
    if box_i then
        local hard, why = grab.probe_interact_hard_lock(box_i)
        if hard then return true, "coin_hard:" .. tostring(box_nm) .. ":" .. why end
        local success_n = 0
        local state_s = ""
        pcall(function() success_n = tonumber(box_i:get_field("InteractSuccessCount")) or 0 end)
        pcall(function() state_s = tostring(box_i:get_field("NowState") or "") end)
        if success_n > 0 or state_s:find("Success", 1, true) then
            return false, ""
        end
        return true, "coin_machine:" .. tostring(box_nm) .. ":not_success"
    end
    return true, "coin_machine:" .. tostring(ctx) .. ":no_fsm"
end

grab.entry_native_lock_context = function(entry)
    local out = { search = false, search_nm = "", coin = false, coin_nm = "", container = false, container_nm = "" }
    if not entry then return out end
    local sgo, snm = grab.search_box_parent_go(entry)
    if sgo then
        out.search = true
        out.search_nm = tostring(snm)
    end
    local cgo, cnm, cfsm = nil, "", nil
    if grab.entry_lock_container then
        cgo, cnm, cfsm = grab.entry_lock_container(entry)
    end
    if cgo or cfsm then
        out.container = true
        out.container_nm = tostring(cnm)
    end
    local in_coin, cnm_coin = grab.entry_in_coin_machine_context(entry)
    if in_coin then
        out.coin = true
        out.coin_nm = tostring(cnm_coin)
    end
    return out
end

grab.puzzle_container_parent_go = function(entry)
    if not entry then return nil, "" end
    local tf = entry.tf
    if not tf and entry.go then
        pcall(function() tf = entry.go:call("get_Transform") end)
    end
    if not tf then return nil, "" end
    local parent = nil
    pcall(function() parent = tf:call("get_Parent") end)
    tf = parent
    local n = 0
    while tf and n < 16 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        local nm = ""
        if go then nm = go_name(go) end
        if grab.is_puzzle_context_name(nm) then
            return go, nm
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return nil, ""
end

grab.probe_go_native_locked = function(go)
    if not go then return false, "" end
    local locked, why = false, ""
    grab.each_interact_on_go(go, function(comp)
        if locked then return end
        locked, why = grab.probe_interact_native_gate(comp)
    end)
    return locked, why
end

grab.probe_chain_native_locked = function(start_go)
    if not start_go then return false, "" end
    local tf = nil
    pcall(function() tf = start_go:call("get_Transform") end)
    if not tf then return false, "" end
    local n = 0
    while tf and n < 16 do
        n = n + 1
        local go = nil
        pcall(function() go = tf:call("get_GameObject") end)
        if go then
            local nm = go_name(go)
            local probe = (go == start_go)
            if not probe then
                probe = nm:find("InteractSearch", 1, true)
                    or (nm:find("DetailSearch", 1, true) and not nm:find("DetailSearchItem", 1, true))
                    or nm:find("HungBox", 1, true)
            end
            if probe then
                local l, w = grab.probe_go_native_locked(go)
                if l then
                    return true, go_name(go) .. ":" .. w
                end
            end
        end
        local nxt = nil
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return false, ""
end

grab.probe_interact_native_gate = function(interact)
    if not interact or not managed_alive(interact) then
        return false, "no_interact"
    end
    local isen, iok, wfsm, subpause = nil, nil, nil, nil
    pcall(function() isen = interact:get_field("IsEnable") end)
    pcall(function() iok = interact:get_field("IsInteractOk") end)
    if isen == false then return true, "IsEnable" end
    if iok == false then return true, "IsInteractOk" end
    pcall(function() wfsm = interact:get_field("WaitFsmExecuteOff") == true end)
    if wfsm then return true, "WaitFsm" end
    pcall(function() subpause = interact:get_field("SubInteractPause") == true end)
    if subpause then return true, "SubInteractPause" end
    local sub = nil
    pcall(function() sub = interact:get_field("SubInteractComp") end)
    if sub and managed_alive(sub) then
        local sl, sw = grab.probe_interact_native_gate(sub)
        if sl then return true, "SubInteract:" .. sw end
    end
    local mgr = get_interact_manager()
    if mgr then
        local permit, stop = nil, nil
        pcall(function() permit = mgr:call("isPermitInteract", interact) end)
        if permit == false then return true, "isPermitInteract" end
        pcall(function() stop = mgr:call("isTriggerInStopInteract", interact) == true end)
        if stop then return true, "stopInteract" end
    end
    return false, ""
end

grab.find_item_interact = function(entry)
    if not entry or not entry.item then return nil end
    if entry.item_interact and managed_alive(entry.item_interact) then
        return entry.item_interact
    end
    local mgr = get_interact_manager()
    if not mgr then return nil end
    local lists = { nil, nil }
    pcall(function() lists[1] = mgr:get_field("ListObj") end)
    pcall(function() lists[2] = mgr:get_field("ListObjInteractAuto") end)
    local li = 1
    while li <= 2 do
        local list = lists[li]
        li = li + 1
        local n = list_count(list)
        local i = 0
        while i < n do
            local interact = list_item(list, i)
            i = i + 1
            if interact then
                local ibase = nil
                pcall(function()
                    ibase = interact:get_field("ItemBase")
                    if ibase == nil then ibase = interact:get_field("_WeaponItem") end
                    if ibase == nil then ibase = interact:call("findItemBehavior") end
                end)
                if ibase and ibase == entry.item then
                    entry.item_interact = interact
                    return interact
                end
            end
        end
    end
    return nil
end

-- Refresh per-entry native-lock cache. force=true on scan / grab / near-hand.
grab.refresh_entry_native_lock = function(entry, force)
    if not entry then return false, "" end
    if grab.cfg.require_native_unlock == false then
        entry.lock_search = false
        entry.lock_search_nm = ""
        entry.lock_coin = false
        entry.lock_coin_nm = ""
        entry.native_locked = false
        entry.native_lock_why = ""
        entry.native_lock_t = now_s()
        return false, ""
    end
    local t = now_s()
    local ttl = 0.30
    if force ~= true
        and type(entry.native_lock_t) == "number"
        and (t - entry.native_lock_t) < ttl
    then
        return entry.native_locked == true, entry.native_lock_why or ""
    end

    local lctx = { search = false, search_nm = "", coin = false, coin_nm = "" }
    local sgo, snm = grab.search_box_parent_go(entry)
    if sgo then
        lctx.search = true
        lctx.search_nm = tostring(snm)
    end
    local ic_interact = entry.interact
    if not ic_interact and grab.attach_entry_interact then
        ic_interact = grab.attach_entry_interact(entry)
    elseif not ic_interact and grab.find_item_interact then
        ic_interact = grab.find_item_interact(entry)
    end
    local inspect_collect = false
    if grab.is_inspect_collect_pickup then
        inspect_collect = grab.is_inspect_collect_pickup(entry, ic_interact) == true
    end
    local in_coin, cnm = grab.entry_in_coin_machine_context(entry)
    if in_coin then
        lctx.coin = true
        lctx.coin_nm = tostring(cnm)
    end
    entry.lock_search = lctx.search == true
    entry.lock_search_nm = lctx.search_nm
    entry.lock_coin = lctx.coin == true
    entry.lock_coin_nm = lctx.coin_nm

    local locked, why = false, ""
    -- Inspect-collect floor pickups stay grabable unless a gimmick/box FSM is still closed.
    -- Do not use IsInteractOk here for those (VR look-angle). Search boxes that are not
    -- inspect-collect still use the existing chain/gate probe.
    if lctx.search and not inspect_collect then
        if entry.go then
            locked, why = grab.probe_chain_native_locked(entry.go)
            if locked then why = "chain:" .. why end
        end
        if not locked and entry.interact then
            locked, why = grab.probe_interact_native_gate(entry.interact)
        end
        if not locked and entry.item then
            local item_i = grab.find_item_interact(entry)
            if item_i then
                locked, why = grab.probe_interact_native_gate(item_i)
                if locked then why = "item:" .. why end
            end
        end
    end
    if not locked and grab.entry_lock_container then
        local _cgo, ctnm, cfsm = grab.entry_lock_container(entry)
        if cfsm then
            local cl, cw = grab.container_fsm_locked(cfsm)
            if cl then
                locked, why = true, "container:" .. tostring(ctnm) .. ":" .. tostring(cw)
            end
        end
    end
    if not locked and lctx.coin and grab.entry_coin_vended_locked then
        locked, why = grab.entry_coin_vended_locked(entry, entry.interact)
    end

    entry.native_locked = locked == true
    entry.native_lock_why = tostring(why or "")
    entry.native_lock_t = t
    return entry.native_locked, entry.native_lock_why
end

grab.entry_native_locked = function(entry, force)
    if grab.refresh_entry_native_lock then
        return grab.refresh_entry_native_lock(entry, force == true)
    end
    return false, ""
end

grab.interact_detail_locked = function(interact, search_go)
    if grab.cfg.require_native_unlock == false then return false, "" end
    if not interact then return false, "" end
    local pseudo = { go = search_go, search_go = search_go, interact = interact }
    if search_go then
        pcall(function() pseudo.tf = search_go:call("get_Transform") end)
    end
    local lctx = grab.entry_native_lock_context(pseudo)
    if not lctx.search and not lctx.coin and not lctx.container then return false, "" end
    if lctx.search then
        local locked, why = grab.probe_interact_native_gate(interact)
        if locked then return true, why end
        if search_go then
            locked, why = grab.probe_chain_native_locked(search_go)
            if locked then return true, "chain:" .. why end
        end
    end
    if lctx.container and grab.entry_lock_container then
        local _cgo, ctnm, cfsm = grab.entry_lock_container(pseudo)
        if cfsm then
            local cl, cw = grab.container_fsm_locked(cfsm)
            if cl then return true, "container:" .. tostring(ctnm) .. ":" .. tostring(cw) end
        end
    end
    if lctx.coin and grab.entry_coin_vended_locked then
        local locked, why = grab.entry_coin_vended_locked(pseudo, interact)
        if locked then return true, why end
    end
    return false, ""
end

grab.interact_native_locked = function(interact, entry, search_go)
    if grab.cfg.require_native_unlock == false then return false, "" end
    if entry then
        return grab.entry_native_locked(entry)
    end
    if search_go or interact then
        return grab.interact_detail_locked(interact, search_go)
    end
    return false, ""
end

local function pocket_suppress_prompt_ui(interact)
    -- Soft only: never close menus. Closing KeyHelpPlayable every frame
    -- also kills/reopens the native get-item popup â†’ flicker.
    if interact and managed_alive(interact) then
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
    end
end

local function pocket_block_press_a_prompt(interact)
    pocket_suppress_prompt_ui(interact)
    -- Only while we still need to fire A. After that, leave message/UI alone
    -- so the player can read what was pocketed.
    if (pocket_pad.press_left or 0) <= 0 then return end
    local mgr = get_interact_manager()
    if not mgr then return end
    pcall(function() mgr:set_field("IsNowDispKeyHelp", false) end)
end

local function pocket_hide_item_mesh()
    local go = pocket_pad.drive_go
    if not go or not managed_alive(go) then return end
    if pocket_pad.draw_was == nil then
        local before = true
        pcall(function() before = go:call("get_DrawSelf") == true end)
        pocket_pad.draw_was = before
    end
    pcall(function() go:call("set_DrawSelf", false) end)
end

local function pocket_restore_item_mesh()
    local go = pocket_pad.drive_go
    local was = pocket_pad.draw_was
    pocket_pad.drive_go = nil
    pocket_pad.draw_was = nil
    if was == nil or not go or not managed_alive(go) then return end
    pcall(function() go:call("set_DrawSelf", was == true) end)
end

local function pocket_cam_aim_pos()
    local cam = nil
    pcall(function() cam = sdk.get_primary_camera() end)
    if not cam then return nil end
    local wm = nil
    pcall(function()
        local go = cam:call("get_GameObject")
        local xf = go and go:call("get_Transform")
        if xf then wm = xf:call("get_WorldMatrix") end
    end)
    if not wm then
        pcall(function() wm = cam:call("get_WorldMatrix") end)
    end
    if not wm then return nil end
    local c = matrix_col(wm, 3)
    local f = vec3_normalize(matrix_col(wm, 2))
    if not is_vec3(c) or not is_vec3(f) then return nil end
    return {
        x = c.x + f.x * 0.42,
        y = c.y + f.y * 0.42,
        z = c.z + f.z * 0.42,
    }
end

local function pocket_restore_interact_relax()
    local interact = pocket_pad.interact
    local relax = pocket_pad.relax
    pocket_pad.relax = nil
    if not relax or not interact or not managed_alive(interact) then return end
    pcall(function()
        if relax.check_angle ~= nil then
            interact:set_field("IsCheckAngle", relax.check_angle == true)
        end
        if relax.ray_check ~= nil then
            interact:set_field("IsRayCheck", relax.ray_check == true)
        end
        if relax.cam_x ~= nil then interact:set_field("CameraInRateX", relax.cam_x) end
        if relax.cam_y ~= nil then interact:set_field("CameraInRateY", relax.cam_y) end
        if relax.cam_dist ~= nil then interact:set_field("CameraInDistMax", relax.cam_dist) end
    end)
end

local function pocket_restore_item_pose()
    local tf = pocket_pad.drive_tf
    local pos = pocket_pad.saved_pos
    local rot = pocket_pad.saved_rot
    pocket_pad.drive_tf = nil
    pocket_pad.saved_pos = nil
    pocket_pad.saved_rot = nil
    pocket_pad.moved_to_cam = false
    if not tf or not managed_alive(tf) then return false end
    if not is_vec3(pos) then return false end
    local ok = false
    pcall(function()
        tf:call("set_Position", pos)
        if is_quat(rot) then tf:call("set_Rotation", rot) end
        ok = true
    end)
    return ok
end

-- Pocket rival/select helpers continue on PK.

function PK.read_mgr_selection(mgr, want)
    local sel, now, near = nil, nil, nil
    if not mgr then return false, nil, nil, nil end
    pcall(function()
        sel = mgr:get_field("SelectedInteractObject")
        if sel == nil then sel = mgr:call("get_selectedInteractObject") end
    end)
    pcall(function() now = mgr:call("get_NowInteractObject") end)
    pcall(function() near = mgr:call("getInteractObjectBaseNearCameraCenter") end)
    local same = (want ~= nil and sel ~= nil and sel == want)
    return same, sel, now, near
end

function PK.disable_rival(obj)
    if not obj or not managed_alive(obj) then return false end
    local want = pocket_pad.interact
    if want and obj == want then return false end
    if type(pocket_pad.rivals) ~= "table" then pocket_pad.rivals = {} end
    for i = 1, #pocket_pad.rivals do
        if pocket_pad.rivals[i] and pocket_pad.rivals[i].obj == obj then
            return true
        end
    end
    local was_en, was_isen, was_ok, was_disp = true, true, true, true
    pcall(function() was_en = obj:call("get_Enabled") == true end)
    pcall(function() was_isen = obj:get_field("IsEnable") == true end)
    pcall(function() was_ok = obj:get_field("IsInteractOk") == true end)
    pcall(function() was_disp = obj:get_field("IsDispTargetKeyHelp") == true end)
    pocket_pad.rivals[#pocket_pad.rivals + 1] = {
        obj = obj,
        en = was_en,
        isen = was_isen,
        ok = was_ok,
        disp = was_disp,
    }
    -- Hard disable while A is injected (soft IsInteractOk-only was not enough;
    -- drawer still stole A). Full field restore happens in restore_rivals.
    pcall(function() obj:call("set_Enabled", false) end)
    pcall(function() obj:set_field("IsEnable", false) end)
    pcall(function() obj:set_field("IsInteractOk", false) end)
    pcall(function() obj:set_field("IsDispTargetKeyHelp", false) end)
    return true
end

function PK.restore_rivals()
    local list = pocket_pad.rivals
    pocket_pad.rivals = nil
    if type(list) == "table" then
        for i = 1, #list do
            local r = list[i]
            if r and r.obj and managed_alive(r.obj) then
                pcall(function() r.obj:call("set_Enabled", r.en == true) end)
                pcall(function() r.obj:set_field("IsEnable", r.isen == true) end)
                pcall(function() r.obj:set_field("IsInteractOk", r.ok == true) end)
                pcall(function() r.obj:set_field("IsDispTargetKeyHelp", r.disp == true) end)
            end
        end
    end
    -- Let world prompts reclaim selection (pocket item may be gone).
    local mgr = get_interact_manager()
    if mgr then
        pcall(function() mgr:call("resetSelect") end)
        pcall(function() mgr:call("set_NowInteractObject", nil) end)
        pcall(function() mgr:set_field("SelectedInteractObject", nil) end)
    end
end

function PK.rival_inert(obj, want)
    if not obj or obj == want then return true end
    local en, isen = true, true
    pcall(function() en = obj:call("get_Enabled") == true end)
    pcall(function() isen = obj:get_field("IsEnable") == true end)
    return (en ~= true) or (isen ~= true)
end

function PK.suppress_rival_prompts()
    local mgr = get_interact_manager()
    local want = pocket_pad.interact
    if not mgr or not want or not managed_alive(want) then return 0, false end
    local n = 0
    local same, sel, now, near = PK.read_mgr_selection(mgr, want)
    if now and now ~= want then
        if PK.disable_rival(now) then n = n + 1 end
        pcall(function() mgr:call("set_NowInteractObject", nil) end)
    end
    if near and near ~= want then
        if PK.disable_rival(near) then n = n + 1 end
    end
    if sel and sel ~= want then
        if PK.disable_rival(sel) then n = n + 1 end
    end
    -- Re-assert item selection after clearing rivals.
    pcall(function() mgr:call("selectObj", want) end)
    pcall(function() mgr:set_field("SelectedInteractObject", want) end)
    pcall(function() mgr:call("set_NowInteractObject", want) end)
    same, sel, now, near = PK.read_mgr_selection(mgr, want)
    local clean = same == true
        and (now == nil or now == want or PK.rival_inert(now, want))
        and (near == nil or near == want or PK.rival_inert(near, want))
    return n, clean == true
end

function PK.permit_retval(retval)
    if (pocket_pad.frames or 0) <= 0 then
        return retval
    end
    if pocket_pad.gate_block == true then
        return sdk.to_ptr(0)
    end
    return sdk.to_ptr(1)
end

-- Generic cinematic / special-anim pickup detection (not item-id lists).
-- Proven markers (runtime Handgun_M19):
--   app.InteractWeapon / CH9InteractWeapon.IsGetEventEnabled
--   IsDirectInventryIn == false on item interacts
--   InteractEventAction with EventSettings (event camera / motion)
function PK.interact_has_item(interact)
    local item = nil
    pcall(function()
        item = interact:get_field("ItemBase")
            or interact:get_field("_WeaponItem")
        if item == nil then item = interact:call("findItemBehavior") end
    end)
    return item ~= nil, item
end

function PK.interact_event_action_count(interact)
    local n = 0
    pcall(function()
        local iea = interact:get_field("InteractEventAction")
        if iea == nil then iea = interact:get_field("_InteractEventAction") end
        if iea == nil then return end
        local list = iea:get_field("EventSettings")
        if list then n = tonumber(list:call("get_Count")) or 0 end
    end)
    return n
end

function PK.interact_triggers_cinematic(interact)
    if not interact or not managed_alive(interact) then return false, "" end
    local reason = ""
    local hit = false
    pcall(function()
        if interact:get_field("IsGetEventEnabled") == true then
            hit = true
            reason = "IsGetEventEnabled"
            return
        end
        local event_mode = nil
        pcall(function() event_mode = interact:call("get_IsEventMode") end)
        if event_mode == true then
            hit = true
            reason = "IsEventMode"
            return
        end
        local has_item = select(1, PK.interact_has_item(interact))
        if not has_item then return end
        if interact:get_field("IsDirectInventryIn") == false then
            hit = true
            reason = "IsDirectInventryIn=false"
            return
        end
        if PK.interact_event_action_count(interact) > 0 then
            hit = true
            reason = "InteractEventAction"
            return
        end
        -- Do not match bare InteractWeapon presence: every instance has
        -- InteractEventAction field; use flags / EventSettings count above.
    end)
    return hit, reason
end

-- Impl assigned later (needs pocket helpers / resolve_hold_visual defined first).
function PK.fire_search_native(interact)
    local out = { start = "", mgr = "" }
    if not interact or not managed_alive(interact) then
        out.start = "no_interact"
        return out
    end
    local player = nil
    pcall(function()
        local r = get_re8vr()
        if r then player = r.player end
    end)
    if player then
        local ok, res = pcall(function() return interact:call("startInteract", player) end)
        out.start = ok and "ok" or ("err:" .. tostring(res))
    else
        out.start = "no_player"
    end
    local mgr = get_interact_manager()
    if mgr then
        local ok, res = pcall(function() return mgr:call("interactStart", interact) end)
        out.mgr = ok and "ok" or ("err:" .. tostring(res))
    else
        out.mgr = "no_mgr"
    end
    return out
end

function PK.try_grab_native_cinematic(hand_key, entry)
    local impl = PK._arm_grab_native_cinematic
    if type(impl) ~= "function" then return false end
    local ok, res = pcall(impl, hand_key, entry)
    if not ok then
        return false
    end
    return res == true
end

function PK.pocket_player_y()
    local y = nil
    pcall(function()
        local tf = get_player_transform()
        if not tf then return end
        local p = tf:call("get_Position")
        if p then y = p.y end
    end)
    return y
end

function PK.pocket_force_move_get()
    local v = nil
    pcall(function()
        local mgr = get_interact_manager()
        if mgr then v = mgr:call("get_isForceInteractMove") end
    end)
    return v == true
end

local function pocket_force_select_interact(interact)
    if not interact or not managed_alive(interact) then
        return false, false
    end
    local mgr = get_interact_manager()
    if not mgr then return false, false end
    local selected_ok = false
    local same = false
    pcall(function()
        mgr:call("selectObj", interact)
        selected_ok = true
    end)
    pcall(function() mgr:set_field("SelectedInteractObject", interact) end)
    pcall(function()
        local sel = mgr:get_field("SelectedInteractObject")
        if sel == nil then sel = mgr:call("get_selectedInteractObject") end
        same = (sel ~= nil and sel == interact)
    end)
    -- Soft-block Press-A prompt only while A is still being injected.
    pocket_block_press_a_prompt(interact)
    return selected_ok, same
end

local function pocket_place_on_look_ray(interact)
    local aim = pocket_cam_aim_pos()
    if not is_vec3(aim) then return false end
    local tf = pocket_pad.drive_tf
    if tf and managed_alive(tf) then
        pcall(function()
            tf:call("set_Position", aim)
            pocket_pad.moved_to_cam = true
        end)
    end
    -- Hide mesh while on look ray so the pop-in isn't visible.
    pocket_hide_item_mesh()
    if interact and managed_alive(interact) then
        pcall(function() interact:set_field("CheckPos", aim) end)
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
    end
    return true
end

local function pocket_relax_look_gates(interact)
    if not interact or not managed_alive(interact) then return false end
    local relax = {
        check_angle = nil,
        ray_check = nil,
        cam_x = nil,
        cam_y = nil,
        cam_dist = nil,
    }
    pcall(function() relax.check_angle = interact:get_field("IsCheckAngle") end)
    pcall(function() relax.ray_check = interact:get_field("IsRayCheck") end)
    pcall(function() relax.cam_x = interact:get_field("CameraInRateX") end)
    pcall(function() relax.cam_y = interact:get_field("CameraInRateY") end)
    pcall(function() relax.cam_dist = interact:get_field("CameraInDistMax") end)
    pocket_pad.relax = relax
    pcall(function() interact:set_field("IsCheckAngle", false) end)
    pcall(function() interact:set_field("IsRayCheck", false) end)
    pcall(function() interact:set_field("CameraInRateX", 1.0) end)
    pcall(function() interact:set_field("CameraInRateY", 1.0) end)
    pcall(function()
        local d = tonumber(relax.cam_dist) or 2.0
        if d < 12.0 then d = 12.0 end
        interact:set_field("CameraInDistMax", d)
    end)
    return true
end

local function pocket_item_state_name(item)
    local name = ""
    pcall(function()
        local st = item:call("getItemState")
        if st == nil then return end
        local map = grab._itemstate_names
        if type(map) ~= "table" then
            map = {}
            grab._itemstate_names = map
            pcall(function()
                local td = sdk.find_type_definition("app.Item.ITEMSTATE")
                if not td then return end
                local names = {
                    "CHARA_HOLD", "DROP_SET", "EQUIP_MAIN", "EQUIP_SUB",
                    "INVENTRY_IN", "LOST", "LOST_NOSAVE", "SCENE_SET",
                }
                local ni = 1
                while names[ni] do
                    local fn = names[ni]
                    ni = ni + 1
                    local f = td:get_field(fn)
                    if f then
                        local okv, v = pcall(function() return f:get_data(nil) end)
                        if okv and v ~= nil then
                            map[tostring(v)] = fn
                            local nv = tonumber(tostring(v))
                            if nv ~= nil then map[tostring(nv)] = fn end
                            pcall(function()
                                local iv = v.value__
                                if iv == nil and v.get_field then
                                    iv = v:get_field("value__")
                                end
                                if iv ~= nil then map[tostring(iv)] = fn end
                            end)
                        end
                    end
                end
            end)
        end
        local mapped = map[tostring(st)]
        if (type(mapped) ~= "string" or mapped == "") then
            pcall(function()
                local iv = st
                if type(st) ~= "number" then
                    iv = st.value__
                    if iv == nil and st.get_field then
                        iv = st:get_field("value__")
                    end
                end
                mapped = map[tostring(iv)]
            end)
        end
        if type(mapped) == "string" and mapped ~= "" then
            name = mapped
        else
            name = tostring(st)
        end
    end)
    return name
end

local function pocket_pickup_succeeded()
    -- Full inventory is decided only BEFORE A (try_pocket_insert).
    -- Do not re-query isItemFull/isCanAddItem after A: a successful insert
    -- often makes those return "full/no" while the world GO still exists.
    if pocket_pad.inv_full == true then return false end
    if pocket_pad.can_add_before == false then return false end
    if pocket_pad.did_press ~= true then return false end
    -- A must have been injected while no rival prompt owned Now/Near.
    if pocket_pad.a_clean ~= true then return false end

    -- Grab-native / cinematic pickups must NEVER be treated as pocket success.
    -- Runtime: inject window ends before is_in_cutscene flips; orphan-success
    -- then despawns the event source and freezes the cutscene.
    if pocket_pad.from_grab_native == true or pocket_pad.skip_pose == true then
        return false
    end
    if pocket_pad.interact and PK.interact_triggers_cinematic(pocket_pad.interact) then
        return false
    end

    local item = pocket_pad.item
    local reason = "no_item"
    local ok = false
    if item and managed_alive(item) then
        local st_name = pocket_item_state_name(item)
        if st_name:find("INVENTRY_IN", 1, true) or st_name:find("INVENTORY", 1, true) then
            ok, reason = true, "state_inventory"
        elseif st_name:find("LOST", 1, true) then
            ok, reason = true, "state_lost"
        else
            local drop = true
            pcall(function() drop = item:call("isDropOrSceneSet") == true end)
            if drop == false then
                ok, reason = true, "not_drop_or_scene"
            elseif type(pocket_pad.rivals) == "table" and #pocket_pad.rivals > 0 then
                ok, reason = false, "still_world_with_rivals"
            else
                -- Still a world drop. If a cinematic already started, do NOT
                -- claim orphan-success (despawn would kill the event source).
                local in_cine = false
                pcall(function()
                    local r = get_re8vr()
                    in_cine = r ~= nil and r.is_in_cutscene == true
                end)
                if in_cine then
                    ok, reason = false, "still_world_in_cutscene"
                else
                    ok, reason = true, "orphan_still_world_no_rivals"
                end
            end
        end
        return ok
    end
    return false
end

grab.interact_item_in_inventory = function(interact)
    if not interact then return false end
    local item = nil
    pcall(function() item = interact:get_field("ItemBase") end)
    if not item then
        pcall(function() item = interact:call("findItemBehavior") end)
    end
    if not item or not managed_alive(item) then return false end
    local st = pocket_item_state_name(item)
    return st:find("INVENTRY_IN", 1, true) ~= nil
        or st:find("INVENTORY", 1, true) ~= nil
end

grab.interact_should_block_grab = function(interact)
    if not interact or not managed_alive(interact) then return true end
    if grab.interact_pocket_banned(interact) then return true end
    if grab.interact_item_in_inventory(interact) then return true end
    local after = false
    pcall(function() after = interact:get_field("IsAfterInventryIn") == true end)
    if after and grab.interact_item_in_inventory(interact) then return true end
    return false
end

grab.sweep_collected_detail_search = function()
    local e = grab.pocket.pending_despawn
    if type(e) ~= "table" then return end
    pocket_despawn_entry(e)
end

grab.heal_world_bomb_interacts = function()
    local mgr = get_interact_manager()
    if not mgr then return end
    local list = nil
    pcall(function() list = mgr:get_field("ListObj") end)
    if not list then return end
    local n = list_count(list)
    local i = 0
    while i < n do
        local interact = list_item(list, i)
        i = i + 1
        if interact and managed_alive(interact) then
            local item = nil
            pcall(function() item = interact:get_field("ItemBase") end)
            if not item then
                pcall(function() item = interact:call("findItemBehavior") end)
            end
            local id = ""
            pcall(function()
                if item then id = tostring(item:get_field("ItemDataID") or "") end
            end)
            if type(id) == "string" and id:lower():find("bomb", 1, true) then
                local st = pocket_item_state_name(item)
                local skip = st:find("INVENTRY_IN", 1, true) ~= nil
                    or st:find("INVENTORY", 1, true) ~= nil
                    or st:find("EQUIP", 1, true) ~= nil
                if not skip then
                    pcall(function() interact:call("set_Enabled", true) end)
                    pcall(function() interact:set_field("IsEnable", true) end)
                    pcall(function() interact:set_field("IsInteractOk", true) end)
                    pcall(function() interact:set_field("IsDispTargetKeyHelp", true) end)
                    pcall(function() interact:call("set_Valid", true) end)
                end
            end
        end
    end
end

grab.tick_collected_ghost_cleanup = function()
    local pending = grab.pocket.pending_despawn
    if type(pending) ~= "table" then return end
    local now = now_s()
    if (now - (grab._ghost_sweep_t or 0)) < 0.20 then return end
    grab._ghost_sweep_t = now
    grab.sweep_collected_detail_search()
end

grab.pocket_ban_interact = function(interact)
    if not interact then return end
    local addr = nil
    pcall(function() addr = tostring(interact:get_address()) end)
    if not addr then return end
    local bans = grab.pocket.banned_interact_addr
    if type(bans) ~= "table" then
        bans = {}
        grab.pocket.banned_interact_addr = bans
    end
    bans[addr] = true
end

grab.interact_pocket_banned = function(interact)
    if not interact then return false end
    local addr = nil
    pcall(function() addr = tostring(interact:get_address()) end)
    local bans = grab.pocket.banned_interact_addr
    return addr ~= nil and type(bans) == "table" and bans[addr] == true
end

grab.collect_pocket_blocked = function(interact, go)
    if grab.interact_pocket_banned(interact) then return true end
    local e = grab.pocket.pending_despawn
    if type(e) == "table" then
        if interact and e.interact and interact == e.interact then return true end
        if go and e.drive_go and go == e.drive_go then return true end
        if go and e.search_go and go == e.search_go then return true end
        if go and e.go and go == e.go then return true end
    end
    local k = go and go_key(go) or nil
    local ban = grab.pocket.despawn_ban
    if k and type(ban) == "table" and ban[k] == true then return true end
    return false
end

local function pocket_ban_go(go)
    if not go then return end
    local ban = grab.pocket.despawn_ban
    if type(ban) ~= "table" then
        ban = {}
        grab.pocket.despawn_ban = ban
    end
    local k = go_key(go)
    if k then ban[k] = true end
end

local function pocket_hard_hide_go(go_obj, ways, tag)
    if not go_obj or not managed_alive(go_obj) then return end
    pcall(function() go_obj:call("set_DrawSelf", false) end)
    pcall(function() go_obj:call("set_UpdateSelf", false) end)
    pcall(function()
        local tf = go_obj:call("get_Transform")
        if tf then
            tf:call("set_Position", Vector3f.new(0.0, -5000.0, 0.0))
        end
    end)
    if destroy_moved_go(go_obj) and ways then
        ways[#ways + 1] = tag
    end
    untrack_moved_go(go_obj)
    pocket_ban_go(go_obj)
end

-- Despawn world orphan after successful A. drive_go is often only the mesh
-- child â€” also kill Item GO / interact GO. Never destroyItem if already INVENTRY_IN.
local function pocket_despawn_entry(e)
    if type(e) ~= "table" then return {} end
    local ways = {}
    local interact = e.interact
    local item = e.item
    local drive_go = e.drive_go
    local go = e.go
    local item_go = e.item_go
    if (not item_go) and item and managed_alive(item) then
        pcall(function() item_go = item:call("get_GameObject") end)
        e.item_go = item_go
    end


    -- Never destroy cinematic / event-pickup sources (even pre-cutscene race).
    do
        local cine_interact = false
        if interact and managed_alive(interact) then
            cine_interact = select(1, PK.interact_triggers_cinematic(interact))
        end
        if cine_interact or e.from_grab_native == true or e.skip_pose == true then
            return { "skipped_cinematic" }
        end
    end

    -- Item is already collected (LOST / inventory). Do not disable the
    -- InteractDetailSearch: planted LiquidBombs reuse it, and IsEnable=false
    -- kills native pickup prompts.
    if interact and managed_alive(interact) then
        ways[#ways + 1] = "interact_keep"
    end

    local in_inv = false
    local still_world = false
    local st_name = ""
    if item and managed_alive(item) then
        st_name = pocket_item_state_name(item)
        in_inv = st_name:find("INVENTRY_IN", 1, true) ~= nil
            or st_name:find("INVENTORY", 1, true) ~= nil
        local already_lost = st_name:find("LOST", 1, true) ~= nil
        if (not in_inv) and (not already_lost) then
            still_world = true
            pcall(function()
                if item:call("isDropOrSceneSet") ~= true then
                    still_world = false
                end
            end)
        end
        pcall(function() item:call("itemMegusuriDisp", false) end)
        local megu_icon = e.megu_icon
        local megu_go = e.megu_go
        if not megu_icon then
            pcall(function() megu_icon = item:get_field("MeguIcon") end)
        end
        if not megu_go then
            pcall(function() megu_go = item:get_field("MeguObj") end)
        end
        if megu_icon then
            close_menu_ui(megu_icon)
            ways[#ways + 1] = "megu_icon_close"
        end
        if megu_go and megu_go ~= item_go then
            pcall(function() megu_go:call("set_DrawSelf", false) end)
            pcall(function() megu_go:call("set_UpdateSelf", false) end)
            ways[#ways + 1] = "hide_megu"
        end
        -- Pocket insert already succeeded. Never destroyItem / changeStateLost:
        -- that Item is (or becomes) the inventory object later used to plant.
        if in_inv then
            ways[#ways + 1] = "already_inv"
        elseif already_lost then
            ways[#ways + 1] = "already_lost"
        else
            ways[#ways + 1] = "not_world_drop"
        end
        still_world = false
    end

    -- Hide leftover world mesh/interact. Do not destroy, teleport, or hide
    -- the Item GO itself (planted LiquidBomb reuses that object).
    local function hide_no_destroy(go_obj, tag)
        if not go_obj or not managed_alive(go_obj) then return end
        if item_go and go_obj == item_go then return end
        pcall(function() go_obj:call("set_DrawSelf", false) end)
        pcall(function() go_obj:call("set_UpdateSelf", false) end)
        ways[#ways + 1] = tag
        untrack_moved_go(go_obj)
    end
    hide_no_destroy(drive_go, "hide_drive")
    if e.search_go and e.search_go ~= drive_go then
        hide_no_destroy(e.search_go, "hide_search")
    end
    if interact then
        local igo = nil
        pcall(function() igo = interact:call("get_GameObject") end)
        if igo and igo ~= drive_go and igo ~= e.search_go then
            hide_no_destroy(igo, "hide_interact_go")
        end
    end
    if go and go ~= drive_go then
        hide_no_destroy(go, "hide_go")
    end

    return ways
end

local function pocket_cleanup_world_item()
    local item = pocket_pad.item
    local item_go = nil
    if item and managed_alive(item) then
        pcall(function() item_go = item:call("get_GameObject") end)
    end
    local entry = {
        item = item,
        interact = pocket_pad.interact,
        drive_go = pocket_pad.drive_go,
        go = pocket_pad.go,
        search_go = pocket_pad.search_go,
        item_go = item_go,
        megu_go = pocket_pad.megu_go,
        megu_icon = pocket_pad.megu_icon,
    }
    local ways = pocket_despawn_entry(entry)

    pocket_pad.drive_tf = nil
    pocket_pad.saved_pos = nil
    pocket_pad.saved_rot = nil
    pocket_pad.moved_to_cam = false
    pocket_pad.drive_go = nil
    pocket_pad.draw_was = nil
    pocket_pad.go = nil
    pocket_pad.item = nil
    pocket_pad.megu_go = nil
    pocket_pad.megu_icon = nil
    return ways
end

local function pocket_queue_pending_despawn()
    local item = pocket_pad.item
    local item_go = nil
    if item and managed_alive(item) then
        pcall(function() item_go = item:call("get_GameObject") end)
    end
    -- Never queue despawn for cinematic grab-native pickups.
    if pocket_pad.from_grab_native == true or pocket_pad.skip_pose == true then
        return
    end
    if pocket_pad.interact and PK.interact_triggers_cinematic(pocket_pad.interact) then
        return
    end
    local search_go = pocket_pad.search_go
    local interact_go = nil
    if pocket_pad.interact then
        pcall(function() interact_go = pocket_pad.interact:call("get_GameObject") end)
    end
    pocket_ban_go(search_go)
    if pocket_pad.drive_go and pocket_pad.drive_go ~= item_go then
        pocket_ban_go(pocket_pad.drive_go)
    end
    if pocket_pad.go and pocket_pad.go ~= item_go and pocket_pad.go ~= pocket_pad.drive_go then
        pocket_ban_go(pocket_pad.go)
    end
    if interact_go and interact_go ~= item_go then
        pocket_ban_go(interact_go)
    end
    if pocket_pad.interact then
        grab.pocket_ban_interact(pocket_pad.interact)
    end
    local wait_inspect = pocket_pad.inspect_collect == true
    if wait_inspect and pocket_pad.interact then
        local igapi = rawget(_G, "__vr_inspect_grab_api")
        if igapi and igapi.on_collect_pocketed then
            pcall(function()
                igapi.on_collect_pocketed(
                    pocket_pad.interact,
                    pocket_pad.search_go,
                    pocket_pad.drive_go,
                    pocket_pad.item_id
                )
            end)
        end
    end
    grab.pocket.pending_despawn = {
        item = item,
        interact = pocket_pad.interact,
        drive_go = pocket_pad.drive_go,
        go = pocket_pad.go,
        search_go = search_go,
        item_go = item_go,
        megu_go = pocket_pad.megu_go,
        megu_icon = pocket_pad.megu_icon,
        item_id = pocket_pad.item_id,
        from_grab_native = false,
        skip_pose = false,
        wait_inspect_close = wait_inspect,
        frames_left = wait_inspect and 9999 or 20,
    }
end

local function tick_pocket_pending_despawn()
    local e = grab.pocket.pending_despawn
    if type(e) ~= "table" then return end
    -- Do not keep destroying while a pickup cinematic owns the item.
    do
        local in_cine = false
        pcall(function()
            local r = get_re8vr()
            in_cine = r ~= nil and r.is_in_cutscene == true
        end)
        if in_cine then
            grab.pocket.pending_despawn = nil
            grab.pocket.despawn_ban = {}
            grab.pocket.banned_interact_addr = {}
            return
        end
    end
    if e.wait_inspect_close == true then
        if e.interact and managed_alive(e.interact) then
            pcall(function() e.interact:set_field("IsDispTargetKeyHelp", false) end)
        end
        if e.drive_go and managed_alive(e.drive_go) and e.drive_go ~= e.item_go then
            pcall(function() e.drive_go:call("set_DrawSelf", false) end)
            pcall(function() e.drive_go:call("set_UpdateSelf", false) end)
        end
        if e.search_go and managed_alive(e.search_go) and e.search_go ~= e.drive_go and e.search_go ~= e.item_go then
            pcall(function() e.search_go:call("set_DrawSelf", false) end)
            pcall(function() e.search_go:call("set_UpdateSelf", false) end)
        end
        if e.interact then
            grab.pocket_ban_interact(e.interact)
        end
        local inspect_open = grab.search_inspect_active()
        if inspect_open then
            e.frames_left = 9999
            return
        end
        e.wait_inspect_close = false
        if (tonumber(e.frames_left) or 0) > 20 then
            e.frames_left = 20
        end
        pocket_despawn_entry(e)
        grab.sweep_collected_detail_search()
        grab.pocket.pending_despawn = nil
        grab.pocket.despawn_ban = {}
        grab.pocket.banned_interact_addr = {}
        return
    end
    local left = tonumber(e.frames_left) or 0
    if left <= 0 then
        grab.pocket.pending_despawn = nil
        grab.pocket.despawn_ban = {}
        grab.pocket.banned_interact_addr = {}
        return
    end
    e.frames_left = left - 1
    pocket_despawn_entry(e)
    grab.pocket.pending_despawn = nil
    grab.pocket.despawn_ban = {}
    grab.pocket.banned_interact_addr = {}
end

local function pocket_start_drop_fall()
    local hand_key = pocket_pad.hand_key or "rh"
    local tf = pocket_pad.drive_tf
    local drive_go = pocket_pad.drive_go
    local go = pocket_pad.go
    local interact = pocket_pad.interact
    local item = pocket_pad.item

    -- Unhide mesh; keep refs for fall ownership.
    if drive_go and managed_alive(drive_go) and pocket_pad.draw_was ~= nil then
        pcall(function() drive_go:call("set_DrawSelf", pocket_pad.draw_was == true) end)
    end
    pocket_pad.draw_was = nil

    if pocket_pad.saved_pos and tf and managed_alive(tf) then
        pcall(function()
            tf:call("set_Position", pocket_pad.saved_pos)
            if is_quat(pocket_pad.saved_rot) then
                tf:call("set_Rotation", pocket_pad.saved_rot)
            end
        end)
    end

    if interact and managed_alive(interact) then
        pcall(function() interact:call("set_Enabled", true) end)
        pcall(function() interact:set_field("IsEnable", true) end)
    end

    if not tf or not managed_alive(tf) then
        return false
    end
    if grab.cfg.fall_on_release ~= true then
        return true
    end

    local phys = ensure_fall_phys(hand_key)
    if not phys or not phys.begin then return false end

    local wpos = nil
    pcall(function() wpos = tf:call("get_Position") end)
    if not is_vec3(wpos) then wpos = pocket_pad.saved_pos end
    local wrot = read_go_rot(tf)
    if not is_vec3(wpos) then return false end

    clear_fall(hand_key, true)
    local ok = select(1, phys.begin(tf, wpos, wrot, {
        from_hand = true,
        vx = 0.0,
        vy = 0.0,
        vz = 0.0,
    }))
    if not ok then return false end
    pcall(function()
        phys.tick(1.0 / 90.0)
        phys.apply_pose(tf)
    end)

    local fall = grab.fall[hand_key]
    fall.active = true
    fall.drive_tf = tf
    fall.drive_go = drive_go
    fall.go = go
    fall.tf = nil
    fall.mesh = nil
    fall.visual_src = ""
    fall.interact = interact
    fall.interact_was_enabled = true
    fall.mesh_ignore_before = nil
    fall.ui_hidden = nil
    fall.keyhelp_was_disp = nil
    fall.kh_force_hide = nil
    fall.held_item = item
    fall.item = item
    fall.item_id = nil
    if item and managed_alive(item) then
        local id = nil
        pcall(function() id = item:get_field("ItemDataID") end)
        if type(id) ~= "string" or id == "" then
            pcall(function() id = tostring(item:call("getItemDataId", false) or "") end)
        end
        if type(id) == "string" and id ~= "" then
            fall.item_id = id
            fall.name = id
        end
    end
    fall.key = nil
    fall.state = "FALLING"
    fall.last_err = "pocket_full_drop"
    fall.floor_se_played = false
    return true
end

local function pocket_finish_confirm(_reason)
    -- Full was decided before A only. Re-checking after A false-positives
    -- on successful inserts and leaves an orphan world mesh.
    local full = pocket_pad.inv_full == true or pocket_pad.can_add_before == false
    local succeeded = (not full) and pocket_pickup_succeeded()

    -- Cinematic handoff FIRST: do not resetSelect / restore gates / re-teleport
    -- while the event camera is taking over (causes wild camera).
    -- Also hand off AFTER A for grab-native BEFORE cutscene flag flips â€” otherwise
    -- orphan-success despawns the source and freezes (proven in logs).
    do
        local in_cine = false
        pcall(function()
            local r = get_re8vr()
            in_cine = r ~= nil and r.is_in_cutscene == true
        end)
        local grab_native = (pocket_pad.from_grab_native == true
            or pocket_pad.skip_pose == true)
            and pocket_pad.from_search_box ~= true
        local want_handoff = not full and (
            (in_cine and (pocket_pad.did_press == true or grab_native))
            or (grab_native and pocket_pad.did_press == true)
        )
        if want_handoff then
            grab.pocket.pending_despawn = nil
            -- Put item back to world spawn once for event framing (if we moved it).
            if pocket_pad.cine_pose_restored ~= true
                and pocket_pad.moved_to_cam == true
                and pocket_pad.drive_tf
                and managed_alive(pocket_pad.drive_tf)
                and is_vec3(pocket_pad.saved_pos)
            then
                pcall(function()
                    pocket_pad.drive_tf:call("set_Position", pocket_pad.saved_pos)
                    if is_quat(pocket_pad.saved_rot) then
                        pocket_pad.drive_tf:call("set_Rotation", pocket_pad.saved_rot)
                    end
                end)
                pocket_pad.moved_to_cam = false
                pocket_pad.cine_pose_restored = true
            end
            -- Unhide mesh only; do not keep nudging transforms.
            if pocket_pad.drive_go and managed_alive(pocket_pad.drive_go) and pocket_pad.draw_was ~= nil then
                pcall(function()
                    pocket_pad.drive_go:call("set_DrawSelf", pocket_pad.draw_was == true)
                end)
            end
            if pocket_pad.interact and managed_alive(pocket_pad.interact) then
                pcall(function()
                    pocket_pad.interact:call("set_Enabled", true)
                    pocket_pad.interact:set_field("IsEnable", true)
                    pocket_pad.interact:set_field("IsInteractOk", true)
                end)
            end
            -- Defer rival/select restore until cutscene ends (resetSelect mid-event
            -- fights cinematic camera).
            grab._pocket_defer_rivals = pocket_pad.rivals
            grab._pocket_defer_relax = {
                interact = pocket_pad.interact,
                relax = pocket_pad.relax,
            }
            -- Prevent grip-held re-arm while cutscene / defer is active.
            pcall(function()
                grab._grab_native_cool_until = now_s() + 2.5
            end)
            pocket_pad.rivals = nil
            pocket_pad.relax = nil
            grab.ui.pocket_status = in_cine and "cinematic handoff" or "cine handoff wait"
            pocket_pad.interact = nil
            pocket_pad.item = nil
            pocket_pad.go = nil
            pocket_pad.button = nil
            pocket_pad.frames = 0
            pocket_pad.press_left = 0
            pocket_pad.edge = false
            pocket_pad.did_press = false
            pocket_pad.inv_full = false
            pocket_pad.can_add_before = nil
            pocket_pad.a_clean = false
            pocket_pad.select_ok_ever = false
            pocket_pad.select_fail_n = 0
            pocket_pad.drive_tf = nil
            pocket_pad.saved_pos = nil
            pocket_pad.saved_rot = nil
            pocket_pad.moved_to_cam = false
            pocket_pad.drive_go = nil
            pocket_pad.draw_was = nil
            pocket_pad.cine_pose_restored = false
            pocket_pad.native_event = false
            pocket_pad.native_start_ok = false
            pocket_pad.world_pos = nil
            pocket_pad.world_rot = nil
            pocket_pad.near_check = nil
            pocket_pad.player_y0 = nil
            pocket_pad.skip_pose = false
            pocket_pad.from_grab_native = false
            pocket_pad.from_search_box = false
            grab._pocket_busy = false
            return
        end
    end

    pocket_restore_interact_relax()
    PK.restore_rivals()

    if succeeded then
        pocket_queue_pending_despawn()
        if pocket_pad.inspect_collect ~= true then
            pocket_cleanup_world_item()
        end
        if pocket_pad.inspect_collect == true and pocket_pad.interact then
            local igapi = rawget(_G, "__vr_inspect_grab_api")
            if igapi and igapi.on_collect_pocketed then
                pcall(function()
                    igapi.on_collect_pocketed(
                        pocket_pad.interact,
                        pocket_pad.search_go,
                        pocket_pad.drive_go,
                        pocket_pad.item_id
                    )
                end)
            end
        end
        grab.ui.pocket_status = (pocket_pad.inspect_collect == true) and "pocketed+inspect_wait" or "pocketed+despawn"
    else
        -- Grab-native cinematic leave-world path: nothing to drop/restore.
        if pocket_pad.from_search_box == true then
            grab.ui.pocket_status = "native search"
        elseif pocket_pad.from_grab_native == true or pocket_pad.skip_pose == true then
            grab.ui.pocket_status = "native cine miss"
        else
            if full then
                pocket_full_haptic(pocket_pad.hand_key or "rh")
            end
            local dropped = pocket_start_drop_fall()
            if not dropped then
                if pocket_pad.drive_tf and managed_alive(pocket_pad.drive_tf) then
                    pocket_restore_item_pose()
                    pocket_restore_item_mesh()
                end
            else
                pocket_pad.drive_tf = nil
                pocket_pad.saved_pos = nil
                pocket_pad.saved_rot = nil
                pocket_pad.moved_to_cam = false
                pocket_pad.drive_go = nil
                pocket_pad.go = nil
                pocket_pad.draw_was = nil
            end
            grab.ui.pocket_status = full and "inventory full â†’ drop" or "pocket restore"
        end
    end

    pocket_pad.interact = nil
    pocket_pad.item = nil
    pocket_pad.go = nil
    pocket_pad.button = nil
    pocket_pad.frames = 0
    pocket_pad.press_left = 0
    pocket_pad.edge = false
    pocket_pad.did_press = false
    pocket_pad.inv_full = false
    pocket_pad.can_add_before = nil
    pocket_pad.a_clean = false
    pocket_pad.select_ok_ever = false
    pocket_pad.select_fail_n = 0
    grab._pocket_busy = false
    pocket_pad.native_event = false
    pocket_pad.native_start_ok = false
    pocket_pad.world_pos = nil
    pocket_pad.world_rot = nil
    pocket_pad.near_check = nil
    pocket_pad.player_y0 = nil
    pocket_pad.skip_pose = false
    pocket_pad.from_grab_native = false
    pocket_pad.from_search_box = false
    pocket_pad.inspect_collect = false
    pocket_pad.search_go = nil
end

local function pocket_pad_device()
    local dev = nil
    pcall(function()
        local padman = sdk.get_managed_singleton("app.PadManager")
        if not padman then return end
        local mp = padman:call("get_activePad")
        if not mp then mp = padman:call("get_mergedPad") end
        if mp then dev = mp:get_field("Device") end
    end)
    return dev
end

local function pocket_inject_pad()
    if (pocket_pad.frames or 0) <= 0 or not pocket_pad.button then return end

    -- If A already started a cinematic, stop look-ray teleports (camera feedback)
    -- and hand off immediately.
    do
        local in_cine = false
        pcall(function()
            local r = get_re8vr()
            in_cine = r ~= nil and r.is_in_cutscene == true
        end)
        if in_cine and (pocket_pad.did_press == true
            or pocket_pad.from_grab_native == true
            or pocket_pad.skip_pose == true)
        then
            pocket_pad.frames = 0
            pocket_pad.press_left = 0
            pocket_finish_confirm("cutscene_started")
            return
        end
    end

    local sel_same = false
    local target_clean = false
    -- Grab-native cinematic: leave world pose alone; only select + A.
    if pocket_pad.interact and (pocket_pad.press_left or 0) > 0 then
        if pocket_pad.skip_pose ~= true then
            pocket_place_on_look_ray(pocket_pad.interact)
        end
        _, target_clean = PK.suppress_rival_prompts()
        _, sel_same = pocket_force_select_interact(pocket_pad.interact)
        if sel_same then
            pocket_pad.select_ok_ever = true
        else
            pocket_pad.select_fail_n = (tonumber(pocket_pad.select_fail_n) or 0) + 1
        end
        -- Re-evaluate clean after select.
        if not target_clean then
            _, target_clean = PK.suppress_rival_prompts()
        end
    elseif pocket_pad.interact then
        pocket_suppress_prompt_ui(pocket_pad.interact)
    end

    local dev = pocket_pad_device()
    if not dev then
        pocket_pad.frames = pocket_pad.frames - 1
        if (pocket_pad.frames or 0) <= 0 then
            pocket_finish_confirm("no_pad")
        end
        return
    end
    -- Short A tap only â€” and ONLY when no rival prompt owns Now/Near.
    if (pocket_pad.press_left or 0) > 0 then
        if target_clean ~= true then
            -- Keep trying to clear rivals; do not consume the A budget forever.
            if (pocket_pad.frames or 0) <= 4 then
                pocket_pad.press_left = (pocket_pad.press_left or 0) - 1
            end
        else
            pcall(function()
                local cur = dev:call("get_Button") or 0
                dev:call("set_Button", cur | pocket_pad.button)
                if pocket_pad.edge then
                    local curd = dev:call("get_ButtonDown") or 0
                    dev:call("set_ButtonDown", curd | pocket_pad.button)
                    pocket_pad.edge = false
                end
                pocket_pad.did_press = true
                pocket_pad.a_clean = true
            end)
            pocket_pad.press_left = (pocket_pad.press_left or 0) - 1
        end
    end
    pocket_pad.frames = pocket_pad.frames - 1
    if (pocket_pad.frames or 0) <= 0 then
        pocket_finish_confirm("inject_done")
    end
end

local function pocket_gate_true_retval(retval)
    -- Gate force is required for pocket A to fire when the HMD is not looking
    -- at the world item (proven by prior runs that started the cinematic).
    if (pocket_pad.frames or 0) > 0 then
        return sdk.to_ptr(1)
    end
    return retval
end

local function ensure_pocket_gate_hooks()
    if pocket_pad.gate_hooked then return end
    local td = sdk.find_type_definition("app.InteractManager")
    if not td then return end
    local names = {
        "isInCameraView",
        "rayCheck",
        "rayCheckEFF",
        "lengthCheck",
        "isPermitInteract",
    }
    local ok_n = 0
    for i = 1, #names do
        local name = names[i]
        local m = td:get_method(name)
        if m then
            local ok = pcall(function()
                if name == "isPermitInteract" then
                    sdk.hook(m, function(args)
                        pocket_pad.gate_block = false
                        if (pocket_pad.frames or 0) <= 0 then return end
                        local want = pocket_pad.interact
                        if not want then return end
                        local obj = nil
                        pcall(function() obj = sdk.to_managed_object(args[3]) end)
                        if obj and obj ~= want then
                            pocket_pad.gate_block = true
                        end
                    end, PK.permit_retval)
                else
                    sdk.hook(m, function(_args) end, pocket_gate_true_retval)
                end
            end)
            if ok then ok_n = ok_n + 1 end
        end
    end
    pocket_pad.gate_hooked = ok_n > 0
end

local function ensure_pocket_pad_hook()
    if pocket_pad.hooked then return end
    ensure_pocket_gate_hooks()
    local ok_pad = pcall(function()
        sdk.hook(
            sdk.find_type_definition("app.Pad"):get_method("update"),
            function(_args)
                pcall(pocket_inject_pad)
            end,
            function(retval)
                return retval
            end
        )
    end)
    local ok_sel = pcall(function()
        sdk.hook(
            sdk.find_type_definition("app.InteractManager"):get_method("doLateUpdate"),
            function(_args)
                if (pocket_pad.frames or 0) > 0 and pocket_pad.interact
                    and (pocket_pad.press_left or 0) > 0 then
                    if pocket_pad.skip_pose ~= true then
                        pcall(pocket_place_on_look_ray, pocket_pad.interact)
                    end
                    pcall(pocket_force_select_interact, pocket_pad.interact)
                end
            end,
            function(retval)
                if (pocket_pad.frames or 0) > 0 and pocket_pad.interact
                    and (pocket_pad.press_left or 0) > 0 then
                    pcall(pocket_force_select_interact, pocket_pad.interact)
                end
                return retval
            end
        )
    end)
    pocket_pad.hooked = (ok_pad == true)
end

local function try_pocket_insert(hand_key)
    if grab.cfg.pocket_enabled == false then return false end
    local pz = grab.pocket[hand_key]
    if not pz or pz.in_zone ~= true then return false end
    local slot = grab.hold[hand_key]
    if not slot or not slot.active then return false end

    local item_id = tostring(slot.item_id or slot.name or "?")
    local interact = slot.interact
    local had_interact = interact ~= nil and managed_alive(interact)
    local drive_tf = slot.drive_tf
    local drive_go = slot.drive_go or slot.go
    local item_ref = slot.item or slot.held_item
    local go_ref = slot.go


    -- Inventory full: double haptic + let caller drop (do not despawn).
    if pocket_inventory_is_full(interact, item_ref) then
        pocket_full_haptic(hand_key)
        grab.ui.pocket_status = "inventory full"
        return false
    end

    local saved_pos, saved_rot = nil, nil
    if drive_tf and managed_alive(drive_tf) then
        pcall(function() saved_pos = drive_tf:call("get_Position") end)
        pcall(function() saved_rot = drive_tf:call("get_Rotation") end)
    end

    -- Arm press window before any UI soft-block so Press-A prompt is gated.
    pocket_pad.press_left = 3
    pocket_pad.frames = 14
    grab._pocket_busy = true
    pocket_pad.player_y0 = PK.pocket_player_y()
    pocket_pad.did_press = false
    pocket_pad.hand_key = hand_key
    pocket_pad.inv_full = false
    pocket_pad.can_add_before = true
    pocket_pad.select_ok_ever = false
    pocket_pad.select_fail_n = 0
    pocket_pad.a_clean = false
    pocket_pad.rivals = nil
    pocket_pad.item_id = item_id
    pocket_pad.cine_pose_restored = false
    pocket_pad.native_event = false
    pocket_pad.native_start_ok = false
    pocket_pad.interact = had_interact and interact or nil
    pocket_pad.inspect_collect = slot.inspect_collect == true
    pocket_pad.search_go = nil
    if had_interact and interact then
        pcall(function() pocket_pad.search_go = interact:call("get_SearchObject") end)
    end
    -- Capture world grab pose before clear_hold wipes slot fields.
    pocket_pad.world_pos = nil
    pocket_pad.world_rot = nil
    if is_vec3(slot.grab_pos) then
        pocket_pad.world_pos = copy_vec3(slot.grab_pos)
    elseif is_vec3(slot.start_pos) then
        pocket_pad.world_pos = copy_vec3(slot.start_pos)
    end
    if is_quat(slot.grab_rot) then
        pocket_pad.world_rot = copy_quat(slot.grab_rot)
    elseif is_quat(slot.start_rot) then
        pocket_pad.world_rot = copy_quat(slot.start_rot)
    end
    do
        local inv = get_player_inventory()
        if inv and item_ref and managed_alive(item_ref) then
            local can = nil
            pcall(function() can = inv:call("isCanAddItem", item_ref) end)
            if can == false then pocket_pad.can_add_before = false end
            if can == true then pocket_pad.can_add_before = true end
        end
    end
    pocket_pad.item = item_ref
    pocket_pad.go = go_ref
    pocket_pad.drive_go = drive_go
    pocket_pad.drive_tf = drive_tf
    pocket_pad.saved_pos = saved_pos
    pocket_pad.saved_rot = saved_rot
    pocket_pad.megu_go = slot.megu_go
    pocket_pad.megu_icon = slot.megu_icon
    if item_ref and managed_alive(item_ref) then
        if not pocket_pad.megu_go then
            pcall(function() pocket_pad.megu_go = item_ref:get_field("MeguObj") end)
        end
        if not pocket_pad.megu_icon then
            pcall(function() pocket_pad.megu_icon = item_ref:get_field("MeguIcon") end)
        end
        pcall(function() item_ref:call("itemMegusuriDisp", false) end)
    end

    if had_interact then
        slot.interact_was_enabled = true
        pcall(function() interact:call("set_Enabled", true) end)
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
        pcall(function() interact:set_field("IsEnable", true) end)
        pcall(function() interact:set_field("IsInteractOk", true) end)
        -- Cinematic pickups are handled at grab time via native A (no hold).
        -- Pocket always uses the look-ray confirm path for direct inventory items.
        pocket_pad.native_event = false
        pocket_pad.skip_pose = false
        pocket_pad.from_grab_native = false
        pocket_pad.from_search_box = false
        pocket_relax_look_gates(interact)
        PK.suppress_rival_prompts()
        pocket_place_on_look_ray(interact)
        local _, sel_same = pocket_force_select_interact(interact)
        if sel_same then pocket_pad.select_ok_ever = true end
    end

    clear_hold(slot, true)
    -- Soft-block Press-A only; do not close menus (get-item UI lives there).
    pocket_block_press_a_prompt(had_interact and interact or nil)
    -- Hide world ItemHere icons once â€” not KeyHelp get-item popup.
    pcall(hide_itemhere_icons, nil, nil)
    pocket_hide_item_mesh()
    slot.last_err = "pocket_a_confirm"
    reset_pocket_hand(hand_key)

    local btn = nil
    pcall(function()
        btn = via.hid.GamePadButton.Decide | via.hid.GamePadButton.RDown
    end)
    if btn == nil then
        pcall(function() btn = via.hid.GamePadButton.RDown end)
    end
    if btn == nil then
        grab.ui.pocket_status = "no A button"
        pocket_finish_confirm("no_button")
        return true
    end

    ensure_pocket_pad_hook()
    pocket_pad.button = btn
    pocket_pad.edge = true
    pocket_pad.interact = had_interact and interact or nil
    pocket_pad.item = item_ref
    pocket_pad.go = go_ref
    pocket_pad.drive_tf = drive_tf
    pocket_pad.drive_go = drive_go
    pocket_pad.saved_pos = saved_pos
    pocket_pad.saved_rot = saved_rot
    grab.ui.pocket_status = "confirm A+cam " .. item_id


    return true
end

local function purge_moved_items(reason)
    local list = grab.moved
    local destroyed = 0

    -- Stop driving anything first.
    if grab.hold.lh.active then clear_hold(grab.hold.lh) end
    if grab.hold.rh.active then clear_hold(grab.hold.rh) end
    clear_fall("lh", false)
    clear_fall("rh", false)

    if type(list) == "table" then
        for i = 1, #list do
            local e = list[i]
            if e then
                if e.item then
                    local ok_item = false
                    pcall(function() e.item:call("destroyItem"); ok_item = true end)
                    if not ok_item then
                        pcall(function() e.item:call("destroyItemExternal"); ok_item = true end)
                    end
                    if not ok_item then
                        pcall(function() e.item:call("disableFromScene") end)
                    end
                end
                if destroy_moved_go(e.drive_go) then destroyed = destroyed + 1 end
                if e.go and e.go ~= e.drive_go then
                    destroy_moved_go(e.go)
                end
            end
        end
        grab.moved = {}
    end

    -- Helper-spawned drops are tracked separately; clear the list (GOs already
    -- destroyed above if they were also in moved via track_moved_item).
    local spawned = grab.spawned
    if type(spawned) == "table" and #spawned > 0 then
        for i = 1, #spawned do
            local e = spawned[i]
            if e then
                if e.item then
                    pcall(function() e.item:call("destroyItem") end)
                    pcall(function() e.item:call("destroyItemExternal") end)
                    pcall(function() e.item:call("disableFromScene") end)
                end
                if destroy_moved_go(e.drive_go) then destroyed = destroyed + 1 end
                if e.go and e.go ~= e.drive_go then
                    destroy_moved_go(e.go)
                end
            end
        end
        grab.spawned = {}
    end

    return destroyed
end

local function get_mesh_on_go(go)
    if not go then return nil end
    local mesh = nil
    pcall(function()
        local td = sdk.typeof("via.render.Mesh")
        if td then mesh = go:call("getComponent(System.Type)", td) end
    end)
    return mesh
end

-- Walk transform tree for via.render.Mesh (actual item visual, not prompt/icon).
local function walk_find_mesh(tf, depth)
    if not tf or (depth or 0) > 8 then return nil, nil, nil end
    local go = safe_call(tf, "get_GameObject")
    local mesh = get_mesh_on_go(go)
    if mesh then return go, mesh, tf end
    local child = nil
    pcall(function() child = tf:call("get_Child") end)
    while child do
        local g, m, t = walk_find_mesh(child, (depth or 0) + 1)
        if m then return g, m, t end
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
    return nil, nil, nil
end

local function resolve_hold_visual(entry)
    local interact_go = entry and entry.go or nil
    local item_go = nil
    local megu_go = nil
    local megu_icon = nil
    if entry and entry.item then
        pcall(function() item_go = entry.item:call("get_GameObject") end)
        pcall(function() megu_go = entry.item:get_field("MeguObj") end)
        pcall(function() megu_icon = entry.item:get_field("MeguIcon") end)
    end
    local roots = {}
    if item_go then roots[#roots + 1] = item_go end
    if interact_go and interact_go ~= item_go then roots[#roots + 1] = interact_go end
    -- Also try parent of interact (mesh often sibling/parent folder)
    if interact_go then
        local itf = safe_call(interact_go, "get_Transform")
        local parent = itf and safe_call(itf, "get_Parent")
        local pgo = parent and safe_call(parent, "get_GameObject")
        if pgo then roots[#roots + 1] = pgo end
    end

    for i = 1, #roots do
        local root = roots[i]
        local rtf = safe_call(root, "get_Transform")
        local g, m, t = walk_find_mesh(rtf, 0)
        if m and g and g ~= megu_go then
            return {
                drive_go = g,
                drive_tf = t,
                mesh = m,
                interact_go = interact_go,
                item_go = item_go,
                megu_go = megu_go,
                megu_icon = megu_icon,
                src = "mesh",
            }
        end
    end

    if item_go and item_go ~= megu_go then
        local tf = safe_call(item_go, "get_Transform")
        return {
            drive_go = item_go,
            drive_tf = tf,
            mesh = get_mesh_on_go(item_go),
            interact_go = interact_go,
            item_go = item_go,
            megu_go = megu_go,
            megu_icon = megu_icon,
            src = "item_go",
        }
    end

    local tf = entry and entry.tf or (interact_go and safe_call(interact_go, "get_Transform"))
    return {
        drive_go = interact_go,
        drive_tf = tf,
        mesh = get_mesh_on_go(interact_go),
        interact_go = interact_go,
        item_go = item_go,
        megu_go = megu_go,
        megu_icon = megu_icon,
        src = "interact_go",
    }
end

-- Assigned here so pocket helpers + resolve_hold_visual exist (forward-ref safe).
PK._arm_grab_native_cinematic = function(hand_key, entry)
    if not entry then return false end
    local visual = resolve_hold_visual(entry)
    if grab.attach_entry_interact then
        grab.attach_entry_interact(entry, true)
    end
    local interact = resolve_interact_comp(entry, visual)
    local is_cine, cine_why = PK.interact_triggers_cinematic(interact)
    local is_get, get_why = false, ""
    if grab.entry_requires_native_get then
        is_get, get_why = grab.entry_requires_native_get(entry, interact)
        is_get = is_get == true
    end
    -- Coins / inspect+collect: hold in hand, then chest A opens inspect. Do not start inspect here.
    if grab.is_inspect_collect_pickup and grab.is_inspect_collect_pickup(entry, interact) then
        return false
    end
    local search_go, search_nm = nil, ""
    if grab.search_box_parent_go then
        search_go, search_nm = grab.search_box_parent_go(entry)
    end
    if search_go then
        local box_i = nil
        if grab.find_search_interact then
            box_i = select(1, grab.find_search_interact(entry))
        end
        if box_i then
            return true
        else
            return true
        end
    end
    if not is_cine and not is_get then return false end
    if not interact or not managed_alive(interact) then
        return true
    end

    -- Do not re-arm while already injecting, deferring, or mid-cutscene
    -- (grip held every frame was spamming armed/handoff).
    local in_cine = false
    pcall(function()
        local r = get_re8vr()
        in_cine = r ~= nil and r.is_in_cutscene == true
    end)
    if in_cine then
        return true
    end
    if grab._pocket_defer_rivals ~= nil or grab._pocket_defer_relax ~= nil then
        if not search_go then
        return true
        end
    end
    if grab._pocket_busy == true
        and (pocket_pad.frames or 0) > 0
        and (pocket_pad.from_grab_native == true or pocket_pad.from_search_box == true)
    then
        return true
    end
    local cool = tonumber(grab._grab_native_cool_until) or 0
    if (not search_go) and cool > 0 and now_s() < cool then
        return true
    end

    local item_id = tostring(
        (entry.item_data_id and entry.item_data_id ~= "" and entry.item_data_id)
            or entry.name
            or "?"
    )
    local btn = nil
    pcall(function()
        btn = via.hid.GamePadButton.Decide | via.hid.GamePadButton.RDown
    end)
    if btn == nil then
        pcall(function() btn = via.hid.GamePadButton.RDown end)
    end
    if btn == nil then return false end

    pcall(function() interact:call("set_Enabled", true) end)
    pcall(function() interact:set_field("IsEnable", true) end)
    pcall(function() interact:set_field("IsInteractOk", true) end)
    if not search_go then
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
    end

    pocket_pad.press_left = 4
    pocket_pad.frames = 16
    grab._pocket_busy = true
    pocket_pad.did_press = false
    pocket_pad.hand_key = hand_key
    pocket_pad.inv_full = false
    pocket_pad.can_add_before = true
    pocket_pad.select_ok_ever = false
    pocket_pad.select_fail_n = 0
    pocket_pad.a_clean = false
    pocket_pad.rivals = nil
    pocket_pad.item_id = item_id
    pocket_pad.cine_pose_restored = false
    pocket_pad.native_event = false
    pocket_pad.skip_pose = true
    pocket_pad.from_grab_native = search_go == nil
    pocket_pad.from_search_box = search_go ~= nil
    pocket_pad.player_y0 = PK.pocket_player_y()
    pocket_pad.interact = interact
    pocket_pad.item = entry.item
    pocket_pad.go = entry.go
    pocket_pad.drive_tf = nil
    pocket_pad.drive_go = nil
    pocket_pad.saved_pos = nil
    pocket_pad.saved_rot = nil
    pocket_pad.world_pos = nil
    pocket_pad.world_rot = nil
    pocket_pad.near_check = nil
    pocket_pad.moved_to_cam = false
    pocket_pad.button = btn
    pocket_pad.edge = true

    pocket_relax_look_gates(interact)
    PK.suppress_rival_prompts()
    pocket_force_select_interact(interact)
    ensure_pocket_pad_hook()

    grab.ui.pocket_status = "native cine " .. item_id
    return true
end

local function write_tf_pose(tf, pos, rot)
    if not tf or not is_vec3(pos) then return false end
    local ok_pos = false
    pcall(function()
        tf:call("set_Position", Vector3f.new(pos.x, pos.y, pos.z))
        ok_pos = true
    end)
    if is_quat(rot) then
        local eq = to_engine_quat(rot)
        if eq then
            pcall(function() tf:call("set_Rotation", eq) end)
        end
    end
    return ok_pos
end

------------------------------------------------------------
-- Per-item hold poses (JSON). One pose per item, auto-mirrored Lâ†”R.
-- Stored in LH-canonical local space (same idea as finger poses).
-- Right hand applies cfg hold_mirror_negate_* at apply time.
------------------------------------------------------------

local function default_hand_pose()
    local cfg = grab.cfg
    return {
        right = tonumber(cfg.hold_off_right) or 0.0,
        up = tonumber(cfg.hold_off_up) or 0.0,
        forward = tonumber(cfg.hold_off_forward) or 0.04,
        yaw = tonumber(cfg.hold_yaw) or 0.0,
        pitch = tonumber(cfg.hold_pitch) or 0.0,
        roll = tonumber(cfg.hold_roll) or 0.0,
    }
end

local function copy_hand_pose(p)
    p = p or default_hand_pose()
    return {
        right = tonumber(p.right) or 0.0,
        up = tonumber(p.up) or 0.0,
        forward = tonumber(p.forward) or 0.04,
        yaw = tonumber(p.yaw) or 0.0,
        pitch = tonumber(p.pitch) or 0.0,
        roll = tonumber(p.roll) or 0.0,
    }
end

-- Mirror LH-canonical <-> RH local using hold_mirror_negate_* flags.
local function mirror_hand_pose(p)
    p = copy_hand_pose(p)
    local cfg = grab.cfg
    if cfg.hold_mirror_negate_right ~= false then
        p.right = -(tonumber(p.right) or 0.0)
    end
    if cfg.hold_mirror_negate_up == true then
        p.up = -(tonumber(p.up) or 0.0)
    end
    if cfg.hold_mirror_negate_forward == true then
        p.forward = -(tonumber(p.forward) or 0.0)
    end
    if cfg.hold_mirror_negate_yaw ~= false then
        p.yaw = -(tonumber(p.yaw) or 0.0)
    end
    if cfg.hold_mirror_negate_pitch == true then
        p.pitch = -(tonumber(p.pitch) or 0.0)
    end
    if cfg.hold_mirror_negate_roll == true then
        p.roll = -(tonumber(p.roll) or 0.0)
    end
    return p
end

local function pose_is_defaultish(p)
    if type(p) ~= "table" then return true end
    local d = default_hand_pose()
    local keys = { "right", "up", "forward", "yaw", "pitch", "roll" }
    for i = 1, #keys do
        local k = keys[i]
        if math.abs((tonumber(p[k]) or 0.0) - (tonumber(d[k]) or 0.0)) > 1e-4 then
            return false
        end
    end
    return true
end

-- Normalize {lh,rh} or flat pose into { pose = LH-canonical }.
local function normalize_item_entry(entry)
    if type(entry) ~= "table" then
        return { pose = default_hand_pose() }
    end
    if type(entry.pose) == "table" then
        entry.pose = copy_hand_pose(entry.pose)
        entry.lh = nil
        entry.rh = nil
        return entry
    end
    -- Flat pose fields directly on entry
    if entry.right ~= nil or entry.forward ~= nil or entry.yaw ~= nil then
        local pose = copy_hand_pose(entry)
        return { pose = pose }
    end
    -- Separate L/R poses: prefer tuned left, else un-mirror right into LH-canonical.
    local rh = (type(entry.rh) == "table") and entry.rh or nil
    local lh = (type(entry.lh) == "table") and entry.lh or nil
    local pose = default_hand_pose()
    if lh and not pose_is_defaultish(lh) then
        pose = copy_hand_pose(lh)
    elseif rh and not pose_is_defaultish(rh) then
        pose = mirror_hand_pose(rh)
    elseif lh then
        pose = copy_hand_pose(lh)
    elseif rh then
        pose = mirror_hand_pose(rh)
    end
    return { pose = pose }
end

local function ensure_item_poses(item_id)
    if type(item_id) ~= "string" or item_id == "" then return nil end
    if type(grab.item_poses) ~= "table" then
        grab.item_poses = {}
    end
    local entry = grab.item_poses[item_id]
    entry = normalize_item_entry(entry)
    grab.item_poses[item_id] = entry
    return entry
end

-- Returns the pose to apply for this hand (mirrored for right).
local function get_hand_pose(item_id, hand_key)
    local entry = ensure_item_poses(item_id)
    local pose = (entry and entry.pose) or default_hand_pose()
    local applied = pose
    if hand_key == "rh" then
        applied = mirror_hand_pose(pose)
    else
        applied = copy_hand_pose(pose)
    end
    return applied
end

local function resolve_edit_item_id()
    local ui = grab.ui
    if type(ui.edit_item_id) == "string" and ui.edit_item_id ~= "" then
        return ui.edit_item_id
    end
    if grab.hold.rh.active and grab.hold.rh.item_id and grab.hold.rh.item_id ~= "" then
        return grab.hold.rh.item_id
    end
    if grab.hold.lh.active and grab.hold.lh.item_id and grab.hold.lh.item_id ~= "" then
        return grab.hold.lh.item_id
    end
    local n = grab.nearest.overall or grab.nearest.rh or grab.nearest.lh
    if n then
        if n.item_data_id and n.item_data_id ~= "" then return n.item_data_id end
        if n.name and n.name ~= "" then return n.name end
    end
    return ""
end

local function save_grab_cfg()
    -- Ensure all entries are normalized before write.
    if type(grab.item_poses) == "table" then
        for id, entry in pairs(grab.item_poses) do
            if type(id) == "string" then
                grab.item_poses[id] = normalize_item_entry(entry)
            end
        end
    end
    local payload = {
        version = 5,
        cfg = {
            enabled = grab.cfg.enabled ~= false,
            grab_radius = grab.cfg.grab_radius,
            grab_reach_y = grab.cfg.grab_reach_y or 0.90,
            grab_haptic_enabled = grab.cfg.grab_haptic_enabled ~= false,
            grab_haptic_duration = grab.cfg.grab_haptic_duration or 0.15,
            grab_haptic_frequency = grab.cfg.grab_haptic_frequency or 59.0,
            grab_haptic_amplitude = grab.cfg.grab_haptic_amplitude or 0.05,
            grab_haptic_frames = grab.cfg.grab_haptic_frames or 3,
            grab_haptic_interval_s = grab.cfg.grab_haptic_interval_s or 0.12,
            grab_lerp_s = grab.cfg.grab_lerp_s,
            palm_attach = grab.cfg.palm_attach,
            attach_body_hand = grab.cfg.attach_body_hand ~= false,
            depth_always_on_top = grab.cfg.depth_always_on_top,
            grip_release_debounce_s = grab.cfg.grip_release_debounce_s,
            throw_vel_scale = grab.cfg.throw_vel_scale,
            throw_max_speed = grab.cfg.throw_max_speed,
            throw_up_scale = grab.cfg.throw_up_scale,
            throw_vel_smooth = grab.cfg.throw_vel_smooth,
            hold_off_right = grab.cfg.hold_off_right,
            hold_off_up = grab.cfg.hold_off_up,
            hold_off_forward = grab.cfg.hold_off_forward,
            hold_yaw = grab.cfg.hold_yaw,
            hold_pitch = grab.cfg.hold_pitch,
            hold_roll = grab.cfg.hold_roll,
            finger_pose_enabled = grab.cfg.finger_pose_enabled ~= false,
            finger_blend_sec = grab.cfg.finger_blend_sec or 0.12,
            finger_mirror_negate_x = grab.cfg.finger_mirror_negate_x == true,
            finger_mirror_negate_y = grab.cfg.finger_mirror_negate_y ~= false,
            finger_mirror_negate_z = grab.cfg.finger_mirror_negate_z ~= false,
            hold_mirror_negate_right = grab.cfg.hold_mirror_negate_right ~= false,
            hold_mirror_negate_up = grab.cfg.hold_mirror_negate_up == true,
            hold_mirror_negate_forward = grab.cfg.hold_mirror_negate_forward == true,
            hold_mirror_negate_yaw = grab.cfg.hold_mirror_negate_yaw ~= false,
            hold_mirror_negate_pitch = grab.cfg.hold_mirror_negate_pitch == true,
            hold_mirror_negate_roll = grab.cfg.hold_mirror_negate_roll == true,
            pocket_enabled = grab.cfg.pocket_enabled ~= false,
            pocket_trigger_m = grab.cfg.pocket_trigger_m or 0.22,
            pocket_release_m = grab.cfg.pocket_release_m or 0.30,
            pocket_off_right = grab.cfg.pocket_off_right or 0.0,
            pocket_off_up = grab.cfg.pocket_off_up or 0.0,
            pocket_off_forward = grab.cfg.pocket_off_forward or 0.05,
            pocket_haptic_enabled = grab.cfg.pocket_haptic_enabled ~= false,
            pocket_haptic_duration = grab.cfg.pocket_haptic_duration or 0.15,
            pocket_haptic_frequency = grab.cfg.pocket_haptic_frequency or 59.0,
            pocket_haptic_amplitude = grab.cfg.pocket_haptic_amplitude or 0.05,
            pocket_haptic_frames = grab.cfg.pocket_haptic_frames or 3,
            block_rh_when_weapon = grab.cfg.block_rh_when_weapon ~= false,
            block_other_hand_when_holding = grab.cfg.block_other_hand_when_holding ~= false,
            holster_priority_over_grab = grab.cfg.holster_priority_over_grab ~= false,
            require_native_unlock = grab.cfg.require_native_unlock ~= false,
            grab_sfx_enabled = grab.cfg.grab_sfx_enabled ~= false,
            grab_sfx_file = tostring(grab.cfg.grab_sfx_file or ""),
            grab_sfx_volume = tonumber(grab.cfg.grab_sfx_volume) or 1.0,
            grab_sfx_spatial = grab.cfg.grab_sfx_spatial ~= false,
            fall_getitem_sfx = grab.cfg.fall_getitem_sfx ~= false,
        },
        item_poses = grab.item_poses or {},
        item_finger_poses = grab.item_finger_poses or {},
    }
    local ok = false
    pcall(function()
        json.dump_file(GRAB_CFG_PATH, payload)
        ok = true
    end)
    grab.ui.last_save_status = ok and ("saved " .. GRAB_CFG_PATH) or "save_failed"
    return ok
end

local function load_grab_cfg()
    local data = nil
    pcall(function() data = json.load_file(GRAB_CFG_PATH) end)
    if type(data) ~= "table" then
        grab.ui.last_save_status = "no_cfg_file"
        return false
    end
    if type(data.cfg) == "table" then
        for k, v in pairs(data.cfg) do
            if grab.cfg[k] ~= nil then
                grab.cfg[k] = v
            end
        end
    end
    -- Cap release debounce so drop responds quickly.
    local deb = tonumber(grab.cfg.grip_release_debounce_s) or 0.03
    local deb_migrated = false
    if deb > 0.08 then
        grab.cfg.grip_release_debounce_s = 0.03
        deb_migrated = true
    end
    local file_ver = tonumber(data.version) or 1
    if type(data.item_poses) == "table" then
        local normalized = {}
        for id, entry in pairs(data.item_poses) do
            if type(id) == "string" then
                normalized[id] = normalize_item_entry(entry)
            end
        end
        -- v2 mirrored roll incorrectly; undo stored roll sign once when upgrading.
        if file_ver == 2 then
            for id, entry in pairs(normalized) do
                if type(entry) == "table" and type(entry.pose) == "table" then
                    entry.pose.roll = -(tonumber(entry.pose.roll) or 0.0)
                end
            end
        end
        -- v4 stored RH-canonical. Convert to LH-canonical with the old right/yaw flip.
        if file_ver < 5 then
            for id, entry in pairs(normalized) do
                if type(entry) == "table" and type(entry.pose) == "table" then
                    local p = entry.pose
                    p.right = -(tonumber(p.right) or 0.0)
                    p.yaw = -(tonumber(p.yaw) or 0.0)
                end
            end
        end
        grab.item_poses = normalized
    end
    if type(data.item_finger_poses) == "table" then
        local fp = {}
        for id, entry in pairs(data.item_finger_poses) do
            if type(id) == "string" and type(entry) == "table" then
                fp[id] = {
                    apply_enabled = entry.apply_enabled ~= false,
                    pose = (type(entry.pose) == "table") and entry.pose or {},
                    emv = (type(entry.emv) == "table") and entry.emv or {},
                }
            end
        end
        grab.item_finger_poses = fp
    end
    grab.ui.last_save_status = "loaded " .. GRAB_CFG_PATH
    if file_ver < 5 or deb_migrated then
        save_grab_cfg()
    end
    return true
end

pcall(load_grab_cfg)
pcall(function()
    if grab.audio and grab.audio.init then
        grab.audio.init({
            cfg = grab.cfg,
            save = save_grab_cfg,
            can_play = function()
                return grab.gameplay_blocks_grab() == nil
            end,
        })
    end
end)

------------------------------------------------------------
-- Per-item finger poses (reuse re7_vr_hand_poser).
-- Stored LH-canonical (pl0000 l_hand_*). RH hold applies mirrored.
------------------------------------------------------------

-- Same axis flips hand-gestures uses for Lâ†”R finger rest-delta (CFG.mirror_from_right).
local function finger_mirror_negate()
    local cfg = grab.cfg
    return {
        x = cfg.finger_mirror_negate_x == true,
        y = cfg.finger_mirror_negate_y ~= false,
        z = cfg.finger_mirror_negate_z ~= false,
    }
end

local function finger_pose_bone_count(pose)
    if type(pose) ~= "table" then return 0 end
    local n = 0
    for _ in pairs(pose) do n = n + 1 end
    return n
end

local function ensure_finger_entry(item_id)
    if type(item_id) ~= "string" or item_id == "" then return nil end
    if type(grab.item_finger_poses) ~= "table" then
        grab.item_finger_poses = {}
    end
    local e = grab.item_finger_poses[item_id]
    if type(e) ~= "table" then
        e = { apply_enabled = true, pose = {}, emv = {} }
        grab.item_finger_poses[item_id] = e
    end
    if type(e.pose) ~= "table" then e.pose = {} end
    if type(e.emv) ~= "table" then e.emv = {} end
    if e.apply_enabled == nil then e.apply_enabled = true end
    return e
end

local function copy_finger_pose_table(pose)
    local out = {}
    if type(pose) ~= "table" then return out end
    for bone, vec in pairs(pose) do
        if type(bone) == "string" and type(vec) == "table" then
            out[bone] = {
                tonumber(vec[1]) or 0.0,
                tonumber(vec[2]) or 0.0,
                tonumber(vec[3]) or 0.0,
            }
        end
    end
    return out
end

local function copy_finger_emv_table(emv)
    local out = {}
    if type(emv) ~= "table" then return out end
    for bone, slot in pairs(emv) do
        if type(bone) == "string" and type(slot) == "table" then
            out[bone] = {
                _LocalEulerAngle = tostring(slot._LocalEulerAngle or ""),
            }
        end
    end
    return out
end

local function copy_finger_entry_data(entry)
    if type(entry) ~= "table" then
        return { apply_enabled = true, pose = {}, emv = {} }
    end
    return {
        apply_enabled = entry.apply_enabled ~= false,
        pose = copy_finger_pose_table(entry.pose),
        emv = copy_finger_emv_table(entry.emv),
    }
end

local function item_clipboard_summary()
    local clip = grab.item_clipboard
    if type(clip) ~= "table" or type(clip.kind) ~= "string" then
        return "(empty)"
    end
    local hold_n = (type(clip.hold_pose) == "table") and 1 or 0
    local bone_n = 0
    if type(clip.fingers) == "table" then
        bone_n = finger_pose_bone_count(clip.fingers.pose)
    end
    return string.format(
        "%s from %s  (hold=%d fingers=%d bones)",
        tostring(clip.kind),
        tostring(clip.from_id or "?"),
        hold_n,
        bone_n
    )
end

local function copy_item_to_clipboard(item_id, kind)
    if type(item_id) ~= "string" or item_id == "" then
        grab.ui.transfer_status = "no source item"
        return false
    end
    kind = tostring(kind or "all")
    local clip = {
        kind = kind,
        from_id = item_id,
        hold_pose = nil,
        fingers = nil,
    }
    if kind == "hold" or kind == "all" then
        local hold = ensure_item_poses(item_id)
        clip.hold_pose = copy_hand_pose(hold and hold.pose)
        -- Keep flat clipboard in sync for older buttons.
        grab.clipboard = { item_id = item_id, pose = copy_hand_pose(clip.hold_pose) }
    end
    if kind == "fingers" or kind == "all" then
        local fsrc = grab.item_finger_poses and grab.item_finger_poses[item_id]
        clip.fingers = copy_finger_entry_data(fsrc)
        grab.finger_clipboard = {
            item_id = item_id,
            pose = copy_finger_pose_table(clip.fingers.pose),
            emv = copy_finger_emv_table(clip.fingers.emv),
            apply_enabled = clip.fingers.apply_enabled ~= false,
        }
    end
    grab.item_clipboard = clip
    grab.ui.transfer_status = "copied " .. kind .. " from " .. item_id
    grab.ui.finger_status = grab.ui.transfer_status
    return true
end

local function paste_item_from_clipboard(dest_id, kind)
    if type(dest_id) ~= "string" or dest_id == "" then
        grab.ui.transfer_status = "no destination item"
        return false
    end
    local clip = grab.item_clipboard
    if type(clip) ~= "table" then
        -- Fallback to flat clipboards.
        if kind == "hold" and grab.clipboard and grab.clipboard.pose then
            clip = {
                kind = "hold",
                from_id = grab.clipboard.item_id,
                hold_pose = grab.clipboard.pose,
            }
        elseif kind == "fingers" and grab.finger_clipboard and grab.finger_clipboard.pose then
            clip = {
                kind = "fingers",
                from_id = grab.finger_clipboard.item_id,
                fingers = {
                    apply_enabled = grab.finger_clipboard.apply_enabled ~= false,
                    pose = grab.finger_clipboard.pose,
                    emv = grab.finger_clipboard.emv or {},
                },
            }
        else
            grab.ui.transfer_status = "clipboard empty"
            return false
        end
    end

    kind = tostring(kind or clip.kind or "all")
    local did = false

    if (kind == "hold" or kind == "all") and type(clip.hold_pose) == "table" then
        local dest = ensure_item_poses(dest_id)
        if dest then
            dest.pose = copy_hand_pose(clip.hold_pose)
            did = true
        end
    elseif kind == "hold" then
        grab.ui.transfer_status = "clipboard has no hold pose"
        return false
    end

    if (kind == "fingers" or kind == "all") and type(clip.fingers) == "table" then
        local dest_f = ensure_finger_entry(dest_id)
        if dest_f then
            local src_f = copy_finger_entry_data(clip.fingers)
            dest_f.apply_enabled = src_f.apply_enabled ~= false
            dest_f.pose = src_f.pose
            dest_f.emv = src_f.emv
            did = true
        end
    elseif kind == "fingers" then
        grab.ui.transfer_status = "clipboard has no finger pose"
        return false
    end

    if not did then
        grab.ui.transfer_status = "nothing to paste for " .. kind
        return false
    end

    grab.ui.transfer_status = string.format(
        "pasted %s onto %s (from %s)",
        kind, dest_id, tostring(clip.from_id or "?"))
    grab.ui.finger_status = grab.ui.transfer_status
    save_grab_cfg()
    return true
end

local function list_known_item_ids()
    local seen = {}
    local out = {}
    local function add(id)
        if type(id) == "string" and id ~= "" and not seen[id] then
            seen[id] = true
            out[#out + 1] = id
        end
    end
    if type(grab.item_poses) == "table" then
        for id, _ in pairs(grab.item_poses) do add(id) end
    end
    if type(grab.item_finger_poses) == "table" then
        for id, _ in pairs(grab.item_finger_poses) do add(id) end
    end
    table.sort(out)
    return out
end

local function capture_grab_finger_pose_left(item_id)
    if not grab_poser or not grab_poser.capture_pl0000_pose then
        grab.ui.finger_status = "poser missing"
        return false
    end
    local entry = ensure_finger_entry(item_id)
    if not entry then
        grab.ui.finger_status = "no item id"
        return false
    end
    local cap, n = grab_poser.capture_pl0000_pose()
    if not cap or not cap.pose then
        local st = grab_poser.get_state and grab_poser.get_state() or {}
        grab.ui.finger_status = string.format(
            "capture failed (src=%s n=%s)",
            tostring(st.capture_src or st.src or "?"), tostring(n or 0))
        return false
    end
    entry.pose = cap.pose
    entry.emv = cap.emv or {}
    entry.apply_enabled = true
    local bone_n = finger_pose_bone_count(entry.pose)
    grab.ui.finger_last_n = bone_n
    grab.ui.finger_status = string.format("captured LH %d bones for %s", bone_n, item_id)
    save_grab_cfg()
    return true
end

local function capture_grab_finger_pose_from_right(item_id)
    if not grab_poser or not grab_poser.capture_pl0000_pose_from_right_mirrored then
        grab.ui.finger_status = "poser mirror missing"
        return false
    end
    local entry = ensure_finger_entry(item_id)
    if not entry then
        grab.ui.finger_status = "no item id"
        return false
    end
    local cap, n = grab_poser.capture_pl0000_pose_from_right_mirrored({
        negate = finger_mirror_negate(),
    })
    if not cap or not cap.pose then
        local st = grab_poser.get_state and grab_poser.get_state() or {}
        grab.ui.finger_status = string.format(
            "mirror capture failed (src=%s n=%s)",
            tostring(st.capture_src or st.src or "?"), tostring(n or 0))
        return false
    end
    entry.pose = cap.pose
    entry.emv = cap.emv or {}
    entry.apply_enabled = true
    local bone_n = finger_pose_bone_count(entry.pose)
    grab.ui.finger_last_n = bone_n
    grab.ui.finger_status = string.format(
        "mirrored Râ†’L %d bones (%s) for %s",
        bone_n, tostring(cap.mirror_mode or "?"), item_id)
    save_grab_cfg()
    return true
end

local function finger_entry_ready(item_id)
    if type(item_id) ~= "string" or item_id == "" then return nil end
    local entry = grab.item_finger_poses and grab.item_finger_poses[item_id]
    if type(entry) ~= "table" or entry.apply_enabled == false then return nil end
    if finger_pose_bone_count(entry.pose) < 1 then
        if type(entry.emv) ~= "table" then return nil end
        local n = 0
        for _ in pairs(entry.emv) do n = n + 1 end
        if n < 1 then return nil end
    end
    return entry
end

local function apply_grab_finger_pose_for_hand(hand_key, factor)
    factor = tonumber(factor) or 0.0
    if factor <= 0.0001 then return 0 end
    if grab.cfg.finger_pose_enabled == false then return 0 end
    if not grab_poser then return 0 end

    local fb = grab.finger_blend
    if type(fb) ~= "table" then
        fb = { lh = 0.0, rh = 0.0, last_t = 0.0 }
        grab.finger_blend = fb
    end

    local slot = grab.hold[hand_key]
    local slot_active = slot and slot.active == true
    local entry = nil
    if slot_active then
        entry = finger_entry_ready(slot.item_id)
        if entry then
            -- Keep last pose so blend-out can continue after release.
            if hand_key == "lh" then
                fb.lh_entry = entry
                fb.lh_item = slot.item_id
            else
                fb.rh_entry = entry
                fb.rh_item = slot.item_id
            end
        end
    else
        entry = (hand_key == "lh") and fb.lh_entry or fb.rh_entry
        if type(entry) ~= "table" or entry.apply_enabled == false then
            local id = (hand_key == "lh") and fb.lh_item or fb.rh_item
            entry = finger_entry_ready(id)
        end
    end
    if not entry then return 0 end

    local applied = 0
    if hand_key == "lh" then
        if grab_poser.apply_pl0000_pose then
            applied = grab_poser.apply_pl0000_pose(entry, factor) or 0
        end
    else
        if grab_poser.apply_pl0000_pose_to_right_mirrored then
            applied = grab_poser.apply_pl0000_pose_to_right_mirrored(
                entry, factor, { negate = finger_mirror_negate() }) or 0
        end
    end
    return applied
end

local function tick_grab_finger_poses()
    local fb = grab.finger_blend
    if type(fb) ~= "table" then
        fb = { lh = 0.0, rh = 0.0, last_t = 0.0 }
        grab.finger_blend = fb
    end

    local now = os.clock()
    local last = tonumber(fb.last_t) or now
    local dt = math.max(0.0, math.min(0.1, now - last))
    fb.last_t = now

    local sec = tonumber(grab.cfg.finger_blend_sec) or 0.12
    if sec < 0.0 then sec = 0.0 end

    local function ramp(cur, want)
        if sec <= 0.0001 then return want and 1.0 or 0.0 end
        local target = want and 1.0 or 0.0
        local step = dt / sec
        if cur < target then return math.min(target, cur + step) end
        if cur > target then return math.max(target, cur - step) end
        return cur
    end

    local enabled = grab.cfg.enabled == true and grab.cfg.finger_pose_enabled ~= false
    local want_lh = false
    local want_rh = false
    if enabled and grab_poser then
        local sl = grab.hold.lh
        local sr = grab.hold.rh
        want_lh = sl and sl.active == true and finger_entry_ready(sl.item_id) ~= nil
        want_rh = sr and sr.active == true and finger_entry_ready(sr.item_id) ~= nil
    end

    fb.lh = ramp(tonumber(fb.lh) or 0.0, want_lh)
    fb.rh = ramp(tonumber(fb.rh) or 0.0, want_rh)

    -- Yield gestures while grab owns the hand (including blend-out).
    -- OR inspect-grab ownership so this tick does not clear inspect finger yield.
    local lh_on = want_lh or ((fb.lh or 0) > 0.001) or (rawget(_G, "__vr_inspect_hand_pose_lh_active") == true)
    local rh_on = want_rh or ((fb.rh or 0) > 0.001) or (rawget(_G, "__vr_inspect_hand_pose_rh_active") == true)
    rawset(_G, "__vr_grab_hand_pose_lh_active", lh_on)
    rawset(_G, "__vr_grab_hand_pose_rh_active", rh_on)

    if (fb.lh or 0) > 0.001 then
        pcall(apply_grab_finger_pose_for_hand, "lh", fb.lh)
    end
    if (fb.rh or 0) > 0.001 then
        pcall(apply_grab_finger_pose_for_hand, "rh", fb.rh)
    end
end

local function compute_hold_world(hand_pos, hand_rot, rel_pos, rel_rot, item_id, hand_key)
    local pose = get_hand_pose(item_id, hand_key)
    if not is_vec3(hand_pos) then return nil, nil end
    local rx = (rel_pos and rel_pos.x) or 0.0
    local ry = (rel_pos and rel_pos.y) or 0.0
    local rz = (rel_pos and rel_pos.z) or 0.0
    local ox = tonumber(pose.right) or 0.0
    local oy = tonumber(pose.up) or 0.0
    local oz = tonumber(pose.forward) or 0.0
    local wx, wy, wz = quat_rotate_vec(hand_rot, rx + ox, ry + oy, rz + oz)
    local pos = {
        x = hand_pos.x + wx,
        y = hand_pos.y + wy,
        z = hand_pos.z + wz,
    }
    local rot = hand_rot
    if is_quat(hand_rot) and is_quat(rel_rot) then
        rot = quat_mul(hand_rot, rel_rot)
    elseif is_quat(hand_rot) then
        rot = copy_quat(hand_rot)
    end
    local ypr = quat_from_ypr(pose.yaw, pose.pitch, pose.roll)
    if is_quat(rot) and is_quat(ypr) then
        rot = quat_mul(rot, ypr)
    end
    return pos, rot
end

local function lerp_vec3(a, b, t)
    if not is_vec3(a) then return copy_vec3(b) end
    if not is_vec3(b) then return copy_vec3(a) end
    local u = math.max(0.0, math.min(1.0, t))
    return {
        x = a.x + (b.x - a.x) * u,
        y = a.y + (b.y - a.y) * u,
        z = a.z + (b.z - a.z) * u,
    }
end

local function nlerp_quat(a, b, t)
    if not is_quat(a) then return copy_quat(b) end
    if not is_quat(b) then return copy_quat(a) end
    local u = math.max(0.0, math.min(1.0, t))
    local aw, ax, ay, az = a.w, a.x or 0, a.y or 0, a.z or 0
    local bw, bx, by, bz = b.w, b.x or 0, b.y or 0, b.z or 0
    if (aw * bw + ax * bx + ay * by + az * bz) < 0.0 then
        bw, bx, by, bz = -bw, -bx, -by, -bz
    end
    local w = aw + (bw - aw) * u
    local x = ax + (bx - ax) * u
    local y = ay + (by - ay) * u
    local z = az + (bz - az) * u
    local len = math.sqrt(w * w + x * x + y * y + z * z)
    if len < 1e-8 then return { w = 1.0, x = 0.0, y = 0.0, z = 0.0 } end
    return { w = w / len, x = x / len, y = y / len, z = z / len }
end

local function ease_out_cubic(t)
    local u = math.max(0.0, math.min(1.0, t))
    local inv = 1.0 - u
    return 1.0 - inv * inv * inv
end

local function apply_hold_pose(hand_key, phase)
    local slot = grab.hold[hand_key]
    if not slot or not slot.active then return end
    if not managed_alive(slot.drive_go) or not managed_alive(slot.drive_tf) then
        clear_hold(slot)
        slot.last_err = "object_lost"
        return
    end
    local hand_pos, hand_rot = get_hold_attach_pose(hand_key)
    local palm_pos, palm_rot = compute_hold_world(
        hand_pos, hand_rot, slot.rel_pos, slot.rel_rot, slot.item_id, hand_key
    )
    if not palm_pos then
        slot.last_err = "no_hand_pose"
        return
    end

    -- Palm attach: lerp from world grab pose into the hand for a physical pickup feel.
    local pos, rot = palm_pos, palm_rot
    local blend = 1.0
    local lerp_s = tonumber(grab.cfg.grab_lerp_s) or 0.18
    if grab.cfg.palm_attach == true and is_vec3(slot.start_pos) and lerp_s > 0.001 then
        local age = now_s() - (tonumber(slot.grab_t0) or now_s())
        blend = ease_out_cubic(age / lerp_s)
        pos = lerp_vec3(slot.start_pos, palm_pos, blend)
        rot = nlerp_quat(slot.start_rot, palm_rot, blend)
    end

    local ok = write_tf_pose(slot.drive_tf, pos, rot)
    if slot.go and slot.drive_go and slot.go ~= slot.drive_go and managed_alive(slot.tf) then
        write_tf_pose(slot.tf, pos, rot)
    end
    if ok then
        slot.last_err = ""
        if phase == "LateUpdateBehavior" then
            local items = grab.scan.items
            for i = 1, #items do
                local e = items[i]
                if e and e.key == slot.key then
                    e.pos = copy_vec3(pos)
                    e.tf = slot.drive_tf
                    break
                end
            end
        end
    else
        slot.last_err = "write_failed"
    end
    keep_pick_button_ui_hidden(slot, phase)
end

-- True if this hand's palm score on its nearest candidate beats the other hand.
local function hand_is_closer_to_nearest(hand_key)
    local n = grab.nearest[hand_key]
    if not n then return false end
    local d_self = (hand_key == "lh") and n.aim_lh or n.aim_rh
    local d_other = (hand_key == "lh") and n.aim_rh or n.aim_lh
    if type(d_self) ~= "number" then return false end
    if type(d_other) ~= "number" then return true end
    return d_self >= (d_other - 0.03)
end

local function try_begin_hold(hand_key, side)
    local slot = grab.hold[hand_key]
    if slot.active then return end
    local blocked = grab.blocked_reason(hand_key)
    if blocked then
        slot.last_err = blocked
        return
    end
    local nearest = grab.nearest[hand_key]
    if not nearest or not nearest.grab_ok then
        slot.last_err = "no_candidate"
        return
    end
    local in_r = (hand_key == "lh") and nearest.in_radius_lh or nearest.in_radius_rh
    if not in_r then
        slot.last_err = "out_of_radius"
        return
    end
    if not managed_alive(nearest.go) then
        slot.last_err = "go_dead"
        return
    end
    local key = nearest.key or go_key(nearest.go)
    if is_held_key(key) then
        slot.last_err = "held_other_hand"
        return
    end
    if PK.try_grab_native_cinematic(hand_key, nearest) then
        slot.last_err = "native_cinematic"
        return
    end
    begin_hold_on_entry(hand_key, nearest)
end

-- Force-hold a known entry (scan / spawn / catch). Skips radius checks.
begin_hold_on_entry = function(hand_key, entry)
    local slot = grab.hold[hand_key]
    if not slot or not entry then return false end
    if grab.collect_pocket_blocked(entry.interact, entry.go) then
        slot.last_err = "pocket_cleanup"
        return false
    end
    if entry.interact and grab.interact_should_block_grab(entry.interact) then
        slot.last_err = "inv_collected"
        return false
    end
    if grab.entry_native_locked then
        local locked, why = grab.entry_native_locked(entry, true)
        if locked then
            slot.last_err = "native_locked:" .. tostring(why)
            return false
        end
    end
    local blocked = grab.blocked_reason(hand_key)
    if blocked then
        slot.last_err = blocked
        return false
    end
    if slot.active then
        slot.last_err = "already_holding"
        return false
    end
    if not managed_alive(entry.go) then
        slot.last_err = "go_dead"
        return false
    end
    local key = entry.key or go_key(entry.go)
    if is_held_key(key) then
        slot.last_err = "held_other_hand"
        return false
    end
    if PK.try_grab_native_cinematic(hand_key, entry) then
        slot.last_err = "native_cinematic"
        return true
    end
    if grab.entry_requires_native_get and select(1, grab.entry_requires_native_get(entry, entry.interact)) then
        slot.last_err = "native_get_required"
        return false
    end

    local hand_pos, hand_rot = get_hold_attach_pose(hand_key)
    if not is_vec3(hand_pos) then
        slot.last_err = "no_hand_pose"
        return false
    end

    local visual = resolve_hold_visual(entry)
    local tf = visual.drive_tf
    local drive_go = visual.drive_go
    if not tf or not drive_go then
        slot.last_err = "no_tf"
        return false
    end

    local item_pos = nil
    pcall(function() item_pos = tf:call("get_Position") end)
    if not is_vec3(item_pos) then
        item_pos = entry.pos or select(1, read_go_pos(drive_go))
    end
    local item_rot = read_go_rot(tf)
    if not is_vec3(item_pos) then
        slot.last_err = "no_item_pos"
        return false
    end

    local dx = item_pos.x - hand_pos.x
    local dy = item_pos.y - hand_pos.y
    local dz = item_pos.z - hand_pos.z

    local lx, ly, lz = 0.0, 0.0, 0.0
    local rel_rot = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    if grab.cfg.palm_attach ~= true then
        lx, ly, lz = quat_inv_rotate_vec(hand_rot, dx, dy, dz)
        if is_quat(hand_rot) and is_quat(item_rot) then
            rel_rot = quat_mul(quat_inv(hand_rot), item_rot)
        end
    end

    local parent_before = read_tf_parent(tf)
    unparent_tf(tf)

    slot.active = true
    slot.go = entry.go
    slot.tf = entry.tf or safe_call(entry.go, "get_Transform")
    slot.drive_go = drive_go
    slot.drive_tf = tf
    slot.mesh = visual.mesh
    slot.visual_src = visual.src or ""
    slot.item = entry.item
    slot.name = entry.name or ""
    slot.item_id = (entry.item_data_id and entry.item_data_id ~= "") and entry.item_data_id or entry.name
    slot.key = key
    local had_pose = type(grab.item_poses) == "table"
        and type(grab.item_poses[slot.item_id]) == "table"
    ensure_item_poses(slot.item_id)
    grab.ui.edit_item_id = slot.item_id or ""
    if not had_pose then
        save_grab_cfg()
    end
    slot.grab_pos = copy_vec3(item_pos)
    slot.grab_rot = copy_quat(item_rot)
    slot.hand_pos0 = copy_vec3(hand_pos)
    slot.hand_rot0 = copy_quat(hand_rot)
    slot.start_pos = copy_vec3(item_pos)
    slot.start_rot = copy_quat(item_rot) or { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    slot.grab_t0 = now_s()
    slot.rel_pos = { x = lx, y = ly, z = lz }
    slot.rel_rot = rel_rot
    slot.last_err = ""

    track_moved_item({
        drive_go = drive_go,
        go = entry.go,
        item = entry.item,
        key = key,
        name = entry.name,
        item_id = slot.item_id,
        parent_tf = parent_before,
        origin_pos = copy_vec3(item_pos),
        origin_rot = copy_quat(item_rot),
    })

    if slot.mesh and grab.cfg.depth_always_on_top == true then
        local before = set_mesh_ignore_depth(slot.mesh, true)
        slot.mesh_ignore_before = before
        slot._chris_real_depth = nil
    end

    local interact = resolve_interact_comp(entry, visual)
    if interact then
        slot.interact = interact
        local en = true
        pcall(function() en = interact:call("get_Enabled") == true end)
        slot.interact_was_enabled = en
        pcall(function() interact:call("set_Enabled", false) end)
    end
    slot.inspect_collect = grab.is_inspect_collect_pickup
        and grab.is_inspect_collect_pickup(entry, interact or slot.interact) == true

    hide_pick_button_ui(slot, visual, drive_go, interact, entry.item or slot.item)
    pcall(function()
        if grab.audio and grab.audio.play then
            grab.audio.play(hand_key)
        end
    end)
    return true
end

do

    local function write_tf_local_pose(tf, parent_tf, local_pos, local_rot)
        if not tf or not managed_alive(tf) then return false end
        if parent_tf and managed_alive(parent_tf) then
            pcall(function() tf:call("set_Parent", parent_tf) end)
        end
        local ok_pos = false
        if is_vec3(local_pos) then
            pcall(function()
                tf:call("set_LocalPosition", Vector3f.new(local_pos.x, local_pos.y, local_pos.z))
                ok_pos = true
            end)
        end
        if is_quat(local_rot) then
            local eq = to_engine_quat(local_rot)
            if eq then
                pcall(function() tf:call("set_LocalRotation", eq) end)
            end
        end
        return ok_pos
    end

    function grab._restore_inspect_collect_release(hand_key)
        local slot = grab.hold[hand_key]
        if not slot or not slot.active or slot.inspect_collect ~= true then
            return false
        end
        local tf = slot.drive_tf
        if tf and managed_alive(tf) then
            if slot.origin_local_pos and slot.parent_tf then
                write_tf_local_pose(tf, slot.parent_tf, slot.origin_local_pos, slot.origin_local_rot)
            else
                local origin_pos, origin_rot = slot.start_pos, slot.start_rot
                local parent_tf = slot.parent_tf
                local list = grab.moved
                if type(list) == "table" and slot.drive_go then
                    for i = 1, #list do
                        local e = list[i]
                        if e and e.drive_go == slot.drive_go then
                            origin_pos = e.origin_pos or origin_pos
                            origin_rot = e.origin_rot or origin_rot
                            parent_tf = e.parent_tf or parent_tf
                            break
                        end
                    end
                end
                if parent_tf and slot.origin_local_pos then
                    write_tf_local_pose(tf, parent_tf, slot.origin_local_pos, slot.origin_local_rot)
                else
                    write_tf_pose(tf, origin_pos, origin_rot)
                end
            end
        end
        untrack_moved_go(slot.drive_go)
        clear_hold(slot, false)
        reset_pocket_hand(hand_key)
        slot.last_err = "inspect_collect_restore"
        return true
    end
end

function grab.adopt_inspect_collect(hand_key, payload)
    if hand_key ~= "lh" and hand_key ~= "rh" then return false end
    payload = payload or {}
    if grab.collect_pocket_blocked(payload.interact, payload.drive_go) then return false end
    local slot = grab.hold[hand_key]
    if not slot or slot.active then return false end
    if grab.gameplay_blocks_grab() then return false end
    local blocked = grab.blocked_reason(hand_key)
    if blocked then return false end

    payload = payload or {}
    local interact = payload.interact
    local item = payload.item
    local drive_go = payload.drive_go
    local tf = payload.drive_tf
    if not tf or not drive_go or not managed_alive(tf) then return false end

    local hand_pos, hand_rot = get_hold_attach_pose(hand_key)
    if not is_vec3(hand_pos) then return false end

    local item_pos = payload.origin_pos
    local item_rot = payload.origin_rot
    if not is_vec3(item_pos) then
        pcall(function() item_pos = tf:call("get_Position") end)
    end
    if not is_quat(item_rot) then
        item_rot = read_go_rot(tf)
    end
    if not is_vec3(item_pos) then return false end

    local dx = item_pos.x - hand_pos.x
    local dy = item_pos.y - hand_pos.y
    local dz = item_pos.z - hand_pos.z
    local lx, ly, lz = 0.0, 0.0, 0.0
    local rel_rot = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    if grab.cfg.palm_attach ~= true then
        lx, ly, lz = quat_inv_rotate_vec(hand_rot, dx, dy, dz)
        if is_quat(hand_rot) and is_quat(item_rot) then
            rel_rot = quat_mul(quat_inv(hand_rot), item_rot)
        end
    end

    local parent_before = payload.parent_tf or read_tf_parent(tf)
    unparent_tf(tf)

    slot.active = true
    slot.go = payload.go or drive_go
    slot.tf = payload.tf or safe_call(slot.go, "get_Transform")
    slot.drive_go = drive_go
    slot.drive_tf = tf
    slot.mesh = payload.mesh or get_mesh_on_go(drive_go)
    slot.visual_src = "inspect_collect"
    slot.item = item
    slot.name = payload.name or ""
    slot.item_id = (payload.item_data_id and payload.item_data_id ~= "") and payload.item_data_id or payload.name or ""
    slot.key = payload.key or go_key(drive_go)
    slot.inspect_collect = true
    slot.parent_tf = parent_before
    slot.origin_local_pos = payload.origin_local_pos
    slot.origin_local_rot = payload.origin_local_rot
    slot.sticky = false
    slot.sticky_drop_armed = false

    slot.grab_pos = copy_vec3(item_pos)
    slot.grab_rot = copy_quat(item_rot)
    slot.hand_pos0 = copy_vec3(hand_pos)
    slot.hand_rot0 = copy_quat(hand_rot)
    slot.start_pos = copy_vec3(item_pos)
    slot.start_rot = copy_quat(item_rot) or { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    slot.grab_t0 = now_s()
    slot.rel_pos = { x = lx, y = ly, z = lz }
    slot.rel_rot = rel_rot
    slot.last_err = ""

    track_moved_item({
        drive_go = drive_go,
        go = slot.go,
        item = item,
        key = slot.key,
        name = slot.name,
        item_id = slot.item_id,
        parent_tf = parent_before,
        origin_pos = copy_vec3(item_pos),
        origin_rot = copy_quat(item_rot),
    })

    if slot.mesh and grab.cfg.depth_always_on_top == true then
        local before = set_mesh_ignore_depth(slot.mesh, true)
        slot.mesh_ignore_before = before
        slot._chris_real_depth = nil
    end

    if interact and managed_alive(interact) then
        slot.interact = interact
        local en = true
        pcall(function() en = interact:call("get_Enabled") == true end)
        slot.interact_was_enabled = en
        pcall(function() interact:call("set_Enabled", false) end)
        pcall(function() interact:set_field("IsDispTargetKeyHelp", false) end)
    end

    local item_go = nil
    if item then pcall(function() item_go = item:call("get_GameObject") end) end
    hide_pick_button_ui(slot, {
        drive_go = drive_go,
        drive_tf = tf,
        mesh = slot.mesh,
        interact_go = payload.go,
        item_go = item_go,
        megu_go = nil,
        megu_icon = nil,
    }, drive_go, interact, item)

    pcall(function()
        if grab.audio and grab.audio.play then
            grab.audio.play(hand_key)
        end
    end)
    return true
end

local function find_item_comp_on_go(go)
    if not go then return nil end
    local item = nil
    pcall(function()
        local td = sdk.typeof("app.Item")
        if td then item = go:call("getComponent(System.Type)", td) end
    end)
    if item then return item end
    pcall(function()
        local td = sdk.typeof("app.ItemInteract")
        if td then
            local interact = go:call("getComponent(System.Type)", td)
            if interact then
                item = interact:get_field("Item")
                    or interact:get_field("<Item>k__BackingField")
                    or interact:call("get_Item")
            end
        end
    end)
    return item
end

local function spawn_item_to_hand(item_id, hand_key)
    local su = grab.spawn_ui
    if type(item_id) ~= "string" or item_id == "" then
        su.last_err = "no_id"
        return false
    end
    if hand_key ~= "lh" and hand_key ~= "rh" then
        su.last_err = "bad_hand"
        return false
    end
    local blocked = grab.blocked_reason(hand_key)
    if blocked then
        su.last_err = blocked
        return false
    end

    local hand_pos, hand_rot = get_hold_attach_pose(hand_key)
    if not is_vec3(hand_pos) then
        su.last_err = "no_hand_pose"
        return false
    end

    local slot = grab.hold[hand_key]
    if slot and slot.active then
        clear_hold(slot)
    end
    clear_fall(hand_key, true)

    local im = get_item_manager()
    if not im then
        su.last_err = "no_item_manager"
        return false
    end

    local host = get_player_go()
    if not host then
        local items = grab.scan.items
        if type(items) == "table" then
            for i = 1, #items do
                if items[i] and items[i].go then
                    host = items[i].go
                    break
                end
            end
        end
    end
    if not host then
        su.last_err = "no_host_go"
        return false
    end

    local go = nil
    pcall(function()
        go = im:call("createDropItemInstance", host, item_id, 1)
    end)
    if not go then
        pcall(function()
            go = im:call("createItemInstance", host, item_id)
        end)
    end
    if not go then
        su.last_err = "spawn_failed:" .. item_id
        return false
    end

    local item = find_item_comp_on_go(go)
    local tf = safe_call(go, "get_Transform")
    write_tf_pose(tf, hand_pos, hand_rot)

    local entry = {
        go = go,
        tf = tf,
        item = item,
        name = item_id,
        item_data_id = item_id,
        key = go_key(go),
        pos = copy_vec3(hand_pos),
        grab_ok = true,
    }

    local ok = begin_hold_on_entry(hand_key, entry)
    if not ok then
        su.last_err = "hold_failed:" .. tostring(slot and slot.last_err or "?")
        -- Still track for despawn even if hold failed.
    end

    grab.spawned[#grab.spawned + 1] = {
        go = go,
        drive_go = (slot and slot.drive_go) or go,
        item = item,
        item_id = item_id,
        key = entry.key,
    }
    if ok then
        -- Stay attached without holding grip; drop on that hand's grip press+release.
        slot.sticky = true
        slot.sticky_drop_armed = (not grab.input[hand_key].down)
        su.last_err = ""
        su.last_spawn = item_id .. " -> " .. hand_key .. " (sticky)"
        apply_hold_pose(hand_key, "spawn")
    end
    return ok
end

local function is_spawned_go(go)
    if not go then return false end
    local list = grab.spawned
    if type(list) ~= "table" then return false end
    for i = 1, #list do
        local e = list[i]
        if e and (e.go == go or e.drive_go == go) then
            return true
        end
    end
    return false
end

local function despawn_spawned()
    local list = grab.spawned
    local n = 0
    if type(list) ~= "table" then
        grab.spawned = {}
        return 0
    end

    -- Drop holds that are on spawned pose items.
    local sides = { "lh", "rh" }
    for i = 1, #sides do
        local hk = sides[i]
        local slot = grab.hold[hk]
        if slot and slot.active and is_spawned_go(slot.go) then
            clear_hold(slot)
        end
        local fall = grab.fall[hk]
        if fall and fall.active and is_spawned_go(fall.go) then
            clear_fall(hk, true)
        end
    end

    for i = 1, #list do
        local e = list[i]
        if e then
            if e.item then
                local ok_item = false
                pcall(function() e.item:call("destroyItem"); ok_item = true end)
                if not ok_item then
                    pcall(function() e.item:call("destroyItemExternal"); ok_item = true end)
                end
                if not ok_item then
                    pcall(function() e.item:call("disableFromScene") end)
                end
            end
            if destroy_moved_go(e.drive_go) then n = n + 1 end
            if e.go and e.go ~= e.drive_go then
                destroy_moved_go(e.go)
            end
        end
    end
    grab.spawned = {}
    grab.spawn_ui.last_spawn = "despawned " .. tostring(n)
    return n
end

-- Mid-fall re-grab: grip near a falling item cancels physics and re-attaches to that hand.
try_catch_fall = function(hand_key)
    local slot = grab.hold[hand_key]
    if not slot or slot.active then return false end
    local blocked = grab.blocked_reason(hand_key)
    if blocked then
        slot.last_err = blocked
        return false
    end

    -- Reach with controller; attach relative to body hand when enabled.
    local reach_pos = (hand_key == "lh") and grab.hands.lh_pos or grab.hands.rh_pos
    if not is_vec3(reach_pos) then return false end
    local hand_pos, hand_rot = get_hold_attach_pose(hand_key)
    if not is_vec3(hand_pos) then
        hand_pos = reach_pos
        hand_rot = (hand_key == "lh") and grab.hands.lh_rot or grab.hands.rh_rot
    end

    local radius = tonumber(grab.cfg.grab_radius) or 0.45
    local reach_y = tonumber(grab.cfg.grab_reach_y) or 0.90
    if radius < 0.02 then radius = 0.02 end

    local best_fk, best_dist = nil, nil
    local sides = { "lh", "rh" }
    for i = 1, #sides do
        local fk = sides[i]
        local fall = grab.fall[fk]
        if fall and fall.active and managed_alive(fall.drive_tf) then
            local pos = nil
            pcall(function() pos = fall.drive_tf:call("get_Position") end)
            if is_vec3(pos) then
                local in_r, hd = hand_item_reach(reach_pos, pos, radius, reach_y)
                if in_r then
                    local d = hd or vec3_dist(reach_pos, pos)
                    if type(d) == "number" then
                        if best_dist == nil or d < best_dist then
                            best_dist = d
                            best_fk = fk
                        end
                    end
                end
            end
        end
    end
    if not best_fk then return false end

    local fall = grab.fall[best_fk]
    local tf = fall.drive_tf
    local drive_go = fall.drive_go
    local go = fall.go
    local item_tf = fall.tf
    local mesh = fall.mesh
    local visual_src = fall.visual_src
    local interact = fall.interact
    local interact_was_enabled = fall.interact_was_enabled
    local mesh_ignore_before = fall.mesh_ignore_before
    local ui_hidden = fall.ui_hidden
    local keyhelp_was_disp = fall.keyhelp_was_disp
    local kh_force_hide = fall.kh_force_hide
    local held_item = fall.held_item
    local item = fall.item
    local item_id = fall.item_id
    local key = fall.key
    local name = fall.name

    local item_pos = nil
    pcall(function() item_pos = tf:call("get_Position") end)
    local item_rot = read_go_rot(tf)
    if not is_vec3(item_pos) then return false end

    -- Stop fall sim; keep depth/UI hidden (still in-hand).
    clear_fall(best_fk, false)

    local dx = item_pos.x - hand_pos.x
    local dy = item_pos.y - hand_pos.y
    local dz = item_pos.z - hand_pos.z
    local lx, ly, lz = 0.0, 0.0, 0.0
    local rel_rot = { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    if grab.cfg.palm_attach ~= true then
        lx, ly, lz = quat_inv_rotate_vec(hand_rot, dx, dy, dz)
        if is_quat(hand_rot) and is_quat(item_rot) then
            rel_rot = quat_mul(quat_inv(hand_rot), item_rot)
        end
    end

    unparent_tf(tf)

    slot.active = true
    slot.go = go
    slot.tf = item_tf
    slot.drive_go = drive_go
    slot.drive_tf = tf
    slot.mesh = mesh
    slot.visual_src = visual_src or ""
    slot.item = item
    slot.name = name or ""
    slot.item_id = item_id or name or ""
    slot.key = key
    slot.interact = interact
    slot.interact_was_enabled = interact_was_enabled
    slot.mesh_ignore_before = mesh_ignore_before
    slot.ui_hidden = ui_hidden
    slot.keyhelp_was_disp = keyhelp_was_disp
    slot.kh_force_hide = true
    slot.held_item = held_item or item
    if type(slot.item_id) == "string" and slot.item_id ~= "" then
        grab.ui.edit_item_id = slot.item_id
    end
    slot.grab_pos = copy_vec3(item_pos)
    slot.grab_rot = copy_quat(item_rot)
    slot.hand_pos0 = copy_vec3(hand_pos)
    slot.hand_rot0 = copy_quat(hand_rot)
    slot.start_pos = copy_vec3(item_pos)
    slot.start_rot = copy_quat(item_rot) or { w = 1.0, x = 0.0, y = 0.0, z = 0.0 }
    slot.grab_t0 = now_s()
    slot.rel_pos = { x = lx, y = ly, z = lz }
    slot.rel_rot = rel_rot
    slot.last_err = "caught_fall"

    if slot.mesh and grab.cfg.depth_always_on_top == true then
        local before = set_mesh_ignore_depth(slot.mesh, true)
        if slot.mesh_ignore_before == nil then
            slot.mesh_ignore_before = before
        end
        slot._chris_real_depth = nil
    end
    if slot.interact then
        pcall(function() slot.interact:call("set_Enabled", false) end)
        pcall(function() slot.interact:set_field("IsDispTargetKeyHelp", false) end)
    end
    keep_pick_button_ui_hidden(slot)
    return true
end

local function tick_hold_side(hand_key)
    if grab.tick_search_lock then grab.tick_search_lock() end
    local slot = grab.hold[hand_key]
    local inp = grab.input[hand_key]

    if not slot.active then
        reset_pocket_hand(hand_key)
        -- Start grab only on this hand's grip. Sustained `down` alone used to
        -- auto-grab when the support hand was already gripping a weapon and the
        -- other (weapon) hand reached an item â€” item wrongly attached to LH.
        local want_grab = false
        if inp.pressed then
            want_grab = true
        elseif inp.down and hand_is_closer_to_nearest(hand_key) then
            -- Search boxes: only a fresh grip press. Held grip + reach retriggers
            -- the inspector and steals sticks (proven in logs).
            local n = grab.nearest[hand_key]
            local box = n ~= nil and n.lock_search == true
            if not box then
                want_grab = true
            end
        end
        if want_grab then
            if try_catch_fall(hand_key) then
                apply_hold_pose(hand_key, "catch")
                return
            end
            try_begin_hold(hand_key, hand_key == "lh" and "left" or "right")
        end
        return
    end

    update_pocket_for_hand(hand_key)

    -- Pose-spawn sticky hold: stay attached without grip; drop on press+release.
    if slot.sticky == true then
        if not slot.sticky_drop_armed then
            -- Wait until grip is up so an already-held grip at spawn doesn't drop immediately.
            if not inp.down then
                slot.sticky_drop_armed = true
            end
            apply_hold_pose(hand_key, "sticky_arm")
            return
        end
        if inp.released then
            if try_pocket_insert(hand_key) then return end
            if slot.inspect_collect == true then
                grab._restore_inspect_collect_release(hand_key)
                return
            end
            begin_release_fall(hand_key)
            return
        end
        apply_hold_pose(hand_key, "sticky")
        return
    end

    -- Release fall ASAP. Tiny debounce only filters OpenXR flicker; keep following until then.
    if not inp.down then
        local debounce = tonumber(grab.cfg.grip_release_debounce_s) or 0.03
        if debounce < 0.0 then debounce = 0.0 end
        local up_since = tonumber(inp.up_since) or 0
        local up_age = (up_since > 0) and (now_s() - up_since) or 0
        local do_release = false
        if inp.released or debounce <= 0.0005 then
            do_release = true
        else
            local held_up = (up_since > 0) and (up_age >= debounce)
            if held_up then
                do_release = true
            else
                apply_hold_pose(hand_key, "release_wait")
            end
        end
        if do_release then
            if try_pocket_insert(hand_key) then return end
            if slot.inspect_collect == true then
                grab._restore_inspect_collect_release(hand_key)
                return
            end
            begin_release_fall(hand_key)
        end
        return
    end

    -- Steady hold pose is applied in LateUpdate/PrepareRendering (after animation).
    keep_pick_button_ui_hidden(slot, "on_frame")
end

local function tick_holds()
    if grab.gameplay_blocks_grab() then return end
    tick_hold_side("lh")
    tick_hold_side("rh")
end

local function apply_all_holds(phase)
    if grab.hold.lh.active then apply_hold_pose("lh", phase) end
    if grab.hold.rh.active then apply_hold_pose("rh", phase) end
end

------------------------------------------------------------
-- Tick / deps
------------------------------------------------------------

local function ensure_ready()
    local re8vr = get_re8vr()
    local vrmod = get_vrmod()
    if re8vr and vrmod then
        grab.ready = true
        if grab.status == "waiting_deps" then
            grab.status = "ok"
        end
        return true
    end
    grab.ready = false
    grab.status = "waiting_deps"
    return false
end

local function tick_grab()
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("grab.tick") end

    if grab.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then
        grab.status = "disabled"
        if _on then _p.finish("grab.tick") end
        return
    end
    ensure_ready()
    update_grip_input()
    pcall(function()
        if grab.audio and grab.audio.update_listener then
            grab.audio.update_listener()
        end
    end)

    local holding = grab.hold.lh.active or grab.hold.rh.active
        or grab.fall.lh.active or grab.fall.rh.active

    local interval = tonumber(grab.cfg.scan_interval_s) or 0.35
    if interval < 0.05 then interval = 0.05 end
    local t = now_s()
    if (t - (grab.scan.last_scan_t or 0)) >= interval then
        run_scan()
    else
        refresh_item_positions()
    end

    local nitems = (type(grab.scan.items) == "table") and #grab.scan.items or 0
    if holding or nitems > 0 then
        update_hands()
    end
    if nitems > 0 then
        update_distances()
        tick_grab_proximity_haptic()
    end
    step_catalog_cache_build()
    if holding or nitems > 0 then
        local ok_h, err_h = pcall(tick_holds)
        if not ok_h then
            grab.scan.last_error = "holds:" .. tostring(err_h)
        end
    end
    if holding then
        tick_pocket_full_haptic()
    end
    tick_pocket_pending_despawn()
    grab.tick_collected_ghost_cleanup()
    -- Deferred rival/gate restore after cinematic pickup handoff.
    do
        if grab._pocket_defer_rivals ~= nil or grab._pocket_defer_relax ~= nil then
            local in_cine = false
            pcall(function()
                local r = get_re8vr()
                in_cine = r ~= nil and r.is_in_cutscene == true
            end)
            if not in_cine then
                if type(grab._pocket_defer_rivals) == "table" then
                    pocket_pad.rivals = grab._pocket_defer_rivals
                    grab._pocket_defer_rivals = nil
                    PK.restore_rivals()
                else
                    grab._pocket_defer_rivals = nil
                end
                if type(grab._pocket_defer_relax) == "table" then
                    pocket_pad.interact = grab._pocket_defer_relax.interact
                    pocket_pad.relax = grab._pocket_defer_relax.relax
                    grab._pocket_defer_relax = nil
                    pocket_restore_interact_relax()
                    pocket_pad.interact = nil
                else
                    grab._pocket_defer_relax = nil
                end
            end
        end
    end
    do
        -- Finger poses are applied after animation in LateUpdateBehavior.
        local fb = grab.finger_blend
        if type(fb) == "table" and (fb.lh or 0) <= 0.001 and (fb.rh or 0) <= 0.001 then
            rawset(_G, "__vr_grab_hand_pose_lh_active", rawget(_G, "__vr_inspect_hand_pose_lh_active") == true)
            rawset(_G, "__vr_grab_hand_pose_rh_active", rawget(_G, "__vr_inspect_hand_pose_rh_active") == true)
        end
    end
    if grab._session_watch_tick then
        pcall(grab._session_watch_tick)
    end

    -- Periodically repair KeyHelp menus disabled by older hard-hide paths.
    do
        local holding = grab.hold.lh.active or grab.hold.rh.active
            or grab.fall.lh.active or grab.fall.rh.active
        if not holding then
            local t = now_s()
            if (t - (grab._last_heal_t or 0)) > 1.5 then
                grab._last_heal_t = t
                heal_prompt_menus()
                if grab.heal_world_bomb_interacts then
                    pcall(grab.heal_world_bomb_interacts)
                end
            end
        end
    end

    local dt = 1.0 / 90.0
    local ht = grab.hands.last_t
    if type(grab._fall_last_t) == "number" and type(ht) == "number" then
        dt = ht - grab._fall_last_t
    end
    grab._fall_last_t = ht
    if dt < 1e-4 then dt = 1e-4 end
    if dt > 0.05 then dt = 0.05 end
    if grab.fall.lh.active or grab.fall.rh.active then
        tick_falls(dt)
    end
    if _on then _p.finish("grab.tick") end
end

------------------------------------------------------------
-- ImGui
------------------------------------------------------------

local function draw_nearest_block(label, entry, hand_key)
    imgui.text(label)
    if not entry then
        imgui.text("  (none)")
        return
    end
    local dist = (hand_key == "lh") and entry.dist_lh or entry.dist_rh
    local in_r = (hand_key == "lh") and entry.in_radius_lh or entry.in_radius_rh
    imgui.text(string.format("  name: %s", tostring(entry.name)))
    imgui.text(string.format("  dist: %s  in_radius: %s  grab_ok: %s",
        dist and string.format("%.4f", dist) or "(nil)",
        tostring(in_r == true),
        tostring(entry.grab_ok == true)))
    imgui.text(string.format("  src=%s  has_item=%s  enabled=%s  valid=%s",
        tostring(entry.src),
        tostring(entry.has_item == true),
        tostring(entry.enabled == true),
        tostring(entry.valid == true)))
    if entry.item_data_id and entry.item_data_id ~= "" then
        imgui.text("  ItemDataID: " .. tostring(entry.item_data_id))
    end
    if entry.stack ~= nil or entry.state ~= nil then
        imgui.text(string.format("  stack=%s  state=%s  dropOrScene=%s",
            tostring(entry.stack),
            tostring(entry.state),
            tostring(entry.drop_or_scene)))
    end
end

local function draw_hold_block(label, hand_key)
    local slot = grab.hold[hand_key]
    local fall = grab.fall[hand_key]
    local inp = grab.input[hand_key]
    imgui.text(label)
    imgui.text(string.format(
        "  grip: down=%s pressed=%s released=%s axis=%.2f src=%s",
        tostring(inp.down),
        tostring(inp.pressed),
        tostring(inp.released),
        tonumber(inp.axis) or -1,
        tostring(inp.src)
    ))
    if slot.active then
        local pz = grab.pocket[hand_key]
        imgui.text(string.format("  HOLDING: %s%s%s", tostring(slot.name),
            (slot.sticky == true) and " [sticky]" or "",
            (pz and pz.in_zone) and " [POCKET ZONE]" or ""))
        imgui.text(string.format("  visual=%s drive=%s", tostring(slot.visual_src), go_name(slot.drive_go)))
        imgui.text(string.format("  key=%s err=%s", tostring(slot.key), tostring(slot.last_err)))
    elseif fall and fall.active then
        imgui.text(string.format("  FALLING: %s  state=%s", tostring(fall.name), tostring(fall.state)))
    else
        imgui.text("  HOLDING: (idle)  last=" .. tostring(slot.last_err))
    end
end

local function draw_ui()
    if not imgui.tree_node("Physical Grab") then return end

    local cfg = grab.cfg
    local dirty = false

    do
        local ch, v = imgui.checkbox("Enable Physical Grab Interaction##rg_en", cfg.enabled == true)
        if ch then
            cfg.enabled = v == true
            dirty = true
        end
    end
    do
        local ch, v = imgui.checkbox("Grab Contact Haptics##rg_hap", cfg.grab_haptic_enabled ~= false)
        if ch then
            cfg.grab_haptic_enabled = v == true
            dirty = true
        end
    end

    if dirty then
        save_grab_cfg()
    end

    imgui.tree_pop()
end

------------------------------------------------------------
-- Hooks
------------------------------------------------------------

-- Session / save / checkpoint reload: destroy orphaned unparented items so
-- native world pickups can restore at their original locations.
-- Nested function keeps these locals out of the main-chunk 200 limit.
local function _install_session_watch()
    local S = {
        was_loading = false,
        cool_until = 0.0,
        hooks_ok = false,
    }

    local function session_reset(reason, force)
        local now = os.clock()
        if not force and now < (S.cool_until or 0) then
            return
        end
        S.cool_until = now + 0.75
        pcall(function() purge_moved_items(reason or "session") end)
        grab.pocket.despawn_ban = {}
        grab.pocket.banned_interact_addr = {}
        grab.pocket.pending_despawn = nil
        local igapi = rawget(_G, "__vr_inspect_grab_api")
        if igapi and igapi.clear_session_state then
            pcall(igapi.clear_session_state)
        end
        grab.scan.items = {}
        grab.scan.count = 0
        grab.nearest.lh = nil
        grab.nearest.rh = nil
        grab.nearest.overall = nil
        grab.prox_haptic.gate_ok = false
        -- Keep grab-ready haptic off through load UI / spawn settle.
        grab._prox_block_until = now + 3.0
        grab.status = "session_reset"
    end

    local function session_watch_tick()
        local gm = sdk.get_managed_singleton("app.GameManager")
        local loading = false
        if gm then
            pcall(function()
                loading = gm:call("get_IsSceneLoading") == true
            end)
        end
        if loading and not S.was_loading then
            if grab.hold.lh.active then clear_hold(grab.hold.lh) end
            if grab.hold.rh.active then clear_hold(grab.hold.rh) end
            clear_fall("lh", false)
            clear_fall("rh", false)
            pcall(function() purge_moved_items("load_begin") end)
            grab.nearest.lh = nil
            grab.nearest.rh = nil
            grab.nearest.overall = nil
            grab.prox_haptic.gate_ok = false
            grab._prox_block_until = os.clock() + 8.0
        end
        if S.was_loading and not loading then
            session_reset("scene_load_end")
        end
        S.was_loading = loading == true
        grab._scene_loading = loading == true
        -- First confirmed idle after boot: drop the infinite startup block.
        if not loading and (grab._prox_block_until or 0) >= 1e8 then
            grab._prox_block_until = os.clock() + 2.0
        end
    end

    local function install_session_hooks()
        if S.hooks_ok then return end
        local td = sdk.find_type_definition("app.GameManager")
        if not td then return end
        local m_end = td:get_method("sceneLoadAllEnd")
        if m_end then
            pcall(function()
                sdk.hook(m_end,
                    function(_args) end,
                    function(retval)
                        pcall(session_reset, "sceneLoadAllEnd")
                        return retval
                    end)
            end)
        end
        local m_init = td:get_method("loadInit")
        if m_init then
            pcall(function()
                sdk.hook(m_init,
                    function(_args)
                        if grab.hold.lh.active then clear_hold(grab.hold.lh) end
                        if grab.hold.rh.active then clear_hold(grab.hold.rh) end
                        clear_fall("lh", false)
                        clear_fall("rh", false)
                        grab._scene_loading = true
                        grab._prox_block_until = os.clock() + 8.0
                        grab.prox_haptic.gate_ok = false
                    end,
                    function(retval) return retval end)
            end)
        end
        S.hooks_ok = true
    end

    install_session_hooks()
    grab._session_watch_tick = session_watch_tick
    grab.reset_mod_session_state = session_reset
end
_install_session_watch()


re.on_frame(function()
    local ok, err = pcall(tick_grab)
    if not ok then
        grab.status = "tick_error"
        grab.scan.last_error = tostring(err)
    elseif grab.status == "tick_error" then
        grab.status = "ok"
    end
end)

-- Re-apply after game motion so the held mesh is not snapped back.
-- UpdateMotion is too early (animation overwrites). Pose+fingers live in LateUpdate;
-- PrepareRendering only rewrites the item transform if the game fights it.
re.on_application_entry("UpdateMotion", function()
    if grab.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then return end
    if not (grab.fall.lh.active or grab.fall.rh.active) then return end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("grab.falls_um") end
    pcall(function()
        apply_all_falls()
    end)
    if _on then _p.finish("grab.falls_um") end
end)

re.on_application_entry("LateUpdateBehavior", function()
    if grab.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then return end
    local holding = grab.hold.lh.active == true or grab.hold.rh.active == true
    local falling = grab.fall.lh.active == true or grab.fall.rh.active == true
    local fb = grab.finger_blend
    local finger_busy = type(fb) == "table"
        and (((fb.lh or 0) > 0.001) or ((fb.rh or 0) > 0.001))
    if not holding and not falling and not finger_busy then
        return
    end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("grab.hold_lu") end
    pcall(function()
        if holding then
            apply_all_holds("LateUpdateBehavior")
        end
        if falling then
            apply_all_falls()
        end
        if holding or finger_busy then
            tick_grab_finger_poses()
        end
    end)
    if _on then _p.finish("grab.hold_lu") end
end)

re.on_application_entry("PrepareRendering", function()
    if grab.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then return end
    local holding = grab.hold.lh.active == true or grab.hold.rh.active == true
    local falling = grab.fall.lh.active == true or grab.fall.rh.active == true
    local fb = grab.finger_blend
    local finger_busy = type(fb) == "table"
        and (((fb.lh or 0) > 0.001) or ((fb.rh or 0) > 0.001))
    if not holding and not falling and not finger_busy then
        return
    end
    local _p = rawget(_G, "__re7_perf")
    local _on = _p and _p.enabled == true
    if _on then _p.begin("grab.hold_pr") end
    pcall(function()
        if holding then
            apply_all_holds("PrepareRendering")
        end
        if falling then
            apply_all_falls()
        end
        if holding or finger_busy then
            tick_grab_finger_poses()
        end
    end)
    if _on then _p.finish("grab.hold_pr") end
end)

re.on_draw_ui(function()
    local ok, err = pcall(draw_ui)
    if not ok then
        if imgui.tree_node("Physical Grab") then
            imgui.text("UI error: " .. tostring(err))
            imgui.tree_pop()
        end
    end
end)

re.on_script_reset(function()
    if grab.reset_mod_session_state then
        pcall(function() grab.reset_mod_session_state("script_reset", true) end)
    else
        clear_hold(grab.hold.lh)
        clear_hold(grab.hold.rh)
        clear_fall("lh", true)
        clear_fall("rh", true)
        grab.moved = {}
    end
    grab.scan.items = {}
    grab.scan.count = 0
    grab.nearest.lh = nil
    grab.nearest.rh = nil
    grab.nearest.overall = nil
    grab.status = "reset"
    grab.ready = false
end)

rawset(_G, "__vr_physical_grab_api", {
    adopt_inspect_collect = function(hand_key, payload)
        return grab.adopt_inspect_collect(hand_key, payload) == true
    end,
    nested_item_reason = function(interact, entry)
        if not grab.nested_item_reason then return nil end
        return grab.nested_item_reason(interact, entry)
    end,
    is_inspect_collect_pickup = function(entry, interact)
        if not grab.is_inspect_collect_pickup then return false end
        return grab.is_inspect_collect_pickup(entry, interact) == true
    end,
    hand_active = function(hand_key)
        local slot = grab.hold[hand_key]
        return slot ~= nil and slot.active == true
    end,
    collect_pocket_busy = function(interact)
        return grab.interact_should_block_grab(interact) == true
    end,
    interact_should_block_grab = function(interact)
        return grab.interact_should_block_grab(interact) == true
    end,
    go_pocket_banned = function(go)
        if not go then return false end
        local k = go_key(go)
        local ban = grab.pocket.despawn_ban
        return k ~= nil and type(ban) == "table" and ban[k] == true
    end,
    sweep_collected_ghosts = function()
        grab.sweep_collected_detail_search()
    end,
    interact_native_locked = function(interact, entry)
        if not grab.interact_native_locked then return false end
        return select(1, grab.interact_native_locked(interact, entry)) == true
    end,
    entry_native_locked = function(entry)
        if not grab.entry_native_locked then return false end
        return select(1, grab.entry_native_locked(entry)) == true
    end,
    entry_requires_native_get = function(entry, interact)
        if not grab.entry_requires_native_get then return false end
        return select(1, grab.entry_requires_native_get(entry, interact)) == true
    end,
    interact_detail_locked = function(interact, search_go)
        if not grab.interact_detail_locked then return false end
        return select(1, grab.interact_detail_locked(interact, search_go)) == true
    end,
})

if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
    rawset(_G, "__re7_vr_overlay_bind", {})
end
rawget(_G, "__re7_vr_overlay_bind").grab = {
    push = function(api)
        api.set_bool("grab.enabled", grab.cfg.enabled ~= false, false)
        api.set_bool("grab.haptics", grab.cfg.grab_haptic_enabled ~= false, false)
    end,
    pull = function(api)
        grab.cfg.enabled = api.get_bool("grab.enabled", grab.cfg.enabled ~= false)
        grab.cfg.grab_haptic_enabled = api.get_bool("grab.haptics", grab.cfg.grab_haptic_enabled ~= false)
        save_grab_cfg()
    end,
}

return {}
