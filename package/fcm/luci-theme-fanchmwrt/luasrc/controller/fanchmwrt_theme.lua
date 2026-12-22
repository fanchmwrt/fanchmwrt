module("luci.controller.fanchmwrt_theme", package.seeall)

local http = require "luci.http"
local json = require "luci.jsonc"
local nixio = require "nixio"
local fs = require "nixio.fs"
local config = "fanchmwrt"
local base = "/fwx_data"
local theme_dir = base .. "/fanchmwrt"
local directory = theme_dir .. "/wallpapers"
local limit = 10 * 1024 * 1024
local reserve = 1024 * 1024
local types = { jpg = "image/jpeg", jpeg = "image/jpeg", png = "image/png",
                webp = "image/webp", avif = "image/avif" }

function index()
    entry({"admin", "fanchmwrt_theme", "prefs"}, call("prefs"), nil).leaf = true
    entry({"admin", "fanchmwrt_theme", "prefs_save"}, post("prefs_save"), nil).leaf = true
    -- The login page has no session. Only the currently configured image is public.
    entry({"fanchmwrt_login", "background"}, call("background"), nil).leaf = true
end

local function allowed(permission)
    local sid = require("luci.dispatcher").context.authsession
    if not sid then return false end
    local result = require("luci.util").ubus("session", "access", {
        ubus_rpc_session = sid, scope = "uci", object = config, ["function"] = permission
    })
    return result and result.access
end

local function respond(reason, data)
    http.prepare_content("application/json")
    http.header("Cache-Control", "no-store")
    http.write(json.stringify({ code = reason and 1 or 0, reason = reason, data = data }))
end

local function folder(create)
    local parent = "/"
    for _, path in ipairs({ base, theme_dir, directory }) do
        if create and not fs.lstat(path) then fs.mkdir(path) end
        local stat = fs.lstat(path)
        if not stat or stat.type ~= "dir" then return false, parent end
        parent = path
    end
    return true, directory
end

local function picture(name)
    local ext = type(name) == "string" and name:match("^login_bg_%d+%.(%a+)$")
    if not types[ext] or not folder(false) then return end
    local path = directory .. "/" .. name
    local stat = fs.lstat(path)
    if stat and stat.type == "reg" and stat.size > 0 and stat.size <= limit then
        return path, ext, stat.size
    end
end

local function matches(bytes, ext)
    if ext == "jpg" or ext == "jpeg" then return bytes:sub(1, 3) == "\255\216\255" end
    if ext == "png" then return bytes:sub(1, 8) == "\137PNG\r\n\26\n" end
    if ext == "webp" then return bytes:sub(1, 4) == "RIFF" and bytes:sub(9, 12) == "WEBP" end
    if ext == "avif" and bytes:sub(5, 8) == "ftyp" then
        for i = 9, #bytes - 3, 4 do
            local brand = bytes:sub(i, i + 3)
            if brand == "avif" or brand == "avis" then return true end
        end
    end
    return false
end

function background()
    local method = http.getenv("REQUEST_METHOD")
    if method ~= "GET" and method ~= "HEAD" then return http.status(405, "Method Not Allowed") end
    local section = require("luci.util").ubus("uci", "get", { config = config, section = "login" })
    local path, ext = picture(section and section.values and section.values.wallpaper)
    local fd = path and nixio.open(path, "r")
    local chunk = fd and fd:read(8192)
    if not chunk or not matches(chunk, ext) then
        if fd then fd:close() end
        return http.status(404, "Not Found")
    end
    http.header("Cache-Control", "no-store")
    http.header("X-Content-Type-Options", "nosniff")
    http.prepare_content(types[ext])
    if method == "GET" then
        while chunk and #chunk > 0 do
            http.write(chunk)
            chunk = fd:read(8192)
        end
    end
    fd:close()
end

local function color(value)
    return type(value) == "string" and value:match("^#%x%x%x%x%x%x$") or nil
end

local function number(value, max)
    local n = tonumber(value)
    if n and n >= 0 and n <= max then return tostring(n) end
end

local function login_title(value)
    if type(value) ~= "string" or #value > 64 or value:find("%c") then return "" end
    -- Count UTF-8 code points, not bytes, to match the editor's 16-character limit.
    local _, count = value:gsub("[^\128-\191]", "")
    if count > 16 then return "" end
    return value:match("^%s*(.-)%s*$")
end

local function normalize(values)
    return {
        title = login_title(values.title),
        background_color = color(values.background_color) or "",
        text_color = color(values.text_color) or "",
        input_color = color(values.input_color) or "",
        input_text_color = color(values.input_text_color) or "",
        button_color = color(values.button_color) or "",
        button_text_color = color(values.button_text_color) or "",
        opacity = number(values.opacity, 100) or "",
        input_opacity = number(values.input_opacity, 100) or "",
        blur = number(values.blur, 30) or ""
    }
end

