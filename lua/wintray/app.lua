-- wintray.app: pure-Lua ergonomic layer over the native wintray module.
-- Lua 5.1 compatible (works on LuaJIT 2.1, PUC Lua 5.4, and Lua 5.5).
--
-- This module does NOT modify or replace the native `wintray` module.
-- It wraps it with a higher-level API:
--
--   local app = require("wintray.app")
--
--   -- One-shot: create, run event loop, clean up.
--   app.run({
--     tooltip = "Hi",
--     icon = {system = "information"},
--     menu = {
--       {label = "Hello", action = function(a) a:notify("Hello", "World") end},
--       {separator = true},
--       {label = "Quit",  action = function(a) a:quit() end},
--     },
--   })
--
--   -- Manual control: create an instance and drive it yourself.
--   local a = app.new{tooltip = "Hi", menu = {...}}
--   while not a:is_quit() do
--     a:step(100)  -- poll with 100ms timeout
--   end
--   a:close()
--
-- Design notes:
--   * All callbacks run on the owner thread after poll() returns.
--   * Menu IDs are assigned internally and mapped to user callbacks.
--   * Callback errors are caught with pcall, the tray is closed, and
--     the error is re-raised. No os.exit, no background threads.
--   * The native module's poll/close contract is untouched.

local native = require("wintray")

local app = {}

-- ---------------------------------------------------------------------------
-- Instance metatable
-- ---------------------------------------------------------------------------

local App = {}
App.__index = App

-- ---------------------------------------------------------------------------
-- app.new(opts) -> instance
-- ---------------------------------------------------------------------------

function app.new(opts)
    opts = opts or {}

    local self = setmetatable({
        _tray = nil,
        _menu = {},        -- id -> {label=..., action=...}
        _next_id = 1,
        _quit = false,
        _closed = false,
        _on_activate = opts.on_activate,
        _on_context = opts.on_context,
        _on_taskbar_created = opts.on_taskbar_created,
    }, App)

    -- Create the native tray. Pass through tooltip/icon/guid.
    local tray_opts = {
        tooltip = opts.tooltip,
        icon = opts.icon,
        guid = opts.guid,
    }
    local tray, err = native.new(tray_opts)
    if not tray then
        error("wintray.app: native tray creation failed: " .. tostring(err))
    end
    self._tray = tray

    -- Build and assign the native menu.
    if opts.menu then
        self:_build_menu(opts.menu)
    end

    return self
end

-- ---------------------------------------------------------------------------
-- Menu construction: assign stable IDs, map to callbacks
-- ---------------------------------------------------------------------------

function App:_build_menu(items)
    local native_items = {}
    for _, item in ipairs(items) do
        if item.separator then
            table.insert(native_items, {id = 0})
        else
            local id = self._next_id
            self._next_id = self._next_id + 1
            self._menu[id] = {
                label = item.label,
                action = item.action,
            }
            table.insert(native_items, {
                id = id,
                label = item.label,
                enabled = item.enabled,
                checked = item.checked,
            })
        end
    end
    local ok, err = self._tray:set_menu(native_items)
    if not ok then
        error("wintray.app: set_menu failed: " .. tostring(err))
    end
end

-- ---------------------------------------------------------------------------
-- Event processing
-- ---------------------------------------------------------------------------

function App:_dispatch(event)
    if event.type == "menu" then
        local entry = self._menu[event.id]
        if entry and entry.action then
            -- Protected callback: catch errors, clean up, re-raise.
            local ok, cb_err = pcall(entry.action, self)
            if not ok then
                self:close()
                error("wintray.app: menu callback error: " .. tostring(cb_err))
            end
        end
    elseif event.type == "activate" or event.type == "double_click" then
        if self._on_activate then
            local ok, cb_err = pcall(self._on_activate, self, event)
            if not ok then
                self:close()
                error("wintray.app: on_activate callback error: "
                      .. tostring(cb_err))
            end
        end
    elseif event.type == "context" then
        if self._on_context then
            local ok, cb_err = pcall(self._on_context, self, event)
            if not ok then
                self:close()
                error("wintray.app: on_context callback error: "
                      .. tostring(cb_err))
            end
        end
    elseif event.type == "taskbar_created" then
        if self._on_taskbar_created then
            local ok, cb_err = pcall(self._on_taskbar_created, self, event)
            if not ok then
                self:close()
                error("wintray.app: on_taskbar_created callback error: "
                      .. tostring(cb_err))
            end
        end
    end
end

-- ---------------------------------------------------------------------------
-- Public instance methods
-- ---------------------------------------------------------------------------

-- Poll once and dispatch any event. Returns true on success (event or
-- timeout), false,err on native poll failure.
function App:step(timeout_ms)
    if self._closed then
        return false, "app is closed"
    end
    timeout_ms = timeout_ms or 0
    local event, err = self._tray:poll(timeout_ms)
    if err then
        return false, err
    end
    if event then
        self:_dispatch(event)
    end
    return true
end

-- Run the event loop until quit() is called or an error occurs.
-- Blocks on poll(-1). Cleans up on exit.
function App:run()
    while not self._quit and not self._closed do
        local ok, err = self:step(-1)
        if not ok then
            self:close()
            error("wintray.app: poll failed: " .. tostring(err))
        end
    end
    self:close()
end

-- Request the event loop to stop.
function App:quit()
    self._quit = true
end

function App:is_quit()
    return self._quit
end

-- Close the tray and release resources. Idempotent.
function App:close()
    if self._closed then return end
    self._closed = true
    if self._tray then
        self._tray:close()
        self._tray = nil
    end
end

-- Delegate native methods.
function App:notify(title, body)
    if self._closed then return false, "app is closed" end
    return self._tray:notify(title, body)
end

function App:set_tooltip(text)
    if self._closed then return false, "app is closed" end
    return self._tray:set_tooltip(text)
end

function App:set_visible(v)
    if self._closed then return false, "app is closed" end
    return self._tray:set_visible(v)
end

function App:set_icon(icon)
    if self._closed then return false, "app is closed" end
    return self._tray:set_icon(icon)
end

-- ---------------------------------------------------------------------------
-- Module-level convenience: one-shot run
-- ---------------------------------------------------------------------------

function app.run(opts)
    local instance = app.new(opts)
    instance:run()
end

return app
