---@meta

---Event types emitted by poll().
---@alias wintray.EventType
---| "activate"          # Left-click / activation
---| "context"           # Right-click / context menu request
---| "double_click"      # Double-click
---| "menu"              # A menu item was selected (see `id`)
---| "taskbar_created"   # Explorer restarted; tray should re-register

---An event returned by tray:poll().
---@class wintray.Event
---@field type wintray.EventType
---@field id integer   # Menu command id (for "menu" events); otherwise 0
---@field x integer    # Cursor x at event time
---@field y integer    # Cursor y at event time

---A single menu item for tray:set_menu().
---@class wintray.MenuItem
---@field id integer       # Positive unique command id; 0 is a separator
---@field label string?    # UTF-8 label; optional for separators (id=0)
---@field enabled boolean? # Default true when omitted
---@field checked boolean? # Default false when omitted

---Named system icon for the {system=...} table form.
---@alias wintray.SystemIcon
---| "application"  # IDI_APPLICATION
---| "information"  # IDI_INFORMATION
---| "warning"      # IDI_WARNING
---| "error"        # IDI_ERROR
---| "question"     # IDI_QUESTION
---| "shield"       # IDI_SHIELD

---Typed icon source table for wintray.new{icon=...} and tray:set_icon(...).
---Exactly one form must be present; mixing forms or unknown keys are errors.
---@class wintray.IconSource
---@field system wintray.SystemIcon? # Named shared system icon (LoadIconW)
---@field dll string?                # DLL/EXE name or path; bare names resolve
---                                  # strictly under System32 (not cwd)
---@field index integer?             # Zero-based resource ordinal (>= 0);
---                                  # required when dll is present

---Icon argument accepted by wintray.new{icon=...} and tray:set_icon(...).
---@alias wintray.IconArg
---| string              # File path to ICO or DLL/EXE (legacy string form)
---| wintray.IconSource  # Typed table form

---Options accepted by wintray.new(). All fields optional.
---@class wintray.Opts
---@field tooltip string?      # Initial tooltip text (UTF-8, no embedded NUL)
---@field icon wintray.IconArg? # Icon source; omitted/nil/empty uses the
---                             # shared system default icon
---@field guid string?         # Stable application-owned GUID string

---A system tray icon. Create with wintray.new().
---Thread-affine: ALL operations including close() and __gc must be
---called from the thread that created the tray. Calling from another
---thread will fail (wt_destroy returns 0). Use close() explicitly for
---reliable cleanup; __gc is best-effort only.
---@class wintray.Tray
---@field set_tooltip fun(self: wintray.Tray, tooltip: string): boolean|nil, string?
---@field set_icon fun(self: wintray.Tray, icon: wintray.IconArg): boolean|nil, string?
---        # Argument is required (nil/missing is an error). Empty string
---        # selects the default system icon. On failure the previous
---        # icon is preserved (transactional).
---@field set_visible fun(self: wintray.Tray, visible: boolean): boolean|nil, string?
---@field set_menu fun(self: wintray.Tray, items: wintray.MenuItem[]): boolean|nil, string?
---@field notify fun(self: wintray.Tray, title: string, body: string): boolean|nil, string?
---@field poll fun(self: wintray.Tray, timeout_ms: integer?): wintray.Event|nil, string?
---@field close fun(self: wintray.Tray): boolean|nil, string?
---        # true on success. nil,error on destroy failure (wrong
---        # thread, reentrant, or DestroyWindow failure); handle is
---        # retained so close() can be retried. Idempotent: returns
---        # true if already closed.

---@class wintray.Mailslot
---@field poll fun(self: wintray.Mailslot): string|nil, string? # Raw message, nil if empty
---@field close fun(self: wintray.Mailslot): boolean|nil, string? # Idempotent

---@class wintray.MailslotAPI
---@field open fun(name: string, max_bytes: integer?): wintray.Mailslot|nil, string?
---@field send fun(name: string, bytes: string): boolean|nil, string?

---A menu item for wintray.app. Use `label` + `action`, or `separator = true`.
---@class wintray.app.MenuItem
---@field label string?          # Menu label (required unless separator)
---@field action fun(self: wintray.app.App)? # Callback invoked on selection
---@field separator boolean?     # true for a separator line
---@field enabled boolean?       # Default true
---@field checked boolean?       # Default false

---Options accepted by wintray.app.new() / wintray.app.run().
---@class wintray.app.Opts
---@field tooltip string?                            # Initial tooltip text
---@field icon wintray.IconArg?                      # Icon source (typed table or path)
---@field guid string?                               # Stable app-owned GUID
---@field menu wintray.app.MenuItem[]?               # Menu items with callbacks
---@field on_activate fun(self: wintray.app.App, event: wintray.Event)? # Left-click / double-click
---@field on_context fun(self: wintray.app.App, event: wintray.Event)?  # Right-click
---@field on_taskbar_created fun(self: wintray.app.App, event: wintray.Event)? # Explorer restart

---A wintray.app instance. Create with wintray.app.new().
---All methods must be called on the thread that created the tray.
---@class wintray.app.App
---@field step fun(self: wintray.app.App, timeout_ms: integer?): boolean|nil, string?
---        # Poll once and dispatch events. timeout_ms=0 is non-blocking
---        # (suitable for GUI embedded hosts); -1 waits. Returns true on
---        # success (event or timeout), false,err on native poll failure.
---@field run fun(self: wintray.app.App) # Run event loop until quit() or error. Guarantees cleanup.
---@field quit fun(self: wintray.app.App) # Request the event loop to stop
---@field is_quit fun(self: wintray.app.App): boolean
---@field close fun(self: wintray.app.App): boolean|nil, string?
---        # Close and release resources. Idempotent. On native failure
---        # returns nil,err and retains the handle for retry.
---@field notify fun(self: wintray.app.App, title: string, body: string): boolean|nil, string?
---@field set_tooltip fun(self: wintray.app.App, text: string): boolean|nil, string?
---@field set_icon fun(self: wintray.app.App, icon: wintray.IconArg): boolean|nil, string?
---@field set_visible fun(self: wintray.app.App, visible: boolean): boolean|nil, string?

---@class wintray.app
---@field new fun(opts: wintray.app.Opts?): wintray.app.App # Create an app instance
---@field run fun(opts: wintray.app.Opts)                   # One-shot: create, run, clean up

local wintray = {}
---@type wintray.MailslotAPI
wintray.mailslot = {}

---Create a new system tray icon.
---@param opts wintray.Opts? # Optional initial configuration
---@return wintray.Tray|nil tray # The tray userdata, or nil on failure
---@return string? err # Error message when tray is nil
---@overload fun(): wintray.Tray|nil, string?
function wintray.new(opts) end

return wintray
