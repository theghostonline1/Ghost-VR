-- RE7 VR Weapon Ammo HUD
-- Pins app.WeaponInfoGUI to the right-hand world pose (manual mode + keep_open).
--
--   - Manual RH world matrix attach + ViewType World with REF-style child recenter
--   - Keep open while armed; soft-hide on knife/bare (pre_gui suppress, no setDraw false)
--   - Full resetWeaponInfoGUI recover after inventory / show_edge / HMD resume
--   - Holster publishes Hand / __re7_bare_hands for bare-hands hide
--   - Hide camcorder tape window (effect_envm_* on the camera)

if reframework:get_game_name() ~= "re7" then
    return {}
end

local statics = nil
pcall(function() statics = require("utility/Statics") end)

local CFG_PATH = "re7_vr/re7_vr_ammo_hud.json"
local LOG_TAG = "[re7_vr_ammo_hud]"


-- display: "default" = game HUD as-is | "weapon" = pin to RH | "off" = hide ammo UI
local DISPLAY_LABELS = { "default", "weapon", "off" }

local CFG = {
    display = "weapon",
    -- Attach backend when display == "weapon": "manual" | "native"
    mode = "manual",
    keep_open = true,
    force_open_interval_s = 2.0,
    set_vr_mode = true,
    set_world_view = true,
    -- Local offset on right hand (meters): +right / +up / +forward
    off_right = 0.04,
    off_up = -0.02,
    off_forward = 0.08,
    rot_yaw = 0.0,
    rot_pitch = 0.0,
    rot_roll = 0.0,
    scale = 0.55,
    native_rot_mode = "None",
    poll_s = 0.35,
    hide_vhs_window = true,
}

local function display_mode()
    local d = tostring(CFG.display or "weapon")
    if d == "default" or d == "weapon" or d == "off" then return d end
    return "weapon"
end

-- Chris DLC uses a different weapon UI; never pin/show WeaponInfoGUI there.
local function is_chris_player()
    local key = nil
    pcall(function()
        local vr_char = rawget(_G, "__vr_re7_character")
        if vr_char and vr_char.get_active_profile_key then
            key = vr_char.get_active_profile_key(re8vr and re8vr.player or nil)
        end
    end)
    if key == "chris" then return true end
    local n = ""
    pcall(function()
        if re8vr and re8vr.player then
            local go = re8vr.player:call("get_GameObject")
            if go then n = tostring(go:call("get_Name") or "") end
        end
    end)
    n = string.lower(n)
    return n:find("pl1000", 1, true) ~= nil
end

local function effective_display()
    if is_chris_player() then return "off" end
    return display_mode()
end

local function is_weapon_mode()
    return effective_display() == "weapon"
end

local STATE = {
    status = "init",
    menu_mgr = nil,
    cacher = nil,
    wig = nil,
    vr_gui = nil,
    track = nil,
    go = nil,
    xform = nil,
    gui_comp = nil,
    track_mode_enum = nil,
    track_rot_enum = nil,
    is_open = false,
    weapon_info_type = "",
    load_text = "",
    stack_text = "",
    rh_index = nil,
    hand_src = "",
    last_poll_t = 0,
    last_open_t = 0,
    last_draw_t = 0,
    last_pos = nil,
    apply_count = 0,
    draw_count = 0,
    last_err = "",
    menu_blocking = false,
    menu_was_blocking = false,
    recover_t = 0,
    mm_pause = false,
    mm_inv = false,
    mm_box = false,
    active_weapon_id = "",
    weapon_id_src = "",
    hide_reason = "",
    show_ammo = false,
    was_show_ammo = false,
    lost_show_t = 0,
    last_recover_t = 0,
    recover_reason = "",
    mm_freeze = false,
    pause_gui_time = 0,
    last_ammo_id = "",
    last_ammo_t = 0,
    recover_draw_count = 0,
    pre_menu_ammo_id = "",
    pre_menu_show = false,
    hmd_was = nil,
}


local function log_info(msg)
    if log and log.info then
        pcall(function() log.info(LOG_TAG .. " " .. tostring(msg)) end)
    end
end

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

local function obj_addr(obj)
    if not managed_alive(obj) then return 0 end
    local a = 0
    pcall(function()
        if obj.get_address then a = obj:get_address() or 0 end
    end)
    return tonumber(a) or 0
end

-- Exact pause GUIs only. Never match PauseMenuGUI (always draws in RE7 VR).
local PAUSE_GUI_EXACT = {
    PauseMenu = true,
    GUIPause = true,
    MultiSubMenu = true,
    FileMenu = true,
    CH9PauseMenu = true,
    GUIConfirm = true,
    GUISaveLoad = true,
}

local function is_blocking_menu()
    -- isOpenPauseMenu is sticky True after Continue — never use it as a continuous gate.
    local fn = rawget(_G, "__vr_is_interaction_blocked")
    if type(fn) == "function" then
        local ok, v = pcall(fn)
        if ok and v == true then
            return true
        end
    end
    local now = os.clock()
    -- Exact PauseMenu (not PauseMenuGUI) recent draw.
    if (now - (STATE.pause_gui_time or 0)) < 0.50 then
        return true
    end
    return false
end

local function safe_call(obj, method, ...)
    if not managed_alive(obj) then return nil end
    local ok, res = pcall(function(...)
        return obj:call(method, ...)
    end, ...)
    if ok then return res end
    return nil
end

local function read_str(v)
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

local function load_cfg()
    local data = nil
    pcall(function() data = json.load_file(CFG_PATH) end)
    if type(data) ~= "table" then
        pcall(function() json.dump_file(CFG_PATH, CFG) end)
        return
    end
    for k, v in pairs(data) do
        if CFG[k] ~= nil and type(v) == type(CFG[k]) then
            CFG[k] = v
        end
    end
    -- Migrate older enabled/attach flags → display.
    if type(data.display) ~= "string" then
        if data.enabled == false then
            CFG.display = "default"
        elseif data.attach == false then
            CFG.display = "default"
        else
            CFG.display = "weapon"
        end
    elseif data.display ~= "default" and data.display ~= "weapon" and data.display ~= "off" then
        CFG.display = "weapon"
    end
    pcall(function() json.dump_file(CFG_PATH, CFG) end)
