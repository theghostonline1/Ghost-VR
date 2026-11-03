-- RE7 VR 21 card-game bindings
-- Maps motion-controller buttons onto CardGameCommand (Draw / Stay / trump UI).

if reframework.get_game_name and reframework:get_game_name() ~= "re7" then
    return {}
end

local CFG_PATH = "re7_vr/re7_vr_21.json"
local LOG_TAG = "[re7_vr_21]"

local BIND_VALUES = {
    "right_trigger",
    "left_trigger",
    "right_a",
    "right_b",
    "left_a",
    "left_b",
    "right_grip",
    "left_grip",
    "none",
}

local BIND_LABELS = {
    "Right Trigger",
    "Left Trigger",
    "Right A",
    "Right B",
    "Left A",
    "Left B",
    "Right Grip",
    "Left Grip",
    "None",
}

local CFG = {
    enabled = true,
    debug = false,
    trigger_axis = 0.65,
    draw = "right_trigger",
    stay = "left_trigger",
    inventory = "left_b",
    table_ui = "right_b",
}

local STATE = {
    active = false,
    we_suppressed_block = false,
    down = {},
    pending = {},
    pending_frames = 0,
    last_queued = "",
    last_flushed = "",
    last_requested_ok = false,
    last_err = "",
    commander_ok = false,
    ids_ok = false,
    take_requested = false,
    stay_requested = false,
    mgr = nil,
    commander = nil,
}

local CMD = {
    TakeCard = 1712042422,
    NoTakeCard = 3689476392,
    InventoryOpen = 2092734978,
    TableItemUIOpen = 1769977145,
}

local TYPES = {
    mgr = nil,
    commander = nil,
    menu = nil,
    flag = nil,
}

local VR = {
    trigger = nil,
    grip = nil,
    a_btn = nil,
    b_btn = nil,
    left_joy = nil,
    right_joy = nil,
}

local HOOKED = false
local hook_stack = {}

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

local function valid_bind(v)
    if type(v) ~= "string" then
        return false
    end
    local i = 1
    while i <= #BIND_VALUES do
        if BIND_VALUES[i] == v then
            return true
        end
        i = i + 1
    end
    return false
end

local function load_cfg()
    local data = nil
    pcall(function() data = json.load_file(CFG_PATH) end)
    if type(data) ~= "table" then
        pcall(function() json.dump_file(CFG_PATH, CFG) end)
        return
    end
    if type(data.enabled) == "boolean" then CFG.enabled = data.enabled end
    if type(data.debug) == "boolean" then CFG.debug = data.debug end
    if type(data.trigger_axis) == "number" then
        local a = data.trigger_axis
        if a < 0.2 then a = 0.2 end
        if a > 0.95 then a = 0.95 end
        CFG.trigger_axis = a
    end
    if valid_bind(data.draw) then CFG.draw = data.draw end
    if valid_bind(data.stay) then CFG.stay = data.stay end
    if valid_bind(data.inventory) then CFG.inventory = data.inventory end
    if valid_bind(data.table_ui) then CFG.table_ui = data.table_ui end
end

local function save_cfg()
    pcall(function() json.dump_file(CFG_PATH, CFG) end)
end

local function master_on()
    local v = rawget(_G, "__vr_reloaded_master_enabled")
    if v == nil then
        return true
    end
    return v ~= false
end

local function cache_types()
    if TYPES.mgr == nil then
        pcall(function() TYPES.mgr = sdk.find_type_definition("app.CardGameManager") end)
    end
    if TYPES.commander == nil then
        pcall(function() TYPES.commander = sdk.find_type_definition("app.Command.CommandUpdater") end)
    end
    if TYPES.menu == nil then
        pcall(function() TYPES.menu = sdk.find_type_definition("app.MenuManager") end)
    end
    if TYPES.flag == nil then
        pcall(function() TYPES.flag = sdk.find_type_definition("app.FsmCardGame.CardGameCommandFlagSet") end)
    end
end

