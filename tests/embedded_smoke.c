/* Embedded host smoke test for lua-wintray (Windows only).
 *
 * Embeds a Lua 5.4 state, statically registers the wintray module with
 * luaL_requiref(L, "wintray", luaopen_wintray, 1) (no wintray.dll needed on
 * disk), runs the shared tests/smoke.lua script against a real tray icon,
 * then verifies the host keeps executing: the Lua state remains usable after
 * the script and the Win32 message loop keeps dispatching.
 *
 * Queue preservation: while a tray icon is open, the host posts a message to
 * its own sentinel HWND and WM_QUIT to the thread queue. tray:poll(0) must
 * leave both queued; the host then drains them explicitly and confirms the
 * sentinel window actually received its message (no fake pass on an empty
 * queue). The foreground window is checked to be untouched throughout.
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

#define WM_SENTINEL (WM_APP + 1)

static int g_failures = 0;
static int g_sentinel_hits = 0;

static void check(int condition, const char *message)
{
    if (condition) {
        printf("ok - %s\n", message);
    } else {
        printf("FAIL - %s\n", message);
        g_failures++;
    }
}

static int run_lua(lua_State *L, const char *chunk, const char *what)
{
    if (luaL_dostring(L, chunk) != LUA_OK) {
        fprintf(stderr, "FAIL - %s: %s\n", what, lua_tostring(L, -1));
        g_failures++;
        return 0;
    }
    return 1;
}

static LRESULT CALLBACK SentinelWndProc(HWND hwnd, UINT msg,
                                        WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SENTINEL) {
        g_sentinel_hits++;
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

int main(int argc, char **argv)
{
    const char *script = argc > 1 ? argv[1] : "tests/smoke.lua";
    HWND foreground_before = GetForegroundWindow();
    HINSTANCE instance = GetModuleHandle(NULL);
    HWND sentinel = NULL;
    lua_State *L = NULL;
    MSG msg;
    int quit_seen = 0;

    /* Host-owned sentinel window (not shown; never takes focus). */
    {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SentinelWndProc;
        wc.hInstance = instance;
        wc.lpszClassName = L"WintraySmokeSentinel";
        if (!RegisterClassExW(&wc)) {
            fprintf(stderr, "FAIL - RegisterClassExW\n");
            return 1;
        }
        sentinel = CreateWindowExW(0, L"WintraySmokeSentinel", L"sentinel",
                                   WS_OVERLAPPED, 0, 0, 0, 0,
                                   NULL, NULL, instance, NULL);
        if (sentinel == NULL) {
            fprintf(stderr, "FAIL - CreateWindowExW\n");
            return 1;
        }
    }
    printf("ok - host-owned sentinel HWND created\n");

    L = luaL_newstate();
    if (L == NULL) {
        fprintf(stderr, "FAIL - luaL_newstate failed\n");
        DestroyWindow(sentinel);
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
        DestroyWindow(sentinel);
        return 1;
    }
    printf("ok - smoke script ran to completion "
           "(new/tooltip/visible/menu/poll/notify/close)\n");

    /* The host keeps executing: the Lua state must still be usable. */
    if (luaL_dostring(L, "assert(_G.__wintray_smoke_ok == true)") == LUA_OK) {
        printf("ok - Lua state still executable after smoke script\n");
    } else {
        fprintf(stderr, "FAIL - post-script Lua check: %s\n",
                lua_tostring(L, -1));
        g_failures++;
    }

    /* --- Queue preservation -------------------------------------------
     * Open a tray, post a host window message and WM_QUIT, then let the
     * tray poll(0). Neither host message may be consumed by the tray. */
    if (run_lua(L,
            "_G.__tray = assert(wintray.new{tooltip = 'sentinel phase'})",
            "sentinel-phase tray creation")) {
        PostMessageW(sentinel, WM_SENTINEL, 111, 222);
        PostQuitMessage(0);

        /* Guard against a fake pass: both messages must actually be queued
         * before the tray polls. */
        check(PeekMessage(&msg, sentinel, WM_SENTINEL, WM_SENTINEL,
                          PM_NOREMOVE) != 0,
              "sentinel message queued before poll(0)");
        check(PeekMessage(&msg, NULL, WM_QUIT, WM_QUIT, PM_NOREMOVE) != 0,
              "WM_QUIT queued before poll(0)");

        run_lua(L,
                "local e = __tray:poll(0);"
                "assert(e == nil or type(e) == 'table')",
                "tray:poll(0) during sentinel phase");

        /* Both must still be queued after poll(0). */
        check(PeekMessage(&msg, sentinel, WM_SENTINEL, WM_SENTINEL,
                          PM_NOREMOVE) != 0,
              "sentinel message still queued after poll(0)");
        check(PeekMessage(&msg, NULL, WM_QUIT, WM_QUIT, PM_NOREMOVE) != 0,
              "WM_QUIT still queued after poll(0)");

        /* Host explicitly drains: dispatch the window message to its own
         * window, consume WM_QUIT deliberately. */
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit_seen = 1;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        check(quit_seen == 1, "host consumed WM_QUIT explicitly");
        check(g_sentinel_hits == 1,
              "sentinel window received its dispatched message");

        run_lua(L, "if _G.__tray then _G.__tray:close() end",
                "sentinel-phase tray close");
    }

    lua_close(L);

    /* The host keeps its message loop alive after Lua teardown: dispatch
     * queued window messages for a bounded window. */
    {
        DWORD loop_start = GetTickCount();
        int quit_received = 0;
        int dispatched = 0;
        while (!quit_received && GetTickCount() - loop_start < 1000) {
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
    }

    DestroyWindow(sentinel);

    check(GetForegroundWindow() == foreground_before,
          "foreground window unchanged (no focus steal)");

    if (g_failures != 0) {
        printf("embedded_smoke: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("embedded_smoke: PASS\n");
    return 0;
}
