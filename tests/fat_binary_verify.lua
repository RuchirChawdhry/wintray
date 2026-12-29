-- Fat binary verification test.
-- Runs from a fresh location (NOT the repo) with isolated LUA_PATH/LUA_CPATH.
-- Does NOT prepend any repository lua/ path — relies solely on the
-- isolated environment variables set by verify-fat-binary.ps1.
--
-- Tests:
--   1. require("wintray") — native module loads
--   2. Typed icon sources (system, dll) via wintray.new/set_icon
--   3. require("wintray.app") — pure-Lua ergonomic layer (if packaged)
--   4. Mailslot API (open/send/poll/close)
--
-- Sets _G.__fat_binary_verify_ok = true on full success.
-- Sets _G.__fat_binary_app_ok = true when wintray.app loads successfully.

local results = {}

-- --- 1. Native module ---
local ok_native, native_or_err = pcall(require, "wintray")
if not ok_native then
    error("FAIL: cannot require('wintray'): " .. tostring(native_or_err))
end
local wintray = native_or_err
results.native = true
print("ok - require('wintray')")

-- --- 2. Typed icon sources ---
local ok_typed, typed_err = pcall(function()
    local tray = assert(wintray.new{tooltip = "fat binary verify"})
    assert(tray:set_icon({system = "information"}))
    assert(tray:set_icon({system = "warning"}))
    assert(tray:set_icon({dll = "shell32.dll", index = 0}))
    assert(tray:set_visible(false))
    assert(tray:set_visible(true))
    assert(tray:close())
end)
if not ok_typed then
    error("FAIL: typed icon test: " .. tostring(typed_err))
end
results.typed_icons = true
print("ok - typed icon sources (system + dll)")

-- --- 3. wintray.app pure-Lua layer ---
local ok_app, app_or_err = pcall(require, "wintray.app")
if ok_app then
    local app = app_or_err
    local ok_app_run, app_run_err = pcall(function()
        local a = assert(app.new{
            tooltip = "fat binary app verify",
            icon = {system = "information"},
            menu = {
                {label = "Hello", action = function(self) end},
                {separator = true},
                {label = "Quit", action = function(self) self:quit() end},
            },
        })
        assert(a:step(0))
        assert(a:set_tooltip("updated"))
        assert(a:set_visible(false))
        assert(a:set_visible(true))
        assert(a:notify("Test", "Body"))
        a:quit()
        assert(a:is_quit())
        assert(a:close())
        assert(a:close())
    end)
    if not ok_app_run then
        error("FAIL: wintray.app runtime test: " .. tostring(app_run_err))
    end
    _G.__fat_binary_app_ok = true
    results.app = true
    print("ok - require('wintray.app') + app lifecycle")
else
    print("warn - require('wintray.app') not available: " .. tostring(app_or_err))
    results.app = false
end

-- --- 4. Mailslot API ---
local ok_mailslot, mailslot_err = pcall(function()
    local slot = wintray.mailslot
    local name = "fatbin-" .. tostring(os.time()) .. "-" .. tostring(math.random(100000, 999999))
    local inbox = assert(slot.open(name, 64))
    assert(inbox:poll() == nil, "expected empty queue")
    assert(slot.send(name, "hello"))
    assert(inbox:poll() == "hello", "message mismatch")
    assert(inbox:poll() == nil, "queue not empty")
    assert(inbox:close())
    assert(inbox:close())
end)
if not ok_mailslot then
    error("FAIL: mailslot test: " .. tostring(mailslot_err))
end
results.mailslot = true
print("ok - mailslot API")

-- --- Summary ---
_G.__fat_binary_verify_ok = true
print("fat_binary_verify.lua: PASS")
print("  native: " .. tostring(results.native))
print("  typed_icons: " .. tostring(results.typed_icons))
print("  app: " .. tostring(results.app))
print("  mailslot: " .. tostring(results.mailslot))
