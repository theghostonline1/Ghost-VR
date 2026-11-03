-- RE7 playable-character → holster profile key.
-- Detect plXXXX profile from the player GameObject name.

if _RE7CharacterLib ~= nil then
    return _RE7CharacterLib
end

local CHAR = {}

local PROFILE_DEFAULT = "default"
local PROFILE_CHRIS = "chris"
local PROFILE_MIA = "mia"
local PROFILE_CLANCY = "clancy"
local PROFILE_ZOE = "zoe"

CHAR.PROFILE_DEFAULT = PROFILE_DEFAULT
CHAR.PROFILE_CHRIS = PROFILE_CHRIS
CHAR.PROFILE_MIA = PROFILE_MIA
CHAR.PROFILE_CLANCY = PROFILE_CLANCY
CHAR.PROFILE_ZOE = PROFILE_ZOE

CHAR.ALL_PROFILE_KEYS = {
    PROFILE_DEFAULT,
    PROFILE_CHRIS,
    PROFILE_MIA,
    PROFILE_CLANCY,
    PROFILE_ZOE,
}

CHAR.DISPLAY_NAME = {
    [PROFILE_DEFAULT] = "Ethan (default)",
    [PROFILE_CHRIS] = "Chris",
    [PROFILE_MIA] = "Mia",
    [PROFILE_CLANCY] = "Clancy",
    [PROFILE_ZOE] = "Zoe",
}

-- File / PlayerID map (RE7 player folders).
local PL_MAP = {
    pl0000 = PROFILE_DEFAULT, -- Ethan
    pl1000 = PROFILE_CHRIS,
    pl2000 = PROFILE_MIA,     -- Mia flashback
    pl2100 = PROFILE_MIA,     -- Mia (if present as GO name)
    pl3000 = PROFILE_CLANCY,
    pl3100 = PROFILE_CLANCY,
    pl3400 = PROFILE_ZOE,
}

local ALIAS_TO_PROFILE = {
    default = PROFILE_DEFAULT,
    ethan = PROFILE_DEFAULT,
    winters = PROFILE_DEFAULT,
    chris = PROFILE_CHRIS,
    redfield = PROFILE_CHRIS,
    mia = PROFILE_MIA,
    clancy = PROFILE_CLANCY,
    jarvis = PROFILE_CLANCY,
    zoe = PROFILE_ZOE,
}

function CHAR.extract_pl_id(name)
    if type(name) ~= "string" then return nil end
    name = name:lower()
    return name:match("(pl%d%d%d%d)")
end

function CHAR.map_pl_id_to_profile(pl_id)
    if type(pl_id) ~= "string" then return nil end
    return PL_MAP[pl_id:lower()]
end

function CHAR.get_default_profile_key()
    return PROFILE_DEFAULT
end

function CHAR.is_known_profile_key(key)
    if type(key) ~= "string" then return false end
    for _, known in ipairs(CHAR.ALL_PROFILE_KEYS) do
        if known == key then return true end
    end
    return false
end

function CHAR.normalize_profile_name(raw)
    if raw == nil then
        return CHAR.get_default_profile_key()
    end
    local name = tostring(raw):lower()
    if ALIAS_TO_PROFILE[name] then
        return ALIAS_TO_PROFILE[name]
    end
    for alias, profile in pairs(ALIAS_TO_PROFILE) do
        if name:find(alias, 1, true) then
            return profile
        end
    end
    local pl_id = CHAR.extract_pl_id(name)
    if pl_id then
        local mapped = CHAR.map_pl_id_to_profile(pl_id)
        if mapped then return mapped end
    end
    if CHAR.is_known_profile_key(name) then
        return name
    end
    return CHAR.get_default_profile_key()
end

function CHAR.profile_key_from_name(name)
    return CHAR.normalize_profile_name(name)
end

function CHAR.display_name(key)
    key = CHAR.normalize_profile_name(key)
    return CHAR.DISPLAY_NAME[key] or key
end

local function player_go_name(player)
    if player == nil then return "" end
    local go_name = ""
    pcall(function() go_name = player:call("get_Name") or "" end)
    if go_name ~= "" then return go_name end
    -- Sometimes re8vr.player is a component; climb to GameObject.
    pcall(function()
        local go = player:call("get_GameObject")
        if go then go_name = go:call("get_Name") or "" end
    end)
    return go_name or ""
end

function CHAR.get_active_profile_key(player)
    local override = rawget(_G, "__vr_active_char")
    if override ~= nil then
        return CHAR.normalize_profile_name(override)
    end
    if player == nil and type(re8vr) == "table" then
        player = re8vr.player
    end
    local go_name = player_go_name(player)
    if go_name ~= "" then
        return CHAR.normalize_profile_name(go_name)
    end
    return CHAR.get_default_profile_key()
end

_RE7CharacterLib = CHAR
_G.__vr_re7_character = CHAR

return CHAR