end

local function save_cfg()
    pcall(function() json.dump_file(CFG_PATH, CFG) end)
end

load_cfg()

local function ensure_enums()
    if STATE.track_mode_enum and STATE.track_rot_enum then return true end
    if not statics then return false end
    pcall(function()
        STATE.track_mode_enum = statics.generate("app.VrGui.VrTrackModeDef", true)
        STATE.track_rot_enum = statics.generate("app.VrGui.VrTrackRotModeDef", true)
    end)
    return STATE.track_mode_enum ~= nil
end

local function matrix_col(m, idx)
    if not m then return nil end
    local c = nil
    pcall(function() c = m[idx] end)
    if c and type(c.x) == "number" then return c end
    return nil
end

local function vec3_normalize(v)
    if not v or type(v.x) ~= "number" then return nil end
    local len = math.sqrt(v.x * v.x + v.y * v.y + v.z * v.z)
    if len < 1e-8 then return nil end
    return { x = v.x / len, y = v.y / len, z = v.z / len }
end

local function quat_from_ypr(yaw_deg, pitch_deg, roll_deg)
    local q = nil
    pcall(function()
        q = Quaternion.new(Vector3f.new(
            math.rad(tonumber(pitch_deg) or 0.0),
            math.rad(tonumber(yaw_deg) or 0.0),
            math.rad(tonumber(roll_deg) or 0.0)
        )):normalized()
    end)
    if q then return q end
    local hy = math.rad(tonumber(yaw_deg) or 0.0) * 0.5
    local hp = math.rad(tonumber(pitch_deg) or 0.0) * 0.5
    local hr = math.rad(tonumber(roll_deg) or 0.0) * 0.5
    local qz = Quaternion.new(math.cos(hy), 0, 0, math.sin(hy))
    local qy = Quaternion.new(math.cos(hp), 0, math.sin(hp), 0)
    local qx = Quaternion.new(math.cos(hr), math.sin(hr), 0, 0)
    return (qz * qy * qx):normalized()
end

local function write_vec4(obj, vec, offset)
    if not obj or not vec then return end
    pcall(function()
        obj:write_float(offset, vec.x or 0)
        obj:write_float(offset + 4, vec.y or 0)
        obj:write_float(offset + 8, vec.z or 0)
        obj:write_float(offset + 12, vec.w or 0)
    end)
end

local function clear_hud_children()
    STATE.vr_gui = nil
    STATE.track = nil
    STATE.go = nil
    STATE.xform = nil
    STATE.gui_comp = nil
end

local function clear_refs()
    STATE.cacher = nil
    STATE.wig = nil
    clear_hud_children()
end

local function get_component(go, type_name)
    if not managed_alive(go) then return nil end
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

local function resolve_active_weapon_id()
    -- Holster bare flag is authoritative after WeaponID.Hand stow.
    if rawget(_G, "__re7_bare_hands") == true then
        return "Hand", "bare_flag"
    end
    local pub = rawget(_G, "__re7_active_weapon_id")
    if type(pub) == "string" and pub ~= "" then
        return pub, "pub"
    end
    local re8vr = rawget(_G, "re8vr")
    if type(re8vr) == "table" and managed_alive(re8vr.weapon) then
        local n = nil
        pcall(function()
            local go = re8vr.weapon:call("get_GameObject")
            if go then n = go:call("get_Name") end
        end)
        if type(n) == "string" and n ~= "" then
            return n, "re8vr"
        end
    end
    local em = nil
    pcall(function()
        if type(re8vr) == "table" and managed_alive(re8vr.player) then
            em = re8vr.player:call("get_EquipManager")
            if not em then
                em = get_component(re8vr.player, "app.EquipManager")
            end
        end
    end)
    if managed_alive(em) then
        local none = false
        pcall(function() none = em:call("get_isNoneEquipped") == true end)
        if none then return "Hand", "bare" end
        local hand_enum = nil
        if statics then
            pcall(function()
                local e = statics.generate("app.WeaponID")
                if e then hand_enum = e.Hand end
            end)
        end
        local id_right = nil
        pcall(function() id_right = em:get_field("EquipWeaponIdRight") end)
        if hand_enum ~= nil and id_right == hand_enum then
            return "Hand", "hand"
        end
        local w = safe_call(em, "get_equipWeaponRight")
        if managed_alive(w) then
            local n = nil
            pcall(function()
                local go = w:call("get_GameObject")
                if go then n = go:call("get_Name") end
            end)
            if type(n) == "string" and n ~= "" then
                return n, "em"
            end
        end
    end
    return "", "none"
end

local function is_explicit_melee_id(id)
    if id == nil or id == "" then return false end
    local s = tostring(id)
    if s:find("Knife", 1, true) or s:find("Axe", 1, true) then return true end
    if s == "Hand" or s:find("BareHand", 1, true) then return true end
    local lower = s:lower()
    if lower:find("timebomb", 1, true)
        or lower:find("liquidbomb", 1, true)
        or lower:find("grenadebomb", 1, true)
        or lower:find("stangrenade", 1, true)
        or lower:find("thermatebomb", 1, true)
        or lower:find("circularsaw", 1, true)
        or lower:find("chainsaw", 1, true)
        or lower:find("candle", 1, true)
        or lower:find("glasses", 1, true)
        or lower:find("ch9_wp", 1, true) then
        return true
    end
    return false
end

-- Returns "ammo" | "melee" | "unknown".
-- Empty id during weapon swaps is short-grace "unknown". Confirmed bare/Hand is melee.
local function classify_weapon_for_ammo()
    if not is_weapon_mode() then
        STATE.active_weapon_id = ""
        STATE.weapon_id_src = ""
        STATE.hide_reason = "mode"
        return "melee"
    end
    local id, src = resolve_active_weapon_id()
    STATE.active_weapon_id = id or ""
    STATE.weapon_id_src = src or ""
    if src == "bare" or src == "hand" or src == "bare_flag" then
        STATE.hide_reason = "bare"
        return "melee"
    end
    if is_explicit_melee_id(id) then
        STATE.hide_reason = "melee"
        return "melee"
    end
    if id == nil or id == "" then
        STATE.hide_reason = "unknown"
        return "unknown"
    end
    STATE.hide_reason = ""
    return "ammo"
