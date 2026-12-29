/* lua-wintray Lua binding. Windows only. Wraps src/wintray_core.h.
 *
 * Supports PUC Lua 5.4/5.5 natively and LuaJIT / Lua 5.1 via the compat
 * shim below. No FFI dependency. ABI-specific builds are the build
 * system's concern; this source is ABI-agnostic.
 *
 * Error model:
 *   - Native failures (wt_* returns 0 or -1) -> return nil, error_string
 *   - Validation errors (wrong type, embedded NUL, closed tray,
 *     out-of-range values, duplicate IDs, non-string arguments)
 *     -> conventional Lua error via luaL_error / luaL_argcheck
 *
 * The binding never calls into the Lua VM from WndProc and never exits
 * the host process. All string arguments are strictly type-checked
 * (lua_type == LUA_TSTRING) to reject number coercion and embedded NUL
 * bytes.
 *
 * Thread affinity: all tray operations including close() and __gc must
 * be called from the thread that created the tray. wt_destroy returns
 * 0 on wrong thread / reentrant call / DestroyWindow failure; close()
 * surfaces this as nil,error and retains the handle for retry.
 */
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <windows.h>
#include <wchar.h>

#include <lua.h>
#include <lauxlib.h>

#include "wintray_core.h"

#if defined(WINTRAY_EXPECT_LUA_ABI) && LUA_VERSION_NUM != WINTRAY_EXPECT_LUA_ABI
#error WinTray Lua header ABI does not match the selected runtime
#endif

/* ------------------------------------------------------------------ */
/* Compatibility shim: Lua 5.1 (LuaJIT)                                */
/* ------------------------------------------------------------------ */
#if LUA_VERSION_NUM == 501

#ifndef lua_rawlen
#define lua_rawlen(L, i) lua_objlen(L, i)
#endif

static void wt_luaL_setfuncs(lua_State *L, const luaL_Reg *l, int nup) {
    luaL_checkstack(L, nup, "too many upvalues");
    for (; l->name != NULL; l++) {
        int i;
        for (i = 0; i < nup; i++)  /* copy upvalues to the top */
            lua_pushvalue(L, -nup);
        lua_pushcclosure(L, l->func, nup);
        lua_setfield(L, -(nup + 2), l->name);
    }
    lua_pop(L, nup);
}
#define luaL_setfuncs(L, l, n) wt_luaL_setfuncs(L, l, n)

#ifndef luaL_newlib
#define luaL_newlib(L, l) (lua_newtable(L), luaL_setfuncs(L, l, 0))
#endif

#ifndef lua_absindex
#define lua_absindex(L, i) \
    ((i) > 0 || (i) <= LUA_REGISTRYINDEX ? (i) : lua_gettop(L) + (i) + 1)
#endif

#ifndef LUA_OK
#define LUA_OK 0
#endif

#endif /* LUA_VERSION_NUM == 501 */

/* ------------------------------------------------------------------ */
/* Module internals                                                    */
/* ------------------------------------------------------------------ */

#define WINTRAY_METATABLE "wintray.tray"
#define WT_MAX_MENU_ITEMS 256

typedef struct {
    wt_tray *tray;
    int closed;
} lua_wintray_t;

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/* Strict string check: reject non-string types (no number coercion,
 * which would create unanchored temporary strings). Also reject
 * embedded NUL bytes. Raises a Lua error on failure. */
static const char *wt_lua_checkstring(lua_State *L, int idx, size_t *len) {
    if (lua_type(L, idx) != LUA_TSTRING) {
        luaL_error(L, "string expected, got %s",
                   lua_typename(L, lua_type(L, idx)));
    }
    const char *s = lua_tolstring(L, idx, len);
    luaL_argcheck(L, strlen(s) == *len, idx, "string contains embedded NUL");
    return s;
}

/* Fetch the tray userdata, raising a Lua error if wrong type or closed. */
static lua_wintray_t *wt_lua_checktray(lua_State *L, int idx) {
    lua_wintray_t *ud =
        (lua_wintray_t *)luaL_checkudata(L, idx, WINTRAY_METATABLE);
    luaL_argcheck(L, !ud->closed && ud->tray != NULL, idx, "tray is closed");
    return ud;
}

