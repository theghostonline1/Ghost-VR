-- RE7 VR inspect grab.
-- 3D detail-search props: grip opens native inspect and follows the hand.
-- Text-only inspect (files / memos) is left to native interact.

if reframework.get_game_name and reframework:get_game_name() ~= "re7" then
    return {}
end

local ig = {
    cfg = {
        enabled = true,
        grab_radius = 0.28,
        grab_reach_y = 0.90,
        palm_aim_min = 0.35,
        -- Hand must extend toward the item (not tucked near the torso).
        arm_reach_min = 0.32,
        arm_reach_closer = 0.10,
        arm_reach_floor_min = 0.16,
        -- When native A prompt is gone (moved items), allow cylinder proximity grab.
        prox_fallback = true,
        grip_axis_on = 0.65,
        grip_release_debounce_s = 0.03,
        hold_off_right = 0.0,
        hold_off_up = 0.0,
        hold_off_forward = 0.08,
        scan_interval_s = 0.85,
        scan_chunk = 24,
        max_items = 64,
        grab_haptic_enabled = true,
        grab_haptic_duration = 0.15,
        grab_haptic_frequency = 59.0,
        grab_haptic_amplitude = 0.05,
        grab_haptic_interval_s = 0.12,
        block_rh_when_weapon = true,
        min_hold_frames = 4,
        restore_frames = 12,
        finger_pose_enabled = false,
        finger_curl_strength = 1.0,
        finger_blend_sec = 0.12,
        finger_mirror_negate_x = false,
        finger_mirror_negate_y = true,
        finger_mirror_negate_z = true,
    },
    input = {
        lh = { down = false, prev = false, pressed = false, released = false, up_since = 0 },
        rh = { down = false, prev = false, pressed = false, released = false, up_since = 0 },
    },
    hold = {
        active = false,
        hand_key = nil,
        interact = nil,
        search_go = nil,
        search_tf = nil,
        parent = nil,
        saved_pos = nil,
        saved_rot = nil,
        saved_local_pos = nil,
        saved_local_rot = nil,
        rel_rot = nil,
        name = "",
        opened = false,
        t0 = 0,
        frames = 0,
        restore_left = 0,
        restore_snap = nil,
        collects = false,
        collect_left = 0,
        collect_interact = nil,
        inner_interact = nil,
        inner_drive_go = nil,
        inner_search_go = nil,
        mesh_size = 0.15,
        curl_factor = 0.6,
    },
    finger = {
        blend = 0.0,
        want = false,
        last_apply_t = 0,
        last_hand_key = nil,
    },
    unstick_left = 0,
    items = {},
    nearest = { lh = nil, rh = nil },
    haptic = {
        lh = { was = false, last_t = 0 },
        rh = { was = false, last_t = 0 },
    },
    last_scan_t = 0,
    last_err = "",
    ban = {},
    pocketed_interact = {},
    _detail_search_open = false,
    post_pocket = nil,
    ghost_spheres = {},
    pad = {
        hooked = false,
        frames = 0,
        press_left = 0,
        edge = false,
        button = nil,
        interact = nil,
        drive_go = nil,
        search_go = nil,
        a_was = false,
    },
}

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

local function is_vec3(v)
    return type(v) == "table" or (v ~= nil and v.x ~= nil)
end

local function is_quat(q)
    return q ~= nil and q.w ~= nil
end

local function copy_vec3(v)
    if not is_vec3(v) then return nil end
    return { x = v.x or 0, y = v.y or 0, z = v.z or 0 }
end

local function copy_quat(q)
    if not is_quat(q) then return nil end
    return { w = q.w or 1, x = q.x or 0, y = q.y or 0, z = q.z or 0 }
end

local function vec3_dist2(a, b)
    if not is_vec3(a) or not is_vec3(b) then return 1e9 end
    local dx = (a.x or 0) - (b.x or 0)
    local dy = (a.y or 0) - (b.y or 0)
    local dz = (a.z or 0) - (b.z or 0)
    return dx * dx + dy * dy + dz * dz
end

local function go_name(go)
    local nm = ""
    if go then pcall(function() nm = tostring(go:call("get_Name") or "") end) end
    return nm
end

local function go_key(go)
    if not go then return nil end
    local ok, addr = pcall(function() return go:get_address() end)
    if ok and addr then return tostring(addr) end
    return nil
end

local function type_name(obj)
    local tn = ""
    pcall(function() tn = obj:get_type_definition():get_full_name() or "" end)
    return tn
end

local function is_a(obj, tn)
    local ok = false
    pcall(function()
        ok = obj:get_type_definition():is_a(tn) == true
    end)
    return ok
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

local function get_player()
    local re8vr = get_re8vr()
    if re8vr and re8vr.player then return re8vr.player end
    local om = nil
    pcall(function() om = sdk.get_managed_singleton("app.ObjectManager") end)
    if not om then return nil end
    local p = nil
    pcall(function() p = om:get_field("PlayerObj") end)
    return p
end

local function get_interact_manager()
    local mgr = nil
    pcall(function() mgr = sdk.get_managed_singleton("app.InteractManager") end)
    return mgr
end

local function quat_mul(a, b)
    if not is_quat(a) or not is_quat(b) then return a or b end
    return {
        w = (a.w or 1) * (b.w or 1) - (a.x or 0) * (b.x or 0) - (a.y or 0) * (b.y or 0) - (a.z or 0) * (b.z or 0),
        x = (a.w or 1) * (b.x or 0) + (a.x or 0) * (b.w or 1) + (a.y or 0) * (b.z or 0) - (a.z or 0) * (b.y or 0),
        y = (a.w or 1) * (b.y or 0) - (a.x or 0) * (b.z or 0) + (a.y or 0) * (b.w or 1) + (a.z or 0) * (b.x or 0),
        z = (a.w or 1) * (b.z or 0) + (a.x or 0) * (b.y or 0) - (a.y or 0) * (b.x or 0) + (a.z or 0) * (b.w or 1),
    }
end

local function quat_inv(q)
    if not is_quat(q) then return { w = 1, x = 0, y = 0, z = 0 } end
    local n = (q.w or 1) * (q.w or 1) + (q.x or 0) * (q.x or 0) + (q.y or 0) * (q.y or 0) + (q.z or 0) * (q.z or 0)
    if n < 1e-8 then return { w = 1, x = 0, y = 0, z = 0 } end
    n = 1.0 / n
    return { w = (q.w or 1) * n, x = -(q.x or 0) * n, y = -(q.y or 0) * n, z = -(q.z or 0) * n }
end

local function quat_rotate_vec(q, vx, vy, vz)
    local ox, oy, oz = vx, vy, vz
    pcall(function()
        local hq = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
        local world_off = hq * Vector3f.new(vx, vy, vz)
        ox, oy, oz = world_off.x, world_off.y, world_off.z
    end)
    return ox, oy, oz
end

local function to_engine_quat(q)
    if not is_quat(q) then return nil end
    local out = nil
    pcall(function()
        out = Quaternion.new(q.w or 1.0, q.x or 0.0, q.y or 0.0, q.z or 0.0)
    end)
    return out or q
end

local function to_engine_vec(v)
    if not is_vec3(v) then return nil end
    local out = nil
    pcall(function()
        out = Vector3f.new(v.x or 0, v.y or 0, v.z or 0)
    end)
    return out or v
end

local function matrix_col(m, idx)
    if not m then return nil end
    local c = m[idx]
    if c and type(c.x) == "number" then return c end
    return nil
end

local function vec3_normalize(v)
    if not is_vec3(v) then return nil end
    local x, y, z = v.x or 0, v.y or 0, v.z or 0
    local len = math.sqrt(x * x + y * y + z * z)
    if len < 1e-8 then return { x = 0, y = 1, z = 0 } end
    return { x = x / len, y = y / len, z = z / len }
end

function ig.cam_project_hand(side)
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

function ig.read_hand_pos(side)
    local pos = nil
    local src = "none"
    local re8vr = get_re8vr()
    if re8vr then
        local last = (side == "left") and re8vr.last_left_hand_position or re8vr.last_right_hand_position
        if is_vec3(last) then
            pos = last
            src = "vr_last"
        end
        if not is_vec3(pos) then
            local tf = (side == "left") and re8vr.left_hand_ik_transform or re8vr.right_hand_ik_transform
            if tf then
                pcall(function() pos = tf:call("get_Position") end)
                if is_vec3(pos) then src = "ik" end
            end
        end
    end
    if not is_vec3(pos) then
        local pgo = get_player()
        local ptf = nil
        if pgo then pcall(function() ptf = pgo:call("get_Transform") end) end
        if ptf then
            local jn = (side == "left") and "L_Hand" or "R_Hand"
            local j = nil
            pcall(function() j = ptf:call("getJointByName", jn) end)
            if j then
                pcall(function() pos = j:call("get_Position") end)
                if is_vec3(pos) then src = "joint" end
            end
        end
    end
    ig.pos_src = ig.pos_src or {}
    ig.pos_src[side] = src
    if is_vec3(pos) then return copy_vec3(pos) end
    return nil
end

function ig.read_hand_rot(side)
    local rot = nil
    local re8vr = get_re8vr()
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

function ig.prompt_ready(interact)
    if not interact or not managed_alive(interact) then
        return false
    end
    local isen = true
    pcall(function() isen = interact:get_field("IsEnable") end)
    if isen == false then
        return false
    end
    local mgr = get_interact_manager()
    if not mgr then
        return false
    end
    local sel = nil
    pcall(function() sel = mgr:get_field("SelectedInteractObject") end)
    if sel == nil then
        pcall(function() sel = mgr:call("get_selectedInteractObject") end)
    end
    if sel == nil then
        return false
    end
    if sel == interact then
        return true
    end
    local sa, ia = nil, nil
    pcall(function() sa = sel:get_address() end)
    pcall(function() ia = interact:get_address() end)
    return sa ~= nil and sa == ia
end