end

local function should_show_ammo_hud()
    local kind = classify_weapon_for_ammo()
    if kind == "ammo" then
        STATE.show_ammo = true
        return true
    end
    if kind == "melee" then
        STATE.show_ammo = false
        return false
    end
    -- unknown: hold last decided show flag
    return STATE.show_ammo == true
end

local function resolve_gui_text(cache_field)
    if not managed_alive(STATE.wig) then return "" end
    local cache = nil
    pcall(function() cache = STATE.wig:get_field(cache_field) end)
    if not managed_alive(cache) then return "" end
    local elem = nil
    pcall(function()
        elem = cache:get_field("_Element")
            or cache:get_field("Element")
            or safe_call(cache, "get_Element")
    end)
    if not managed_alive(elem) then return "" end
    local txt = safe_call(elem, "get_Message")
        or safe_call(elem, "get_Text")
        or safe_call(elem, "get_OutputText")
    return read_str(txt)
end

local function rh_ctrl_idx()
    local controllers = nil
    pcall(function()
        if vrmod then controllers = vrmod:get_controllers() end
    end)
    local idx = controllers and controllers[2]
    if idx == nil then idx = 2 end
    STATE.rh_index = idx
    return idx
end

-- World-space right hand + rotation (matches re7_vr_holster projection).
local function right_hand_world_pose()
    local re8vr = rawget(_G, "re8vr")
    local pos, rot, src = nil, nil, "none"

    if re8vr and re8vr.right_hand_ik_transform then
        pcall(function() pos = re8vr.right_hand_ik_transform:call("get_Position") end)
        pcall(function() rot = re8vr.right_hand_ik_transform:call("get_Rotation") end)
        if pos and type(pos.x) == "number" then src = "ik_transform" end
    end

    if (not pos) and re8vr and re8vr.last_right_hand_position
        and type(re8vr.last_right_hand_position.x) == "number" then
        pos = re8vr.last_right_hand_position
        src = "re8vr_last"
        if re8vr.last_right_hand_rotation then
            rot = re8vr.last_right_hand_rotation
        end
    end

    if not pos then
        local w = rawget(_G, "__vr_rh_world")
        if w and type(w.x) == "number" then
            pos = w
            src = "global_world"
        end
    end

    if (not pos or not rot) and vrmod then
        local idx = rh_ctrl_idx()
        local cam = nil
        local wm = nil
        pcall(function() cam = sdk.get_primary_camera() end)
        pcall(function()
            if cam then
                local cgo = cam:call("get_GameObject")
                local xf = cgo and cgo:call("get_Transform")
                if xf then wm = xf:call("get_WorldMatrix") end
            end
        end)

        local ctrl = nil
        local hmd = nil
        local ctrl_rot = nil
        pcall(function() ctrl = vrmod:get_position(idx) end)
        pcall(function() hmd = vrmod:get_position(0) end)
        pcall(function() ctrl_rot = vrmod:get_rotation(idx) end)

        if not pos and wm and ctrl and hmd and type(ctrl.x) == "number" then
            local dx, dy, dz = ctrl.x - hmd.x, ctrl.y - hmd.y, ctrl.z - hmd.z
            local r = vec3_normalize(matrix_col(wm, 0))
            local u = vec3_normalize(matrix_col(wm, 1))
            local f = vec3_normalize(matrix_col(wm, 2))
            local c = matrix_col(wm, 3)
            if r and u and f and c then
                pos = {
                    x = c.x + dx * r.x + dy * u.x + dz * f.x,
                    y = c.y + dx * r.y + dy * u.y + dz * f.y,
                    z = c.z + dx * r.z + dy * u.z + dz * f.z,
                }
                src = "cam_project"
            end
        end

        if not rot and ctrl_rot then
            local cam_rot = nil
            pcall(function()
                if cam then
                    local cgo = cam:call("get_GameObject")
                    local xf = cgo and cgo:call("get_Transform")
                    if xf then cam_rot = xf:call("get_Rotation") end
                end
            end)
            if cam_rot then
                local ok, q = pcall(function() return cam_rot * ctrl_rot end)
                if ok and q then
                    rot = q
                else
                    rot = ctrl_rot
                end
            else
                rot = ctrl_rot
            end
            if src == "none" then src = "vrmod_rot" end
        end
    end

    STATE.hand_src = src
    if not pos or type(pos.x) ~= "number" then
        return nil, nil, src
    end
    return pos, rot, src
end

local function fix_screen_children_for_world(view)
    -- REFramework VR.cpp Screen→World path recenters via.gui children with half ScreenSize.
    -- We force ViewType=World ourselves, so that path never runs — children stay at screen
    -- pixel offsets (hundreds of units) and the ammo HUD is invisible in the HMD.
    -- Pausing VR briefly lets REF convert Screen→World once (user-reported flash of visibility).
    if not managed_alive(view) then return 0 end
    local hw, hh = 0.0, 0.0
    pcall(function()
        local sz = view:call("get_ScreenSize")
        if sz ~= nil then
            local w = sz.w
            local h = sz.h
            if type(w) ~= "number" then pcall(function() w = sz:get_field("w") end) end
            if type(h) ~= "number" then pcall(function() h = sz:get_field("h") end) end
            hw = (tonumber(w) or 0) * 0.5
            hh = (tonumber(h) or 0) * 0.5
        end
    end)
    local child = safe_call(view, "get_Child")
    local n = 0
    while managed_alive(child) and n < 64 do
        n = n + 1
        pcall(function()
            child:call("set_Position", Vector3f.new(hw, hh, 0.0))
        end)
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
    end
    return n
end

local function ensure_world_view(gui_comp)
    if not CFG.set_world_view then return end
    if not managed_alive(gui_comp) then return end
    local view = safe_call(gui_comp, "get_View")
    if not managed_alive(view) then return end
    pcall(function() view:call("set_ViewType", 1) end) -- World
    pcall(function() view:call("set_Overlay", true) end)
    pcall(function() view:call("set_Detonemap", true) end)
    -- Match re4_vr_crosshair / VR.cpp
    pcall(function() view:call("set_DepthTest", true) end)
    fix_screen_children_for_world(view)
