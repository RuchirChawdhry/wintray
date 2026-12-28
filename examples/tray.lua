local wintray = require("wintray")
local tray = assert(wintray.new{tooltip = "WinTray example"})

local ok, err = pcall(function()
  assert(tray:set_menu{
    {id = 1, label = "Hello"},
    {id = 0},
    {id = 2, label = "Quit"},
  })
  while true do
    local event, poll_error = tray:poll(-1)
    if poll_error then error(poll_error) end
    if event then
      if event.type == "menu" and event.id == 2 then break end
      if event.type == "activate" or (event.type == "menu" and event.id == 1) then
        print("Hello from WinTray!")
      end
    end
  end
end)
assert(tray:close())
if not ok then error(err, 0) end
