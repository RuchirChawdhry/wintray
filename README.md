# WinTray

<p align="center"><img src="assets/icon.svg" alt="WinTray native Windows notification area icon" width="144"></p>

**Native Windows system tray icons, menus and notifications for Lua.** A small C extension wraps the supported Win32 tray API, and a Lua-facing userdata provides icon, tooltip, menu, notification and event handling. No GUI framework, LuaJIT FFI, or background Lua VM is required.

[Documentation](https://ruchirchawdhry.github.io/wintray/) · [API](wiki/API.md) · [Embedding guide](docs/embedding.md)

## Installation

The [published WinTray 0.01-1 rock](https://luarocks.org/modules/ruchir/wintray) targets Windows x64 with Lua 5.4. Install with LuaRocks and the matching Lua headers, import library and MSVC toolchain:

```powershell
luarocks install wintray
```

The development branch builds against **Lua 5.4.9, Lua 5.5.1 and LuaJIT 2.1**, each with its own native ABI. The existing 0.01 package is unchanged. See the [runtime test matrix](docs/validation.md) to build the development version against another runtime.

## Build and test on Windows 11

Requirements: MSVC Build Tools + Windows SDK, CMake 3.24+, and Go Task.

```powershell
task configure
task build
task test
```

The build pins and verifies Lua 5.4.9 from lua.org. The built 64-bit `wintray.dll` uses the same `lua54.dll` as the bundled test interpreter. For other runtimes, use the same local runtime-specific smoke test script CI runs.

## Quick start

```lua
local wintray = require("wintray")
local tray = assert(wintray.new{tooltip = "My Lua app"})
assert(tray:set_menu{
  {id = 1, label = "Hello"},
  {id = 0},
  {id = 2, label = "Quit"},
})

while true do
  local event, err = tray:poll(-1)
  if err then
    assert(tray:close())
    error(err)
  end
  if event and event.type == "menu" and event.id == 2 then break end
end

assert(tray:close())
```

Run the complete example from the repository root:

```powershell
$env:LUA_CPATH_5_4 = "$PWD/build/Release/?.dll;;"
./build/Release/lua.exe examples/tray.lua
```

The icon may appear under Windows' notification-area overflow caret. Right-click it to open the menu and choose Quit to remove the icon.

## API

| Method | Purpose |
|---|---|
| `wintray.new{tooltip, icon, guid}` | Create an icon; optional UTF-8 tooltip, icon source, stable app-owned GUID |
| `tray:set_tooltip(text)` | Update tooltip |
| `tray:set_icon(icon)` | Update icon; accepts a file path string or a typed table (see below); empty string selects default |
| `tray:set_visible(bool)` | Hide/show the tray icon |
| `tray:set_menu(items)` | Set native menu entries (positive IDs; 0 is separator; enabled/checked optional) |
| `tray:notify(title, body)` | Send a notification-area balloon through the shell, respecting quiet time |
| `tray:poll(timeout_ms)` | Receive the next queued event; 0 is non-blocking, -1 waits |
| `tray:close()` | Remove icon and release resources; safe to call twice on owner thread |

### Icon sources

`icon` in `wintray.new{...}` and the argument to `tray:set_icon(...)` accept:

| Form | Description |
|---|---|
| `"path/to/icon.ico"` | File path to an ICO file or DLL/EXE (legacy string form) |
| `""` or omitted/`nil` (in `new`) | Shared system default icon |
| `{system = "information"}` | Named system icon: `application`, `information`, `warning`, `error`, `question`, `shield` |
| `{dll = "shell32.dll", index = 0}` | Zero-based icon resource ordinal from a DLL/EXE. Bare names resolve strictly under System32; explicit paths (with `\` or `/`) are used as-is |

`set_icon` requires an argument (nil/missing is an error). On any failure the previous icon is preserved. LuaLS annotations: `types/wintray.d.lua`.

Native failures return `nil, error_message`; invalid arguments raise Lua errors. Events carry `type`, `id`, and anchor `x/y`. Event types include activate, context, double_click, menu, and taskbar_created. LuaLS annotations are in `types/wintray.d.lua`.

## Embedded Lua

The module does not create a separate Lua state, and it never enters Lua from a native window callback. A C/C++ host can link the native implementation and register `luaopen_wintray` via `luaL_requiref`; a .NET host can load the matching Lua DLL, then let Lua's native-module loader require `wintray`. An existing GUI host should poll non-blockingly rather than blocking its own message loop. Create, operate, close and collect the tray on the same OS thread. Close explicitly before moving or destroying the host's Lua VM.

- [Embedding guide](docs/embedding.md)
- Native C host regression test: `tests/embedded_smoke.c`
- .NET 10 host probe: `tests/embedded_dotnet/` (loads real Lua C exports; no additional NuGet libraries)

Run the optional .NET test after building:

```powershell
dotnet run --project tests/embedded_dotnet/EmbedProbe.csproj -c Release -- "$PWD/build/Release/lua54.dll" "$PWD/build/Release"
```

A matching Lua ABI and architecture are essential. The Windows x64 PUC Lua 5.4.9 build is the first verified target; Separate x64 builds for PUC Lua 5.5.1 and LuaJIT 2.1 pass both standalone and embedded-host lifecycle tests. See [validation and compatibility](docs/validation.md) for the verified matrix and build notes. A sandboxed host must explicitly permit native modules.

## Optional local IPC (development branch)

```lua
local ms = require("wintray").mailslot
local inbox = assert(ms.open("my-app"))
assert(ms.send("my-app", "Ready")) -- another local process can send this too
assert(inbox:poll() == "Ready")
assert(inbox:close())
```

A one-way, binary-safe Windows mailslot queue using native Win32 APIs. No service, named pipes, protocol or automatic dispatch. See the [API reference](wiki/API.md#optional-local-mailslots-development-branch). The existing 0.01 LuaRocks package is unchanged.

## Scope and status

The current module uses real Windows notification-area icons and native menus (not a custom skin engine). It attempts to restore icons when Explorer broadcasts TaskbarCreated, and queues events rather than invoking Lua from a WindowProc. Interactive menu selection, high-DPI custom icon resources, Explorer restart, and other Lua runtime/architecture combinations require further manual verification. Balloon appearance is governed by Windows settings; a successful API call does not guarantee a notification is displayed.

<p align="center"><a href="LICENSE">License</a> · <a href="https://ruchirchawdhry.github.io/wintray/sitemap.xml">Sitemap</a> · <a href="https://ruchirchawdhry.github.io/wintray/robots.txt">Robots</a> · <a href="https://ruchirchawdhry.github.io/wintray/llms.txt">LLMs</a></p>
