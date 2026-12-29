-- Pure-Lua tests for wintray.app using a stub native module.
-- Lua 5.1 compatible. Run with any supported interpreter:
--   lua tests/app_test.lua
--   luajit tests/app_test.lua
--
-- The stub simulates the native wintray module: tray creation, menu
-- assignment, poll events, notify, and close. Tests inject menu events
-- to verify callback dispatch, quit behavior, and error cleanup.

-- ---------------------------------------------------------------------------
-- Stub native module
-- ---------------------------------------------------------------------------

local stub = {}

-- Tray instance metatable
local StubTray = {}
StubTray.__index = StubTray

function StubTray:new(opts)
    local self = setmetatable({
        _opts = opts,
        _menu = {},
        _closed = false,
        _notifications = {},
        _tooltip = opts and opts.tooltip or nil,
        _icon = opts and opts.icon or nil,
        _visible = true,
        -- Test control: queue of events to return from poll
        _event_queue = {},
        -- Test control: number of close() calls
        _close_count = 0,
    }, StubTray)
    return self
end

function StubTray:set_menu(items)
    if self._closed then return nil, "tray is closed" end
    self._menu = items
    return true
end

function StubTray:poll(timeout_ms)
    if self._closed then return nil, "tray is closed" end
    if #self._event_queue > 0 then
        local ev = table.remove(self._event_queue, 1)
        return ev, nil
    end
    return nil, nil  -- timeout, no event
end

function StubTray:notify(title, body)
    if self._closed then return nil, "tray is closed" end
    table.insert(self._notifications, {title = title, body = body})
    return true
end

function StubTray:set_tooltip(text)
    if self._closed then return nil, "tray is closed" end
    self._tooltip = text
    return true
end

function StubTray:set_visible(v)
    if self._closed then return nil, "tray is closed" end
    self._visible = v
    return true
end

function StubTray:set_icon(icon)
    if self._closed then return nil, "tray is closed" end
    self._icon = icon
    return true
end

function StubTray:close()
    if self._closed then return true end
    self._closed = true
    self._close_count = self._close_count + 1
    return true
end

-- Test helper: inject an event to be returned by the next poll.
function StubTray:_inject(event)
    table.insert(self._event_queue, event)
end

function stub.new(opts)
    return StubTray:new(opts)
end

-- Register the stub as the "wintray" module before loading wintray.app.
package.preload["wintray"] = function()
    return stub
end

-- ---------------------------------------------------------------------------
-- Test harness
-- ---------------------------------------------------------------------------

local passed = 0
local failed = 0

local function ok(cond, msg)
    if cond then
        passed = passed + 1
        print("ok - " .. msg)
    else
        failed = failed + 1
        print("FAIL - " .. msg)
    end
end

local function eq(actual, expected, msg)
    ok(actual == expected,
       msg .. " (expected " .. tostring(expected) .. ", got " .. tostring(actual) .. ")")
end

-- ---------------------------------------------------------------------------
-- Load the module under test
-- ---------------------------------------------------------------------------

package.path = "./lua/?.lua;./lua/?/init.lua;" .. package.path
local app = require("wintray.app")

-- ---------------------------------------------------------------------------
-- Test 1: app.new creates instance and assigns menu IDs
-- ---------------------------------------------------------------------------