local function read_static_u32(type_name, field_name)
    local v = nil
    pcall(function()
        local td = sdk.find_type_definition(type_name)
        if td == nil then
            return
        end
        local f = td:get_field(field_name)
        if f == nil then
            return
        end
        v = f:get_data(nil)
    end)
    if type(v) == "number" and v ~= 0 then
        return v
    end
    return nil
end

local function resolve_command_ids(commander)
    local names = { "TakeCard", "NoTakeCard", "InventoryOpen", "TableItemUIOpen" }
    local i = 1
    while i <= #names do
        local name = names[i]
        local static_v = read_static_u32("app.Command.CardGameCommand", name)
        if static_v ~= nil then
            CMD[name] = static_v
        elseif commander ~= nil then
            local hashed = nil
            pcall(function()
                hashed = commander:call("commandNameToId", name)
            end)
            if type(hashed) == "number" and hashed ~= 0 then
                CMD[name] = hashed
            end
        end
        i = i + 1
    end
    STATE.ids_ok = type(CMD.TakeCard) == "number" and CMD.TakeCard ~= 0
end

local function refresh_vr_actions()
    if vrmod == nil then
        return
    end
    pcall(function() VR.trigger = vrmod:get_action_trigger() end)
    pcall(function() VR.grip = vrmod:get_action_grip() end)
    pcall(function() VR.a_btn = vrmod:get_action_a_button() end)
    pcall(function() VR.b_btn = vrmod:get_action_b_button() end)
    pcall(function() VR.left_joy = vrmod:get_left_joystick() end)
    pcall(function() VR.right_joy = vrmod:get_right_joystick() end)
end

local function action_down(action, joy)
    if action == nil or joy == nil or vrmod == nil then
        return false
    end
    local ok, v = pcall(function()
        return vrmod:is_action_active(action, joy)
    end)
    return ok and v == true
end

local function trigger_axis_down(joy)
    if joy == nil or vrmod == nil then
        return false
    end
    local axis = nil
    pcall(function()
        if vrmod.get_action_trigger_axis then
            axis = vrmod:get_action_trigger_axis(joy)
        elseif vrmod.get_trigger_axis then
            axis = vrmod:get_trigger_axis(joy)
        end
    end)
    if type(axis) == "number" and axis >= (CFG.trigger_axis or 0.65) then
        return true
    end
    return false
end

local function vr_ready()
    if vrmod == nil then
        return false
    end
    local hmd = false
    local pads = false
    pcall(function() hmd = vrmod:is_hmd_active() == true end)
    pcall(function() pads = vrmod:is_using_controllers() == true end)
    return hmd and pads
end

local function is_bind_down(bind)
    if bind == nil or bind == "none" then
        return false
    end
    if bind == "right_trigger" then
        return action_down(VR.trigger, VR.right_joy) or trigger_axis_down(VR.right_joy)
    end
    if bind == "left_trigger" then
        return action_down(VR.trigger, VR.left_joy) or trigger_axis_down(VR.left_joy)
    end
    if bind == "right_a" then
        return action_down(VR.a_btn, VR.right_joy)
    end
    if bind == "right_b" then
        return action_down(VR.b_btn, VR.right_joy)
    end
    if bind == "left_a" then
        return action_down(VR.a_btn, VR.left_joy)
    end
    if bind == "left_b" then
        return action_down(VR.b_btn, VR.left_joy)
    end
    if bind == "right_grip" then
        return action_down(VR.grip, VR.right_joy)
    end
    if bind == "left_grip" then
        return action_down(VR.grip, VR.left_joy)
    end
    return false
end

local function get_card_manager()
    local mgr = nil
    pcall(function() mgr = sdk.get_managed_singleton("app.CardGameManager") end)
    if mgr == nil then
        return nil
    end
    local enabled = false
    pcall(function() enabled = mgr:call("get_Enabled") == true end)
    if not enabled then
        return nil
    end
    local master = nil
    pcall(function() master = mgr:call("get_nowMaster") end)
    if master == nil then
        return nil
    end
    return mgr
end

local function get_commander(mgr)
    if mgr == nil then
        return nil
    end
    local commander = nil
    pcall(function() commander = mgr:call("get_commander") end)
    return commander
end