function ig.arm_reach_ok(hand_pos, body_pos, item_pos)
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
        local r = tonumber(ig.cfg.grab_radius) or 0.45
        if r < 0.40 then r = 0.45 end
        local ry = tonumber(ig.cfg.grab_reach_y) or 0.90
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
    local min_along = tonumber(ig.cfg.arm_reach_min) or 0.32
    local closer = tonumber(ig.cfg.arm_reach_closer) or 0.10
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

function ig.palm_aim_score(palm_pos, rot, item_pos)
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

-- Prefer palm over wrist so props sit in the hand (reach still uses read_hand_pos).
local IG_BODY_HAND_JOINTS = {
    left = { "L_Palm", "L_Hand", "l_arm_wrist", "L_Hand_s" },
    right = { "R_Palm", "R_Hand", "r_arm_wrist", "R_Hand_s" },
}
local IG_BODY_HAND_MESH_HINTS = {
    left = { "LArmMesh", "UpperBodyMesh", "player", "player_go" },
    right = { "RArmMesh", "UpperBodyMesh", "player", "player_go" },
}
local ig_body_hand_cache = {
    left = { joint = nil, name = "", last_t = 0 },
    right = { joint = nil, name = "", last_t = 0 },
}

local function ig_find_joint_on_tf(tf, names)
    if not tf or type(names) ~= "table" then return nil, "" end
    local i = 1
    while i <= #names do
        local j = nil
        pcall(function() j = tf:call("getJointByName", names[i]) end)
        if j then return j, names[i] end
        i = i + 1
    end
    return nil, ""
end

local function ig_collect_body_tfs()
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
    local holster_list = nil
    pcall(function()
        local fn = rawget(_G, "__re7_holster_collect_transforms")
        if type(fn) == "function" then holster_list = fn() end
    end)
    if type(holster_list) == "table" then
        local i = 1
        while i <= #holster_list do
            local e = holster_list[i]
            i = i + 1
            if e and e.tf then add(e.tf, e.src or "?") end
        end
    end
    local pgo = get_player()
    if pgo then
        local ptf = nil
        pcall(function() ptf = pgo:call("get_Transform") end)
        add(ptf, "player")
    end
    local re8vr = get_re8vr()
    if re8vr and re8vr.player then
        local ptf = nil
        pcall(function() ptf = re8vr.player:call("get_Transform") end)
        add(ptf, "player_go")
    end
    return out
end

function ig.resolve_body_hand_joint(side)
    local cache = (side == "left") and ig_body_hand_cache.left or ig_body_hand_cache.right
    local now = now_s()
    if cache.joint and managed_alive(cache.joint) and (now - (cache.last_t or 0)) < 0.35 then
        return cache.joint, cache.name
    end
    local names = IG_BODY_HAND_JOINTS[side] or IG_BODY_HAND_JOINTS.right
    local best_j, best_name = nil, ""
    local list = ig_collect_body_tfs()
    local prefer = {}
    do
        local hints = IG_BODY_HAND_MESH_HINTS[side] or IG_BODY_HAND_MESH_HINTS.right
        local p = 100
        local hi = 1
        while hi <= #hints do
            prefer[hints[hi]] = p
            p = p - 10
            hi = hi + 1
        end
    end
    local best_pri = -1
    local li = 1
    while li <= #list do
        local entry = list[li]
        li = li + 1
        local j, nm = ig_find_joint_on_tf(entry.tf, names)
        if j then
            local pri = prefer[tostring(entry.src or "")] or 10
            -- Prefer palm name over wrist even on lower-priority mesh.
            if nm == "L_Palm" or nm == "R_Palm" then pri = pri + 50 end
            if pri > best_pri then
                best_pri = pri
                best_j = j
                best_name = nm
            end
        end
    end
    cache.joint = best_j
    cache.name = best_name or ""
    cache.last_t = now
    return best_j, cache.name
end

-- Yield gestures while inspect owns fingers (same contract as physical grab).
function ig.sync_hand_pose_yield_flags()
    local busy = (ig.finger.want == true) or ((ig.finger.blend or 0) > 0.001)
    local hk = (ig.hold and ig.hold.hand_key) or ig.finger.last_hand_key
    local lh = false
    local rh = false
    if busy then
        if hk == "rh" then
            rh = true
        else
            lh = true
        end
    end
    rawset(_G, "__vr_inspect_hand_pose_lh_active", lh == true)
    rawset(_G, "__vr_inspect_hand_pose_rh_active", rh == true)
    if lh then rawset(_G, "__vr_grab_hand_pose_lh_active", true) end
    if rh then rawset(_G, "__vr_grab_hand_pose_rh_active", true) end
end

function ig.read_palm_attach_pose(side)
    -- Body R_Palm/L_Palm sit on the clamped skeleton; logs showed d2_vs_ctrl
    -- of 0.2–0.76 while items looked wrist-stuck. Tracked controller/IK is where
    -- the visible VR hand is for inspect follow.
    local pos = ig.read_hand_pos(side)
    local rot = ig.read_hand_rot(side)
    if is_vec3(pos) then
        return copy_vec3(pos), (is_quat(rot) and copy_quat(rot) or nil), "ctrl"
    end
    local joint, jname = ig.resolve_body_hand_joint(side)
    if joint then
        local bpos, brot = nil, nil
        pcall(function() bpos = joint:call("get_Position") end)
        pcall(function() brot = joint:call("get_Rotation") end)
        if is_vec3(bpos) then
            if not is_quat(brot) then brot = rot end
            return copy_vec3(bpos), (is_quat(brot) and copy_quat(brot) or nil), "body:" .. tostring(jname or "?")
        end
    end
    return nil, nil, "none"
end

function ig.read_side_grip(side)
    local thresh = tonumber(ig.cfg.grip_axis_on) or 0.65
    local down = false
    local vrmod = get_vrmod()
    local joy = get_joystick(side)
    if joy and vrmod then
        local action = nil
        pcall(function() action = vrmod:get_action_grip() end)
        if action then
            local ok, v = pcall(function() return vrmod:is_action_active(action, joy) end)
            if ok and v == true then down = true end
        end
        local axis = -1
        pcall(function()
            if vrmod.get_action_grip_axis then
                axis = vrmod:get_action_grip_axis(joy)
            elseif vrmod.get_grip_axis then
                axis = vrmod:get_grip_axis(joy)
            end
        end)
        if type(axis) == "number" and axis >= thresh then down = true end
    end
    if side == "left" and not down then
        local fn = rawget(_G, "__re7_holster_get_left_grip")
        if type(fn) == "function" then
            local ok, v = pcall(fn)
            if ok and v == true then down = true end
        end
        if not down then
            local re8vr = get_re8vr()
            if re8vr and re8vr.is_holding_left_grip == true then down = true end
        end
    end
    if not down then
        local vrc = rawget(_G, "vrc_manager")
        if vrc and vrc.has_controllers and vrc:has_controllers() then
            local list = vrc.controllers_list
            local c = list and ((side == "left") and list[1] or list[2])
            if c and vrc.Actions and vrc.Actions.GRIP then
                local ok, v = pcall(function() return c:is_action_active(vrc.Actions.GRIP) end)
                if ok and v == true then down = true end
            end
        end
    end
    return down
end

function ig.update_grip()
    local t = now_s()
    local sides = { { key = "lh", side = "left" }, { key = "rh", side = "right" } }
    local i = 1
    while i <= 2 do
        local s = sides[i]
        local slot = ig.input[s.key]
        local down = ig.read_side_grip(s.side)
        slot.prev = slot.down == true
        slot.down = down == true
        slot.pressed = slot.down and not slot.prev
        slot.released = (not slot.down) and slot.prev
        if slot.down then
            slot.up_since = 0
        elseif slot.released then
            slot.up_since = t
        end
        i = i + 1
    end
end

function ig.name_blocked(nm)
    if type(nm) ~= "string" then return true end
    if nm:find("InteractTxt", 1, true) then return true end
    if nm:find("InteractText", 1, true) then return true end
    if nm == "InteractSearch" or nm:find("InteractSearch", 1, true) and not nm:find("InteractDetailSearch", 1, true) then
        return true
    end
    if nm:find("HungBox", 1, true) then return true end
    if nm:find("FileItem", 1, true) then return true end
    if #nm >= 4 and nm:sub(-4) == "_Get" then return true end
    return false
end

-- Unique nested OUTER: SearchEvent.InteractObjComp / InteractObjObj, SubInteractComp,
-- or a child DetailSearchItem. Coins stay inspectable. Inner DetailSearchItem uses native.
function ig.nested_item_reason(interact)
    if not interact or not managed_alive(interact) then return nil end
    if not is_a(interact, "app.InteractDetailSearch") then return nil end
    local tn = type_name(interact)
    if type(tn) == "string" and (tn:find("DetailSearchCoin", 1, true) or tn:find("SearchCoin", 1, true)) then
        return nil
    end
    local sn = ""
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    sn = go_name(sgo)
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.nested_item_reason then
        return api.nested_item_reason(interact, { go = sgo, name = sn, interact = interact })
    end
    -- Fallback: nested OUTER only (do not blanket-block standalone coins).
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
    return nil
end

function ig.parent_blocked(go)
    if not go then return true end
    local tf = nil
    pcall(function() tf = go:call("get_Transform") end)
    local nxt = nil
    pcall(function() nxt = tf and tf:call("get_Parent") end)
    tf = nxt
    local n = 0
    while tf and n < 8 do
        n = n + 1
        local pgo = nil
        pcall(function() pgo = tf:call("get_GameObject") end)
        local nm = go_name(pgo)
        if nm:find("InteractTxt", 1, true) or nm:find("InteractText", 1, true) then return true end
        if nm:find("FileItem", 1, true) then return true end
        if nm:find("HungBox", 1, true) then return true end
        pcall(function() nxt = tf:call("get_Parent") end)
        tf = nxt
    end
    return false
end

