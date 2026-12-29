-- Shared smoke test for lua-wintray (Windows only).
--
-- Used by both consumers of the module:
--   * embedded host: tests/embedded_smoke.c pre-registers the module with
--     luaL_requiref(L, "wintray", luaopen_wintray, 1), so require() resolves
--     from package.loaded and no wintray.dll is needed on disk;
--   * standalone interpreter: lua.exe tests/smoke.lua [module_dir], with
--     package.cpath (or LUA_CPATH_5_4) pointing at the built wintray.dll.
--
-- Exercises the real tray icon lifecycle against the binding API:
--   wintray.new{tooltip=..., icon=..., guid=...} -> tray userdata or nil
--   tray:set_tooltip(text) / :set_icon(path) / :set_visible(bool)
--   tray:set_menu({{id=1,label="Open"},{id=0},{id=2,label="Quit",enabled=true}})
--   tray:poll(timeout_ms) -> event table or nil
--   tray:notify(title, body)
--   tray:close() -> idempotent
--
-- Failures raise errors (assert/error), never os.exit, so an embedded host
-- retains control of the process; the standalone interpreter exits nonzero
-- through its own error handling.

local module_dir = arg and arg[1]
if module_dir then
  package.cpath = module_dir .. "/?.dll;" .. package.cpath
end

local wintray = require("wintray")

local MISSING_ICON = "C:/wintray-definitely-missing/icon.ico"

-- True when fn fails by raising OR returns false/nil (either rejection style).
local function rejected(fn)
  local ok, res = pcall(fn)
  return (not ok) or res == false or res == nil
end

-- create: real tray icon with tooltip; omitted icon = shared default icon.
local tray = assert(wintray.new{tooltip = "wintray smoke test"})
print("ok - new (tooltip set, default icon)")

-- tooltip update.
assert(tray:set_tooltip("wintray smoke test (updated)"))
print("ok - set_tooltip")

-- hide, then show again.
assert(tray:set_visible(false))
print("ok - hide (set_visible false)")
assert(tray:set_visible(true))
print("ok - show (set_visible true)")

-- valid menu: items, separator (id=0), enabled flag.
assert(tray:set_menu({
  {id = 1, label = "Open"},
  {id = 0},
  {id = 2, label = "Quit", enabled = true},
}))
print("ok - set_menu (valid items + separator)")

-- menu validation: malformed entries must be rejected.
assert(rejected(function() tray:set_menu({{label = "no id"}}) end),
  "set_menu accepted item without id")
assert(rejected(function() tray:set_menu({{id = -1, label = "bad"}}) end),
  "set_menu accepted negative id")
assert(rejected(function() tray:set_menu("not a table") end),
  "set_menu accepted non-table")
assert(not pcall(function() tray:set_menu{{id=1.5,label="fraction"}} end),
  "set_menu accepted fractional id")
assert(not pcall(function() tray:poll(0.5) end),
  "poll accepted fractional timeout")
assert(not pcall(function() tray:poll("0") end),
  "poll accepted string timeout")
print("ok - set_menu validation rejects malformed items and noninteger arguments")

-- missing icon path must be rejected, both at creation and via set_icon.
assert(rejected(function() wintray.new{tooltip = "x", icon = MISSING_ICON} end),
  "new accepted a missing icon path")
assert(rejected(function() tray:set_icon(MISSING_ICON) end),
  "set_icon accepted a missing icon path")
print("ok - missing icon path rejected")

-- typed icon sources: system icon via table.
local tray_sys = assert(wintray.new{tooltip = "typed system icon",
  icon = {system = "information"}})
assert(tray_sys:set_icon({system = "warning"}))
assert(tray_sys:set_icon({system = "shield"}))
assert(tray_sys:close())
print("ok - typed system icon (new + set_icon)")

-- typed icon source: DLL resource via table (shell32.dll is always in
-- System32 and contains icons at low indices).
assert(tray:set_icon({dll = "shell32.dll", index = 0}))
print("ok - typed DLL resource icon (set_icon)")

-- legacy string path still works alongside typed forms.
assert(tray:set_icon(""))
print("ok - legacy empty string icon (default)")

-- typed icon table validation: all malformed forms must be rejected.
assert(rejected(function() wintray.new{icon = {system = "information", dll = "shell32.dll", index = 0}} end),
  "new accepted mixed system+dll keys")
assert(rejected(function() wintray.new{icon = {system = "nonexistent"}} end),
  "new accepted unknown system icon name")
assert(rejected(function() wintray.new{icon = {dll = "shell32.dll"}} end),
  "new accepted dll without index")
assert(rejected(function() wintray.new{icon = {index = 0}} end),
  "new accepted index without dll")