local function storage(path)
    local stat = fs.statvfs(path)
    if not stat or not stat.blocks or stat.blocks <= 0 or not stat.bavail then return end
    local block = (stat.frsize or 0) > 0 and stat.frsize or stat.bsize
    if not block or block <= 0 then return end
    return {
        total = stat.blocks * block,
        used = (stat.blocks - (stat.bfree or stat.bavail)) * block,
        available = math.max(0, stat.bavail) * block
    }, block
end

function prefs()
    if not allowed("read") or not allowed("write") then return respond("permission") end
    local values = require("luci.model.uci").cursor():get_all(config, "login")
    if not values then return respond("config") end
    local data = normalize(values)
    local path, _, size = picture(values.wallpaper)
    data.wallpaper = path and values.wallpaper or ""
    -- When the directory does not exist yet, report its nearest existing parent's volume.
    local _, volume = folder(false)
    data.storage = storage(volume) or {}
    data.storage.path = path or (directory .. "/")
    data.storage.image_size = size
    respond(nil, data)
end

local function enough_space(size)
    local usage, block = storage(directory)
    return usage and usage.available >= reserve + math.ceil(size / block) * block
end

-- Stream the multipart file to the same filesystem as its final destination.
local function upload(old)
    local size = tonumber(http.formvalue("size"))
    local ext = http.formvalue("ext")
    if not size or size < 1 or size > limit or size % 1 ~= 0 then return nil, "size" end
    if not types[ext] then return nil, "format" end
    if not folder(true) then return nil, "storage" end
    if not enough_space(size) then return nil, "space" end

    local sec, usec = os.time(), 0
    if nixio.gettimeofday then sec, usec = nixio.gettimeofday() end
    local stamp = math.floor(sec * 1000 + (usec or 0) / 1000)
    local name = string.format("login_bg_%.0f.%s", stamp, ext)
    if name == old or fs.lstat(directory .. "/" .. name) then
        name = string.format("login_bg_%.0f.%s", stamp + 1, ext)
    end
    local target = directory .. "/" .. name
    if name == old or fs.lstat(target) then return nil, "storage" end
    local temp = target .. ".part"
    local fd = nixio.open(temp, nixio.open_flags("creat", "excl", "wronly"), "600")
    if not fd then return nil, "storage" end

    local written, header, finished, failure = 0, "", false, nil
    local ok = pcall(function()
        http.setfilehandler(function(meta, chunk, eof)
            if failure then return end
            if finished or not meta or meta.name ~= "file" then failure = "format"; return end
            if chunk and #chunk > 0 then
                written = written + #chunk
                if written > size then failure = "size"; return end
                if #header < 64 then header = header .. chunk:sub(1, 64 - #header) end
                if fd:write(chunk) ~= #chunk then failure = "storage"; return end
            end
            if eof then finished = true end
        end)
        if not finished or written ~= size then failure = failure or "size" end
        if not failure and not matches(header, ext) then failure = "format" end
        if not failure and not fd:sync() then failure = "storage" end
    end)
    local closed = fd:close()
    if not ok or not closed then failure = "storage" end
    if not failure and not enough_space(0) then failure = "space" end
    if failure or not fs.rename(temp, target) then
        fs.unlink(temp)
        return nil, failure or "storage"
    end
    return name
end

local function save(uci, data, action)
    local old = uci:get_all(config, "login")
    if not old then return "config" end
    local previous = picture(old.wallpaper)
    if action == "replace" then
        local name, err = upload(old.wallpaper)
        if not name then return err end
        data.wallpaper = name
    elseif action == "remove" then
        data.wallpaper = ""
    elseif action ~= "keep" then
        return "invalid"
    end

    local ok, saved = pcall(function()
        local changed = false
        for key, value in pairs(data) do
            if (old[key] or "") ~= value then
                if value == "" then
                    if not uci:delete(config, "login", key) then return false end
                elseif not uci:set(config, "login", key, value) then
                    return false
                end
                changed = true
            end
        end
        return not changed or uci:commit(config)
    end)
    if not ok or not saved then
        if action == "replace" then fs.unlink(directory .. "/" .. data.wallpaper) end
        uci:revert(config)
        return "config"
    end
    if action ~= "keep" and previous then fs.unlink(previous) end
end

function prefs_save()
    if not allowed("write") then return respond("permission") end
    if (tonumber(http.getenv("CONTENT_LENGTH")) or 0) > limit + 16384 then return respond("size") end
    local data = normalize(http.formvalue())
    -- Preserve newer fields when saving from an older cached dialog.
    for key, value in pairs(data) do
        local submitted = http.formvalue(key)
        if submitted == nil then
            data[key] = nil
        elseif value ~= submitted then
            return respond("invalid")
        end
    end
    local action = http.formvalue("action")
    local lock = nixio.open("/var/lock/fanchmwrt-theme.lock", "w", "600")
    if not lock or not lock:lock("tlock") then
        if lock then lock:close() end
        return respond("busy")
    end
    local ok, err = pcall(save, require("luci.model.uci").cursor(), data, action)
    lock:close()
    if not ok then return respond("config") end
    respond(err)
end