/* Push nil, error_message for a native failure. Returns 2. */
static int wt_lua_push_error(lua_State *L, const char *fallback) {
    const char *err = wt_last_error();
    lua_pushnil(L);
    lua_pushstring(L, (err != NULL && err[0] != '\0') ? err : fallback);
    return 2;
}

/* Raw field read: push the value of field `key` from the table at `tidx`.
 * Bypasses __index metamethods to avoid transient unanchored strings. */
/* Lua 5.1/JIT luaL_checkinteger may truncate fractional values. Validate
 * the bounded number before converting so all supported ABIs agree. */
static int wt_lua_int_range(lua_State *L, int idx, int min, int max,
                            const char *name) {
    lua_Number n;
    int value;
    if (lua_type(L, idx) != LUA_TNUMBER)
        return luaL_error(L, "%s must be an integer", name);
    n = lua_tonumber(L, idx);
    if (!(n >= (lua_Number)min && n <= (lua_Number)max))
        return luaL_error(L, "%s out of range [%d, %d]", name, min, max);
    value = (int)n;
    if ((lua_Number)value != n)
        return luaL_error(L, "%s must be an integer", name);
    return value;
}
static void wt_lua_rawgetfield(lua_State *L, int tidx, const char *key) {
    tidx = lua_absindex(L, tidx);
    lua_pushstring(L, key);
    lua_rawget(L, tidx);
}

/* Map a system icon name string to the WT_SYSTEM_* enum. Raises a Lua
 * error on unknown names. */
static wt_system_icon wt_lua_system_icon_name(lua_State *L,
                                               const char *name) {
    if (strcmp(name, "application") == 0) return WT_SYSTEM_APPLICATION;
    if (strcmp(name, "information") == 0) return WT_SYSTEM_INFORMATION;
    if (strcmp(name, "warning") == 0)     return WT_SYSTEM_WARNING;
    if (strcmp(name, "error") == 0)       return WT_SYSTEM_ERROR;
    if (strcmp(name, "question") == 0)    return WT_SYSTEM_QUESTION;
    if (strcmp(name, "shield") == 0)      return WT_SYSTEM_SHIELD;
    luaL_error(L, "unknown system icon '%s' (expected one of: "
              "application, information, warning, error, "
              "question, shield)", name);
    return WT_SYSTEM_APPLICATION; /* unreachable */
}

/* Parse a Lua value into a wt_icon_source. Accepted forms:
 *   nil               -> returns 0 (caller uses default system icon)
 *   "path/to/icon"    -> WT_ICON_PATH (legacy string semantics)
 *   {system="info"}   -> WT_ICON_SYSTEM
 *   {dll="shell32.dll", index=42} -> WT_ICON_RESOURCE
 *
 * Returns 1 when src is filled, 0 when the value is nil. Raises a Lua
 * error on any structural, type, or range violation. String pointers
 * remain valid because the source table stays on the Lua stack for the
 * duration of the native call. */