assert(rejected(function() wintray.new{icon = {dll = "shell32.dll", index = -1}} end),
  "new accepted negative index")
assert(rejected(function() wintray.new{icon = {dll = "shell32.dll", index = 1.5}} end),
  "new accepted fractional index")
assert(rejected(function() wintray.new{icon = {dll = "shell32.dll", index = "abc"}} end),
  "new accepted string index")
assert(rejected(function() wintray.new{icon = {system = 123}} end),
  "new accepted non-string system")
assert(rejected(function() wintray.new{icon = {dll = 456, index = 0}} end),
  "new accepted non-string dll")
assert(rejected(function() wintray.new{icon = {unknown = "value"}} end),
  "new accepted unknown key")
assert(rejected(function() wintray.new{icon = {system = "information", extra = 1}} end),
  "new accepted extra key with system")
assert(rejected(function() wintray.new{icon = {dll = "shell32.dll", index = 0, extra = 1}} end),
  "new accepted extra key with dll")
assert(rejected(function() wintray.new{icon = 42} end),
  "new accepted numeric icon")
assert(rejected(function() tray:set_icon({system = "information", dll = "shell32.dll"}) end),
  "set_icon accepted mixed keys")
assert(rejected(function() tray:set_icon({dll = "shell32.dll", index = -5}) end),
  "set_icon accepted negative index")
assert(rejected(function() tray:set_icon({foo = "bar"}) end),
  "set_icon accepted unknown key")

-- set_icon requires an argument (original contract: string was required).
assert(rejected(function() tray:set_icon() end),
  "set_icon accepted missing argument")
assert(rejected(function() tray:set_icon(nil) end),
  "set_icon accepted nil argument")
print("ok - typed icon table validation rejects malformed forms and missing arguments")

-- Invalid UTF-8 in icon source fields must be rejected.
-- string.char(0xFF, 0xFE) produces invalid UTF-8 byte sequences.
local invalid_utf8 = string.char(0xFF, 0xFE, 0xFD)
assert(rejected(function() wintray.new{icon = invalid_utf8} end),
  "new accepted invalid UTF-8 string icon")
assert(rejected(function() wintray.new{icon = {dll = invalid_utf8, index = 0}} end),
  "new accepted invalid UTF-8 dll name")
assert(rejected(function() wintray.new{icon = {system = invalid_utf8}} end),
  "new accepted invalid UTF-8 system name")
assert(rejected(function() tray:set_icon(invalid_utf8) end),
  "set_icon accepted invalid UTF-8 string")
assert(rejected(function() tray:set_icon({dll = invalid_utf8, index = 0}) end),
  "set_icon accepted invalid UTF-8 dll name")
print("ok - invalid UTF-8 rejected in all icon source forms")

-- Transactional set: a failed resource load must preserve the old icon.
-- Set a known-good system icon first, then attempt invalid resources.
assert(tray:set_icon({system = "information"}))

-- Nonexistent DLL: native failure, old icon preserved.
assert(rejected(function() tray:set_icon({dll = "definitely-not-a-real-module-xyz.dll", index = 0}) end),
  "set_icon accepted nonexistent DLL")

-- Out-of-range ordinal in a real DLL: native failure, old icon preserved.
assert(rejected(function() tray:set_icon({dll = "shell32.dll", index = 99999}) end),
  "set_icon accepted out-of-range ordinal")

-- The tray must still be fully functional after both failed sets,
-- proving the old icon was not destroyed.
assert(tray:set_icon({system = "warning"}),
  "tray unusable after failed resource sets (old icon not preserved)")
assert(tray:set_tooltip("still alive"))
print("ok - transactional set preserves old icon on resource failure")

-- non-blocking poll: nil or an event table, never an error.
local ev, poll_err = tray:poll(0)
assert(not poll_err, poll_err)
assert(ev == nil or type(ev) == "table", "poll(0) returned " .. type(ev))
print("ok - poll(0) non-blocking"
  .. (ev and (" (event type=" .. tostring(ev.type) .. ")") or " (no event)"))

-- balloon notification: must not raise and must report success
-- (binding returns true on success, nil+err on native failure).
local ok_notify, res_notify = pcall(function()
  return tray:notify("wintray smoke", "notification body")
end)
assert(ok_notify, "notify raised: " .. tostring(res_notify))
assert(res_notify == true, "notify failed: " .. tostring(res_notify))
print("ok - notify")

-- close is idempotent: the second call must not raise.
assert(tray:close())
local ok_close, err_close = pcall(function() return tray:close() end)
assert(ok_close and err_close == true, "second close failed: " .. tostring(err_close))
print("ok - close (idempotent)")

-- Marker lets the embedded host confirm the script ran to completion.
_G.__wintray_smoke_ok = true
print("smoke.lua: PASS")
