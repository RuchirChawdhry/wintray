# WinTray API reference

```lua
local wintray = require("wintray")
local tray = assert(wintray.new{tooltip = "My application"})
assert(tray:set_menu{
  {id = 1, label = "Hello"},
  {id = 0},
  {id = 2, label = "Quit"},
})
while true do
  local event, err = tray:poll(-1)
  if err then tray:close(); error(err) end
  if event and event.type == "menu" and event.id == 2 then break end
end
assert(tray:close())
```

| API | Purpose |
| --- | --- |
| `wintray.new{tooltip, icon, guid}` | Create icon |
| `tray:set_tooltip(text)` | Set display tooltip |
| `tray:set_icon(icon)` | Update icon (string path or typed table) |
| `tray:set_visible(bool)` | Hide/show |
| `tray:set_menu(items)` | Set native menu; ID 0 is separator |
| `tray:notify(title, body)` | Shell balloon (OS settings apply) |
| `tray:poll(timeout_ms)` | Receive queued event; 0 nonblocking; -1 waits |
| `tray:close()` | Close explicitly on owner thread |

### Icon sources

The `icon` field in `wintray.new{...}` and the argument to `tray:set_icon(...)` accept:

| Form | Description |
| --- | --- |
| `"C:/path/to/icon.ico"` | File path to an ICO file or DLL/EXE (legacy string form) |
| `""` | Shared system default icon |
| omitted or `nil` (in `new` only) | Shared system default icon |
| `{system = "information"}` | Named shared system icon via `LoadIconW` |
| `{dll = "shell32.dll", index = 0}` | Zero-based icon resource ordinal via `ExtractIconExW` |

**System icon names** (`system` field): `application`, `information`, `warning`, `error`, `question`, `shield`. These are shared handles and are never destroyed.

**DLL/EXE resource** (`dll` + `index` fields): `index` is a zero-based ordinal (must be >= 0). Bare DLL/EXE names (no path separator) resolve strictly under the Windows System32 directory, even if a same-name file exists in the current directory. Explicit paths containing `\` or `/` are used as-is. The module is read for resources only; its code is never executed.

**Validation**: icon tables are strictly checked. Mixing `system` with `dll`/`index`, unknown keys, missing `dll`/`index` pairs, negative or non-integer `index`, wrong types, embedded NUL, and invalid UTF-8 are all rejected with Lua errors.

**Transactional set**: `tray:set_icon(...)` requires an argument (nil/missing is an error). On any failure the previous icon is preserved unchanged.

Native failures return nil plus an error; malformed Lua arguments raise Lua errors. Event types include activate, context, double_click, menu and taskbar_created. In an existing GUI host, poll nonblocking.


## Optional local mailslots (development branch)

An OS-backed, one-way queue. No separate service, connection handshake, background thread, callback or automatic command execution. Loading WinTray opens no mailslot. The public 0.01 rock does not yet include this feature.

Receiver:

```lua
local ms = require("wintray").mailslot
local inbox = assert(ms.open("my-app")) -- default 4096 bytes
local message, err = inbox:poll()      -- returns immediately
if err then error(err) end
if message then print(message) end
assert(inbox:close())
```

Sender in another local process (no persistent connection):

```lua
assert(require("wintray").mailslot.send("my-app", "Build complete!"))
```

| API | Behavior |
| --- | --- |
| `mailslot.open(name, max_bytes?)` | Create one receiving slot; default 4096, range 1–65536 bytes |
| `mailslot.send(name, bytes)` | Write a nonempty raw string/datagram, including embedded NUL; close the writer immediately |
| `inbox:poll()` | Get one queued message, nil when empty, or nil,error on OS failure; never waits |
| `inbox:close()` | Idempotently discard the inbox and pending messages |

Names use 1–80 ASCII letters, digits, hyphens, underscores or dots; no slashes, remote paths or domain broadcasts. WinTray constructs the local endpoint `\\.\mailslot\WinTray\<name>` for interoperability with ordinary Win32 callers. The receiver uses the default Windows security descriptor; the send API does not authenticate peers or acknowledge application consumption. Treat all received bytes as untrusted data, and never automatically execute them. Duplicate receivers fail. A successful write means Windows accepted it, not that the other process handled it.

In an existing UI loop, poll the inbox alongside tray events on your own timer and apply your own interpretation (e.g., updating a tooltip). Do not block the UI or spin continuously.

---

[License](https://github.com/RuchirChawdhry/wintray/blob/main/LICENSE) · [Sitemap](https://ruchirchawdhry.github.io/wintray/sitemap.xml) · [Robots](https://ruchirchawdhry.github.io/wintray/robots.txt) · [LLMs](https://ruchirchawdhry.github.io/wintray/llms.txt)