function ig.has_mesh(go, interact)
    local list = nil
    if interact then
        pcall(function() list = interact:get_field("MeshList") end)
    end
    local n = 0
    if list then
        pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
    end
    if n > 0 then return true end
    if not go then return false end
    local comps = nil
    pcall(function() comps = go:call("get_Components") end)
    local cn = 0
    if comps then pcall(function() cn = tonumber(comps:call("get_Count")) or 0 end) end
    local i = 0
    while i < cn do
        local c = nil
        pcall(function() c = comps:call("get_Item", i) end)
        i = i + 1
        if c then
            local ok = false
            pcall(function()
                ok = c:get_type_definition():is_a("via.render.Mesh") == true
            end)
            if ok then return true end
        end
    end
    return false
end

function ig.visual_name_ok(nm)
    if type(nm) ~= "string" or nm == "" then return false end
    if nm == "InteractDetailSearch" then return false end
    if nm:find("KeyHelp", 1, true) then return false end
    if nm:find("GuideIcon", 1, true) then return false end
    if nm:find("Megu", 1, true) then return false end
    return true
end

function ig.mesh_on(go)
    if not go then return nil end
    if ig._mesh_typeof == nil then
        pcall(function() ig._mesh_typeof = sdk.typeof("via.render.Mesh") end)
        if ig._mesh_typeof == nil then ig._mesh_typeof = false end
    end
    if ig._mesh_typeof == false then return nil end
    local mesh = nil
    pcall(function()
        mesh = go:call("getComponent(System.Type)", ig._mesh_typeof)
    end)
    return mesh
end

function ig.interact_addr(interact)
    local addr = nil
    if interact then pcall(function() addr = tostring(interact:get_address()) end) end
    return addr
end

function ig.detail_lock_cached(interact, search_go, force)
    local api = rawget(_G, "__vr_physical_grab_api")
    if not api or not api.interact_detail_locked then return false end
    local addr = ig.interact_addr(interact)
    local t = now_s()
    ig._lock_cache = ig._lock_cache or {}
    if force ~= true and addr then
        local c = ig._lock_cache[addr]
        if c and (t - (c.t or 0)) < 0.35 then
            return c.locked == true
        end
    end
    local locked = api.interact_detail_locked(interact, search_go) == true
    if addr then
        ig._lock_cache[addr] = { t = t, locked = locked }
    end
    return locked
end

-- Generic wrap pose (pl0000 LH-canonical). Scaled by object size for curl.
local IG_WRAP_POSE = {
    l_hand_thumb_0 = { 12.0, 8.0, -18.0 },
    l_hand_thumb_1 = { 0.0, 0.0, -28.0 },
    l_hand_thumb_2 = { 0.0, 0.0, -22.0 },
    l_hand_index_0 = { 0.0, 4.0, -35.0 },
    l_hand_index_1 = { 0.0, 0.0, -48.0 },
    l_hand_index_2 = { 0.0, 0.0, -40.0 },
    l_hand_middle_0 = { 0.0, 0.0, -38.0 },
    l_hand_middle_1 = { 0.0, 0.0, -52.0 },
    l_hand_middle_2 = { 0.0, 0.0, -42.0 },
    l_hand_ring_0 = { 0.0, -2.0, -8.0 },
    l_hand_ring_1 = { 0.0, 0.0, -36.0 },
    l_hand_ring_2 = { 0.0, 0.0, -50.0 },
    l_hand_ring_3 = { 0.0, 0.0, -38.0 },
    l_hand_little_0 = { 0.0, -4.0, -10.0 },
    l_hand_little_1 = { 0.0, 0.0, -34.0 },
    l_hand_little_2 = { 0.0, 0.0, -46.0 },
    l_hand_little_3 = { 0.0, 0.0, -34.0 },
}