static int wt_lua_parse_icon_source(lua_State *L, int idx,
                                     wt_icon_source *src) {
    int has_system, has_dll, has_index;
    idx = lua_absindex(L, idx);

    if (lua_isnil(L, idx))
        return 0;

    if (lua_type(L, idx) == LUA_TSTRING) {
        size_t len;
        src->type = WT_ICON_PATH;
        src->u.path.path = wt_lua_checkstring(L, idx, &len);
        return 1;
    }

    if (lua_type(L, idx) != LUA_TTABLE)
        return luaL_error(L, "icon must be a string, table, or nil, got %s",
                          lua_typename(L, lua_type(L, idx)));

    /* Read the three recognized fields. */
    wt_lua_rawgetfield(L, idx, "system");
    has_system = !lua_isnil(L, -1);
    if (has_system) {
        if (lua_type(L, -1) != LUA_TSTRING)
            return luaL_error(L, "icon.system must be a string");
        size_t slen;
        const char *name = wt_lua_checkstring(L, -1, &slen);
        src->u.system.name = wt_lua_system_icon_name(L, name);
    }
    lua_pop(L, 1);

    wt_lua_rawgetfield(L, idx, "dll");
    has_dll = !lua_isnil(L, -1);
    if (has_dll) {
        if (lua_type(L, -1) != LUA_TSTRING)
            return luaL_error(L, "icon.dll must be a string");
        size_t dlen;
        const char *dll = wt_lua_checkstring(L, -1, &dlen);
        luaL_argcheck(L, dlen > 0, -1, "icon.dll must not be empty");
        src->u.resource.module = dll;
    }
    lua_pop(L, 1);

    wt_lua_rawgetfield(L, idx, "index");
    has_index = !lua_isnil(L, -1);
    if (has_index)
        src->u.resource.ordinal = wt_lua_int_range(L, -1, 0, INT_MAX,
                                                   "icon.index");
    lua_pop(L, 1);

    /* Structural validation: exactly one coherent form. */
    if (has_system && (has_dll || has_index))
        return luaL_error(L, "icon table cannot mix 'system' with "
                          "'dll'/'index'");
    if (!has_system && (has_dll != has_index))
        return luaL_error(L, "icon table requires both 'dll' and 'index' "
                          "or neither");
    if (!has_system && !has_dll)
        return luaL_error(L, "icon table must contain 'system' or "
                          "'dll'+'index'");

    /* Reject unknown keys: iterate the table and allow only the three
     * recognized string keys. */
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        /* key at -2, value at -1 */
        if (lua_type(L, -2) != LUA_TSTRING) {
            lua_pop(L, 2);
            return luaL_error(L, "icon table keys must be strings");
        }
        {
            size_t klen;
            const char *key = lua_tolstring(L, -2, &klen);
            int known = (klen == 6 && memcmp(key, "system", 6) == 0) ||
                        (klen == 3 && memcmp(key, "dll", 3) == 0) ||
                        (klen == 5 && memcmp(key, "index", 5) == 0);
            if (!known) {
                lua_pop(L, 2);
                return luaL_error(L, "unknown icon field '%s'", key);
            }
        }
        lua_pop(L, 1);  /* pop value, keep key for next lua_next */
    }

    src->type = has_system ? WT_ICON_SYSTEM : WT_ICON_RESOURCE;
    return 1;
}

/* Safe metatable check: returns 1 if the value at `idx` is a userdata
 * whose metatable is exactly WINTRAY_METATABLE. Never raises.
 * Portable to Lua 5.1 (uses only lua_type, lua_getmetatable,
 * luaL_getmetatable, lua_rawequal). */
static int wt_lua_istray(lua_State *L, int idx) {
    if (lua_type(L, idx) != LUA_TUSERDATA)
        return 0;
    if (!lua_getmetatable(L, idx))
        return 0;
    luaL_getmetatable(L, WINTRAY_METATABLE);
    int match = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);  /* pop both metatables */
    return match;
}

/* ------------------------------------------------------------------ */
/* Module function: wintray.new(opts)                                  */
/* ------------------------------------------------------------------ */

static int wt_l_new(lua_State *L) {
    const char *tooltip = NULL;
    const char *guid = NULL;
    wt_icon_source icon_src;
    wt_icon_source *icon_ptr = NULL;
    size_t len;

    if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);

        wt_lua_rawgetfield(L, 1, "tooltip");
        if (!lua_isnil(L, -1))
            tooltip = wt_lua_checkstring(L, -1, &len);
        lua_pop(L, 1);

        wt_lua_rawgetfield(L, 1, "icon");
        if (wt_lua_parse_icon_source(L, -1, &icon_src))
            icon_ptr = &icon_src;
        lua_pop(L, 1);

        wt_lua_rawgetfield(L, 1, "guid");
        if (!lua_isnil(L, -1))
            guid = wt_lua_checkstring(L, -1, &len);
        lua_pop(L, 1);
    }

    /* Allocate userdata FIRST with a NULL native pointer and arm the
     * metatable. If lua_newuserdata OOM-longjmps, no native tray exists
     * to leak. If wt_create_ex fails, __gc sees tray==NULL and does nothing. */
    lua_wintray_t *ud =
        (lua_wintray_t *)lua_newuserdata(L, sizeof(lua_wintray_t));
    ud->tray = NULL;
    ud->closed = 0;

    luaL_getmetatable(L, WINTRAY_METATABLE);
    lua_setmetatable(L, -2);

    wt_tray *tray = wt_create_ex(tooltip, icon_ptr, guid);
    if (tray == NULL) {
        lua_pop(L, 1);  /* discard userdata; __gc is a no-op on NULL tray */
        return wt_lua_push_error(L, "wt_create_ex failed");
    }

    ud->tray = tray;
    return 1;  /* userdata is on top of the stack */
}

