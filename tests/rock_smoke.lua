-- Smoke test for the installed WinTray binary rock.
-- Expects LUA_PATH and LUA_CPATH to be set to the rock's install directories.
-- Does NOT modify package.path or package.cpath.

local app = require("wintray.app")

-- Create app with typed system icon and menu.
local a = assert(app.new{
    tooltip = "binary rock smoke test",
    icon = {system = "information"},
    menu = {
        {label = "Hello", action = function(self) end},
        {separator = true},
        {label = "Quit", action = function(self) self:quit() end},
    },
})
print("ok - app.new with typed system icon and menu")

-- Nonblocking step.
local ok_step, step_err = a:step(0)
assert(ok_step, "step(0) failed: " .. tostring(step_err))
print("ok - nonblocking step(0)")

-- Setters.
assert(a:set_tooltip("updated tooltip"), "set_tooltip failed")
assert(a:set_visible(false), "set_visible(false) failed")
assert(a:set_visible(true), "set_visible(true) failed")
assert(a:set_icon({system = "warning"}), "set_icon failed")
print("ok - setters")

-- Notification.
assert(a:notify("Smoke", "Test"), "notify failed")
print("ok - notify")

-- Quit and close (idempotent).
a:quit()
assert(a:is_quit(), "is_quit should be true after quit()")
assert(a:close(), "close failed")
assert(a:close(), "second close should be idempotent")
print("ok - quit and close (idempotent)")

_G.__rock_smoke_ok = true
print("rock_smoke.lua: PASS")
