/* lua-wintray Lua binding. Windows only. Wraps src/wintray_core.h.
 *
 * Supports PUC Lua 5.4/5.5 natively and LuaJIT / Lua 5.1 via the compat
 * shim below. No FFI dependency. ABI-specific builds are the build
 * system's concern; this source is ABI-agnostic.
 *
 * Error model:
 *   - Native failures (wt_* returns 0 or -1) -> return nil, error_string
 *   - Validation errors (wrong type, embedded NUL, closed tray)
 *     -> conventional Lua error via luaL_error / luaL_argcheck
 *
 * The binding never calls into the Lua VM from WndProc and never exits
 * the host process. All string arguments are validated to reject
 * embedded NUL bytes.
 */
#include <string.h>
#include <stdlib.h>

#include <lua.h>
#include <lauxlib.h>

#include "wintray_core.h"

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

typedef struct {
    wt_tray *tray;
    int closed;
} lua_wintray_t;

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/* Check a string argument and reject embedded NUL bytes.
 * Raises a Lua error on failure (conventional Lua validation). */
static const char *wt_lua_checkstring(lua_State *L, int idx, size_t *len) {
    const char *s = luaL_checklstring(L, idx, len);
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

/* ------------------------------------------------------------------ */
/* Module function: wintray.new(opts)                                  */
/* ------------------------------------------------------------------ */

static int wt_l_new(lua_State *L) {
    const char *tooltip = NULL;
    const char *icon_path = NULL;
    const char *guid = NULL;
    size_t len;

    if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);

        lua_getfield(L, 1, "tooltip");
        if (!lua_isnoneornil(L, -1))
            tooltip = wt_lua_checkstring(L, -1, &len);
        lua_pop(L, 1);

        lua_getfield(L, 1, "icon");
        if (!lua_isnoneornil(L, -1))
            icon_path = wt_lua_checkstring(L, -1, &len);
        lua_pop(L, 1);

        lua_getfield(L, 1, "guid");
        if (!lua_isnoneornil(L, -1))
            guid = wt_lua_checkstring(L, -1, &len);
        lua_pop(L, 1);
    }

    wt_tray *tray = wt_create(tooltip, icon_path, guid);
    if (tray == NULL)
        return wt_lua_push_error(L, "wt_create failed");

    lua_wintray_t *ud =
        (lua_wintray_t *)lua_newuserdata(L, sizeof(lua_wintray_t));
    ud->tray = tray;
    ud->closed = 0;

    luaL_getmetatable(L, WINTRAY_METATABLE);
    lua_setmetatable(L, -2);

    return 1;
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
    size_t len;
    const char *icon_path = wt_lua_checkstring(L, 2, &len);

    if (!wt_set_icon(ud->tray, icon_path))
        return wt_lua_push_error(L, "wt_set_icon failed");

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
    size_t i;

    /* Pass 1: validate every item. Raises Lua errors before any
     * allocation, so a longjmp here leaks nothing. */
    for (i = 1; i <= count; i++) {
        lua_rawgeti(L, 2, i);
        luaL_checktype(L, -1, LUA_TTABLE);

        lua_getfield(L, -1, "id");
        luaL_checkinteger(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, -1, "label");
        {
            size_t len;
            const char *label = luaL_checklstring(L, -1, &len);
            luaL_argcheck(L, strlen(label) == len, -1,
                          "label contains embedded NUL");
        }
        lua_pop(L, 1);

        lua_getfield(L, -1, "enabled");
        lua_pop(L, 1);

        lua_getfield(L, -1, "checked");
        lua_pop(L, 1);

        lua_pop(L, 1);  /* pop item table */
    }

    /* Pass 2: allocate and fill. Item tables stay on the stack so their
     * label strings remain anchored until wt_set_menu copies them. */
    wt_menu_item *items = NULL;
    if (count > 0) {
        items = (wt_menu_item *)malloc(count * sizeof(wt_menu_item));
        if (items == NULL)
            return luaL_error(L, "out of memory");
    }

    for (i = 1; i <= count; i++) {
        lua_rawgeti(L, 2, i);
        int item_idx = lua_gettop(L);

        lua_getfield(L, item_idx, "id");
        items[i - 1].id = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, item_idx, "label");
        items[i - 1].label = lua_tostring(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, item_idx, "enabled");
        items[i - 1].enabled = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);

        lua_getfield(L, item_idx, "checked");
        items[i - 1].checked = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);

        /* item table intentionally left on the stack */
    }

    int ok = wt_set_menu(ud->tray, items, count);
    free(items);

    /* Pop all item tables */
    lua_pop(L, (int)count);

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

    if (!lua_isnoneornil(L, 2))
        timeout_ms = (int)luaL_checkinteger(L, 2);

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

static int wt_l_close(lua_State *L) {
    lua_wintray_t *ud =
        (lua_wintray_t *)luaL_checkudata(L, 1, WINTRAY_METATABLE);
    if (!ud->closed && ud->tray != NULL) {
        wt_destroy(ud->tray);
        ud->tray = NULL;
        ud->closed = 1;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int wt_l_gc(lua_State *L) {
    lua_wintray_t *ud =
        (lua_wintray_t *)luaL_checkudata(L, 1, WINTRAY_METATABLE);
    if (!ud->closed && ud->tray != NULL) {
        wt_destroy(ud->tray);
        ud->tray = NULL;
        ud->closed = 1;
    }
    return 0;
}

static int wt_l_tostring(lua_State *L) {
    lua_wintray_t *ud =
        (lua_wintray_t *)luaL_checkudata(L, 1, WINTRAY_METATABLE);
    if (ud->closed || ud->tray == NULL)
        lua_pushliteral(L, "wintray.tray: closed");
    else
        lua_pushfstring(L, "wintray.tray: %p", (void *)ud->tray);
    return 1;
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

        /* Garbage collection. */
        lua_pushcfunction(L, wt_l_gc);
        lua_setfield(L, -2, "__gc");

        /* String representation. */
        lua_pushcfunction(L, wt_l_tostring);
        lua_setfield(L, -2, "__tostring");

#if LUA_VERSION_NUM >= 504
        /* Lua 5.4+ to-be-closed support. */
        lua_pushcfunction(L, wt_l_close);
        lua_setfield(L, -2, "__close");
#endif
    }
    lua_pop(L, 1);  /* pop metatable */

    /* Create the module table. */
    luaL_newlib(L, wt_module_funcs);
    return 1;
}
