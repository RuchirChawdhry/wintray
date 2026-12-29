-- wintray.lua: ABI loader for the WinTray fat binary rock.
-- Loads the correct native DLL based on the Lua runtime version.
-- Supports LuaJIT (5.1), PUC Lua 5.4, and PUC Lua 5.5.
-- Lua 5.2 and 5.3 are rejected by the runtime guard.
local abi = jit and "corejit"
     or ({["Lua 5.4"] = "core54", ["Lua 5.5"] = "core55"})[_VERSION]
assert(abi, "unsupported Lua runtime (need LuaJIT/5.1, 5.4 or 5.5)")
local module = "wintray/" .. abi
for template in package.cpath:gmatch("[^;]+") do
  local path = template:gsub("%?", module)
  local f = io.open(path, "rb")
  if f then
    f:close()
    return assert(package.loadlib(path, "luaopen_wintray"))()
  end
end
error("WinTray native binary missing for ABI '" .. abi .. "'")