local function card_ui_open()
    local mm = nil
    pcall(function() mm = sdk.get_managed_singleton("app.MenuManager") end)
    if mm == nil then
        return false
    end
    local open = false
    pcall(function()
        open = mm:call("isOpenCardGameInventory") == true
            or mm:call("isOpenTableItemExplanationMenu") == true
    end)
    return open
end

local function queue_command(name)
    if name == nil or CMD[name] == nil then
        return
    end
    STATE.pending[name] = true
    STATE.pending_frames = 3
    STATE.last_queued = name
end

local function clear_pending()
    STATE.pending.TakeCard = nil
    STATE.pending.NoTakeCard = nil
    STATE.pending.InventoryOpen = nil
    STATE.pending.TableItemUIOpen = nil
    STATE.pending_frames = 0
end

local function flush_to_commander(commander)
    if commander == nil then
        STATE.commander_ok = false
        return false
    end
    STATE.commander_ok = true
    local any = false
    local names = { "TakeCard", "NoTakeCard", "InventoryOpen", "TableItemUIOpen" }
    local i = 1
    while i <= #names do
        local name = names[i]
        if STATE.pending[name] == true then
            local id = CMD[name]
            if type(id) == "number" then
                local ok = pcall(function()
                    commander:call("request(System.UInt32)", id)
                end)
                if not ok then
                    ok = pcall(function()
                        commander:call("request", id)
                    end)
                end
                pcall(function()
                    commander:call("requestCommandPC(System.UInt32)", id)
                end)
                if ok then
                    STATE.last_flushed = name
                    STATE.last_requested_ok = true
                    any = true
                else
                    STATE.last_err = "request failed: " .. name
                    STATE.last_requested_ok = false
                end
            end
        end
        i = i + 1
    end
    return any
end

local function same_obj(a, b)
    if a == nil or b == nil then
        return false
    end
    local ok, eq = pcall(function() return a == b end)
    return ok and eq == true
end

local function set_active(active)
    STATE.active = active == true
    rawset(_G, "__vr_21_active", STATE.active)
    if STATE.active then
        rawset(_G, "__vr_suppress_block_gesture", true)
        STATE.we_suppressed_block = true
    elseif STATE.we_suppressed_block then
        rawset(_G, "__vr_suppress_block_gesture", false)
        STATE.we_suppressed_block = false
    end
end

local function poll_edges()
    local now = {
        right_trigger = is_bind_down("right_trigger"),
        left_trigger = is_bind_down("left_trigger"),
        right_a = is_bind_down("right_a"),
        right_b = is_bind_down("right_b"),
        left_a = is_bind_down("left_a"),
        left_b = is_bind_down("left_b"),
        right_grip = is_bind_down("right_grip"),
        left_grip = is_bind_down("left_grip"),
    }
    local prev = STATE.down
    local ui_open = card_ui_open()
    local keys = BIND_VALUES
    local i = 1
    while i <= #keys do
        local key = keys[i]
        if key ~= "none" and now[key] == true and prev[key] ~= true then
            if not ui_open then
                if CFG.draw == key then
                    queue_command("TakeCard")
                end
                if CFG.stay == key then
                    queue_command("NoTakeCard")
                end
            end
            if CFG.inventory == key then
                queue_command("InventoryOpen")
            end
            if CFG.table_ui == key then
                queue_command("TableItemUIOpen")
            end
        end
        i = i + 1
    end
    STATE.down = now
end

local function tick_pending()
    if STATE.pending_frames > 0 then
        STATE.pending_frames = STATE.pending_frames - 1
        if STATE.pending_frames <= 0 then
            clear_pending()
        end
    end
end

local function update_active()
    if CFG.enabled ~= true or not master_on() or not vr_ready() then
        set_active(false)
        clear_pending()
        STATE.mgr = nil
        STATE.commander = nil
        return nil, nil
    end
    local mgr = get_card_manager()
    if mgr == nil then
        set_active(false)
        clear_pending()
        STATE.mgr = nil
        STATE.commander = nil
        return nil, nil
    end
    set_active(true)
    local commander = get_commander(mgr)
    STATE.mgr = mgr
    STATE.commander = commander
    if commander ~= nil and STATE.ids_ok ~= true then
        resolve_command_ids(commander)
    end
    return mgr, commander
