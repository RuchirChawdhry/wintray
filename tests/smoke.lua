-- Shared smoke test for lua-wintray (Windows only).
--
-- Used by both consumers of the module:
--   * embedded host: tests/embedded_smoke.c pre-registers the module with
--     luaL_requiref(L, "wintray", luaopen_wintray, 1), so require() resolves
--     from package.loaded and no wintray.dll is needed on disk;
--   * standalone interpreter: lua.exe tests/smoke.lua [module_dir], with
--     package.cpath (or LUA_CPATH_5_4) pointing at the built wintray.dll.
--
-- Exercises the real tray icon lifecycle: create, tooltip update, hide/show,
-- non-blocking poll(0), close. Exits nonzero on the first failure.
-- Expected binding surface (must match src/wintray_lua.c):
--   wintray.create(tooltip, icon_path, guid) -> tray object or nil
--   wintray.set_tooltip(tray, text)          -> boolean
--   wintray.set_visible(tray, boolean)       -> boolean (false = hide)
--   wintray.poll(tray, timeout_ms)           -> event table or nil
--   wintray.destroy(tray)                    -> close/destroy the icon

local module_dir = arg and arg[1]
if module_dir then
  package.cpath = module_dir .. "/?.dll;" .. package.cpath
end

local function fail(msg)
  io.stderr:write("smoke.lua: FAIL - " .. msg .. "\n")
  os.exit(1)
end

local ok, wintray = pcall(require, "wintray")
if not ok then
  fail("require('wintray'): " .. tostring(wintray))
end

-- create: real tray icon with tooltip; nil icon_path = shared default icon.
local tray = wintray.create("wintray smoke test", nil, nil)
if not tray then
  local err = wintray.last_error and wintray.last_error() or "unknown error"
  fail("create: " .. tostring(err))
end
print("ok - create (tooltip set, default icon)")

-- tooltip update.
if not wintray.set_tooltip(tray, "wintray smoke test (updated)") then
  fail("set_tooltip")
end
print("ok - set_tooltip")

-- hide, then show again.
if not wintray.set_visible(tray, false) then
  fail("set_visible(false)")
end
print("ok - hide (set_visible false)")
if not wintray.set_visible(tray, true) then
  fail("set_visible(true)")
end
print("ok - show (set_visible true)")

-- non-blocking poll: nil or an event table, never an error.
local ev = wintray.poll(tray, 0)
if ev ~= nil and type(ev) ~= "table" then
  fail("poll(0) returned " .. type(ev))
end
print("ok - poll(0) non-blocking"
  .. (ev and (" (event type=" .. tostring(ev.type) .. ")") or " (no event)"))

-- close: destroy icon/window handles; the host keeps running.
wintray.destroy(tray)
print("ok - close (destroy)")

-- Marker lets the embedded host confirm the script ran to completion.
_G.__wintray_smoke_ok = true
print("smoke.lua: PASS")
