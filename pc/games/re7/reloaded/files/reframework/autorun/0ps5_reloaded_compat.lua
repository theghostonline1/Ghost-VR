-- RE7 VR Reloaded on the REFramework build this port ships (nightly 01433).
-- Reloaded was written for REFramework's pd-upscaler build, which gives every
-- pre-hook a new args table. 01433 takes the table from a pool and hands it to
-- the next hook as soon as the pre-hook returns, so a script that keeps args
-- for its post-hook (Reloaded's utility/RE7.lua does, for the camera and the
-- player movement) reads some other hook's arguments there. This gives every
-- pre-hook its own table again and copies what it changed back.
-- The tile puts this beside Reloaded only. It has to run before the scripts
-- that hook: autorun loads in name order (Wine lists folders sorted), hence
-- the 0 in the name.
if reframework:get_game_name() ~= "re7" then return end
if rawget(_G, "__ps5_own_hook_args") then return end
rawset(_G, "__ps5_own_hook_args", true)

local function own_args(pre)
    if type(pre) ~= "function" then return pre end
    return function(args)
        local own = {}
        for k, v in pairs(args) do own[k] = v end
        local result = pre(own)
        for k in pairs(args) do args[k] = own[k] end
        for k, v in pairs(own) do args[k] = v end
        return result
    end
end

local hook = sdk.hook
sdk.hook = function(method, pre, post, ...)
    return hook(method, own_args(pre), post, ...)
end

if sdk.hook_vtable then
    local hook_vtable = sdk.hook_vtable
    sdk.hook_vtable = function(obj, method, pre, post, ...)
        return hook_vtable(obj, method, own_args(pre), post, ...)
    end
end

log.info("[ps5vr] Reloaded compat: own args table per pre-hook")

-- Reloaded's adaptive triggers on the Sense controllers. Its re7_psvr2_triggers.lua
-- picks a profile for the weapon in hand every frame and hands it to its plugin,
-- which drives a bridge program for the PC's PSVR2 Toolkit (both left out here).
-- This is that plugin for the PS5: the bridge's effects (v0.6), sent through
-- REFramework's haptics with a negative frequency, which PS5XR takes as a Sense
-- trigger command: -1MABCD, libScePad's mode M and its bytes A-D.
if rawget(_G, "re7_psvr2_native") == nil then
    -- profile: { mode, a, b, c } as the bridge sends them (1 feedback, 2 weapon)
    local effects = {
        [1] = { 1, 4, 1, 0 }, -- test: pushes back from 4, strength 1
        [2] = { 2, 2, 3, 3 }, -- handguns: gives way between 2 and 3, strength 3
        [3] = { 2, 2, 3, 4 }, -- shotguns
        [4] = { 2, 2, 3, 4 }, -- magnum
        [5] = { 2, 2, 3, 3 }, -- machine gun
        [6] = { 1, 4, 2, 0 }, -- burner: pushes back from 4, strength 2
        [7] = { 2, 2, 8, 4 }, -- grenade launcher: 2 to 8, strength 4
    }
    local OFF = 100000
    local sent, sent_at = {}, {}
    local test_until, test_hand = 0, 1

    local function now_ms() return os.clock() * 1000.0 end

    local function code_for(profile)
        local e = effects[profile]
        if e == nil then return OFF end
        return OFF + e[1] * 10000 + e[2] * 1000 + e[3] * 100 + e[4] * 10
    end

    -- Again after a second as well, in case REFramework dropped it (controllers
    -- not up yet); PS5XR leaves a trigger alone when nothing changed.
    local function send(hand, code)
        local t = now_ms()
        if sent[hand] == code and t - (sent_at[hand] or 0) < 1000.0 then return end
        sent[hand], sent_at[hand] = code, t
        pcall(function()
            local vr = rawget(_G, "__re7_real_vrmod") or vrmod
            local source = hand == 0 and vr:get_left_joystick() or vr:get_right_joystick()
            vr:trigger_haptic_vibration(0.0, 0.0, -code, 0.0, source)
        end)
    end

    local native = {}
    -- profile 0 (or none): both triggers free; hand 0 left, 1 right.
    function native.submit(profile, hand)
        if now_ms() < test_until then profile, hand = 1, test_hand end
        hand = hand == 0 and 0 or 1
        send(hand, code_for(profile))
        send(1 - hand, OFF)
    end
    function native.off()
        test_until = 0
        send(0, OFF)
        send(1, OFF)
    end
    function native.disconnect() native.off() end
    function native.test(hand)
        test_hand, test_until = hand == 0 and 0 or 1, now_ms() + 2000.0
        return true
    end
    function native.connect() return true end
    function native.status() return 2 end -- "Ready"
    function native.result() return 0 end
    function native.running() return true end
    function native.milliseconds() return now_ms() end
    function native.poll_hotkey() return 0 end
    function native.gate_status() return "Original game firing input (PS5 Sense controllers)" end
    function native.write_status(text) end
    rawset(_G, "re7_psvr2_native", native)
    log.info("[ps5vr] Reloaded adaptive triggers: Sense controllers through PS5XR")
end