end

local function on_pre_updater(args)
    local obj = nil
    pcall(function() obj = sdk.to_managed_object(args[2]) end)
    hook_stack[#hook_stack + 1] = obj
end

local function on_post_updater(retval)
    local n = #hook_stack
    local obj = nil
    if n > 0 then
        obj = hook_stack[n]
        hook_stack[n] = nil
    end
    if STATE.active == true and same_obj(obj, STATE.commander) then
        flush_to_commander(obj)
    end
    return retval
end

local function on_pre_flag(args)
    if STATE.active ~= true then
        return
    end
    if STATE.pending_frames <= 0 then
        return
    end
    flush_to_commander(STATE.commander)
end

local function on_post_flag(retval)
    return retval
end

local function install_hooks()
    if HOOKED then
        return
    end
    cache_types()
    if TYPES.commander ~= nil then
        local m = TYPES.commander:get_method("update()") or TYPES.commander:get_method("update")
        if m ~= nil then
            sdk.hook(m, on_pre_updater, on_post_updater)
            HOOKED = true
        else
            log_warn("CommandUpdater.update missing")
        end
    else
        log_warn("CommandUpdater type missing")
    end
    if TYPES.flag ~= nil then
        local m = TYPES.flag:get_method("update(via.fsm.ActionArg)") or TYPES.flag:get_method("update")
        if m ~= nil then
            sdk.hook(m, on_pre_flag, on_post_flag)
        else
            log_warn("CardGameCommandFlagSet.update missing")
        end
    end
end

local function combo_index(current)
    local i = 1
    while i <= #BIND_VALUES do
        if BIND_VALUES[i] == current then
            return i
        end
        i = i + 1
    end
    return 1
end

local function apply_combo(changed, new_idx, cfg_key)
    if not changed or type(new_idx) ~= "number" then
        return
    end
    local v = BIND_VALUES[new_idx] or BIND_VALUES[new_idx + 1]
    if v ~= nil and CFG[cfg_key] ~= v then
        CFG[cfg_key] = v
        save_cfg()
    end
end


local function init()
    load_cfg()
    cache_types()
    resolve_command_ids(nil)
    refresh_vr_actions()
    install_hooks()
    log_info("loaded")
end

local function update()
    refresh_vr_actions()
    local mgr, commander = update_active()
    if mgr == nil then
        return
    end
    poll_edges()
    if STATE.pending_frames > 0 then
        flush_to_commander(commander)
    end
    if CFG.debug == true and mgr ~= nil then
        local take = false
        local stay = false
        pcall(function()
            take = mgr:call("isCommandRequested", CMD.TakeCard) == true
            stay = mgr:call("isCommandRequested", CMD.NoTakeCard) == true
        end)
        STATE.take_requested = take
        STATE.stay_requested = stay
    end
    tick_pending()
end

init()

re.on_pre_application_entry("UpdateBehavior", function()
    update()
end)

_G.__vr_ui_callbacks = _G.__vr_ui_callbacks or {}
table.insert(_G.__vr_ui_callbacks, { order = 55, fn = draw_ui })

if not _G.__vr_ui_master_installed then
    _G.__vr_ui_master_installed = true
    re.on_draw_ui(function()
        if not _G.__vr_ui_callbacks then
            return
        end
        table.sort(_G.__vr_ui_callbacks, function(a, b)
            return (a.order or 0) < (b.order or 0)
        end)
        local i = 1
        local list = _G.__vr_ui_callbacks
        while i <= #list do
            local cb = list[i]
            if cb and cb.fn then
                pcall(cb.fn)
            end
            i = i + 1
        end
    end)
end

re.on_config_save(function()
    save_cfg()
end)

re.on_script_reset(function()
    set_active(false)
    clear_pending()
    hook_stack = {}
    rawset(_G, "__vr_21_active", false)
end)

return {
    cfg = CFG,
    state = STATE,
    cmd = CMD,
}