do
    local callback_called = false
    local a = app.new({
        tooltip = "test",
        icon = {system = "information"},
        menu = {
            {label = "Hello", action = function(t) callback_called = true end},
            {separator = true},
            {label = "Quit", action = function(t) t:quit() end},
        },
    })
    ok(a ~= nil, "app.new returns an instance")
    eq(a._next_id, 3, "menu IDs assigned: 1 and 2 (next_id=3)")
    eq(#a._menu, 2, "two callbacks registered (separator not counted)")
    eq(a._menu[1].label, "Hello", "first menu item has correct label")
    eq(a._menu[2].label, "Quit", "second menu item has correct label")
    a:close()
end

-- ---------------------------------------------------------------------------
-- Test 2: step dispatches menu callback on owner thread
-- ---------------------------------------------------------------------------

do
    local a = app.new({
        menu = {
            {label = "Hello", action = function(t)
                t:notify("Hello", "World")
            end},
        },
    })
    -- Inject a menu event with id=1
    a._tray:_inject({type = "menu", id = 1, x = 0, y = 0})
    local ok_step, err = a:step(0)
    ok(ok_step, "step returns true on success")
    eq(#a._tray._notifications, 1, "menu callback invoked notify")
    eq(a._tray._notifications[1].title, "Hello", "notification title correct")
    eq(a._tray._notifications[1].body, "World", "notification body correct")
    a:close()
end

-- ---------------------------------------------------------------------------
-- Test 3: quit() stops the run loop
-- ---------------------------------------------------------------------------

do
    local a = app.new({
        menu = {
            {label = "Quit", action = function(t) t:quit() end},
        },
    })
    -- Inject a menu event that calls quit()
    a._tray:_inject({type = "menu", id = 1, x = 0, y = 0})
    a:run()
    ok(a:is_quit(), "quit() was called during run")
    ok(a._closed, "app was closed after run loop exits")
    eq(a._tray, nil, "tray released after close")
end

-- ---------------------------------------------------------------------------
-- Test 4: callback error triggers protected cleanup
-- ---------------------------------------------------------------------------

do
    local a = app.new({
        menu = {
            {label = "Bad", action = function(t)
                error("intentional callback error")
            end},
        },
    })
    a._tray:_inject({type = "menu", id = 1, x = 0, y = 0})
    local ok_run, err = pcall(function() a:run() end)
    ok(not ok_run, "run() raises on callback error")
    ok(string.find(tostring(err), "menu callback error") ~= nil,
       "error message mentions callback error")
    ok(a._closed, "app was closed after callback error")
    eq(a._tray, nil, "tray released after error cleanup")
end

-- ---------------------------------------------------------------------------
-- Test 5: app.run one-shot convenience
-- ---------------------------------------------------------------------------

do
    -- We can't easily inject events into a one-shot run, but we can
    -- verify that app.run creates and closes properly when quit is
    -- called via a menu action.
    -- For this test, we pre-inject by monkey-patching native.new.
    local original_new = stub.new
    stub.new = function(opts)
        local tray = original_new(opts)
        -- Inject a quit event after menu is set
        local orig_set_menu = tray.set_menu
        tray.set_menu = function(self, items)
            local ok, err = orig_set_menu(self, items)
            self:_inject({type = "menu", id = 1, x = 0, y = 0})
            return ok, err
        end
        return tray
    end

    local ran = false
    app.run({
        menu = {
            {label = "Quit", action = function(t)
                ran = true
                t:quit()
            end},
        },
    })
    ok(ran, "app.run executed menu callback")

    stub.new = original_new
end

-- ---------------------------------------------------------------------------
-- Test 6: delegate methods work
-- ---------------------------------------------------------------------------

do
    local a = app.new({tooltip = "initial"})
    ok(a:set_tooltip("updated"), "set_tooltip delegates")
    eq(a._tray._tooltip, "updated", "tooltip was updated")
    ok(a:set_visible(false), "set_visible delegates")
    eq(a._tray._visible, false, "visibility was updated")
    ok(a:set_icon({system = "warning"}), "set_icon delegates")
    ok(a:notify("Title", "Body"), "notify delegates")
    eq(#a._tray._notifications, 1, "notification was recorded")
    a:close()
    -- After close, methods should fail
    local ok_notify, err = a:notify("T", "B")
    ok(not ok_notify, "notify fails after close")
end

-- ---------------------------------------------------------------------------
-- Test 7: step with timeout returns true on timeout (no event)
-- ---------------------------------------------------------------------------

do
    local a = app.new({})
    local ok_step, err = a:step(0)
    ok(ok_step, "step(0) returns true on timeout")
    a:close()
end

-- ---------------------------------------------------------------------------
-- Test 8: on_activate callback
-- ---------------------------------------------------------------------------

do
    local activated = false
    local a = app.new({
        on_activate = function(self, event)
            activated = true
            eq(event.type, "activate", "event type is activate")
        end,
    })
    a._tray:_inject({type = "activate", id = 0, x = 10, y = 20})
    a:step(0)
    ok(activated, "on_activate callback was invoked")
    a:close()
end

-- ---------------------------------------------------------------------------
-- Summary
-- ---------------------------------------------------------------------------

print("")
print("app_test: " .. passed .. " passed, " .. failed .. " failed")
if failed > 0 then
    os.exit(1)
end
print("app_test: PASS")
