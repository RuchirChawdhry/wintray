-- Pure-Lua tests for wintray.app using a stub native module.
-- Lua 5.1 compatible. Run with any supported interpreter:
--   lua tests/app_test.lua
--   luajit tests/app_test.lua
--
-- The stub simulates the native wintray module: tray creation, menu
-- assignment, poll events, notify, and close. Tests inject menu events
-- to verify callback dispatch, quit behavior, error cleanup, and
-- close-failure semantics.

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
        -- Test control: make set_menu fail
        _fail_set_menu = false,
        -- Test control: make poll raise a Lua error
        _poll_raises = false,
        -- Test control: make close return failure (nil,err)
        _fail_close = false,
        -- Test control: track whether close was called
        _close_attempted = false,
    }, StubTray)
    return self
end

function StubTray:set_menu(items)
    if self._closed then return nil, "tray is closed" end
    if self._fail_set_menu then return nil, "stub: set_menu failure" end
    self._menu = items
    return true
end

function StubTray:poll(timeout_ms)
    if self._closed then return nil, "tray is closed" end
    if self._poll_raises then
        error("stub: poll raised")
    end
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
    self._close_attempted = true
    if self._closed then return true end
    if self._fail_close then return nil, "stub: close failure" end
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

-- Track all created trays for leak detection.
stub._created_trays = {}
local original_stub_new = stub.new
stub.new = function(opts)
    local tray = original_stub_new(opts)
    table.insert(stub._created_trays, tray)
    return tray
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

local function count_open_trays()
    local n = 0
    for _, tray in ipairs(stub._created_trays) do
        if not tray._closed then n = n + 1 end
    end
    return n
end

-- ---------------------------------------------------------------------------
-- Load the module under test
-- ---------------------------------------------------------------------------

-- Resolve the lua/ directory relative to this script's location so
-- require("wintray.app") works regardless of the working directory
-- (CTest runs from the build directory, not the repo root).
local script_path = debug.getinfo(1, "S").source
if script_path:sub(1, 1) == "@" then
    script_path = script_path:sub(2)
end
local script_dir = script_path:match("^(.*)[\\/]") or "."
local lua_dir = script_dir .. "/../lua"
package.path = lua_dir .. "/?.lua;" .. lua_dir .. "/?/init.lua;" .. package.path

local app = require("wintray.app")

-- ---------------------------------------------------------------------------
-- Test 1: app.new creates instance and assigns menu IDs
-- ---------------------------------------------------------------------------

