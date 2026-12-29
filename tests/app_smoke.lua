-- Shared smoke test for wintray.app using the REAL native module.
-- Used by standalone interpreter, embedded C host, and .NET probe.
--
-- Exercises the wintray.app ergonomic layer end-to-end:
--   app.new with typed system icon + menu
--   nonblocking step(0)
--   setters (set_tooltip, set_visible, set_icon, notify)
--   quit / close (idempotent)
--
-- Sets _G.__wintray_app_smoke_ok = true on completion so the host
-- can verify the Lua state remains usable afterwards.

-- Resolve the lua/ directory relative to this script's location so
-- require("wintray.app") works regardless of the working directory.
local script_path = debug.getinfo(1, "S").source
if script_path:sub(1, 1) == "@" then
    script_path = script_path:sub(2)
end
local script_dir = script_path:match("^(.*)[\\/]") or "."
local lua_dir = script_dir .. "/../lua"
package.path = lua_dir .. "/?.lua;" .. lua_dir .. "/?/init.lua;" .. package.path

-- Optional module directory argument (for standalone interpreter).
local module_dir = arg and arg[1]
if module_dir then
    package.cpath = module_dir .. "/?.dll;" .. package.cpath
end

local app = require("wintray.app")

-- Create app with typed system icon and menu.
local a = assert(app.new{
    tooltip = "wintray.app smoke test",
    icon = {system = "information"},
    menu = {
        {label = "Hello", action = function(self) end},
        {separator = true},
        {label = "Quit", action = function(self) self:quit() end},
    },
})
print("ok - app.new with typed system icon and menu")

-- Nonblocking step: no events expected, should return true.
local ok_step, step_err = a:step(0)
assert(ok_step, "step(0) failed: " .. tostring(step_err))
print("ok - nonblocking step(0)")

-- Setters delegate to the native tray.
assert(a:set_tooltip("updated tooltip"), "set_tooltip failed")
assert(a:set_visible(false), "set_visible(false) failed")
assert(a:set_visible(true), "set_visible(true) failed")
assert(a:set_icon({system = "warning"}), "set_icon failed")
print("ok - setters (set_tooltip, set_visible, set_icon)")

-- Notification.
assert(a:notify("Smoke", "Test"), "notify failed")
print("ok - notify")

-- Quit and close (idempotent).
a:quit()
assert(a:is_quit(), "is_quit should be true after quit()")
assert(a:close(), "close failed")
assert(a:close(), "second close should be idempotent")
print("ok - quit and close (idempotent)")

-- Marker for host verification.
_G.__wintray_app_smoke_ok = true
print("app_smoke.lua: PASS")
