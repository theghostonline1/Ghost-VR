-- PS VR2 on PS5: render settings the headset needs, whatever the game's menu says.
-- RE Engine draws foliage, hair, shadows and ray-traced AO with a dither pattern
-- that only TAA smooths out; without it the headset shows a crawling grain of
-- bright dots, sharpened further by FidelityFX. REFramework keeps a TAA history
-- per eye (its temporal fix), so TAA is kept on (the tile also sets REFramework's
-- "Force Disable TAA" off). Film grain, chromatic aberration and depth of field
-- are flat-screen camera effects: in the lenses they read as noise and blur, the
-- way REFramework already treats motion blur, lens distortion and lens flares.
-- Everything else stays as set in the game.
local renderer_t = sdk.find_type_definition("via.render.Renderer")
local next_check = 0
local logged = false

-- AntiAliasingType: FXAA 0, TAA 1, FXAA_TAA 2, SMAA 3, NONE 4
local wanted = {
    { "FilmGrainEnable", false },
    { "ChromaticAberration", false },
    { "DepthOfFiledEnable", false },
}

re.on_frame(function()
    local now = os.clock()
    if now < next_check then return end
    next_check = now + 2.0
    local renderer = sdk.get_native_singleton("via.render.Renderer")
    if renderer == nil then return end
    local config = sdk.call_native_func(renderer, renderer_t, "get_RenderConfig")
    if config == nil then return end
    local changed = {}
    local ok, aa = pcall(function() return config:call("get_AntiAliasing") end)
    if ok and aa ~= 1 and aa ~= 2 then
        pcall(function() config:call("set_AntiAliasing", 1) end)
        changed[#changed + 1] = "AntiAliasing " .. tostring(aa) .. " -> TAA"
    end
    for _, w in ipairs(wanted) do
        local got, v = pcall(function() return config:call("get_" .. w[1]) end)
        if got and v ~= w[2] then
            pcall(function() config:call("set_" .. w[1], w[2]) end)
            changed[#changed + 1] = w[1] .. " -> " .. tostring(w[2])
        end
    end
    if #changed > 0 then
        log.info("[ps5vr] " .. table.concat(changed, ", "))
    elseif not logged then
        log.info("[ps5vr] render settings as the headset needs them")
    end
    logged = true
end)