do
    local before = count_open_trays()
    local a = app.new({
        tooltip = "test",
        icon = {system = "information"},
        menu = {
            {label = "Hello", action = function(t) end},
            {separator = true},
            {label = "Quit", action = function(t) t:quit() end},
        },
    })
    ok(a ~= nil, "app.new returns an instance")
    eq(a._next_id, 3, "menu IDs assigned: 1 and 2 (next_id=3)")
    eq(#a._menu, 2, "two callbacks registered (separator not counted)")
    eq(a._menu[1].label, "Hello", "first menu item has correct label")
    eq(a._menu[2].label, "Quit", "second menu item has correct label")
    eq(count_open_trays(), before + 1, "one tray opened")
    a:close()
    eq(count_open_trays(), before, "tray closed after close()")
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
    a._tray:_inject({type = "menu", id = 1, x = 0, y = 0})
    a:run()
    ok(a:is_quit(), "quit() was called during run")
    ok(a._closed, "app was closed after run loop exits")
    eq(a._tray, nil, "tray released after close")
end

-- ---------------------------------------------------------------------------
-- Test 4: callback error triggers protected cleanup, original error preserved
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
    ok(string.find(tostring(err), "intentional callback error") ~= nil,
       "original callback error is preserved (not masked by cleanup)")
    ok(a._closed, "app was closed after callback error")
    eq(a._tray, nil, "tray released after error cleanup")
end

-- ---------------------------------------------------------------------------
-- Test 5: app.run one-shot convenience
-- ---------------------------------------------------------------------------

do
    local original_new = stub.new
    stub.new = function(opts)
        local tray = original_new(opts)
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
-- Test 9: validation rejects invalid opts BEFORE native creation
-- ---------------------------------------------------------------------------

do
    local before = #stub._created_trays
    local ok_new, err = pcall(function()
        app.new({tooltip = 123})  -- tooltip must be string
    end)
    ok(not ok_new, "app.new rejects non-string tooltip")
    eq(#stub._created_trays, before, "no native tray created on validation failure")

    ok_new, err = pcall(function()
        app.new({menu = "not a table"})
    end)
    ok(not ok_new, "app.new rejects non-table menu")
    eq(#stub._created_trays, before, "no native tray created on menu validation failure")

    ok_new, err = pcall(function()
        app.new({menu = {{label = 123}}})  -- label must be string
    end)
    ok(not ok_new, "app.new rejects non-string label")
    eq(#stub._created_trays, before, "no native tray created on label validation failure")

    ok_new, err = pcall(function()
        app.new({menu = {{label = "x", action = "not a function"}}})
    end)
    ok(not ok_new, "app.new rejects non-function action")
    eq(#stub._created_trays, before, "no native tray created on action validation failure")

    ok_new, err = pcall(function()
        app.new({on_activate = "not a function"})
    end)
    ok(not ok_new, "app.new rejects non-function on_activate")
    eq(#stub._created_trays, before, "no native tray created on hook validation failure")
end

-- ---------------------------------------------------------------------------
-- Test 10: validation rejects sparse/dense array violations
-- ---------------------------------------------------------------------------

do
    local before = #stub._created_trays

    -- Sparse array: hole at index 2
    local sparse = {[1] = {label = "a"}, [3] = {label = "c"}}
    local ok_new, err = pcall(function() app.new({menu = sparse}) end)
    ok(not ok_new, "app.new rejects sparse menu array (hole)")
    eq(#stub._created_trays, before, "no native tray created on sparse menu")

    -- Non-integer key
    local bad_key = {[1] = {label = "a"}, ["foo"] = {label = "b"}}
    ok_new, err = pcall(function() app.new({menu = bad_key}) end)
    ok(not ok_new, "app.new rejects menu with non-integer key")
    eq(#stub._created_trays, before, "no native tray created on bad key")

    -- Negative key
    local neg_key = {[-1] = {label = "a"}}
    ok_new, err = pcall(function() app.new({menu = neg_key}) end)
    ok(not ok_new, "app.new rejects menu with negative key")
    eq(#stub._created_trays, before, "no native tray created on negative key")
end

-- ---------------------------------------------------------------------------
-- Test 11: menu setup failure closes tray immediately (no GC leak)
-- ---------------------------------------------------------------------------

do
    local before = count_open_trays()
    local original_new = stub.new
    stub.new = function(opts)
        local tray = original_new(opts)
        tray._fail_set_menu = true  -- force set_menu to fail
        return tray
    end

    local ok_new, err = pcall(function()
        app.new({menu = {{label = "Hello", action = function() end}}})
    end)
    ok(not ok_new, "app.new fails when set_menu fails")
    ok(string.find(tostring(err), "menu setup failed") ~= nil,
       "error mentions menu setup failure")
    eq(count_open_trays(), before, "tray closed immediately on menu setup failure")

    stub.new = original_new
end

-- ---------------------------------------------------------------------------
-- Test 12: run guarantees cleanup when native poll raises
-- ---------------------------------------------------------------------------

do
    local before = count_open_trays()
    local a = app.new({})
    a._tray._poll_raises = true  -- make poll raise a Lua error

    local ok_run, err = pcall(function() a:run() end)
    ok(not ok_run, "run() raises when poll raises")
    ok(string.find(tostring(err), "poll raised") ~= nil,
       "original poll error is preserved")
    ok(a._closed, "app was closed after poll exception")
    eq(count_open_trays(), before, "no open trays after poll exception cleanup")
end

-- ---------------------------------------------------------------------------
-- Test 13: run guarantees cleanup when step returns failure
-- ---------------------------------------------------------------------------

do
    local before = count_open_trays()
    local a = app.new({})
    -- Close the native tray directly to make poll return nil,err
    a._tray._closed = true

    local ok_run, err = pcall(function() a:run() end)
    ok(not ok_run, "run() raises when step returns failure")
    ok(a._closed, "app was closed after step failure")
    eq(count_open_trays(), before, "no open trays after step failure cleanup")
end

-- ---------------------------------------------------------------------------
-- Test 14: close failure retains handle, returns nil,err
-- ---------------------------------------------------------------------------

do
    local a = app.new({})
    local tray = a._tray
    tray._fail_close = true  -- make native close fail

    local ok_close, err = a:close()
    ok(not ok_close, "close() returns nil on native close failure")
    ok(err ~= nil, "close() returns error message")
    ok(not a._closed, "app NOT marked closed after close failure")
    eq(a._tray, tray, "handle retained for retry after close failure")
    ok(tray._close_attempted, "native close was attempted")

    -- Retry with close now succeeding
    tray._fail_close = false
    local ok_close2 = a:close()
    ok(ok_close2, "close() succeeds on retry")
    ok(a._closed, "app marked closed after successful retry")
    eq(a._tray, nil, "handle released after successful close")

    -- Idempotent: second close returns true
    local ok_close3 = a:close()
    ok(ok_close3, "close() is idempotent (returns true when already closed)")
end

-- ---------------------------------------------------------------------------
-- Test 15: callback cleanup does not mask original error
-- (even when close also fails)
-- ---------------------------------------------------------------------------

do
    local a = app.new({
        menu = {
            {label = "Bad", action = function(t)
                error("original callback error")
            end},
        },
    })
    -- Make close fail too
    a._tray._fail_close = true
    a._tray:_inject({type = "menu", id = 1, x = 0, y = 0})

    local ok_run, err = pcall(function() a:run() end)
    ok(not ok_run, "run() raises on callback error")
    ok(string.find(tostring(err), "original callback error") ~= nil,
       "original callback error preserved, not masked by close failure")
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