end

local function apply_xform(xform, pos, rot)
    if not managed_alive(xform) or not pos then return false end
    local s = tonumber(CFG.scale) or 0.55

    -- VR.cpp: do NOT call set_Position/set_Rotation on parented GUI transforms — write world matrix only.
    if rot then
        local mat = nil
        pcall(function() mat = rot:to_mat4() end)
        if mat then
            local sx = s
            write_vec4(xform, {
                x = (mat[0] and mat[0].x or 1) * sx,
                y = (mat[0] and mat[0].y or 0) * sx,
                z = (mat[0] and mat[0].z or 0) * sx,
                w = 0,
            }, 0x80)
            write_vec4(xform, {
                x = (mat[1] and mat[1].x or 0) * sx,
                y = (mat[1] and mat[1].y or 1) * sx,
                z = (mat[1] and mat[1].z or 0) * sx,
                w = 0,
            }, 0x90)
            write_vec4(xform, {
                x = (mat[2] and mat[2].x or 0) * sx,
                y = (mat[2] and mat[2].y or 0) * sx,
                z = (mat[2] and mat[2].z or 1) * sx,
                w = 0,
            }, 0xA0)
            write_vec4(xform, {
                x = pos.x, y = pos.y, z = pos.z, w = 1,
            }, 0xB0)
            return true
        end
    end
    write_vec4(xform, { x = pos.x, y = pos.y, z = pos.z, w = 1 }, 0xB0)
    return true
end

local function resolve_weapon_info(force_refresh)
    ensure_enums()

    if not managed_alive(STATE.menu_mgr) then
        STATE.menu_mgr = sdk.get_managed_singleton("app.MenuManager")
    end
    if not managed_alive(STATE.menu_mgr) then
        STATE.status = "no_menu_manager"
        return false
    end

    if force_refresh or not managed_alive(STATE.cacher) then
        STATE.cacher = nil
        pcall(function() STATE.cacher = STATE.menu_mgr:get_field("_WeaponInfoGUI") end)
        if not managed_alive(STATE.cacher) then
            pcall(function() STATE.cacher = STATE.menu_mgr:get_field("_CH9DefaultWeaponInfoGUI") end)
        end
        if not managed_alive(STATE.cacher) then
            pcall(function() STATE.cacher = STATE.menu_mgr:get_field("_CH8WeaponInfoGUI") end)
        end
    end
    if not managed_alive(STATE.cacher) then
        STATE.status = "no_cacher"
        clear_refs()
        return false
    end

    -- Always re-read MenuCacher: inventory/pause can recreate WeaponInfoGUI.
    local fresh = safe_call(STATE.cacher, "get_Menu")
    if not managed_alive(fresh) then
        STATE.status = "no_weapon_info_gui"
        STATE.wig = nil
        clear_hud_children()
        return false
    end
    if force_refresh or obj_addr(STATE.wig) ~= obj_addr(fresh) then
        STATE.wig = fresh
        clear_hud_children()
    end

    if not managed_alive(STATE.vr_gui) then
        STATE.vr_gui = safe_call(STATE.wig, "get_VrGuiBehavior")
        if not managed_alive(STATE.vr_gui) then
            pcall(function() STATE.vr_gui = STATE.wig:get_field("_VrGuiBehavior") end)
        end
    end

    if managed_alive(STATE.vr_gui) and not managed_alive(STATE.track) then
        STATE.track = safe_call(STATE.vr_gui, "getActiveTrackingParam")
        if not managed_alive(STATE.track) then
            STATE.track = safe_call(STATE.vr_gui, "getTrackingParam", 0)
        end
    end

    if not managed_alive(STATE.go) then
        STATE.go = safe_call(STATE.wig, "get_GameObject")
    end
    if managed_alive(STATE.go) and not managed_alive(STATE.xform) then
        STATE.xform = safe_call(STATE.go, "get_Transform")
    end
    if managed_alive(STATE.go) and not managed_alive(STATE.gui_comp) then
        STATE.gui_comp = get_component(STATE.go, "via.gui.GUI")
    end

    local open = safe_call(STATE.wig, "get_IsOpen")
    STATE.is_open = open == true
    pcall(function()
        STATE.weapon_info_type = read_str(STATE.wig:get_field("_NowWeaponInfoType"))
    end)
    STATE.load_text = resolve_gui_text("_LoadNumText")
    STATE.stack_text = resolve_gui_text("_StackNumText")

    if managed_alive(STATE.wig) and managed_alive(STATE.xform) then
        STATE.status = "ready"
        return true
    end
    STATE.status = "partial"
    return managed_alive(STATE.wig)
end

local function force_open_ammo_hud(hard, bypass_weapon)
    if not is_weapon_mode() then
    
        return
    end
    if not bypass_weapon and not should_show_ammo_hud() then
    
        return
    end
    if not CFG.keep_open then return end
    if is_blocking_menu() then
    
        return
    end
    if not managed_alive(STATE.menu_mgr) then return end
    if not managed_alive(STATE.wig) then
        resolve_weapon_info(true)
    end
    if not managed_alive(STATE.wig) then
    
        return
    end

    local now = os.clock()
    local recently_drawn = ((now - (STATE.last_draw_t or 0)) < 0.85)
    -- Soft keep-alive only when HUD is open AND still being drawn.
    if (not hard) and STATE.is_open and recently_drawn then
        pcall(function() STATE.wig:call("setDraw", true) end)
        pcall(function() STATE.wig:call("resetRemainDispTimer") end)
        pcall(function() STATE.wig:set_field("_DispTimeCounter", 30.0) end)
        return
    end

    if (not hard) and (now - (STATE.last_open_t or 0)) < (tonumber(CFG.force_open_interval_s) or 2.0) then
        return
    end
    STATE.last_open_t = now

    local open_before = STATE.is_open
    pcall(function() STATE.menu_mgr:call("openWeaponInfoMenu") end)
    pcall(function() STATE.wig:call("open") end)
    pcall(function() STATE.wig:call("resetRemainDispTimer") end)
    pcall(function() STATE.wig:set_field("_DispTimeCounter", 30.0) end)
    pcall(function() STATE.wig:call("setDraw", true) end)
    pcall(function()
        if managed_alive(STATE.go) then
            STATE.go:call("set_DrawSelf", true)
            STATE.go:call("set_UpdateSelf", true)
        end
    end)
    pcall(function()
        if managed_alive(STATE.vr_gui) then
            STATE.vr_gui:call("setVrMode", true)
        end
    end)
    pcall(function()
        local open = STATE.wig:call("get_IsOpen")
        STATE.is_open = open == true
    end)
