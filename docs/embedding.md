# Embedding lua-wintray

lua-wintray is a Windows notification-area (system tray) module built with the standard Lua C API. The default build targets PUC Lua 5.4.9; Lua 5.5.1 and LuaJIT 2.1 x64 modules also pass the standalone and embedded lifecycle tests. Each needs its own matched ABI build.
The native core (`src/wintray_core.c`) and Lua binding (`src/wintray_lua.c`)
implement the contract in `src/wintray_core.h`. This document describes how a
host program or standalone interpreter consumes the module.

## Consumption models

| Model | Artifact | Registration | Lua runtime |
| --- | --- | --- | --- |
| Dynamic module | `wintray.dll` | `require("wintray")` via `package.cpath` | links the same `lua54.dll` as the interpreter |
| Static / embedded host | linked into the host exe | `luaL_requiref(L, "wintray", luaopen_wintray, 1)` | host's `lua_State`; links `lua54.dll` or static Lua |

In both models the module contains **no Lua runtime of its own**. It operates
only on the `lua_State` supplied by the host/interpreter. Do not bundle a
private copy of Lua into `wintray.dll`.

With `luaL_requiref(..., glb=1)` on Lua 5.4/5.5, or explicit registration in `package.loaded` and `_G` on LuaJIT, the module is published in `package.loaded`
(and as a global), so the same Lua code — including `tests/smoke.lua` — works
unchanged in both models via `require("wintray")`.

The pure-Lua `wintray.app` layer (`lua/wintray/app.lua`) works in both models
without any native changes — it only calls the native `wintray` module.

## ABI, architecture and runtime matching

All of the following must match, or the process will crash or misbehave:

- **Architecture**: host exe, `wintray.dll` and `lua54.dll` must all be x64
  (or all x86). CMake defaults here to `-A x64`; keep interpreter, module and
  host on the same arch.
- **Lua version/ABI**: module and host must use the same ABI: Lua 5.4 (504), Lua 5.5 (505), or LuaJIT (501). The bundled default pins Lua 5.4.9.
- **C runtime**: match runtime configurations where practical; never pass CRT-owned allocations or FILE handles across incompatible runtime boundaries. WinTray keeps its native allocations inside its module.
- **One Lua runtime per process**: the dynamic module must link the *same*
  `lua54.dll` as the interpreter (same file on disk), not just the same
  version. Static hosts link one static Lua runtime into the exe.

## Message-pump requirements (embedded hosts)

From the contract in `src/wintray_core.h`:

- All wintray calls must be made on the **thread that created the tray
  icon**, and only that thread polls events. Close explicitly on that thread before closing or migrating the Lua state; finalization on a foreign thread cannot safely destroy the HWND.
- The host thread must run a **Win32 message loop**
  (`PeekMessage`/`GetMessage` + `TranslateMessage`/`DispatchMessage`) so the
  tray window receives its `WM_*` messages. `wt_poll()` drains its own event queue and dispatches messages addressed to its hidden tray HWND, not the host's unrelated windows. In an existing GUI host use non-blocking `poll(0)` or `step(0)` from the owning UI thread.
- `wt_poll(tray, 0)` is non-blocking; `wt_poll(tray, -1)` waits for the next
  event. Normal host message dispatch may also populate the queue.
- An embedded host must **not consume `WM_QUIT`** or other foreign HWND
  messages inside the poll path; `wt_destroy()` never quits or exits the
  host.
- Creating or destroying the icon must not steal focus or involve Explorer
  beyond the normal notification-area icon lifecycle.

`tests/embedded_smoke.c` demonstrates the required pattern: create state,
`luaL_requiref`, run the script, then keep dispatching messages on the same
thread after Lua teardown.

## Verified embedding matrix

| Host | Lua runtime | Build/load method | Status |
| --- | --- | --- | --- |
| Standalone interpreter | PUC Lua 5.4.9 x64 | CMake shared `lua54.dll` + `wintray.dll` | Confirmed |
| C host | Lua 5.4.9 | Statically linked WinTray, shared Lua DLL; `luaL_requiref` | Confirmed |
| C host | Lua 5.4.9 | Static WinTray and static Lua, `luaL_requiref` | Confirmed |
| C host | Lua 5.5.1 | Separate module against `lua55.dll` | Confirmed |
| C host | LuaJIT 2.1 | Separate module against `lua51.dll` | Confirmed |
| .NET 10 C# host | Lua 5.4.9 | `NativeLibrary` loads actual `lua54.dll`; host opens Lua state and requires matching `wintray.dll` | Confirmed (real Lua C exports) |

No claims about other .NET versions. A DLL compiled for one Lua ABI is not interchangeable with another ABI. The Windows x64 PUC Lua 5.4.9 build is the first verified target; separate x64 builds for PUC Lua 5.5.1 and LuaJIT 2.1 pass both standalone and embedded-host lifecycle tests.

## Expected Lua API surface

The binding (`src/wintray_lua.c`) exposes a `wintray.new` constructor and
tray userdata methods:

```lua
local wintray = require("wintray")
local tray = wintray.new{tooltip=..., icon=..., guid=...} -- tray or nil; icon/guid optional
tray:set_tooltip(text)   --> boolean
tray:set_icon(path)      --> boolean
tray:set_visible(bool)   --> boolean (false = hide)
tray:set_menu{{id=1,label="Open"},{id=0},{id=2,label="Quit",enabled=true}} --> boolean
tray:poll(timeout_ms)    --> event table {type=..., id=..., x=..., y=...} or nil
tray:notify(title, body)
tray:close()             --> idempotent; safe to call more than once
-- Native failures return nil, diagnostic; validation errors raise Lua errors.
```

The `wintray.app` layer (`lua/wintray/app.lua`) wraps this with a
higher-level API:

```lua
local app = require("wintray.app")
app.run{tooltip=..., icon=..., menu={{label="Quit", action=function(a) a:quit() end}}}
-- or manual control:
local a = app.new{tooltip=..., menu={...}}
while not a:is_quit() do
  a:step(100)  -- poll with 100ms timeout; step(0) is non-blocking
end
a:close()
```

Contract details the tests assert:

- Malformed menu entries (missing/negative `id`, non-table input) and missing
  icon paths must be rejected — by raising an error or returning false/nil.
- `tray:close()` is idempotent.
- `tray:poll(0)` must not consume host-owned HWND messages or `WM_QUIT`;
  `tests/embedded_smoke.c` verifies this with a host sentinel window and a
  posted `WM_QUIT`, then drains them explicitly.
- The module links `shell32`, `user32`, `ole32` and `gdi32` explicitly.

`tests/smoke.lua` asserts exactly this surface; if the binding differs, update
both together. Failures raise Lua errors rather than calling `os.exit`, so an
embedded host retains control of the process.

## Build and test

Requires MSVC BuildTools and a Windows SDK (both discovered automatically by
CMake), plus CMake >= 3.24 and Go Task.

```
task configure   # cmake -S . -B build -A x64 (fetches + hash-verifies Lua 5.4.9)
task build       # builds lua54.dll, lua54_static, lua.exe and (when present) wintray
task test        # ctest: smoke_syntax, embedded_smoke, smoke_standalone
```

Tests that need the native module are only registered once
`src/wintray_core.c` and `src/wintray_lua.c` exist; until then CMake prints a
warning and skips them rather than faking a pass. `smoke_syntax` always runs
and only checks that `tests/smoke.lua` compiles.

Options:

- `WINTRAY_HOST_STATIC_LUA=ON` — link embedded hosts against static Lua
  (`lua54_static`) instead of `lua54.dll`.
