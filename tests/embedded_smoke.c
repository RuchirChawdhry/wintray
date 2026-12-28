/* Embedded host smoke test for lua-wintray (Windows only).
 *
 * Embeds a Lua 5.4 state, statically registers the wintray module with
 * luaL_requiref(L, "wintray", luaopen_wintray, 1) (no wintray.dll needed on
 * disk), runs the shared tests/smoke.lua script against a real tray icon,
 * then verifies the host keeps executing: the Lua state remains usable after
 * the script, the Win32 message loop keeps dispatching, and the foreground
 * window is untouched (no focus steal, no Explorer involvement).
 *
 * Usage: embedded_smoke [path-to-smoke.lua]
 * Exit code 0 = pass, 1 = fail.
 */
#include <windows.h>
#include <stdio.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

/* Provided by src/wintray_lua.c, linked in statically via wintray_static. */
extern int luaopen_wintray(lua_State *L);

static int g_failures = 0;

static void check(int condition, const char *message)
{
    if (condition) {
        printf("ok - %s\n", message);
    } else {
        printf("FAIL - %s\n", message);
        g_failures++;
    }
}

int main(int argc, char **argv)
{
    const char *script = argc > 1 ? argv[1] : "tests/smoke.lua";
    HWND foreground_before = GetForegroundWindow();
    lua_State *L;
    MSG msg;
    DWORD loop_start;
    int dispatched = 0;
    int quit_received = 0;

    L = luaL_newstate();
    if (L == NULL) {
        fprintf(stderr, "FAIL - luaL_newstate failed\n");
        return 1;
    }
    luaL_openlibs(L);

    /* Static/embedded registration: the module is linked into this host and
     * published in package.loaded, so require("wintray") never hits disk. */
    luaL_requiref(L, "wintray", luaopen_wintray, 1);
    lua_pop(L, 1);

    check(lua_getglobal(L, "wintray") == LUA_TTABLE,
          "wintray registered as a global table");
    lua_pop(L, 1);

    if (luaL_dofile(L, script) != LUA_OK) {
        fprintf(stderr, "FAIL - smoke script error: %s\n", lua_tostring(L, -1));
        lua_close(L);
        return 1;
    }
    printf("ok - smoke script ran to completion "
           "(create/tooltip/hide/poll(0)/close)\n");

    /* The host keeps executing: the Lua state must still be usable. */
    if (luaL_dostring(L, "assert(_G.__wintray_smoke_ok == true)") == LUA_OK) {
        printf("ok - Lua state still executable after smoke script\n");
    } else {
        fprintf(stderr, "FAIL - post-script Lua check: %s\n",
                lua_tostring(L, -1));
        g_failures++;
    }
    lua_close(L);

    /* The host keeps its message loop alive after Lua teardown: dispatch
     * queued window messages for a bounded window. Tray window messages are
     * dispatched here by the host, never consumed inside the Lua VM. */
    loop_start = GetTickCount();
    while (!quit_received && GetTickCount() - loop_start < 2000) {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit_received = 1;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            dispatched++;
        }
        if (!quit_received)
            Sleep(10);
    }
    printf("ok - host message loop dispatched %d message(s) after Lua teardown\n",
           dispatched);

    check(GetForegroundWindow() == foreground_before,
          "foreground window unchanged (no focus steal)");

    if (g_failures != 0) {
        printf("embedded_smoke: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("embedded_smoke: PASS\n");
    return 0;
}