end

local function force_hide_ammo_hud(destructive)
    if not managed_alive(STATE.wig) then
        resolve_weapon_info(false)
    end
    if not managed_alive(STATE.wig) then return end
    -- Soft hide: do NOT setDraw(false) — Capcom may leave the panel invisible after.
    -- pre_gui returning false is enough to suppress present while melee/bare.
    if destructive then
        pcall(function() STATE.wig:call("setDraw", false) end)
        pcall(function() STATE.wig:set_field("_DispTimeCounter", -1.0) end)
        pcall(function() STATE.wig:call("close") end)
        pcall(function() STATE.wig:call("requestImmediateClose") end)
        if managed_alive(STATE.menu_mgr) then
            pcall(function() STATE.menu_mgr:call("closeWeaponInfoMenu") end)
        end
        STATE.is_open = false
    end
end

local function recover_after_menu(reason)
    -- Same effect as ScriptRunner reset for this HUD: clear refs + resetWeaponInfoGUI.
    -- Soft openWeaponInfoMenu alone is not enough after inventory/pause/immediateClose.
    clear_refs()
    if not managed_alive(STATE.menu_mgr) then
        pcall(function() STATE.menu_mgr = sdk.get_managed_singleton("app.MenuManager") end)
    end
    if managed_alive(STATE.menu_mgr) then
        pcall(function() STATE.menu_mgr:call("resetWeaponInfoGUI") end)
    end
    resolve_weapon_info(true)
    if not managed_alive(STATE.wig) and managed_alive(STATE.menu_mgr) then
        pcall(function() STATE.menu_mgr:call("resetWeaponInfoGUI") end)
        resolve_weapon_info(true)
    end
    STATE.last_open_t = 0
    -- Do not stamp last_draw_t — watchdog must see real draws after reset.
    STATE.last_recover_t = os.clock()
    STATE.recover_t = 0

    local r = tostring(reason or "")
    -- Reopen for guns only; bare/melee keep reset but stay closed until next show_edge.
    local must_open = (r == "menu_close" or r == "show_edge" or r == "draw_watchdog"
        or r == "no_resolve" or r == "pause_close" or r == "hmd_edge")
    local kind_now = classify_weapon_for_ammo()
    local armed = (kind_now == "ammo")
        or (kind_now == "unknown" and (STATE.pre_menu_ammo_id or "") ~= "" and r == "menu_close")
        or (kind_now == "unknown" and (STATE.last_ammo_id or "") ~= "" and (os.clock() - (STATE.last_ammo_t or 0)) < 0.40)
    if must_open and armed then
        if (STATE.last_ammo_id or "") == "" and (STATE.pre_menu_ammo_id or "") ~= "" then
            STATE.last_ammo_id = STATE.pre_menu_ammo_id
            STATE.last_ammo_t = os.clock()
        end
        STATE.show_ammo = true
        STATE.was_show_ammo = true
        STATE.hide_reason = "recover_force"
        force_open_ammo_hud(true, true)
        pcall(function()
            if managed_alive(STATE.gui_comp) then
                ensure_world_view(STATE.gui_comp)
            end
        end)
    elseif must_open and not armed then
        -- Reset done above; leave closed while bare/melee. Next gun draw uses show_edge.
        STATE.show_ammo = false
        STATE.hide_reason = "recover_skip_melee"
    elseif should_show_ammo_hud() then
        force_open_ammo_hud(true)
        pcall(function()
            if managed_alive(STATE.gui_comp) then
                ensure_world_view(STATE.gui_comp)
            end
        end)
    else
        force_hide_ammo_hud(false)
    end

    log_info("recovered WeaponInfoGUI (" .. tostring(reason or "menu") .. ")")
end

local function schedule_recover(delay_s, reason, force)
    local now = os.clock()
    local when = now + (tonumber(delay_s) or 0.05)
    -- Cooldown only for watchdog spam; menu_close / show_edge must always queue.
    if not force and (now - (STATE.last_recover_t or 0)) < 1.25 then
        return
    end
    if STATE.recover_t and STATE.recover_t > 0 and STATE.recover_t <= when then
        STATE.recover_reason = tostring(reason or STATE.recover_reason or "watchdog")
        return
    end
    STATE.recover_t = when
    STATE.recover_reason = tostring(reason or "watchdog")
    STATE.recover_draw_count = STATE.draw_count or 0
end

local function compute_attach_pose()
    local pos, rot, src = right_hand_world_pose()
    if not pos then
        STATE.last_err = "no_right_hand (" .. tostring(src) .. ")"
        return nil
    end

    if not rot then
        pcall(function()
            rot = Quaternion.new(0, 0, 0, 1)
        end)
    end
    if not rot then
        STATE.last_err = "no_right_rot (" .. tostring(src) .. ")"
        return nil
    end

    local ox = tonumber(CFG.off_right) or 0.0
    local oy = tonumber(CFG.off_up) or 0.0
    local oz = tonumber(CFG.off_forward) or 0.0
    local world_off = nil
    pcall(function()
        world_off = rot * Vector3f.new(ox, oy, oz)
    end)
    if not world_off then
        world_off = { x = ox, y = oy, z = oz }
    end

    local final_pos = {
        x = pos.x + (world_off.x or 0),
        y = pos.y + (world_off.y or 0),
        z = pos.z + (world_off.z or 0),
    }

    local extra = quat_from_ypr(CFG.rot_yaw, CFG.rot_pitch, CFG.rot_roll)
    local final_rot = rot
    if extra then
        local ok, q = pcall(function() return rot * extra end)
        if ok and q then final_rot = q end
    end

    return final_pos, final_rot, src
