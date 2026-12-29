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
--   * Options and menu are fully validated BEFORE native tray creation.
--   * If menu setup fails after native creation, the tray is closed
--     immediately (no GC-dependent leak).
--   * Callback errors are caught with pcall; cleanup is also protected
--     so it never masks the original error. No os.exit, no threads.
--   * close() only marks the app closed after native close succeeds;
--     on failure it returns nil,err and retains the handle for retry.
--   * The native module's poll/close contract is untouched.

local native = require("wintray")

local app = {}

-- ---------------------------------------------------------------------------
-- Validation (before native creation)
-- ---------------------------------------------------------------------------

-- Validate opts field types. Raises on invalid input.
local function validate_opts(opts)
    if type(opts) ~= "table" then
        error("wintray.app: opts must be a table", 3)
    end
    if opts.tooltip ~= nil and type(opts.tooltip) ~= "string" then
        error("wintray.app: opts.tooltip must be a string", 3)
    end
    local t = type(opts.icon)
    if opts.icon ~= nil and t ~= "string" and t ~= "table" then
        error("wintray.app: opts.icon must be a string or table", 3)
    end
    if opts.guid ~= nil and type(opts.guid) ~= "string" then
        error("wintray.app: opts.guid must be a string", 3)
    end
    for _, name in ipairs({"on_activate", "on_context", "on_taskbar_created"}) do
        if opts[name] ~= nil and type(opts[name]) ~= "function" then
            error("wintray.app: opts." .. name .. " must be a function", 3)
        end
    end
end

-- Validate menu is a strict dense array of well-formed items.
-- Returns the item count. Raises on invalid input.
local function validate_menu(items)
    if type(items) ~= "table" then
        error("wintray.app: opts.menu must be a table", 3)
    end
    local count = 0
    local max_key = 0
    for k, _ in pairs(items) do
        if type(k) ~= "number" or k < 1 or k % 1 ~= 0 then
            error("wintray.app: opts.menu must be a dense array "
                  .. "(invalid key: " .. tostring(k) .. ")", 3)
        end
        count = count + 1
        if k > max_key then max_key = k end
    end
    if count ~= max_key then
        error("wintray.app: opts.menu must be a dense array (hole detected)", 3)
    end
    for i = 1, count do
        local item = items[i]
        if type(item) ~= "table" then
            error("wintray.app: opts.menu[" .. i .. "] must be a table", 3)
        end
        if item.separator ~= nil then
            if type(item.separator) ~= "boolean" then
                error("wintray.app: opts.menu[" .. i .. "].separator "
                      .. "must be a boolean", 3)
            end
        else
            if type(item.label) ~= "string" then
                error("wintray.app: opts.menu[" .. i .. "].label "
                      .. "must be a string", 3)
            end
            if item.action ~= nil and type(item.action) ~= "function" then
                error("wintray.app: opts.menu[" .. i .. "].action "
                      .. "must be a function", 3)
            end
            if item.enabled ~= nil and type(item.enabled) ~= "boolean" then
                error("wintray.app: opts.menu[" .. i .. "].enabled "
                      .. "must be a boolean", 3)
            end
            if item.checked ~= nil and type(item.checked) ~= "boolean" then
                error("wintray.app: opts.menu[" .. i .. "].checked "
                      .. "must be a boolean", 3)
            end
        end
    end
    return count
end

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

    -- Validate everything BEFORE creating the native tray.
    validate_opts(opts)
    local menu_count = 0
    if opts.menu ~= nil then
        menu_count = validate_menu(opts.menu)
    end

    -- Create the native tray.
    local tray, err = native.new({
        tooltip = opts.tooltip,
        icon = opts.icon,
        guid = opts.guid,
    })
    if not tray then
        error("wintray.app: native tray creation failed: " .. tostring(err), 2)
    end

    local self = setmetatable({
        _tray = tray,
        _menu = {},
        _next_id = 1,
        _quit = false,
        _closed = false,
        _on_activate = opts.on_activate,
        _on_context = opts.on_context,
        _on_taskbar_created = opts.on_taskbar_created,
    }, App)

    -- Build the menu. If this fails, close the tray immediately.
    if menu_count > 0 then
        local ok, build_err = pcall(function()
            self:_build_menu(opts.menu)
        end)
        if not ok then
            pcall(function() tray:close() end)
            error("wintray.app: menu setup failed: " .. tostring(build_err), 2)
        end
    end

    return self