/* ------------------------------------------------------------------ */
/* Methods                                                             */
/* ------------------------------------------------------------------ */

static int wt_l_set_tooltip(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    size_t len;
    const char *tooltip = wt_lua_checkstring(L, 2, &len);

    if (!wt_set_tooltip(ud->tray, tooltip))
        return wt_lua_push_error(L, "wt_set_tooltip failed");

    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_set_icon(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    wt_icon_source icon_src;

    /* The original contract required a string argument; nil or a missing
     * argument is an error. An empty string selects the default icon. */
    luaL_argcheck(L, !lua_isnoneornil(L, 2), 2,
                  "icon source argument is required");

    wt_lua_parse_icon_source(L, 2, &icon_src);

    if (!wt_set_icon_ex(ud->tray, &icon_src))
        return wt_lua_push_error(L, "wt_set_icon_ex failed");

    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_set_visible(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    int visible = lua_toboolean(L, 2) ? 1 : 0;

    if (!wt_set_visible(ud->tray, visible))
        return wt_lua_push_error(L, "wt_set_visible failed");

    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_set_menu(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);

    size_t count = lua_rawlen(L, 2);
    if (count > WT_MAX_MENU_ITEMS)
        return luaL_error(L, "too many menu items (max %d)", WT_MAX_MENU_ITEMS);

    if (!lua_checkstack(L, 8))
        return luaL_error(L, "not enough Lua stack space");

    int ids[WT_MAX_MENU_ITEMS];
    size_t i;

    /* Pass 1: validate every item. Raises Lua errors before any
     * allocation, so a longjmp here leaks nothing. Stack usage is
     * bounded: one item table + one field value at a time. */
    for (i = 1; i <= count; i++) {
        lua_rawgeti(L, 2, (int)i);  /* push item table */
        int item_idx = lua_gettop(L);

        /* id: required, integer in [0, INT_MAX] */
        wt_lua_rawgetfield(L, item_idx, "id");
        {
            ids[i - 1] = wt_lua_int_range(L, -1, 0, INT_MAX, "menu id");
        }
        lua_pop(L, 1);

        /* duplicate check for positive (non-separator) IDs */
        if (ids[i - 1] > 0) {
            size_t j;
            for (j = 0; j < i - 1; j++) {
                if (ids[j] == ids[i - 1])
                    return luaL_error(L, "duplicate menu id %d", ids[i - 1]);
            }
        }

        /* label: required for non-separator (id>0), optional for
         * separator (id==0). If present, must be a strict string
         * (no number coercion) without embedded NUL. */
        wt_lua_rawgetfield(L, item_idx, "label");
        if (ids[i - 1] == 0) {
            if (!lua_isnil(L, -1)) {
                if (lua_type(L, -1) != LUA_TSTRING)
                    return luaL_error(L, "label must be a string");
                size_t len;
                const char *label = lua_tolstring(L, -1, &len);
                luaL_argcheck(L, strlen(label) == len, -1,
                              "label contains embedded NUL");
            }
        } else {
            if (lua_type(L, -1) != LUA_TSTRING)
                return luaL_error(L, "label must be a string");
            size_t len;
            const char *label = lua_tolstring(L, -1, &len);
            luaL_argcheck(L, strlen(label) == len, -1,
                          "label contains embedded NUL");
        }
        lua_pop(L, 1);

        /* enabled: optional; if present must be boolean. Default true. */
        wt_lua_rawgetfield(L, item_idx, "enabled");
        if (!lua_isnil(L, -1))
            luaL_argcheck(L, lua_isboolean(L, -1), -1,
                          "enabled must be a boolean");
        lua_pop(L, 1);

        /* checked: optional; if present must be boolean. Default false. */
        wt_lua_rawgetfield(L, item_idx, "checked");
        if (!lua_isnil(L, -1))
            luaL_argcheck(L, lua_isboolean(L, -1), -1,
                          "checked must be a boolean");
        lua_pop(L, 1);

        lua_pop(L, 1);  /* pop item table */
    }

    /* Pass 2: allocate and fill. All validation is done in pass 1, so
     * no Lua longjmp can occur during the fill loop. The only failure
     * mode is malloc, which is handled with clean up before luaL_error. */
    wt_menu_item *items = NULL;
    char *label_buf = NULL;

    if (count > 0) {
        /* Compute total label buffer size (first fill sub-pass). */
        size_t total_label_len = 0;
        for (i = 1; i <= count; i++) {
            lua_rawgeti(L, 2, (int)i);
            int item_idx = lua_gettop(L);

            wt_lua_rawgetfield(L, item_idx, "label");
            if (!lua_isnil(L, -1)) {
                size_t len;
                lua_tolstring(L, -1, &len);  /* safe: pass 1 validated */
                if (len >= (size_t)-1 - total_label_len)
                    return luaL_error(L, "menu labels too large");
                total_label_len += len + 1;
            }
            lua_pop(L, 1);

            lua_pop(L, 1);  /* pop item table */
        }

        items = (wt_menu_item *)malloc(count * sizeof(wt_menu_item));
        label_buf = (char *)malloc(total_label_len > 0 ? total_label_len : 1);
        if (items == NULL || label_buf == NULL) {
            free(items);
            free(label_buf);
            return luaL_error(L, "out of memory");
        }
        memset(items, 0, count * sizeof(wt_menu_item));
    }

    /* Fill items array. Raw reads only; no metamethods can fire. */
    char *label_ptr = label_buf;
    for (i = 1; i <= count; i++) {
        lua_rawgeti(L, 2, (int)i);
        int item_idx = lua_gettop(L);

        wt_lua_rawgetfield(L, item_idx, "id");
        items[i - 1].id = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);

        wt_lua_rawgetfield(L, item_idx, "label");
        if (!lua_isnil(L, -1)) {
            size_t len;
            const char *label = lua_tolstring(L, -1, &len);
            memcpy(label_ptr, label, len);
            label_ptr[len] = '\0';
            items[i - 1].label = label_ptr;
            label_ptr += len + 1;
        } else {
            items[i - 1].label = NULL;
        }
        lua_pop(L, 1);

        wt_lua_rawgetfield(L, item_idx, "enabled");
        if (lua_isnil(L, -1))
            items[i - 1].enabled = 1;  /* default true */
        else
            items[i - 1].enabled = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);

        wt_lua_rawgetfield(L, item_idx, "checked");
        if (lua_isnil(L, -1))
            items[i - 1].checked = 0;  /* default false */
        else
            items[i - 1].checked = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);

        lua_pop(L, 1);  /* pop item table */
    }

    /* Pass 3: call native and clean up. */
    int ok = wt_set_menu(ud->tray, items, count);
    free(items);
    free(label_buf);

    if (!ok)
        return wt_lua_push_error(L, "wt_set_menu failed");

    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_notify(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    size_t title_len, body_len;
    const char *title = wt_lua_checkstring(L, 2, &title_len);
    const char *body = wt_lua_checkstring(L, 3, &body_len);

    if (!wt_notify(ud->tray, title, body))
        return wt_lua_push_error(L, "wt_notify failed");

    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_poll(lua_State *L) {
    lua_wintray_t *ud = wt_lua_checktray(L, 1);
    int timeout_ms = 0;

    if (!lua_isnoneornil(L, 2)) {
        timeout_ms = wt_lua_int_range(L, 2, -1, INT_MAX, "timeout_ms");
    }

    wt_event event;
    int result = wt_poll(ud->tray, timeout_ms, &event);

    if (result < 0)
        return wt_lua_push_error(L, "wt_poll failed");
    if (result == 0) {
        lua_pushnil(L);
        return 1;
    }

    /* result == 1: push the event table */
    const char *type_str = "unknown";
    switch (event.type) {
    case WT_EVENT_ACTIVATE:         type_str = "activate";         break;
    case WT_EVENT_CONTEXT:          type_str = "context";          break;
    case WT_EVENT_DOUBLE_CLICK:     type_str = "double_click";     break;
    case WT_EVENT_MENU:             type_str = "menu";             break;
    case WT_EVENT_TASKBAR_CREATED:  type_str = "taskbar_created";  break;
    default: break;
    }

    lua_createtable(L, 0, 4);

    lua_pushstring(L, type_str);
    lua_setfield(L, -2, "type");

    lua_pushinteger(L, event.id);
    lua_setfield(L, -2, "id");

    lua_pushinteger(L, event.x);
    lua_setfield(L, -2, "x");

    lua_pushinteger(L, event.y);
    lua_setfield(L, -2, "y");

    return 1;
}

/* close() is a public method. Validates its argument via
 * luaL_checkudata. On wt_destroy failure (wrong thread, reentrant,
 * or DestroyWindow failure) returns nil,error and RETAINS the handle
 * so the user can retry from the correct thread. Idempotent: calling
 * close() on an already-closed tray returns true. */
static int wt_l_close(lua_State *L) {
    lua_wintray_t *ud =
        (lua_wintray_t *)luaL_checkudata(L, 1, WINTRAY_METATABLE);

    if (ud->closed || ud->tray == NULL) {
        lua_pushboolean(L, 1);  /* already closed: idempotent success */
        return 1;
    }

    int result = wt_destroy(ud->tray);
    if (result) {
        ud->tray = NULL;
        ud->closed = 1;
        lua_pushboolean(L, 1);
        return 1;
    }

    /* Destroy failed: retain handle for retry. */
    return wt_lua_push_error(L, "wt_destroy failed");
}

/* __gc must never raise and must never treat arbitrary userdata as a
 * tray. Uses wt_lua_istray (safe metatable comparison via
 * lua_rawequal, portable to Lua 5.1) instead of luaL_checkudata.
 * Best-effort destroy: if wt_destroy fails (wrong thread), the native
 * resources may leak, but __gc cannot report errors. Users must call
 * close() explicitly from the owner thread for reliable cleanup. */
static int wt_l_gc(lua_State *L) {
    if (!wt_lua_istray(L, 1))
        return 0;

    lua_wintray_t *ud = (lua_wintray_t *)lua_touserdata(L, 1);
    if (ud != NULL && !ud->closed && ud->tray != NULL) {
        wt_destroy(ud->tray);  /* best-effort; result ignored in __gc */
        ud->tray = NULL;
        ud->closed = 1;
    }
    return 0;
}

static int wt_l_tostring(lua_State *L) {
    if (!wt_lua_istray(L, 1)) {
        lua_pushliteral(L, "wintray.tray: (not a tray)");
        return 1;
    }

    lua_wintray_t *ud = (lua_wintray_t *)lua_touserdata(L, 1);
    if (ud == NULL || ud->closed || ud->tray == NULL)
        lua_pushliteral(L, "wintray.tray: closed");
    else
        lua_pushfstring(L, "wintray.tray: %p", (void *)ud->tray);
    return 1;
}


/* Opt-in local, single-receiver mailslots. No tray HWND, worker, protocol,
 * or Lua callback is created by loading WinTray. Payloads are opaque bytes. */
#define WT_MAILSLOT_METATABLE "wintray.mailslot"
#define WT_MAILSLOT_NAME_MAX 80
#define WT_MAILSLOT_DEFAULT 4096
#define WT_MAILSLOT_MAX 65536
#define WT_MAILSLOT_PREFIX L"\\\\.\\mailslot\\WinTray\\"

typedef struct { HANDLE handle; DWORD max_message; } wt_lua_slot;

static void wt_slot_path(lua_State *L, int idx, wchar_t *path) {
    size_t len, i, prefix = wcslen(WT_MAILSLOT_PREFIX);
    const char *name = wt_lua_checkstring(L, idx, &len);
    luaL_argcheck(L, len > 0 && len <= WT_MAILSLOT_NAME_MAX, idx,
                  "slot name must contain 1-80 characters");
    wcscpy_s(path, prefix + WT_MAILSLOT_NAME_MAX + 1, WT_MAILSLOT_PREFIX);
    for (i = 0; i < len; i++) {
        char c = name[i];
        luaL_argcheck(L, (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.',
                     idx, "slot names use only A-Z, a-z, 0-9, -, _, .");
        path[prefix + i] = (wchar_t)c;
    }
    path[prefix + len] = L'\0';
    luaL_argcheck(L, strcmp(name, ".") != 0 && strcmp(name, "..") != 0,
                  idx, "invalid slot name");
}

static int wt_slot_error(lua_State *L, const char *operation, DWORD code) {
    lua_pushnil(L);
    lua_pushfstring(L, "%s failed (Win32 error %d)", operation, (int)code);
    return 2;
}

static wt_lua_slot *wt_slot_check(lua_State *L) {
    return (wt_lua_slot *)luaL_checkudata(L, 1, WT_MAILSLOT_METATABLE);
}

static int wt_slot_open(lua_State *L) {
    wchar_t path[sizeof(WT_MAILSLOT_PREFIX) / sizeof(wchar_t) + WT_MAILSLOT_NAME_MAX];
    DWORD max_message = (DWORD)(lua_isnoneornil(L, 2) ? WT_MAILSLOT_DEFAULT :
        wt_lua_int_range(L, 2, 1, WT_MAILSLOT_MAX, "maximum message size"));
    wt_slot_path(L, 1, path);
    wt_lua_slot *slot = (wt_lua_slot *)lua_newuserdata(L, sizeof(*slot));
    slot->handle = INVALID_HANDLE_VALUE;
    slot->max_message = max_message;
    luaL_getmetatable(L, WT_MAILSLOT_METATABLE);
    lua_setmetatable(L, -2);
    /* Timeout zero: ReadFile never waits for a message. Default Windows ACL. */
    slot->handle = CreateMailslotW(path, max_message, 0, NULL);
    if (slot->handle == INVALID_HANDLE_VALUE)
        return wt_slot_error(L, "CreateMailslotW", GetLastError());
    return 1;
}

static int wt_slot_send(lua_State *L) {
    wchar_t path[sizeof(WT_MAILSLOT_PREFIX) / sizeof(wchar_t) + WT_MAILSLOT_NAME_MAX];
    size_t len;
    DWORD wrote = 0, code = 0;
    wt_slot_path(L, 1, path);
    luaL_argcheck(L, lua_type(L, 2) == LUA_TSTRING, 2, "raw string expected");
    const char *payload = lua_tolstring(L, 2, &len);
    luaL_argcheck(L, len > 0 && len <= WT_MAILSLOT_MAX, 2,
                  "payload must contain 1-65536 bytes");
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return wt_slot_error(L, "CreateFileW(mailslot)", GetLastError());
    BOOL ok = WriteFile(h, payload, (DWORD)len, &wrote, NULL);
    if (!ok) code = GetLastError();
    CloseHandle(h);
    if (!ok) return wt_slot_error(L, "WriteFile(mailslot)", code);
    if (wrote != (DWORD)len) {
        lua_pushnil(L);
        lua_pushliteral(L, "mailslot short write");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int wt_slot_poll(lua_State *L) {
    wt_lua_slot *slot = wt_slot_check(L);
    DWORD size = 0, count = 0, got = 0;
    luaL_argcheck(L, slot->handle != INVALID_HANDLE_VALUE, 1, "mailslot is closed");
    if (!GetMailslotInfo(slot->handle, NULL, &size, &count, NULL))
        return wt_slot_error(L, "GetMailslotInfo", GetLastError());
    if (size == MAILSLOT_NO_MESSAGE || count == 0) {
        lua_pushnil(L);
        return 1;
    }
    if (size > slot->max_message) {
        lua_pushnil(L);
        lua_pushliteral(L, "mailslot message exceeds configured maximum");
        return 2;
    }
    /* Lua-owned scratch buffer, safe even if lua_pushlstring raises. */
    char *buffer = (char *)lua_newuserdata(L, size ? size : 1);
    if (!ReadFile(slot->handle, buffer, size ? size : 1, &got, NULL))
        return wt_slot_error(L, "ReadFile(mailslot)", GetLastError());
    lua_pushlstring(L, buffer, got);
    return 1;
}

static int wt_slot_close(lua_State *L) {
    wt_lua_slot *slot = wt_slot_check(L);
    if (slot->handle != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(slot->handle))
            return wt_slot_error(L, "CloseHandle(mailslot)", GetLastError());
        slot->handle = INVALID_HANDLE_VALUE;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int wt_slot_gc(lua_State *L) {
    wt_lua_slot *slot = wt_slot_check(L);
    if (slot->handle != INVALID_HANDLE_VALUE) {
        CloseHandle(slot->handle);
        slot->handle = INVALID_HANDLE_VALUE;
    }
    return 0;
}

static const luaL_Reg wt_slot_methods[] = {
    {"poll", wt_slot_poll}, {"close", wt_slot_close}, {NULL, NULL}
};
static const luaL_Reg wt_slot_functions[] = {
    {"open", wt_slot_open}, {"send", wt_slot_send}, {NULL, NULL}
};

static void wt_slot_register(lua_State *L) {
    if (luaL_newmetatable(L, WT_MAILSLOT_METATABLE)) {
        lua_pushvalue(L, -1);
        lua_setfield(L, -2, "__index");
        luaL_setfuncs(L, wt_slot_methods, 0);
        lua_pushcfunction(L, wt_slot_gc);
        lua_setfield(L, -2, "__gc");
#if LUA_VERSION_NUM >= 504
        lua_pushcfunction(L, wt_slot_close);
        lua_setfield(L, -2, "__close");
#endif
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
    }
    lua_pop(L, 1);
    luaL_newlib(L, wt_slot_functions);
    lua_setfield(L, -2, "mailslot");
}

/* ------------------------------------------------------------------ */
/* Module registration                                                 */
/* ------------------------------------------------------------------ */

static const luaL_Reg wt_tray_methods[] = {
    {"set_tooltip", wt_l_set_tooltip},
    {"set_icon",    wt_l_set_icon},
    {"set_visible", wt_l_set_visible},
    {"set_menu",    wt_l_set_menu},
    {"notify",      wt_l_notify},
    {"poll",        wt_l_poll},
    {"close",       wt_l_close},
    {NULL, NULL}
};

static const luaL_Reg wt_module_funcs[] = {
    {"new", wt_l_new},
    {NULL, NULL}
};

#if defined(_WIN32)
__declspec(dllexport)
#endif
int luaopen_wintray(lua_State *L) {
    /* Create the tray userdata metatable (once). */
    if (luaL_newmetatable(L, WINTRAY_METATABLE)) {
        /* __index = metatable itself, so methods resolve directly. */
        lua_pushvalue(L, -1);
        lua_setfield(L, -2, "__index");

        /* Register methods into the metatable. */
        luaL_setfuncs(L, wt_tray_methods, 0);

        /* Garbage collection: never raises, safe metatable check. */
        lua_pushcfunction(L, wt_l_gc);
        lua_setfield(L, -2, "__gc");

        /* String representation: also safe metatable check. */
        lua_pushcfunction(L, wt_l_tostring);
        lua_setfield(L, -2, "__tostring");

        /* Lock the metatable: getmetatable() returns false instead
         * of the table, preventing users from inspecting or
         * replacing it. */
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");

#if LUA_VERSION_NUM >= 504
        /* Lua 5.4+ to-be-closed support. */
        lua_pushcfunction(L, wt_l_close);
        lua_setfield(L, -2, "__close");
#endif
    }
    lua_pop(L, 1);  /* pop metatable */

    /* Create the module table. */
    luaL_newlib(L, wt_module_funcs);
    wt_slot_register(L);
    return 1;
}
