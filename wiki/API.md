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
| `tray:set_icon(path)` | Update image path |
| `tray:set_visible(bool)` | Hide/show |
| `tray:set_menu(items)` | Set native menu; ID 0 is separator |
| `tray:notify(title, body)` | Shell balloon (OS settings apply) |
| `tray:poll(timeout_ms)` | Receive queued event; 0 nonblocking; -1 waits |
| `tray:close()` | Close explicitly on owner thread |

Native failures return nil plus an error; malformed Lua arguments raise Lua errors. Event types include activate, context, double_click, menu and taskbar_created. In an existing GUI host, poll nonblocking.

---

[License](https://github.com/RuchirChawdhry/wintray/blob/main/LICENSE) · [Sitemap](https://ruchirchawdhry.github.io/wintray/sitemap.xml) · [Robots](https://ruchirchawdhry.github.io/wintray/robots.txt) · [LLMs](https://ruchirchawdhry.github.io/wintray/llms.txt)
