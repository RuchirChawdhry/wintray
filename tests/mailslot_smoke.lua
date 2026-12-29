-- A real mailslot smoke test: same-process API, plus independent sender.
local slot = require("wintray").mailslot
if arg and arg[1] == "--send" then
  assert(slot.send(arg[2], "child\0payload"))
  assert(slot.send(arg[2], "second"))
  return
end

local function reject(fn)
  local ok, result = pcall(fn)
  return not ok or not result
end
local name = "smoke-" .. tostring(os.time()) .. "-" .. tostring(math.random(100000,999999))
local inbox = assert(slot.open(name, 64))
local message, err = inbox:poll()
assert(message == nil and err == nil, err)
assert(reject(function() slot.open(name) end), "duplicate slot accepted")
assert(slot.send(name, "first\0bytes"))
assert(slot.send(name, "second"))
assert(inbox:poll() == "first\0bytes", "binary payload or FIFO failed")
assert(inbox:poll() == "second", "second message missing")
assert(inbox:poll() == nil, "queue not empty")
assert(reject(function() slot.send(name, string.rep("x", 65)) end), "oversized message accepted")
for _, invalid in ipairs({"", "..", "a/b", "a\\b", "\\\\.\\mailslot\\x", "a\0b", string.rep("x",81)}) do
  assert(not pcall(slot.open, invalid), "unsafe name accepted")
  assert(not pcall(slot.send, invalid, "x"), "unsafe target accepted")
end
assert(not pcall(slot.open, name .. "-fraction", 1.5))
assert(not pcall(slot.open, name .. "-oversized", 65537))
assert(not pcall(slot.send, name, 123))
assert(not pcall(slot.send, name, ""))

-- Receiver is already waiting before spawning a separate Lua process.
-- The exe and script are supplied by CTest/LuaRocks validation, not IPC input.
if arg and arg[1] then
  local command = '""' .. arg[1] .. '" "' .. arg[0] .. '" --send "' .. name .. '""'
  local ok, why, code = os.execute(command)
  assert(ok == true or ok == 0, tostring(why) .. ": " .. tostring(code))
  assert(inbox:poll() == "child\0payload", "cross-process payload missing")
  assert(inbox:poll() == "second", "cross-process FIFO failed")
  assert(inbox:poll() == nil, "cross-process queue not empty")
  print("ok - independent process sent two binary-safe FIFO messages")
end
assert(inbox:close())
assert(inbox:close())
assert(not pcall(function() inbox:poll() end))
local sent, send_err = slot.send(name, "no receiver")
assert(sent == nil and type(send_err) == "string", "closed slot accepted send")
local again = assert(slot.open(name))
again = nil
collectgarbage("collect")
collectgarbage("collect")
assert(assert(slot.open(name)):close(), "GC did not release receiver")
print("mailslot_smoke.lua: PASS")