end

local function apply_manual_attach()
    local pos, rot, src = compute_attach_pose()
    if not pos then return false end

    if CFG.set_vr_mode and managed_alive(STATE.vr_gui) then
        pcall(function() STATE.vr_gui:call("setVrMode", true) end)
    end
    ensure_world_view(STATE.gui_comp)

    if not apply_xform(STATE.xform, pos, rot) then
        STATE.last_err = "xform_write_failed"
        return false
    end

    STATE.last_pos = pos
    STATE.apply_count = (STATE.apply_count or 0) + 1
    STATE.last_err = ""
    STATE.hand_src = src or STATE.hand_src
    return true
end

local function apply_native_track()
    if not managed_alive(STATE.vr_gui) or not managed_alive(STATE.track) then
        STATE.last_err = "native_missing_refs"
        return false
    end
    ensure_enums()
    ensure_world_view(STATE.gui_comp)

    if CFG.set_vr_mode then
        pcall(function() STATE.vr_gui:call("setVrMode", true) end)
    end

    local mode_v = STATE.track_mode_enum and STATE.track_mode_enum.Controller
    if mode_v == nil then mode_v = 1 end
    pcall(function() STATE.track:set_field("Mode", mode_v) end)

    local rot_name = tostring(CFG.native_rot_mode or "None")
    local rot_v = STATE.track_rot_enum and STATE.track_rot_enum[rot_name]
    if rot_v == nil then
        rot_v = STATE.track_rot_enum and STATE.track_rot_enum.None
    end
    if rot_v ~= nil then
        pcall(function() STATE.track:set_field("RotMode", rot_v) end)
    end

    pcall(function()
        STATE.track:set_field("OffsetPos", Vector3f.new(
            tonumber(CFG.off_right) or 0,
            tonumber(CFG.off_up) or 0,
            tonumber(CFG.off_forward) or 0))
    end)
    local s = tonumber(CFG.scale) or 0.55
    pcall(function()
        STATE.track:set_field("Scale", Vector3f.new(s, s, s))
    end)
    local q = quat_from_ypr(CFG.rot_yaw, CFG.rot_pitch, CFG.rot_roll)
    if q then
        pcall(function() STATE.track:set_field("OffsetRot", q) end)
    end

    pcall(function() STATE.vr_gui:call("setActiveTrackingParam", 0) end)
    pcall(function() STATE.vr_gui:call("updatePos_Controller") end)
    pcall(function() STATE.vr_gui:call("updateTransform") end)

    STATE.apply_count = (STATE.apply_count or 0) + 1
    STATE.last_err = ""
    return true
end

local function tick_attach()
    if not is_weapon_mode() then return end
    if CFG.mode == "native" then
        apply_native_track()
    else
        apply_manual_attach()
    end
end

local tape_window = {
    last_t = 0,
    gos = {},
    held = false,
    cam_type = nil,
    sm_type = nil,
}

function tape_window.go_name(go)
    local n = ""
    pcall(function() n = tostring(go:call("get_Name") or "") end)
    return n
end

function tape_window.is_camera_name(name)
    local n = string.lower(tostring(name or ""))
    if n == "main camera" then return true end
    if n == "leftcamera" then return true end
    if n == "rightcamera" then return true end
    return false
end

function tape_window.is_envm_name(name)
    local n = string.lower(tostring(name or ""))
    return string.find(n, "effect_envm", 1, true) ~= nil
end

function tape_window.hide_go(go)
    if not managed_alive(go) then return end
    if tape_window.is_camera_name(tape_window.go_name(go)) then return end
    pcall(function() go:call("set_DrawSelf", false) end)
    pcall(function() go:call("set_Draw", false) end)
end

function tape_window.show_go(go)
    if not managed_alive(go) then return end
    if tape_window.is_camera_name(tape_window.go_name(go)) then return end
    pcall(function() go:call("set_DrawSelf", true) end)
    pcall(function() go:call("set_Draw", true) end)
end

function tape_window.has(list, go)
    local i = 1
    while i <= #list do
        if list[i] == go then return true end
        i = i + 1
    end
    return false
end

