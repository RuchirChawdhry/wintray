local app = require("wintray.app")
app.run({
  tooltip = "My Lua app", icon = {system = "information"},
  menu = {
    {label = "Hello", action = function(a) a:notify("Hello", "World") end},
    {separator = true},
    {label = "Quit", action = function(a) a:quit() end},
  },
})
