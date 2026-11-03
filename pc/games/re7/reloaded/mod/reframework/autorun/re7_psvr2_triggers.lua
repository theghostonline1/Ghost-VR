-- Additive PSVR2 adaptive-trigger adapter. Does not change vrmod or other mods.
-- No hooks or writes to game objects. Automatic startup needs no REFramework UI.
if reframework:get_game_name() ~= "re7" then return end

-- Set AUTO_ENABLE to false for manual-only startup; no other mod file changes.
local AUTO_ENABLE = true
local M = { enabled = AUTO_ENABLE, left = false, reason = "Starting", weapon = "", profile = 0 }
local profiles = {
    wp1010_Handgun_Item = 2, wp1210_Handgun_Item = 2,
    wp1240_MiaHandgun_Item = 2, wp1340_ChrisHandgun_Item = 2,
    wp1340_ChrisHandgun_Reward_Item = 2,
    wp1030_Shotgun_Item = 3, wp1230_PumpShotgun_Item = 3,
    wp1330_ChrisShotgun_Item = 3, wp1033_Shotgun_Item = 3,
    wp1110_PortableCannon_Item = 7, wp1140_Magnum_Item = 4,
    wp1160_MachineGun_Item = 5, wp1000_GasBurner_Item = 6,
}
local statuses = {
    [0] = "Stopped", "Starting", "Ready", "Toolkit loader missing",
    "Toolkit C API unavailable: start PSVR2/SteamVR, then reconnect",
    "Required Toolkit export missing", "Toolkit initialization failed",
    "Toolkit driver inactive", "Command failed: stopped",
    "Reset not confirmed", "Bridge version mismatch",
}
local gun_types = { "app.WeaponGun", "app.CH8WeaponGun", "app.CH9WeaponGun" }
local cached_types = {}
local game_manager
local last_status = ""
local last_status_ms = -1000
local last_action = AUTO_ENABLE and "Autorun enabled" or "Started disabled"
local next_connect_ms = 0

local function native() return rawget(_G, "re7_psvr2_native") end
local function call(object, method)
    if object == nil then return nil end
    local ok, result = pcall(function() return object:call(method) end)
    if ok then return result end
    return nil
end
local function field(object, name)
    if object == nil then return nil end
    local ok, result = pcall(function() return object:get_field(name) end)
    if ok then return result end
    return nil
end
local function alive(object)
    if object == nil then return false end
    local ok, addr = pcall(function() return object:get_address() end)
    return ok and addr ~= nil and addr ~= 0
end
local function deny(reason) M.reason = reason; return 0 end

local function gun_for(weapon, go)
    local td = weapon:get_type_definition()
    local type_name = td and td:get_full_name()
    for _, name in ipairs(gun_types) do
        if name == type_name then return weapon end
        if cached_types[name] == nil then cached_types[name] = sdk.typeof(name) end
        if cached_types[name] ~= nil then
            local ok, gun = pcall(function()
                return go:call("getComponent(System.Type)", cached_types[name])
            end)
            if ok and alive(gun) then return gun end
        end
    end
    return nil
end

local function select_profile()
    M.weapon = ""
    if not M.enabled then return deny("Disabled") end
    local vr = rawget(_G, "__re7_real_vrmod") or rawget(_G, "vrmod")
    -- PSVR2/SteamVR can report is_using_controllers() as false even while both
    -- Sense controllers are live. Keep the reliable HMD check here; the native
    -- helper still clears resistance when RE7 loses foreground focus (including
    -- the SteamVR dashboard), and the interaction gate below clears it in menus.
    if vr == nil or vr:is_hmd_active() ~= true then
        return deny("VR HMD inactive")
    end
    -- Do not infer focus from HMD activity. The helper independently checks the
    -- foreground process; OpenXR runtime pause is an additional available gate.
    if vr.should_handle_pause and vr:should_handle_pause() == true then return deny("VR paused") end
    local gate = rawget(_G, "__vr_is_interaction_blocked")
    if type(gate) ~= "function" or gate() ~= false then return deny("Menu / cinematic / interaction gate") end
    if rawget(_G, "__vr_ik_killswitch_active") ~= false then return deny("Death / session not ready") end
    if not alive(game_manager) then game_manager = sdk.get_managed_singleton("app.GameManager") end
    if call(game_manager, "get_IsSceneLoading") ~= false then return deny("Loading / unknown scene state") end
    local r = rawget(_G, "re8vr")
    if r == nil or r.status == nil or r.can_use_hands ~= true then return deny("Player not ready") end
    for _, method in ipairs({"get_IsDead", "get_IsDeadInternal", "get_IsDeadAction"}) do
        if call(r.status, method) == true then return deny("Player dead") end
    end
    -- Passive holster hover must not clear an already-equipped firearm's
    -- resistance; doing so leaves the first post-hover shot unarmed. Clear it
    -- only while the actual holster/equip fly transition is running.
    if rawget(_G, "__re7_holster_fly_active") == true then
        return deny("Holster interaction")
    end
    for _, name in ipairs({"__vr_block_fire_when_empty", "__vr_mag_dropped", "__vr_ammo_dropped",
        "__vr_needs_pump", "__vr_needs_rack", "__vr_slide_needs_rack",
        "__vr_chamber_spent", "__vr_chamber_extracted"}) do
        if rawget(_G, name) == true then return deny("Reload / chamber not ready") end
    end
    if r.is_reloading == true or field(r.order, "Reload") == true then return deny("Reloading") end
    local weapon = r.weapon
    if not alive(weapon) then return deny("No equipped weapon") end
    local go = call(weapon, "get_GameObject")
    if not alive(go) then return deny("No equipped weapon object") end
    local name = call(go, "get_Name")
    if type(name) ~= "string" then return deny("Unknown weapon name") end
    M.weapon = name
    local profile = profiles[name]
    if profile == nil then return deny("Unsupported weapon / empty hands") end
    local gun = gun_for(weapon, go)
    if gun == nil then return deny("Ammo state unavailable") end
    local infinite = call(gun, "get_isLoadNumInfinity")
    local ammo = call(gun, "get_loadNum")
    local empty = call(gun, "get_isMagazineEmpty")
    local loaded = infinite == true or (type(ammo) == "number" and ammo > 0)
        or (type(ammo) ~= "number" and empty == false)
    if not loaded then return deny("Empty / unknown loaded ammo") end
    M.reason = "Weapon resistance ready"
    return profile