end

-- ---------------------------------------------------------------------------
-- Menu construction: assign stable IDs, map to callbacks
-- ---------------------------------------------------------------------------

function App:_build_menu(items)
    local native_items = {}
    for i = 1, #items do
        local item = items[i]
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
        error("set_menu failed: " .. tostring(err))
    end
end

-- ---------------------------------------------------------------------------
-- Protected cleanup helper: never raises, never masks original errors
-- ---------------------------------------------------------------------------

local function safe_close(self)
    pcall(function() self:close() end)
end

-- ---------------------------------------------------------------------------
-- Event processing
-- ---------------------------------------------------------------------------

function App:_dispatch(event)
    if event.type == "menu" then
        local entry = self._menu[event.id]
        if entry and entry.action then
            local ok, cb_err = pcall(entry.action, self)
            if not ok then
                safe_close(self)
                error("wintray.app: menu callback error: "
                      .. tostring(cb_err), 0)
            end
        end
    elseif event.type == "activate" or event.type == "double_click" then
        if self._on_activate then
            local ok, cb_err = pcall(self._on_activate, self, event)
            if not ok then
                safe_close(self)
                error("wintray.app: on_activate callback error: "
                      .. tostring(cb_err), 0)
            end
        end
    elseif event.type == "context" then
        if self._on_context then
            local ok, cb_err = pcall(self._on_context, self, event)
            if not ok then
                safe_close(self)
                error("wintray.app: on_context callback error: "
                      .. tostring(cb_err), 0)
            end
        end
    elseif event.type == "taskbar_created" then
        if self._on_taskbar_created then
            local ok, cb_err = pcall(self._on_taskbar_created, self, event)
            if not ok then
                safe_close(self)
                error("wintray.app: on_taskbar_created callback error: "
                      .. tostring(cb_err), 0)
            end
        end
    end
end

-- ---------------------------------------------------------------------------
-- Public instance methods
-- ---------------------------------------------------------------------------

-- Poll once and dispatch any event. Returns true on success (event or
-- timeout), false,err on native poll failure. Native poll may raise a
-- Lua error (e.g. closed tray); callers must protect with pcall.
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
-- Guarantees cleanup: the tray is always closed, even if poll raises.
-- The original error (if any) is re-raised after cleanup.
function App:run()
    local ok, run_err = pcall(function()
        while not self._quit and not self._closed do
            local step_ok, step_err = self:step(-1)
            if not step_ok then
                error(step_err)
            end
        end
    end)
    -- Cleanup is protected so it never masks the original error.
    local close_ok, close_err = pcall(function() self:close() end)
    if not ok then
        error(run_err, 0)
    end
    if not close_ok then
        error("wintray.app: cleanup failed: " .. tostring(close_err), 2)
    end
end

-- Request the event loop to stop.
function App:quit()
    self._quit = true
end

function App:is_quit()
    return self._quit
end

-- Close the tray and release resources.
-- Returns true on success (including already-closed), nil,err on native
-- close failure. On failure the handle is retained for retry; the app
-- is NOT marked closed.
function App:close()
    if self._closed then
        return true  -- idempotent success
    end
    if not self._tray then
        self._closed = true
        return true
    end
    local ok, err = self._tray:close()
    if not ok then
        return nil, err  -- retain handle for retry
    end
    self._closed = true
    self._tray = nil
    return true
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