function tape_window.walk(list, tf, depth)
    if not managed_alive(tf) or depth < 0 then return end
    local child = nil
    pcall(function() child = tf:call("get_Child") end)
    local hops = 0
    while managed_alive(child) and hops < 24 do
        local go = nil
        pcall(function() go = child:call("get_GameObject") end)
        if managed_alive(go) and (not tape_window.is_camera_name(tape_window.go_name(go))) then
            if tape_window.is_envm_name(tape_window.go_name(go)) and not tape_window.has(list, go) then
                list[#list + 1] = go
            end
            if depth > 0 then
                tape_window.walk(list, child, depth - 1)
            end
        end
        local nxt = nil
        pcall(function() nxt = child:call("get_Next") end)
        child = nxt
        hops = hops + 1
    end
end

function tape_window.collect()
    local picked = {}
    local sm = sdk.get_native_singleton("via.SceneManager")
    if sm == nil then
        tape_window.gos = picked
        return
    end
    if tape_window.sm_type == nil then
        pcall(function() tape_window.sm_type = sdk.find_type_definition("via.SceneManager") end)
    end
    if tape_window.cam_type == nil then
        pcall(function() tape_window.cam_type = sdk.typeof("via.Camera") end)
    end
    if tape_window.sm_type == nil or tape_window.cam_type == nil then
        tape_window.gos = picked
        return
    end
    local scene = nil
    pcall(function()
        scene = sdk.call_native_func(sm, tape_window.sm_type, "get_CurrentScene")
    end)
    if scene == nil then
        tape_window.gos = picked
        return
    end
    local arr = nil
    pcall(function()
        arr = scene:call("findComponents(System.Type)", tape_window.cam_type)
    end)
    if arr == nil then
        tape_window.gos = picked
        return
    end
    local elems = nil
    pcall(function()
        if arr.get_elements then elems = arr:get_elements() end
    end)
    if type(elems) ~= "table" then
        elems = {}
        local n = 0
        pcall(function() n = tonumber(arr:get_size()) or 0 end)
        if n == 0 then
            pcall(function() n = tonumber(arr:call("get_Count")) or 0 end)
        end
        local i = 0
        while i < n do
            local cam = nil
            pcall(function() cam = arr[i] end)
            if not managed_alive(cam) then
                pcall(function() cam = arr:get_Item(i) end)
            end
            elems[#elems + 1] = cam
            i = i + 1
        end
    end
    local ei = 1
    while ei <= #elems do
        local cam = elems[ei]
        if managed_alive(cam) then
            local go = nil
            pcall(function() go = cam:call("get_GameObject") end)
            local tf = nil
            pcall(function()
                if go then tf = go:call("get_Transform") end
            end)
            tape_window.walk(picked, tf, 2)
        end
        ei = ei + 1
    end
    tape_window.gos = picked
end

function tape_window.restore()
    local gos = tape_window.gos
    local i = 1
    while i <= #gos do
        tape_window.show_go(gos[i])
        i = i + 1
    end
    tape_window.held = false
end

function tape_window.apply()
    if rawget(_G, "__vr_reloaded_master_enabled") == false then
        if tape_window.held then
            tape_window.restore()
        end
        return
    end
    if CFG.hide_vhs_window ~= true then
        if tape_window.held then
            tape_window.restore()
        end
        return
    end
    local now = os.clock()
    if (now - (tape_window.last_t or 0)) >= 0.5 then
        tape_window.last_t = now
        tape_window.collect()
    end
    local gos = tape_window.gos
    local i = 1
    while i <= #gos do
        tape_window.hide_go(gos[i])
        i = i + 1
    end
    tape_window.held = true
end

re.on_frame(function()
    if rawget(_G, "__vr_reloaded_master_enabled") == false then
        return
    end
    local now = os.clock()

    -- HMD inactive→active (Virtual Desktop pause/resume) recreates usable GUI state.
    local hmd = false
    pcall(function()
        local vm = rawget(_G, "vrmod")
        if vm and vm.is_hmd_active then hmd = vm:is_hmd_active() == true end
    end)
    local disp = effective_display()
    if hmd and STATE.hmd_was == false and disp == "weapon" then
        schedule_recover(0.25, "hmd_edge", true)
    
    end
    STATE.hmd_was = hmd

    local blocking = is_blocking_menu()
    STATE.menu_blocking = blocking

    -- Classify weapon. Empty id during swaps is "unknown" (hold), not bare.
    local kind = "melee"
    if disp == "weapon" then
        kind = classify_weapon_for_ammo()
    else
        STATE.hide_reason = is_chris_player() and "chris" or "mode"
    end

    local show_ammo = false
    if blocking then
        -- Freeze show decision while menus are open (inventory can briefly report empty/knife).
        if kind == "ammo" then
            STATE.lost_show_t = 0
            STATE.last_ammo_id = tostring(STATE.active_weapon_id or "")
            STATE.last_ammo_t = now
        end
        if (STATE.last_ammo_id or "") == "" and (STATE.pre_menu_ammo_id or "") ~= "" then
            STATE.last_ammo_id = STATE.pre_menu_ammo_id
            STATE.last_ammo_t = now
        end
        show_ammo = (STATE.last_ammo_id or "") ~= ""
            or STATE.pre_menu_show == true
            or STATE.was_show_ammo == true
        STATE.hide_reason = "menu_freeze"
    elseif kind == "ammo" then
        STATE.lost_show_t = 0
        STATE.last_ammo_id = tostring(STATE.active_weapon_id or "")
        STATE.last_ammo_t = now
        show_ammo = true
    elseif kind == "unknown" then
        -- Brief swap grace only — prolonged empty means hide.
        if STATE.last_ammo_id ~= "" and (now - (STATE.last_ammo_t or 0)) < 0.40 then
            show_ammo = true
            STATE.hide_reason = "unknown_grace"
        else
            show_ammo = false
            STATE.hide_reason = "unknown_hide"
        end
    else
        -- Real melee / bare hands when not in a blocking menu.
        STATE.last_ammo_id = ""
        if STATE.was_show_ammo then
            if (STATE.lost_show_t or 0) == 0 then
                STATE.lost_show_t = now
            end
            if (now - STATE.lost_show_t) < 0.12 then
                show_ammo = true
            end
        end
    end

    -- Rising edge after melee hide: full recover (soft open alone fails after knife).
    if show_ammo and not STATE.was_show_ammo and disp == "weapon" and not blocking then
        schedule_recover(0.10, "show_edge", true)
    
    end
    STATE.was_show_ammo = show_ammo
    STATE.show_ammo = show_ammo

    -- Rising/falling edge around inventory/itembox/freeze.
    if blocking and not STATE.menu_was_blocking then
        STATE.menu_was_blocking = true
        STATE.last_err = "menu_open_yield"
        STATE.pre_menu_ammo_id = (STATE.last_ammo_id ~= "" and STATE.last_ammo_id)
            or tostring(STATE.active_weapon_id or "")
        STATE.pre_menu_show = show_ammo == true
            or (STATE.last_ammo_id or "") ~= ""
            or kind == "ammo"
    
    elseif (not blocking) and STATE.menu_was_blocking then
        STATE.menu_was_blocking = false
        if disp == "weapon" then
            -- Always recover after menus — even if weapon id is briefly empty.
            schedule_recover(0.35, "menu_close", true)
        end
    
    end

    if STATE.recover_t and STATE.recover_t > 0 and now >= STATE.recover_t then
        local reason = tostring(STATE.recover_reason or "timer")
        local draw_age = now - (STATE.last_draw_t or 0)
        local drew_since = (STATE.draw_count or 0) - (STATE.recover_draw_count or 0)
    
        STATE.recover_t = 0
        STATE.recover_reason = ""
        local must = (reason == "menu_close" or reason == "show_edge" or reason == "no_resolve" or reason == "pause_close" or reason == "hmd_edge")
        local watchdog_needs = (reason == "draw_watchdog") and (drew_since < 5 or draw_age > 0.85)
        if disp == "weapon" and not is_blocking_menu() and (must or (show_ammo and watchdog_needs)) then
            recover_after_menu(reason)
        else
        
        end
    end

    -- While recover is pending, do not soft-open (fights Capcom teardown).
    if STATE.recover_t and STATE.recover_t > 0 and now < STATE.recover_t then
        STATE.status = "recover_pending"
        return
    end

    if (now - (STATE.last_poll_t or 0)) >= (tonumber(CFG.poll_s) or 0.35) then
        STATE.last_poll_t = now
        if not resolve_weapon_info(false) then
            STATE.status = (disp == "default") and "default" or STATE.status
            if disp == "weapon" and show_ammo and not blocking
                and (now - (STATE.last_draw_t or 0)) > 1.25 then
                schedule_recover(0.05, "no_resolve")
            end
            return
        end
    elseif not managed_alive(STATE.wig) then
        return
    end

    if blocking then
        STATE.status = "menu_yield"
        return
    end

    if disp == "off" then
        STATE.status = "off"
        force_hide_ammo_hud(true)
    elseif disp == "weapon" then
        if not show_ammo then
            STATE.status = "melee_hide"
            -- Soft suppress only — pre_gui returns false. Avoid immediateClose.
            force_hide_ammo_hud(false)
        else
            local draw_age = now - (STATE.last_draw_t or 0)
            -- Soft open alone fails after menus; escalate to full recover.
            if draw_age > 1.25 then
                schedule_recover(0.05, "draw_watchdog")
            elseif STATE.is_open and draw_age > 1.0 then
                force_open_ammo_hud(true)
            else
                force_open_ammo_hud(false)
            end
            tick_attach()
            if STATE.status ~= "ready" and STATE.status ~= "partial" then
                STATE.status = "weapon"
            end
        end
    else
        STATE.status = "default"
    end
end)

-- Draw-time pin / hide. Capcom / VR.cpp may overwrite transform before present.
re.on_pre_gui_draw_element(function(element, context)
    local go = nil
    pcall(function() go = element:call("get_GameObject") end)
    if not managed_alive(go) then return true end

    local name = ""
    pcall(function() name = read_str(go:call("get_Name")) end)

    -- Exact pause menus only (never PauseMenuGUI — always draws in VR).
    if PAUSE_GUI_EXACT[name] then
        STATE.pause_gui_time = os.clock()
    end


    if name ~= "WeaponInfoGUI" then return true end

    local disp = effective_display()
    if disp == "off" then
        return false
    end
    if disp ~= "weapon" then
        return true
    end
    -- Use debounced STATE.show_ammo — do not re-classify here (swap gaps are unknown).
    if STATE.show_ammo ~= true then
        return false
    end
    -- Hide while menus up / recover pending (avoid fighting Capcom).
    if STATE.menu_blocking or is_blocking_menu() then
        return false
    end
    if STATE.recover_t and STATE.recover_t > 0 then
        return false
    end
    if CFG.mode ~= "manual" then return true end

    if not managed_alive(STATE.go) or STATE.go ~= go then
        STATE.go = go
        STATE.xform = safe_call(go, "get_Transform")
        STATE.gui_comp = get_component(go, "via.gui.GUI")
    end

    ensure_world_view(STATE.gui_comp or get_component(go, "via.gui.GUI"))

    local pos, rot = compute_attach_pose()
    if pos then
        local xf = STATE.xform or safe_call(go, "get_Transform")
        if apply_xform(xf, pos, rot) then
            STATE.draw_count = (STATE.draw_count or 0) + 1
            STATE.last_draw_t = os.clock()
            STATE.last_pos = pos
            STATE.last_err = ""
        end
    end
    return true
end)

re.on_draw_ui(function()
    if not imgui.tree_node("Ammo HUD Display") then return end
    local ok, err = pcall(function()
        local disp = display_mode()
        local ui_labels = { "Default", "On Weapon", "Off" }
        local cur_idx = 1
        if disp == "weapon" then cur_idx = 2
        elseif disp == "off" then cur_idx = 3 end
        local c_disp, new_idx = imgui.combo("Ammo HUD Display##ammo_hud_disp", cur_idx, ui_labels)
        if c_disp and type(new_idx) == "number" then
            local map = { "default", "weapon", "off" }
            local next_v = map[new_idx] or map[new_idx + 1]
            if next_v then
                CFG.display = next_v
                save_cfg()
            end
        end
        local c_vhs, v_vhs = imgui.checkbox("Hide VHS window##ammo_vhs_win", CFG.hide_vhs_window ~= false)
        if c_vhs then
            CFG.hide_vhs_window = v_vhs == true
            save_cfg()
            if CFG.hide_vhs_window ~= true then
                tape_window.restore()
            else
                tape_window.last_t = 0
            end
        end
    end)
    imgui.tree_pop()
    if not ok then
        log_info("UI error: " .. tostring(err))
    end
end)

re.on_application_entry("LateUpdateBehavior", function()
    tape_window.apply()
end)

re.on_application_entry("PrepareRendering", function()
    tape_window.apply()
end)

re.on_config_save(function()
    save_cfg()
end)

if type(rawget(_G, "__re7_vr_overlay_bind")) ~= "table" then
    rawset(_G, "__re7_vr_overlay_bind", {})
end
rawget(_G, "__re7_vr_overlay_bind").ammo_hud = {
    push = function(api)
        api.set_string("ammo_hud.display", display_mode(), false)
        if api.set_bool then
            api.set_bool("ammo_hud.hide_vhs_window", CFG.hide_vhs_window ~= false, false)
        end
    end,
    pull = function(api)
        local d = api.get_string("ammo_hud.display", display_mode())
        if d == "default" or d == "weapon" or d == "off" then
            CFG.display = d
        end
        if api.get_bool then
            CFG.hide_vhs_window = api.get_bool("ammo_hud.hide_vhs_window", CFG.hide_vhs_window ~= false)
        end
        save_cfg()
    end,
}

log_info("loaded — ammo HUD RH attach (manual + keep_open)")

return {
    cfg = CFG,
    state = STATE,
    resolve = resolve_weapon_info,
}
