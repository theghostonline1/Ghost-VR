-- PS VR2 on PS5: render settings the headset needs, whatever the game's menu says.
-- Every quality setting goes to its highest: each RenderConfig setter whose value is a
-- quality enum gets the enum's top entry (HIGHEST, else ULTRA, MAX, HIGH), read from the
-- engine's own type, so one script serves every RE Engine game.
-- The picture is drawn at full size: no FidelityFX upscaling (UpscaleType None) and an image
-- quality rate of 1, since PS5XR already asks for the largest picture the game can render.
-- RE Engine draws foliage, hair, shadows and ray-traced AO with a dither pattern
-- that only TAA smooths out; without it the headset shows a crawling grain of
-- bright dots, sharpened further by FidelityFX. REFramework keeps a TAA history
-- per eye (its temporal fix), so TAA is kept on (the tile also sets REFramework's
-- "Force Disable TAA" off). Film grain, chromatic aberration and depth of field
-- are flat-screen camera effects: in the lenses they read as noise and blur, the
-- way REFramework already treats motion blur, lens distortion and lens flares.
local renderer_t = sdk.find_type_definition("via.render.Renderer")
local next_check = 0
local logged = false
local plan = nil

-- AntiAliasingType: FXAA 0, TAA 1, FXAA_TAA 2, SMAA 3, NONE 4
local wanted = {
    { "FilmGrainEnable", false },
    { "ChromaticAberration", false },
    { "DepthOfFiledEnable", false },
    { "ImageQualityRate", 1.0 },
}

local TOP = { "HIGHEST", "ULTRA", "MAX", "HIGH" }

-- The value of the first field of an enum type named in names, or nil.
local function enum_value(t, names)
    for _, name in ipairs(names) do
        local field = t:get_field(name)
        if field ~= nil and field:is_static() then
            local ok, v = pcall(function() return field:get_data(nil) end)
            if ok and v ~= nil then return v, name end
        end
    end
    return nil
end

-- Setters of RenderConfig that take a quality enum, with the value each should get.
local function make_plan(config)
    local out = {}
    local t = config:get_type_definition()
    for _, m in ipairs(t:get_methods()) do
        local name = m:get_name()
        if name:sub(1, 4) == "set_" and m:get_num_params() == 1 then
            local p = m:get_param_types()[1]
            if p ~= nil and p:is_a("System.Enum") then
                local key = name:sub(5)
                if key == "UpscaleType" then
                    local v = enum_value(p, { "None", "NONE", "Off" })
                    if v ~= nil then out[#out + 1] = { key, v, "None" } end
                elseif key:find("Quality") then
                    local v, top = enum_value(p, TOP)
                    if v ~= nil then out[#out + 1] = { key, v, top } end
                end
            end
        end
    end
    return out
end

re.on_frame(function()
    local now = os.clock()
    if now < next_check then return end
    next_check = now + 2.0
    local renderer = sdk.get_native_singleton("via.render.Renderer")
    if renderer == nil then return end
    local config = sdk.call_native_func(renderer, renderer_t, "get_RenderConfig")
    if config == nil then return end
    if plan == nil then
        local ok, made = pcall(make_plan, config)
        plan = ok and made or {}
        local names = {}
        for _, w in ipairs(plan) do names[#names + 1] = w[1] .. "=" .. w[3] end
        log.info("[ps5vr] settings to keep at their top: " .. (#names > 0 and table.concat(names, ", ") or "none found"))
    end
    local changed = {}
    local ok, aa = pcall(function() return config:call("get_AntiAliasing") end)
    if ok and aa ~= 1 and aa ~= 2 then
        pcall(function() config:call("set_AntiAliasing", 1) end)
        changed[#changed + 1] = "AntiAliasing " .. tostring(aa) .. " -> TAA"
    end
    for _, w in ipairs(wanted) do
        local got, v = pcall(function() return config:call("get_" .. w[1]) end)
        if got and v ~= nil and v ~= w[2] then
            pcall(function() config:call("set_" .. w[1], w[2]) end)
            changed[#changed + 1] = w[1] .. " -> " .. tostring(w[2])
        end
    end
    for _, w in ipairs(plan) do
        local got, v = pcall(function() return config:call("get_" .. w[1]) end)
        if got and v ~= nil and v ~= w[2] then
            pcall(function() config:call("set_" .. w[1], w[2]) end)
            changed[#changed + 1] = w[1] .. " " .. tostring(v) .. " -> " .. w[3]
        end
    end
    if #changed > 0 then
        log.info("[ps5vr] " .. table.concat(changed, ", "))
    elseif not logged then
        log.info("[ps5vr] render settings as the headset needs them")
    end
    logged = true
end)