end

local function set_enabled(n, value)
    n.off()
    M.enabled = value == true
    if M.enabled and not n.connect() then M.enabled = false end
    last_action = M.enabled and "Weapon resistance enabled" or "Weapon resistance disabled"
end

local function change_hand(n)
    n.off()
    M.left = not M.left
    last_action = M.left and "Selected left hand" or "Selected right hand"
end

local function test_trigger(n)
    M.enabled = false
    local started = n.test(M.left and 0 or 1)
    last_action = started and "Two-second test requested" or "Test could not start"
end

local function stop(n)
    M.enabled = false
    n.disconnect()
    last_action = "STOP requested; clear triggers and disconnect"
end

local function handle_hotkeys(n)
    -- Allows an old DLL to fail gracefully during an incomplete update.
    if n.poll_hotkey == nil then return end
    local key = n.poll_hotkey()
    if key == 1 then
        local started = n.connect()
        last_action = started and "Toolkit connection requested" or "Toolkit connection failed"
    elseif key == 2 then test_trigger(n)
    elseif key == 3 then set_enabled(n, not M.enabled)
    elseif key == 4 then change_hand(n)
    elseif key == 5 then stop(n)
    end
end

local function automatic_connection(n)
    if not M.enabled then return end
    local status = n.status()
    -- Never automatically re-arm after an effect/reset failure.
    if status == 8 or status == 9 then
        M.enabled = false
        n.off()
        last_action = "Disabled after bridge fault; inspect status before reconnecting"
        return
    end
    local now = n.milliseconds()
    if not n.running() and now >= next_connect_ms then
        next_connect_ms = now + 5000
        local started = n.connect()
        last_action = started and "Automatic Toolkit connection requested" or "Waiting to connect Toolkit"
    end
end

local function report_status(n)
    if n.write_status == nil or n.milliseconds == nil then return end
    local now = n.milliseconds()
    if now - last_status_ms < 500 then return end
    local text = "Weapon resistance: " .. (M.enabled and "ENABLED" or "DISABLED")
        .. "\r\nSelected hand: " .. (M.left and "LEFT" or "RIGHT")
        .. "\r\nToolkit: " .. (statuses[n.status()] or "Unknown") .. " (" .. tostring(n.result()) .. ")"
        .. "\r\nHelper running: " .. tostring(n.running())
        .. "\r\nFiring input: " .. (n.gate_status and n.gate_status() or "Older plugin; full-pull gate unavailable")
        .. "\r\nLast action: " .. last_action
        .. "\r\nState: " .. M.reason .. "\r\nWeapon: " .. M.weapon
        .. "\r\n\r\nControls: hold Ctrl+Shift and tap one function key.\r\n"
        .. "F6 Connect | F7 Test 2 seconds | F8 Toggle resistance | F9 Switch hand | F10 STOP\r\n"
        .. "Keep RE7 focused. Looking at this file may clear resistance until you return.\r\n"
    if text ~= last_status or now - last_status_ms >= 5000 then
        n.write_status(text)
        last_status = text
        last_status_ms = now
    end
end

re.on_frame(function()
    local n = native()
    if n == nil then M.reason = "Native plugin unavailable"; return end
    handle_hotkeys(n)
    automatic_connection(n)
    local ok, profile = pcall(select_profile)
    if not ok then
        M.profile = 0
        M.reason = "State unavailable: " .. tostring(profile)
        n.off()
        report_status(n)
        return
    end
    M.profile = profile
    n.submit(profile, M.left and 0 or 1)
    report_status(n)
end)

re.on_draw_ui(function()
    if not imgui.tree_node("PSVR2 Adaptive Triggers") then return end
    local n = native()
    if n == nil then
        imgui.text("Native plugin not loaded. Check re2_framework_log.txt.")
        imgui.tree_pop(); return
    end
    imgui.text("PSVR2 + Toolkit required. Autorun enabled; no menu needed.")
    imgui.text("Close DSX and other trigger-test programs before enabling.")
    local changed, value = imgui.checkbox("Enable weapon resistance", M.enabled)
    if changed then
        set_enabled(n, value)
    end
    local hc, hv = imgui.checkbox("Weapon in left hand", M.left)
    if hc then n.off(); M.left = hv == true end
    if imgui.button("Connect / reconnect Toolkit") then n.connect(); last_action = "Toolkit connection requested" end
    if imgui.button("Test selected trigger: light resistance, 2 seconds") then
        test_trigger(n)
    end
    if imgui.button("STOP: clear triggers and disconnect") then
        stop(n)
    end
    imgui.text("Toolkit: " .. (statuses[n.status()] or "Unknown") .. " (" .. tostring(n.result()) .. ")")
    imgui.text("Helper running: " .. tostring(n.running()))
    imgui.text("State: " .. M.reason)
    imgui.text("Weapon: " .. M.weapon .. " | profile " .. tostring(M.profile))
    imgui.tree_pop()
end)

re.on_script_reset(function()
    M.enabled = false
    local n = native()
    if n then n.off() end
end)

return M