do
    local ig_poser = nil
    pcall(function() ig_poser = require("re7_vr_hand_poser") end)

    local function ig_safe_call(obj, method, ...)
        if not obj then return nil end
        local ok, val = pcall(function(...)
            return obj:call(method, ...)
        end, ...)
        if ok then return val end
        return nil
    end

    local function ig_collect_tfs_for_poser()
        local holster_list = nil
        pcall(function()
            local fn = rawget(_G, "__re7_holster_collect_transforms")
            if type(fn) == "function" then holster_list = fn() end
        end)
        if type(holster_list) == "table" and #holster_list > 0 then
            return holster_list
        end
        local out = {}
        local pgo = get_player()
        if pgo then
            local tf = nil
            pcall(function() tf = pgo:call("get_Transform") end)
            if tf then out[#out + 1] = { tf = tf, src = "player" } end
        end
        return out
    end

    function ig.ensure_poser()
        if not ig_poser or not ig_poser.init then return nil end
        local st = ig_poser.get_state and ig_poser.get_state() or nil
        if st and st.xform and (tonumber(st.joint_count) or 0) >= 3 then
            return ig_poser
        end
        pcall(function()
            ig_poser.init({
                sc = ig_safe_call,
                collect_transforms = ig_collect_tfs_for_poser,
            })
        end)
        return ig_poser
    end

    function ig.measure_mesh_size(go)
        local mesh = ig.mesh_on(go)
        if mesh then
            local size = 0
            pcall(function()
                mesh:call("updateBoundingBox")
                local aabb = mesh:call("get_WorldAABB")
                if not aabb then
                    aabb = mesh:call("get_ModelLocalAABB")
                end
                if aabb then
                    local mn = aabb:get_field("minpos")
                    local mx = aabb:get_field("maxpos")
                    if mn and mx and type(mn.x) == "number" and type(mx.x) == "number" then
                        local dx = math.abs(mx.x - mn.x)
                        local dy = math.abs(mx.y - mn.y)
                        local dz = math.abs(mx.z - mn.z)
                        size = math.max(dx, dy, dz)
                    end
                end
            end)
            if size > 0.001 then return size end
        end
        if go then
            local tf = nil
            pcall(function() tf = go:call("get_Transform") end)
            if tf then
                local sc = nil
                pcall(function() sc = tf:call("get_Scale") end)
                if is_vec3(sc) then
                    local s = math.max(math.abs(sc.x or 1), math.abs(sc.y or 1), math.abs(sc.z or 1))
                    if s > 0.001 then return s * 0.12 end
                end
            end
        end
        return 0.15
    end

    function ig.size_to_curl(size)
        local s = tonumber(size) or 0.15
        local small = 0.05
        local large = 0.35
        local t = (s - small) / (large - small)
        if t < 0 then t = 0 end
        if t > 1 then t = 1 end
        local curl = 1.0 - t * 0.75
        local strength = tonumber(ig.cfg.finger_curl_strength)
        if strength == nil then strength = 1.0 end
        if strength < 0 then strength = 0 end
        if strength > 2 then strength = 2 end
        curl = curl * strength
        if curl < 0.15 then curl = 0.15 end
        if curl > 1.0 then curl = 1.0 end
        return curl
    end

    function ig.build_scaled_wrap_pose(curl)
        local c = tonumber(curl) or 0.6
        local pose = {}
        for bone, ang in pairs(IG_WRAP_POSE) do
            pose[bone] = {
                (ang[1] or 0) * c,
                (ang[2] or 0) * c,
                (ang[3] or 0) * c,
            }
        end
        return { pose = pose }
    end

    function ig.tick_finger_pose()
        local f = ig.finger
        local sec = tonumber(ig.cfg.finger_blend_sec) or 0.12
        if sec < 0.02 then sec = 0.02 end
        local now = now_s()
        local dt = now - (f.last_apply_t or now)
        if dt < 0 then dt = 0 end
        if dt > 0.05 then dt = 0.05 end
        f.last_apply_t = now
        local step = dt / sec
        local want = f.want == true and ig.cfg.finger_pose_enabled == true
        if want then
            f.blend = (f.blend or 0) + step
            if f.blend > 1 then f.blend = 1 end
        else
            f.blend = (f.blend or 0) - step
            if f.blend < 0 then f.blend = 0 end
        end
        local h = ig.hold
        if h and h.hand_key then
            f.last_hand_key = h.hand_key
        end
        ig.sync_hand_pose_yield_flags()
        local blend = f.blend or 0
        if blend <= 0.001 then
            ig.sync_hand_pose_yield_flags()
            return
        end
        local poser = ig.ensure_poser()
        if not poser then
            return
        end
        local curl = tonumber(h.curl_factor) or 0.6
        local entry = ig.build_scaled_wrap_pose(curl)
        local factor = blend
        local hand_key = h.hand_key or f.last_hand_key or "lh"
        if hand_key == "rh" then
            if poser.apply_pl0000_pose_to_right_mirrored then
                pcall(function()
                    poser.apply_pl0000_pose_to_right_mirrored(entry, factor, {
                        negate = {
                            x = ig.cfg.finger_mirror_negate_x == true,
                            y = ig.cfg.finger_mirror_negate_y ~= false,
                            z = ig.cfg.finger_mirror_negate_z ~= false,
                        },
                    })
                end)
            end
        else
            if poser.apply_pl0000_pose then
                pcall(function() poser.apply_pl0000_pose(entry, factor) end)
            end
        end
    end
end

function ig.walk_mesh(tf, depth)
    if not tf or (depth or 0) > 8 then return nil, nil end
    local go = nil
    pcall(function() go = tf:call("get_GameObject") end)
    if go and ig.visual_name_ok(go_name(go)) and ig.mesh_on(go) then
        return go, tf
    end
    local child = nil
    pcall(function() child = tf:call("get_Child") end)
    while child do
        local g, t = ig.walk_mesh(child, (depth or 0) + 1)
        if g then return g, t end
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
    return nil, nil
end

function ig.resolve_drive(interact, search_go)
    local roots = {}
    local item = nil
    if interact then
        pcall(function() item = interact:get_field("ItemBase") end)
        if not item then
            pcall(function() item = interact:call("findItemBehavior") end)
        end
    end
    local item_go = nil
    if item then
        pcall(function() item_go = item:call("get_GameObject") end)
    end
    if item_go then roots[#roots + 1] = item_go end
    if search_go then roots[#roots + 1] = search_go end
    local igo = nil
    if interact then
        pcall(function() igo = interact:call("get_GameObject") end)
    end
    if igo then roots[#roots + 1] = igo end
    local list = nil
    if interact then
        pcall(function() list = interact:get_field("MeshList") end)
    end
    local mn = 0
    if list then
        pcall(function() mn = tonumber(list:call("get_Count")) or 0 end)
    end
    local mi = 0
    while mi < mn do
        local mesh = nil
        pcall(function() mesh = list:call("get_Item", mi) end)
        mi = mi + 1
        local mgo = nil
        pcall(function() mgo = mesh and mesh:call("get_GameObject") end)
        if mgo then roots[#roots + 1] = mgo end
    end
    local r = 1
    while r <= #roots do
        local root = roots[r]
        r = r + 1
        local tf = nil
        pcall(function() tf = root:call("get_Transform") end)
        local g, t = ig.walk_mesh(tf, 0)
        if g and t then return g, t, go_name(g) end
    end
    if search_go then
        local tf = nil
        pcall(function() tf = search_go:call("get_Transform") end)
        return search_go, tf, go_name(search_go)
    end
    return nil, nil, ""
end

function ig.hide_go(go)
    if not go or not managed_alive(go) then return end
    pcall(function() go:call("set_DrawSelf", false) end)
    pcall(function() go:call("set_UpdateSelf", false) end)
    local k = go_key(go)
    if k then ig.ban[k] = true end
end

function ig.pad_device()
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

function ig.ensure_pad_hook()
    if ig.pad.hooked then return end
    local ok = pcall(function()
        sdk.hook(
            sdk.find_type_definition("app.Pad"):get_method("update"),
            function(_args)
                ig.tick_pad()
            end,
            function(retval)
                return retval
            end
        )
    end)
    ig.pad.hooked = ok == true
    local btn = nil
    pcall(function()
        btn = via.hid.GamePadButton.Decide | via.hid.GamePadButton.RDown
    end)
    if btn == nil then
        pcall(function() btn = via.hid.GamePadButton.RDown end)
    end
    ig.pad.button = btn
end

pcall(function() ig.ensure_pad_hook() end)

function ig.tick_pad()
    local p = ig.pad
    if (tonumber(p.frames) or 0) <= 0 then return end
    local interact = p.interact
    if interact and managed_alive(interact) then
        pcall(function() interact:set_field("IsCheckAngle", false) end)
        pcall(function() interact:set_field("IsRayCheck", false) end)
        pcall(function() interact:set_field("CameraInDistMax", 12.0) end)
        local mgr = get_interact_manager()
        if mgr then
            pcall(function() mgr:call("selectObj", interact) end)
            pcall(function() mgr:set_field("SelectedInteractObject", interact) end)
        end
    end
    if (tonumber(p.press_left) or 0) > 0 and p.button then
        local dev = ig.pad_device()
        if dev then
            pcall(function()
                local cur = dev:call("get_Button") or 0
                dev:call("set_Button", cur | p.button)
                if p.edge then
                    local curd = dev:call("get_ButtonDown") or 0
                    dev:call("set_ButtonDown", curd | p.button)
                    p.edge = false
                end
            end)
        end
        p.press_left = p.press_left - 1
    end
    p.frames = p.frames - 1
    if p.frames <= 0 then
        ig.hide_go(p.drive_go)
        ig.hide_go(p.search_go)
        if interact and managed_alive(interact) then
            pcall(function() interact:call("set_Enabled", false) end)
        end
        p.interact = nil
        p.drive_go = nil
        p.search_go = nil
    end
end

function ig.arm_pad_a(interact, drive_go, search_go)
    ig.ensure_pad_hook()
    local p = ig.pad
    p.interact = interact
    p.drive_go = drive_go
    p.search_go = search_go
    p.frames = 16
    p.press_left = 4
    p.edge = true
end

function ig.relax_inner(interact)
    if not interact or not managed_alive(interact) then return end
    pcall(function() interact:set_field("IsCheckAngle", false) end)
    pcall(function() interact:set_field("IsRayCheck", false) end)
    pcall(function() interact:set_field("CameraInDistMax", 12.0) end)
    local mgr = get_interact_manager()
    if not mgr then return end
    pcall(function() mgr:call("selectObj", interact) end)
    pcall(function() mgr:set_field("SelectedInteractObject", interact) end)
end

function ig.read_a_pressed()
    ig.ensure_pad_hook()
    local down = false
    local dev = ig.pad_device()
    if dev and ig.pad.button then
        local bd = 0
        local cur = 0
        pcall(function() bd = tonumber(dev:call("get_ButtonDown")) or 0 end)
        pcall(function() cur = tonumber(dev:call("get_Button")) or 0 end)
        if (bd & ig.pad.button) ~= 0 or (cur & ig.pad.button) ~= 0 then
            down = true
        end
    end
    if not down then
        local vrmod = get_vrmod()
        if vrmod then
            local act = nil
            pcall(function() act = vrmod:get_action_a_button() end)
            if act then
                local lj = get_joystick("left")
                local rj = get_joystick("right")
                if lj then
                    local ok, v = pcall(function() return vrmod:is_action_active(act, lj) end)
                    if ok and v == true then down = true end
                end
                if not down and rj then
                    local ok, v = pcall(function() return vrmod:is_action_active(act, rj) end)
                    if ok and v == true then down = true end
                end
            end
        end
    end
    local was = ig.pad.a_was == true
    ig.pad.a_was = down
    return down and not was
end

function ig.add_ghost_sphere(pos, radius, duration_s)
    if not is_vec3(pos) then return end
    ig.ghost_spheres[#ig.ghost_spheres + 1] = {
        pos = copy_vec3(pos),
        r = tonumber(radius) or 0.5,
        until_t = now_s() + (tonumber(duration_s) or 120.0),
    }
end

function ig.prune_ghost_spheres()
    local now = now_s()
    local out = {}
    local i = 1
    while i <= #ig.ghost_spheres do
        local s = ig.ghost_spheres[i]
        if s and (tonumber(s.until_t) or 0) > now then
            out[#out + 1] = s
        end
        i = i + 1
    end
    ig.ghost_spheres = out
end

function ig.pos_ghost_blocked(pos)
    if not is_vec3(pos) then return false end
    local i = 1
    while i <= #ig.ghost_spheres do
        local s = ig.ghost_spheres[i]
        i = i + 1
        if s and is_vec3(s.pos) and (tonumber(s.until_t) or 0) > now_s() then
            local dx = (pos.x or 0) - (s.pos.x or 0)
            local dy = (pos.y or 0) - (s.pos.y or 0)
            local dz = (pos.z or 0) - (s.pos.z or 0)
            local r = tonumber(s.r) or 0.5
            if (dx * dx + dy * dy + dz * dz) <= (r * r) then
                return true
            end
        end
    end
    return false
end

function ig.interact_item_id(interact)
    if not interact or not managed_alive(interact) then return "" end
    local item = nil
    pcall(function() item = interact:get_field("ItemBase") end)
    if not item then
        pcall(function() item = interact:call("findItemBehavior") end)
    end
    if not item then return "" end
    local id = ""
    pcall(function() id = item:get_field("ItemDataID") or "" end)
    if id == "" then
        pcall(function() id = tostring(item:call("getItemDataId", false) or "") end)
    end
    return id
end

function ig.capture_pp_inspect_pos()
    local pp = ig.post_pocket
    if not pp then return end
    local mgr = get_interact_manager()
    if not mgr then return end
    local list = nil
    pcall(function() list = mgr:get_field("ListObj") end)
    if not list then return end
    local n = ig.list_count(list)
    local i = 0
    while i < n do
        local interact = ig.list_item(list, i)
        i = i + 1
        if interact and managed_alive(interact) and select(1, ig.will_collect(interact)) then
            local match = false
            if pp.item_id and pp.item_id ~= "" then
                local addr = nil
                pcall(function() addr = tostring(interact:get_address()) end)
                match = addr ~= nil and addr == pp.addr
            end
            if not match and pp.addr then
                local addr = nil
                pcall(function() addr = tostring(interact:get_address()) end)
                match = addr == pp.addr
            end
            if not match and pp.item_id == "" and not pp.addr then
                match = true
            end
            if match then
                local search_go = nil
                pcall(function() search_go = interact:call("get_SearchObject") end)
                local dgo, dtf = ig.resolve_drive(interact, search_go)
                local tf = dtf
                if tf then
                    local pos = nil
                    pcall(function() pos = copy_vec3(tf:call("get_Position")) end)
                    if is_vec3(pos) then
                        pp.inspect_pos = pos
                    end
                end
            end
        end
    end
end

function ig.post_pocket_blocks_interact(interact)
    local pp = ig.post_pocket
    if not pp or not interact then return false end
    local addr = nil
    pcall(function() addr = tostring(interact:get_address()) end)
    if addr and pp.addr and addr == pp.addr then return true end
    return false
end

function ig.sweep_listobj_ghosts()
end

function ig.go_world_visible(go)
    if not go or not managed_alive(go) then return false end
    local draw = false
    pcall(function() draw = go:call("get_DrawSelf") == true end)
    return draw == true
end

function ig.interact_blocked(interact)
    if not interact or not managed_alive(interact) then return true end
    if ig.post_pocket_blocks_interact(interact) then return true end
    local addr = nil
    pcall(function() addr = tostring(interact:get_address()) end)
    if addr and ig.pocketed_interact[addr] == true then return true end
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.interact_should_block_grab and api.interact_should_block_grab(interact) then
        return true
    end
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    if sgo then
        local sk = go_key(sgo)
        if sk and ig.ban[sk] then return true end
    end
    return false
end

function ig.collect_ghost_done(interact)
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.interact_should_block_grab and api.interact_should_block_grab(interact) then
        return true
    end
    return false
end

function ig.ban_entry_keys(entry)
    if not entry then return end
    if entry.interact then
        local addr = nil
        pcall(function() addr = tostring(entry.interact:get_address()) end)
        if addr then ig.pocketed_interact[addr] = true end
    end
    if entry.search_go then
        local k = go_key(entry.search_go)
        if k then ig.ban[k] = true end
    end
    if entry.drive_go then
        local k = go_key(entry.drive_go)
        if k then ig.ban[k] = true end
    end
    if entry.key then ig.ban[entry.key] = true end
end

function ig.prop_grab_visible(interact, search_go, drive_go)
    if interact and select(1, ig.will_collect(interact)) then
        if drive_go and ig.go_world_visible(drive_go) then return true end
        if search_go and ig.go_world_visible(search_go) then return true end
        return false
    end
    if drive_go and ig.go_world_visible(drive_go) then return true end
    if search_go and ig.go_world_visible(search_go) then return true end
    return false
end

function ig.finalize_post_pocket_ghost()
    local pp = ig.post_pocket
    if not pp or pp.finalized == true then return end
    local id = tostring(pp.item_id or "")
    if is_vec3(pp.inspect_pos) and not id:lower():find("bomb", 1, true) then
        local r = (tonumber(ig.cfg.grab_radius) or 0.28) * 2.5
        ig.add_ghost_sphere(pp.inspect_pos, r, 180.0)
    end
    ig.sweep_listobj_ghosts()
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.sweep_collected_ghosts then
        pcall(api.sweep_collected_ghosts)
    end
    ig.pocketed_interact = {}
    ig.ban = {}
    pp.finalized = true
end

function ig.prune_invisible_items()
    if #ig.items == 0 then return end
    if ig._scan_i ~= nil then return end
    if ig.post_pocket == nil then
        ig._prune_n = (ig._prune_n or 0) + 1
        if (ig._prune_n % 8) ~= 0 then
            return
        end
    end
    local pp = ig.post_pocket
    local out = {}
    local i = 1
    while i <= #ig.items do
        local e = ig.items[i]
        i = i + 1
        if e and ig.prop_grab_visible(e.interact, e.search_go, e.drive_go) then
            out[#out + 1] = e
        elseif pp and e then
            if e.tf then
                local pos = nil
                pcall(function() pos = copy_vec3(e.tf:call("get_Position")) end)
                if is_vec3(pos) then
                    pp.inspect_pos = pos
                end
            elseif is_vec3(e.pos) then
                pp.inspect_pos = copy_vec3(e.pos)
            end
            pp.saw_visible = true
        end
    end
    ig.items = out
    if pp and pp.saw_visible and #out == 0 and pp.finalized ~= true then
        ig.finalize_post_pocket_ghost()
        ig.post_pocket = nil
    end
end

function ig.tick_post_pocket()
    local pp = ig.post_pocket
    if not pp then return end
    ig.capture_pp_inspect_pos()
    local visible = false
    local mgr = get_interact_manager()
    if mgr then
        local list = nil
        pcall(function() list = mgr:get_field("ListObj") end)
        if list then
            local n = ig.list_count(list)
            local i = 0
            while i < n do
                local interact = ig.list_item(list, i)
                i = i + 1
                if interact and managed_alive(interact) and ig.post_pocket_blocks_interact(interact) then
                    local search_go = nil
                    pcall(function() search_go = interact:call("get_SearchObject") end)
                    local dgo = select(1, ig.resolve_drive(interact, search_go))
                    if ig.prop_grab_visible(interact, search_go, dgo) then
                        visible = true
                    end
                end
            end
        end
    end
    local age = now_s() - (pp.t0 or 0)
    if visible then
        pp.saw_visible = true
        pp.last_seen_t = now_s()
        if age >= 1.50 and pp.finalized ~= true then
            ig.finalize_post_pocket_ghost()
            ig.post_pocket = nil
        end
    elseif pp.saw_visible and pp.finalized ~= true then
        ig.finalize_post_pocket_ghost()
        ig.post_pocket = nil
    elseif (not visible) and (age >= 0.40) then
        ig.finalize_post_pocket_ghost()
        ig.post_pocket = nil
    end
    ig.items = {}
    ig.nearest.lh = nil
    ig.nearest.rh = nil
    ig.haptic.lh.was = false
    ig.haptic.rh.was = false
end

function ig.tick_detail_search_cleanup()
    local stuck = ig.flags_stuck()
    local was = ig._detail_search_open == true
    local pp = ig.post_pocket

    if pp and stuck then
        ig.capture_pp_inspect_pos()
        ig.items = {}
        ig.nearest.lh = nil
        ig.nearest.rh = nil
    end

    if was and not stuck then
        if pp then
            if is_vec3(pp.inspect_pos) then
                local r = (tonumber(ig.cfg.grab_radius) or 0.28) * 2.5
                ig.add_ghost_sphere(pp.inspect_pos, r, 180.0)
            end
            ig.sweep_listobj_ghosts()
            local api = rawget(_G, "__vr_physical_grab_api")
            if api and api.sweep_collected_ghosts then
                pcall(api.sweep_collected_ghosts)
            end
            ig.post_pocket = nil
        else
            local j = 1
            while j <= #ig.items do
                local e = ig.items[j]
                if e and e.interact and ig.collect_ghost_done(e.interact) then
                    ig.ban_entry_keys(e)
                end
                j = j + 1
            end
            local out = {}
            j = 1
            while j <= #ig.items do
                local e = ig.items[j]
                j = j + 1
                if e and e.interact and not ig.interact_blocked(e.interact) then
                    if ig.prop_grab_visible(e.interact, e.search_go, e.drive_go) then
                        out[#out + 1] = e
                    end
                end
            end
            ig.items = out
        end
        ig.nearest.lh = nil
        ig.nearest.rh = nil
        ig.last_scan_t = 0
        ig.haptic.lh.was = false
        ig.haptic.rh.was = false
    end
    ig.prune_ghost_spheres()
    ig._detail_search_open = stuck
end

function ig.is_rotatable_3d(interact)
    if not interact then return false, "dead" end
    if not is_a(interact, "app.InteractDetailSearch") then return false, "not_detail" end
    local tn = type_name(interact)
    if tn:find("FileItem", 1, true) then return false, "file_item" end
    if tn:find("HungBox", 1, true) then return false, "hung" end
    local file_mode = false
    local name_only = false
    pcall(function() file_mode = interact:get_field("IsFileMode") == true end)
    pcall(function() name_only = interact:get_field("IsItemNameMessageOnly") == true end)
    if file_mode then return false, "file_mode" end
    if name_only then return false, "name_only" end
    local enabled = true
    local valid = true
    pcall(function() enabled = interact:call("get_Enabled") == true end)
    pcall(function() valid = interact:call("get_Valid") == true end)
    if not enabled or not valid then return false, "off" end
    local search_go = nil
    pcall(function() search_go = interact:call("get_SearchObject") end)
    if not search_go then return false, "no_search" end
    local sn = go_name(search_go)
    if ig.name_blocked(sn) then return false, "name" end
    local igo = nil
    pcall(function() igo = interact:call("get_GameObject") end)
    local ign = go_name(igo)
    if ign ~= "InteractDetailSearch" and ig.name_blocked(ign) then return false, "name" end
    if not managed_alive(interact) then return false, "dead" end
    if ig.interact_blocked(interact) then return false, "blocked" end
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.collect_pocket_busy and api.collect_pocket_busy(interact) then
        return false, "pocket_pending"
    end
    if not managed_alive(search_go) then return false, "no_search" end
    if ig.parent_blocked(search_go) then return false, "parent" end
    if not ig.has_mesh(search_go, interact) then return false, "no_mesh" end
    if api and api.go_pocket_banned and api.go_pocket_banned(search_go) then
        return false, "pocket_banned"
    end
    -- Native lock after cheap rejects (same final gate, fewer probes).
    if ig.detail_lock_cached(interact, search_go, false) then
        return false, "native_locked"
    end
    local dgo, dtf, dnm = ig.resolve_drive(interact, search_go)
    if not ig.prop_grab_visible(interact, search_go, dgo) then
        return false, "invisible"
    end
    local nested_why = ig.nested_item_reason(interact)
    if nested_why then
        return false, "nested"
    end
    return true, search_go, dgo, dtf, dnm
end

function ig.list_count(list)
    local n = 0
    if not list then return 0 end
    pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
    return n or 0
end

function ig.list_item(list, i)
    local item = nil
    pcall(function() item = list:call("get_Item", i) end)
    return item
end

function ig.scan()
    if ig.post_pocket then
        ig.items = {}
        ig._scan_i = nil
        ig._scan_out = nil
        return
    end
    local t = now_s()
    local interval = tonumber(ig.cfg.scan_interval_s) or 0.85
    local empty_floor = 0.15
    if ig._scan_i == nil then
        local have = #ig.items > 0
        local min_iv = have and interval or empty_floor
        if (t - (ig.last_scan_t or 0)) < min_iv then
            return
        end
        local mgr = get_interact_manager()
        if not mgr then
            ig.items = {}
            return
        end
        local list = nil
        pcall(function() list = mgr:get_field("ListObj") end)
        ig._scan_list = list
        ig._scan_n = ig.list_count(list)
        ig._scan_i = 0
        ig._scan_out = {}
        ig.last_scan_t = t
        ig._lock_cache = {}
    end
    local list = ig._scan_list
    local n = ig._scan_n or 0
    local out = ig._scan_out
    if type(out) ~= "table" then
        out = {}
        ig._scan_out = out
    end
    local max_n = tonumber(ig.cfg.max_items) or 64
    local chunk = tonumber(ig.cfg.scan_chunk) or 24
    if chunk < 8 then chunk = 8 end
    local i = ig._scan_i or 0
    local done = 0
    while i < n and done < chunk and #out < max_n do
        local interact = ig.list_item(list, i)
        i = i + 1
        done = done + 1
        local ok, search_go, dgo, dtf, dnm = ig.is_rotatable_3d(interact)
        if ok == true and search_go then
            local sk = go_key(search_go)
            if not (sk and ig.ban[sk]) then
            if not dgo or not dtf then
                dgo, dtf, dnm = ig.resolve_drive(interact, search_go)
            end
            local dk = go_key(dgo)
            local pocket_blk = false
            local api = rawget(_G, "__vr_physical_grab_api")
            if api then
                if api.collect_pocket_busy and api.collect_pocket_busy(interact) then
                    pocket_blk = true
                end
                if not pocket_blk and api.go_pocket_banned then
                    if dgo and api.go_pocket_banned(dgo) then pocket_blk = true end
                    if not pocket_blk and search_go and api.go_pocket_banned(search_go) then pocket_blk = true end
                end
            end
            if not (dk and ig.ban[dk]) and not pocket_blk and not ig.interact_blocked(interact) then
            if ig.prop_grab_visible(interact, search_go, dgo) then
            local pos = nil
            local tf = dtf
            pcall(function()
                if tf then pos = tf:call("get_Position") end
            end)
            if is_vec3(pos) and not ig.pos_ghost_blocked(pos) then
                out[#out + 1] = {
                    interact = interact,
                    search_go = search_go,
                    drive_go = dgo,
                    tf = tf,
                    pos = copy_vec3(pos),
                    key = dk or sk,
                    name = (dnm and dnm ~= "" and dnm) or go_name(search_go),
                }
            end
            end
            end
            end
        end
    end
    ig._scan_i = i
    local finished = i >= n
    if finished then
        ig.items = out
        ig._scan_i = nil
        ig._scan_out = nil
        ig._scan_list = nil
        ig._scan_n = nil
    end
end

function ig.cylinder_ok(hand_pos, item_pos)
    if not is_vec3(hand_pos) or not is_vec3(item_pos) then return false, 1e9 end
    local r = tonumber(ig.cfg.grab_radius) or 0.45
    local yallow = tonumber(ig.cfg.grab_reach_y) or 0.90
    local dx = (hand_pos.x or 0) - (item_pos.x or 0)
    local dy = (hand_pos.y or 0) - (item_pos.y or 0)
    local dz = (hand_pos.z or 0) - (item_pos.z or 0)
    local d2 = dx * dx + dy * dy + dz * dz
    local horiz = dx * dx + dz * dz
    if horiz > (r * r) then return false, d2 end
    if math.abs(dy) > yallow then return false, d2 end
    return true, d2
end

function ig.update_nearest()
    ig.nearest.lh = nil
    ig.nearest.rh = nil
    if type(ig.items) ~= "table" or #ig.items == 0 then
        return
    end
    local lh = ig.read_hand_pos("left")
    local rh = ig.read_hand_pos("right")
    local lh_rot = ig.read_hand_rot("left")
    local rh_rot = ig.read_hand_rot("right")
    local body_pos = nil
    local pgo = get_player()
    if pgo then
        pcall(function()
            local tf = pgo:call("get_Transform")
            if tf then body_pos = tf:call("get_Position") end
        end)
    end
    local best_l, best_ls = nil, -2
    local best_r, best_rs = nil, -2
    local min_aim = tonumber(ig.cfg.palm_aim_min) or 0.35
    local prox_on = ig.cfg.prox_fallback ~= false
    local i = 1
    while i <= #ig.items do
        local e = ig.items[i]
        i = i + 1
        if e and e.tf then
            local prompt = ig.prompt_ready(e.interact)
            local pos = nil
            pcall(function() pos = e.tf:call("get_Position") end)
            if is_vec3(pos) and not ig.pos_ghost_blocked(pos) then
                e.pos = copy_vec3(pos)
                local sl = ig.palm_aim_score(lh, lh_rot, e.pos)
                local sr = ig.palm_aim_score(rh, rh_rot, e.pos)
                local rl = ig.arm_reach_ok(lh, body_pos, e.pos)
                local rr = ig.arm_reach_ok(rh, body_pos, e.pos)
                local near_l = select(1, ig.cylinder_ok(lh, e.pos)) == true
                local near_r = select(1, ig.cylinder_ok(rh, e.pos)) == true
                e.aim_lh = sl
                e.aim_rh = sr
                e.reach_lh = rl
                e.reach_rh = rr
                e.prox_lh = near_l
                e.prox_rh = near_r
                e.grab_mode = (prompt and "prompt") or ((near_l or near_r) and "prox") or "none"
                -- Hybrid: native A selection OR close hand proximity (moved items lose prompt).
                local gate_l = prompt == true or (prox_on and near_l)
                local gate_r = prompt == true or (prox_on and near_r)
                if gate_l and sl >= min_aim and rl and sl > best_ls then
                    best_ls = sl
                    best_l = e
                end
                if gate_r and sr >= min_aim and rr and sr > best_rs then
                    best_rs = sr
                    best_r = e
                end
            end
        end
    end
    ig.nearest.lh = best_l
    ig.nearest.rh = best_r
    ig.mind2 = { lh = best_ls, rh = best_rs }
end

function ig.tick_haptic()
    if ig.cfg.grab_haptic_enabled == false then return end
    if ig.hold.active then return end
    if ig.flags_stuck() then return end
    local vrmod = get_vrmod()
    if not vrmod then return end
    local dur = tonumber(ig.cfg.grab_haptic_duration) or 0.15
    local freq = tonumber(ig.cfg.grab_haptic_frequency) or 59.0
    local amp = tonumber(ig.cfg.grab_haptic_amplitude) or 0.05
    local every = tonumber(ig.cfg.grab_haptic_interval_s) or 0.12
    if every < 0.05 then every = 0.05 end
    local now = now_s()
    local sides = { { key = "lh", side = "left" }, { key = "rh", side = "right" } }
    local i = 1
    while i <= 2 do
        local s = sides[i]
        i = i + 1
        local near = ig.nearest[s.key]
        local in_reach = near ~= nil
        if in_reach and near.interact and ig.interact_blocked(near.interact) then
            in_reach = false
        end
        if in_reach and near and not ig.prop_grab_visible(near.interact, near.search_go, near.drive_go) then
            in_reach = false
        end
        if in_reach and near and is_vec3(near.pos) and ig.pos_ghost_blocked(near.pos) then
            in_reach = false
        end
        if s.key == "rh" and ig.rh_weapon_blocked() then in_reach = false end
        local ph = ig.haptic[s.key]
        local was = ph.was == true
        ph.was = in_reach
        if in_reach then
            local due = (not was) or ((now - (ph.last_t or 0)) >= every)
            if due then
                ph.last_t = now
                local joy = get_joystick(s.side)
                if joy then
                    pcall(function()
                        vrmod:trigger_haptic_vibration(0.0, dur, freq, amp, joy)
                    end)
                end
            end
        end
    end
end

function ig.flags_stuck()
    local now = now_s()
    if ig._stuck_cached ~= nil and (now - (ig._stuck_t or 0)) < 0.05 then
        return ig._stuck_cached == true
    end
    local mgr = get_interact_manager()
    if not mgr then
        ig._stuck_t = now
        ig._stuck_cached = false
        return false
    end
    local hit = false
    pcall(function()
        if mgr:call("isDetailSearch") == true then hit = true end
        if mgr:call("get_IsNowInteract") == true then hit = true end
        if mgr:call("get_IsNowDetailSearch") == true then hit = true end
    end)
    ig._stuck_t = now
    ig._stuck_cached = hit == true
    return hit
end

function ig.collect_info(interact)
    local info = {
        after = false,
        direct = false,
        itemget = false,
        has_item = false,
        coin = false,
        ds_item = false,
        tn = "",
    }
    if not interact or not managed_alive(interact) then return info end
    pcall(function() info.tn = interact:get_type_definition():get_full_name() or "" end)
    pcall(function() info.after = interact:get_field("IsAfterInventryIn") == true end)
    pcall(function() info.direct = interact:get_field("IsDirectInventryIn") == true end)
    pcall(function() info.itemget = interact:get_field("IsItemGet") == true end)
    local item = nil
    pcall(function() item = interact:get_field("ItemBase") end)
    if not item then
        pcall(function() item = interact:call("findItemBehavior") end)
    end
    info.has_item = item ~= nil
    if type(info.tn) == "string" and info.tn:find("Coin", 1, true) then
        info.coin = true
    end
    local sgo = nil
    pcall(function() sgo = interact:call("get_SearchObject") end)
    local sn = go_name(sgo)
    if sn:find("DetailSearchItem", 1, true) then
        info.ds_item = true
    end
    if sn:find("DeadBody", 1, true) or sn:find("Pendulum", 1, true) or sn:find("Bra01", 1, true) then
        info.ds_item = true
    end
    if sn:find("Coin", 1, true) then
        info.coin = true
    end
    return info
end

function ig.will_collect(interact)
    local info = ig.collect_info(interact)
    if info.after or info.has_item or info.coin or info.itemget or info.ds_item then
        return true, info
    end
    return false, info
end

function ig.save_pose(h)
    local tf = h.search_tf
    if not tf then return end
    pcall(function() h.parent = tf:call("get_Parent") end)
    pcall(function() h.saved_pos = copy_vec3(tf:call("get_Position")) end)
    pcall(function() h.saved_rot = copy_quat(tf:call("get_Rotation")) end)
    pcall(function() h.saved_local_pos = copy_vec3(tf:call("get_LocalPosition")) end)
    pcall(function() h.saved_local_rot = copy_quat(tf:call("get_LocalRotation")) end)
end

function ig.restore_pose(snap)
    if not snap then return end
    local tf = snap.search_tf
    if not tf or not managed_alive(tf) then return end
    if snap.parent then
        pcall(function() tf:call("set_Parent", snap.parent) end)
    else
        pcall(function() tf:call("set_Parent", nil) end)
    end
    if snap.parent and snap.saved_local_pos then
        pcall(function() tf:call("set_LocalPosition", to_engine_vec(snap.saved_local_pos)) end)
        if snap.saved_local_rot then
            pcall(function() tf:call("set_LocalRotation", to_engine_quat(snap.saved_local_rot)) end)
        end
    else
        if snap.saved_pos then
            pcall(function() tf:call("set_Position", to_engine_vec(snap.saved_pos)) end)
        end
        if snap.saved_rot then
            pcall(function() tf:call("set_Rotation", to_engine_quat(snap.saved_rot)) end)
        end
    end
end

function ig.open_inspect(interact)
    if ig.will_collect(interact) then
        return false
    end
    local player = get_player()
    local ok_start = false
    if player and interact and managed_alive(interact) then
        local ok = pcall(function() interact:call("startInteract", player) end)
        ok_start = ok == true
        pcall(function() interact:call("vrEndCameraOverride") end)
    end
    return ok_start
end

function ig.close_menu_handle()
    local mgr = get_interact_manager()
    if not mgr then return end
    local handle = nil
    pcall(function() handle = mgr:call("get_DetailSearchMenuHandle") end)
    if not handle then
        pcall(function() handle = mgr:get_field("_DetailSearchMenuHandle") end)
    end
    if not handle then return end
    pcall(function() handle:call("requestImmediateClose") end)
    pcall(function() handle:call("close") end)
    local gui = nil
    pcall(function() gui = handle:call("get_Menu") end)
    if gui then
        pcall(function() gui:call("requestImmediateClose") end)
        pcall(function() gui:call("close") end)
        pcall(function() gui:call("setPlayerOperatableFlag", true, "inspect_grab") end)
        pcall(function() gui:call("pauseGame", false) end)
    end
end

function ig.clear_manager_flags()
end

function ig.unlock_player()
    ig.close_menu_handle()
    local mgr = get_interact_manager()
    if mgr then
        pcall(function() mgr:call("set_IsNowDetailSearch", false) end)
    end
    local mm = nil
    pcall(function() mm = sdk.get_managed_singleton("app.MenuManager") end)
    if mm then
        pcall(function() mm:call("pauseGame", false) end)
        pcall(function() mm:call("setPlayerOperatableFlag", true, "") end)
        pcall(function() mm:call("setPlayerOperatableFlag", true, "inspect_grab") end)
    end
end

function ig.close_inspect(interact, collect)
    if interact and managed_alive(interact) then
        pcall(function() interact:call("InteractClose") end)
        pcall(function() interact:call("set_isPause", false) end)
        pcall(function() interact:call("ForcedTermination") end)
        pcall(function() interact:call("vrEndCameraOverride") end)
    end
    ig.unlock_player()
    ig.clear_manager_flags()
end

function ig.clear_hold()
    local h = ig.hold
    h.active = false
    h.hand_key = nil
    h.interact = nil
    h.search_go = nil
    h.search_tf = nil
    h.parent = nil
    h.saved_pos = nil
    h.saved_rot = nil
    h.saved_local_pos = nil
    h.saved_local_rot = nil
    h.rel_rot = nil
    h.name = ""
    h.opened = false
    h.collects = false
    h.collect_left = 0
    h.collect_interact = nil
    h.inner_interact = nil
    h.inner_drive_go = nil
    h.inner_search_go = nil
    h.frames = 0
    h.mesh_size = 0.15
    h.curl_factor = 0.6
end

function ig.build_pg_payload(entry)
    local interact = entry.interact
    local item = nil
    if interact then
        pcall(function() item = interact:get_field("ItemBase") end)
        if not item then
            pcall(function() item = interact:call("findItemBehavior") end)
        end
    end
    local dgo, dtf, dnm = ig.resolve_drive(interact, entry.search_go)
    local origin_pos, origin_rot, parent_tf = nil, nil, nil
    local origin_local_pos, origin_local_rot = nil, nil
    if dtf then
        pcall(function() parent_tf = dtf:call("get_Parent") end)
        pcall(function() origin_pos = copy_vec3(dtf:call("get_Position")) end)
        pcall(function() origin_rot = copy_quat(dtf:call("get_Rotation")) end)
        pcall(function() origin_local_pos = copy_vec3(dtf:call("get_LocalPosition")) end)
        pcall(function() origin_local_rot = copy_quat(dtf:call("get_LocalRotation")) end)
    end
    local igo = nil
    if interact then
        pcall(function() igo = interact:call("get_GameObject") end)
    end
    local item_data_id = ""
    if item then
        pcall(function() item_data_id = item:get_field("ItemDataID") or "" end)
        if item_data_id == "" then
            pcall(function() item_data_id = tostring(item:call("getItemDataId", false) or "") end)
        end
    end
    local sgo_tf = nil
    if entry.search_go then
        pcall(function() sgo_tf = entry.search_go:call("get_Transform") end)
    end
    return {
        interact = interact,
        item = item,
        go = igo or entry.search_go,
        tf = sgo_tf,
        drive_go = dgo,
        drive_tf = dtf,
        mesh = ig.mesh_on(dgo),
        name = (dnm ~= "" and dnm) or entry.name or "",
        item_data_id = item_data_id,
        key = go_key(dgo) or entry.key,
        origin_pos = origin_pos,
        origin_rot = origin_rot,
        parent_tf = parent_tf,
        origin_local_pos = origin_local_pos,
        origin_local_rot = origin_local_rot,
    }
end

function ig.try_handoff_collect(hand_key, entry)
    if not entry or not entry.interact then return false end
    local collects = select(1, ig.will_collect(entry.interact))
    if collects ~= true then return false, nil end
    local api = rawget(_G, "__vr_physical_grab_api")
    if not api or not api.adopt_inspect_collect then return false, nil end
    local payload = ig.build_pg_payload(entry)
    if not payload.drive_tf or not payload.drive_go then return false, payload end
    local ok = api.adopt_inspect_collect(hand_key, payload) == true
    return ok, payload
end

function ig.begin_hold(hand_key, entry)
    if not entry then return false end
    local re8vr = get_re8vr()
    if re8vr and re8vr.is_in_cutscene == true then return false end
    if ig.hold.active then return false end
    local collects = select(1, ig.will_collect(entry.interact))
    if collects == true then
        local ok, payload = ig.try_handoff_collect(hand_key, entry)
        return ok == true
    end
    local api = rawget(_G, "__vr_physical_grab_api")
    if api and api.interact_detail_locked
        and ig.detail_lock_cached(entry.interact, entry.search_go or entry.drive_go, true) then
        return false
    end
    local h = ig.hold
    h.active = true
    h.hand_key = hand_key
    h.interact = entry.interact
    h.search_go = entry.drive_go or entry.search_go
    h.search_tf = entry.tf
    h.name = entry.name or ""
    h.helper_go = entry.search_go
    h.opened = false
    h.t0 = now_s()
    h.frames = 0
    h.restore_left = 0
    h.restore_snap = nil
    h.inner_interact = nil
    h.inner_drive_go = nil
    h.inner_search_go = nil
    ig.save_pose(h)
    local side = (hand_key == "lh") and "left" or "right"
    local palm_pos, hand_rot = ig.read_palm_attach_pose(side)
    local item_rot = h.saved_rot or { w = 1, x = 0, y = 0, z = 0 }
    if is_quat(hand_rot) then
        h.rel_rot = quat_mul(quat_inv(hand_rot), item_rot)
    else
        h.rel_rot = { w = 1, x = 0, y = 0, z = 0 }
    end
    h.mesh_size = ig.measure_mesh_size(h.search_go or entry.drive_go or entry.search_go)
    h.curl_factor = ig.size_to_curl(h.mesh_size)
    ig.finger.want = ig.cfg.finger_pose_enabled == true
    ig.finger.last_apply_t = now_s()
    h.opened = ig.open_inspect(entry.interact) == true
    h.collects = false
    return true
end

function ig.apply_hold_pose()
    local h = ig.hold
    if h.restore_left and h.restore_left > 0 and h.restore_snap then
        ig.restore_pose(h.restore_snap)
        return
    end
    if not h.active or not h.search_tf or not managed_alive(h.search_tf) then return end
    local side = (h.hand_key == "lh") and "left" or "right"
    local pos, rot = ig.read_palm_attach_pose(side)
    if not is_vec3(pos) or not is_quat(rot) then
        return
    end
    local ox = tonumber(ig.cfg.hold_off_right)
    if ox == nil then ox = 0 end
    local oy = tonumber(ig.cfg.hold_off_up)
    if oy == nil then oy = 0 end
    local oz = tonumber(ig.cfg.hold_off_forward)
    if oz == nil then oz = 0.08 end
    if h.hand_key == "rh" then ox = -ox end
    local dx, dy, dz = quat_rotate_vec(rot, ox, oy, oz)
    local wp = { x = (pos.x or 0) + dx, y = (pos.y or 0) + dy, z = (pos.z or 0) + dz }
    local wr = rot
    if is_quat(h.rel_rot) then
        wr = quat_mul(rot, h.rel_rot)
    end
    pcall(function() h.search_tf:call("set_Parent", nil) end)
    pcall(function() h.search_tf:call("set_Position", to_engine_vec(wp)) end)
    pcall(function() h.search_tf:call("set_Rotation", to_engine_quat(wr)) end)
    if h.collects == true and h.interact and managed_alive(h.interact) then
        pcall(function() h.interact:set_field("NeedIgnoreDepthAndViewScaling", true) end)
    end
    if h.interact and managed_alive(h.interact) then
        pcall(function() h.interact:call("vrEndCameraOverride") end)
    end
end

function ig.end_hold()
    local h = ig.hold
    if not h.active then return end
    local interact = h.interact
    local snap = {
        search_tf = h.search_tf,
        parent = h.parent,
        saved_pos = h.saved_pos,
        saved_rot = h.saved_rot,
        saved_local_pos = h.saved_local_pos,
        saved_local_rot = h.saved_local_rot,
    }
    local collect = h.collects == true
    ig.finger.want = false
    if collect then
        ig.clear_hold()
        return
    end
    ig.close_inspect(interact, false)
    ig.restore_pose(snap)
    h.restore_snap = snap
    h.restore_left = tonumber(ig.cfg.restore_frames) or 12
    ig.clear_hold()
    h.restore_snap = snap
    h.restore_left = tonumber(ig.cfg.restore_frames) or 12
end

function ig.tick_restore()
    local h = ig.hold
    if (tonumber(h.collect_left) or 0) > 0 then
        h.collect_left = h.collect_left - 1
        local tf = h.restore_snap and h.restore_snap.search_tf
        local alive = tf and managed_alive(tf)
        if not alive then
            h.collect_left = 0
            h.restore_snap = nil
            ig.unlock_player()
            return
        end
        if h.collect_left <= 0 then
            ig.restore_pose(h.restore_snap)
            h.restore_left = tonumber(ig.cfg.restore_frames) or 12
            ig.unlock_player()
        end
        return
    end
    if not h.restore_left or h.restore_left <= 0 then return end
    ig.restore_pose(h.restore_snap)
    h.restore_left = h.restore_left - 1
    if h.restore_left <= 0 then
        h.restore_snap = nil
    end
end

function ig.rh_weapon_blocked()
    if ig.cfg.block_rh_when_weapon == false then return false end
    local re8vr = get_re8vr()
    if re8vr and re8vr.weapon and managed_alive(re8vr.weapon) then
        return true
    end
    return false
end

function ig.tick_hold()
    ig.tick_restore()
    if not ig.hold.active then
        local sides = { "lh", "rh" }
        local i = 1
        while i <= 2 do
            local key = sides[i]
            i = i + 1
            local inp = ig.input[key]
            if inp.pressed then
                local api = rawget(_G, "__vr_physical_grab_api")
                if api and api.hand_active and api.hand_active(key) then
                    return
                end
                local rh_blk = (key == "rh") and ig.rh_weapon_blocked()
                local e = ig.nearest[key]
                if rh_blk then
                else
                    if e then
                        if ig.interact_blocked(e.interact) then
                            return
                        end
                        ig.begin_hold(key, e)
                        return
                    end
                end
            end
        end
        return
    end
    local h = ig.hold
    h.frames = (tonumber(h.frames) or 0) + 1
    local key = h.hand_key
    local inp = ig.input[key]
    if not inp then
        ig.end_hold()
        return
    end
    local min_f = tonumber(ig.cfg.min_hold_frames) or 4
    if h.frames < min_f then return end
    if h.opened == true and (tonumber(h.collect_left) or 0) <= 0 then
        if (h.frames % 3) == 0 or h.inner_interact == nil then
            local mgr = get_interact_manager()
            local list = nil
            if mgr then
                pcall(function() list = mgr:get_field("ListObj") end)
            end
            local n = 0
            if list then
                pcall(function() n = tonumber(list:call("get_Count")) or 0 end)
            end
            if n > 0 then
                h.inner_interact = nil
                h.inner_drive_go = nil
                h.inner_search_go = nil
                local i = 0
                while i < n do
                    local interact = nil
                    pcall(function() interact = list:call("get_Item", i) end)
                    i = i + 1
                    if interact and managed_alive(interact) then
                        local prompt = false
                        pcall(function() prompt = interact:get_field("IsDispTargetKeyHelp") == true end)
                        if prompt == true then
                            local collects = select(1, ig.will_collect(interact))
                            if collects == true then
                                local search_go = nil
                                pcall(function() search_go = interact:call("get_SearchObject") end)
                                if search_go then
                                    local dgo = select(1, ig.resolve_drive(interact, search_go))
                                    if dgo then
                                        h.inner_interact = interact
                                        h.inner_drive_go = dgo
                                        h.inner_search_go = search_go
                                        break
                                    end
                                end
                            end
                        end
                    end
                end
            end
        end
        if h.inner_interact then
            ig.relax_inner(h.inner_interact)
        end
        if h.inner_interact and ig.read_a_pressed() == true then
            local snap = {
                search_tf = h.search_tf,
                parent = h.parent,
                saved_pos = h.saved_pos,
                saved_rot = h.saved_rot,
                saved_local_pos = h.saved_local_pos,
                saved_local_rot = h.saved_local_rot,
            }
            ig.arm_pad_a(h.inner_interact, h.inner_drive_go, h.inner_search_go)
            h.collect_left = 30
            h.restore_snap = snap
            ig.clear_hold()
            h.collect_left = 30
            h.restore_snap = snap
        end
    end
    if inp.released or (not inp.down) then
        local deb = tonumber(ig.cfg.grip_release_debounce_s) or 0.03
        local up = tonumber(inp.up_since) or 0
        if (not inp.down) and (up == 0 or (now_s() - up) >= deb) then
            ig.end_hold()
        end
    end
end

function ig.draw_ui()
    -- ImGui mirrors the VR overlay Physical Grab section only.
    -- Inspect Grab shares grab.enabled / grab.haptics via overlay bind; no separate menu.
end

re.on_draw_ui(function()
    -- Intentionally empty: use Physical Grab ImGui / VR overlay for player options.
end)

re.on_pre_application_entry("UpdateBehavior", function()
    local open = false
    if ig.hold and ig.hold.active == true then
        open = true
    else
        pcall(function()
            if ig.flags_stuck and ig.flags_stuck() == true then open = true end
        end)
    end
    rawset(_G, "__vr_inspect_window_open", open)
end)

re.on_frame(function()
    local holding = ig.hold and ig.hold.active == true
    local stuck = false
    if not holding then
        pcall(function()
            if ig.flags_stuck and ig.flags_stuck() == true then stuck = true end
        end)
    end
    rawset(_G, "__vr_inspect_window_open", holding or stuck)
    if ig.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then
        if ig.hold.active then ig.end_hold() end
        ig.finger.want = false
        ig.sync_hand_pose_yield_flags()
        return
    end
    ig.update_grip()
    ig.tick_detail_search_cleanup()
    ig.tick_post_pocket()
    ig.scan()
    local n = (type(ig.items) == "table") and #ig.items or 0
    local restore = (tonumber(ig.hold and ig.hold.restore_left) or 0) > 0
        or (tonumber(ig.hold and ig.hold.collect_left) or 0) > 0
    if (not holding) and (not stuck) and (not restore) and ig.post_pocket == nil
        and ig._scan_i == nil and n == 0 then
        ig.sync_hand_pose_yield_flags()
        return
    end
    ig.prune_invisible_items()
    ig.update_nearest()
    ig.tick_haptic()
    ig.tick_hold()
    ig.sync_hand_pose_yield_flags()
end)

-- Hold pose is applied in LateUpdate/PrepareRendering only.
-- UpdateMotion is overwritten by animation (same pattern as physical grab).
re.on_application_entry("LateUpdateBehavior", function()
    if ig.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then return end
    local h = ig.hold
    local finger_busy = (ig.finger.want == true) or ((ig.finger.blend or 0) > 0.001)
    if not h.active and (tonumber(h.restore_left) or 0) <= 0 and (tonumber(h.collect_left) or 0) <= 0 and not finger_busy then
        return
    end
    ig.apply_hold_pose()
    ig.tick_finger_pose()
end)

re.on_application_entry("PrepareRendering", function()
    if ig.cfg.enabled ~= true or rawget(_G, "__vr_reloaded_master_enabled") == false then return end
    local h = ig.hold
    local finger_busy = (ig.finger.want == true) or ((ig.finger.blend or 0) > 0.001)
    if not h.active and (tonumber(h.restore_left) or 0) <= 0 and (tonumber(h.collect_left) or 0) <= 0 and not finger_busy then
        return
    end
    ig.apply_hold_pose()
    ig.tick_finger_pose()
end)

rawset(_G, "__vr_inspect_grab_api", {
    on_collect_pocketed = function(interact, search_go, drive_go, item_id)
        local addr = nil
        pcall(function() addr = tostring(interact:get_address()) end)
        if (not item_id or item_id == "") and interact then
            item_id = ig.interact_item_id(interact)
        end
        ig.post_pocket = {
            addr = addr,
            item_id = item_id or "",
            inspect_pos = nil,
            t0 = now_s(),
            saw_visible = false,
            finalized = false,
        }
        local tf = nil
        if drive_go then pcall(function() tf = drive_go:call("get_Transform") end) end
        if not tf and search_go then pcall(function() tf = search_go:call("get_Transform") end) end
        if tf then
            local pos = nil
            pcall(function() pos = copy_vec3(tf:call("get_Position")) end)
            if is_vec3(pos) then ig.post_pocket.inspect_pos = pos end
        end
        ig.ban_entry_keys({
            interact = interact,
            search_go = search_go,
            drive_go = drive_go,
        })
        ig.items = {}
        ig.nearest.lh = nil
        ig.nearest.rh = nil
        ig.last_scan_t = 0
        ig.haptic.lh.was = false
        ig.haptic.rh.was = false
    end,
    clear_session_state = function()
        ig.post_pocket = nil
        ig.pocketed_interact = {}
        ig.ban = {}
        ig.ghost_spheres = {}
        ig.items = {}
        ig.nearest.lh = nil
        ig.nearest.rh = nil
    end,
})

-- Overlay bind: sync ig.cfg enabled/haptic to match physical grab settings.
if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
    rawset(_G, "__re7_vr_overlay_bind", {})
end
rawget(_G, "__re7_vr_overlay_bind").inspect_grab = {
    push = function(api)
    end,
    pull = function(api)
        ig.cfg.enabled = api.get_bool("grab.enabled", ig.cfg.enabled ~= false)
        ig.cfg.grab_haptic_enabled = api.get_bool("grab.haptics", ig.cfg.grab_haptic_enabled ~= false)
    end,
}

return ig
