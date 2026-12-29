/* Embedded host smoke test for lua-wintray (Windows only).
 *
 * Embeds a Lua 5.4, 5.5 or LuaJIT state, statically registers the wintray module with
 * luaL_requiref(L, "wintray", luaopen_wintray, 1) (no wintray.dll needed on
 * disk), runs the shared tests/smoke.lua script against a real tray icon,
 * then verifies the host keeps executing: the Lua state remains usable after
 * the script and the Win32 message loop keeps dispatching.
 *
 * Queue preservation, in two separate phases while a tray icon is open:
 *   Phase A (sentinel): the host posts a message to its own sentinel HWND.
 *     tray:poll(0) must leave it queued; the host then drains and dispatches
 *     it, confirming the sentinel window received it exactly once.
 *   Phase B (WM_QUIT): after the host drains all other queued work,
 *     PostQuitMessage(17) is issued. A PM_NOREMOVE peek must return exactly
 *     WM_QUIT with exit code 17 both before and after tray:poll(0); the host
 *     then consumes it explicitly. Peeking unfiltered and asserting the
 *     message and wParam avoids relying on filtered WM_QUIT retrieval.
 * Every precheck asserts the message is actually queued first, so an empty
 * queue can never produce a fake pass. The foreground window is checked to
 * be untouched throughout.
 *
 * Usage: embedded_smoke [path-to-smoke.lua]
 * Exit code 0 = pass, 1 = fail.
 */
#include <windows.h>
#include <stdio.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#ifndef LUA_OK
#define LUA_OK 0
#endif

/* Provided by src/wintray_lua.c, linked in statically via wintray_static. */
extern int luaopen_wintray(lua_State *L);

#define WM_SENTINEL (WM_APP + 1)
#define WM_QUIT_CODE 17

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

/* Host drain: dispatch everything queued for this thread. Returns the
 * number of WM_QUIT messages seen (expected 0 outside phase B). */
static int host_drain(void)
{
    MSG msg;
    int quits = 0;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            quits++;
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return quits;
}

int main(int argc, char **argv)
{
    const char *script = argc > 1 ? argv[1] : "tests/smoke.lua";
    /* Derive the wintray.app smoke script path by replacing the filename. */
    char app_script[MAX_PATH];
    const char *last_sep = strrchr(script, '\\');
    if (!last_sep) last_sep = strrchr(script, '/');
    if (last_sep) {
        size_t dir_len = (size_t)(last_sep - script + 1);
        _snprintf_s(app_script, sizeof app_script, _TRUNCATE,
                    "%.*sapp_smoke.lua", (int)dir_len, script);
    } else {
        strcpy_s(app_script, sizeof app_script, "tests/app_smoke.lua");
    }
    HWND foreground_before = GetForegroundWindow();
    HINSTANCE instance = GetModuleHandle(NULL);
    HWND sentinel = NULL;
    lua_State *L = NULL;
    MSG msg;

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
#if LUA_VERSION_NUM == 501
    /* LuaJIT uses the 5.1 API: publish the module in package.loaded and _G. */
    luaopen_wintray(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "wintray");
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "loaded");
    lua_pushvalue(L, -3);
    lua_setfield(L, -2, "wintray");
    lua_pop(L, 3);
#else
    luaL_requiref(L, "wintray", luaopen_wintray, 1);
    lua_pop(L, 1);
#endif

    lua_getglobal(L, "wintray");
    check(lua_istable(L, -1),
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

    /* Run the wintray.app ergonomic layer smoke test. The script
     * resolves its own package.path to find lua/wintray/app.lua. */
    if (luaL_dofile(L, app_script) != LUA_OK) {
        fprintf(stderr, "FAIL - app smoke script error: %s\n",
                lua_tostring(L, -1));
        lua_close(L);
        DestroyWindow(sentinel);
        return 1;
    }
    printf("ok - app smoke script ran to completion "
           "(app.new/step/setters/quit/close)\n");

    if (luaL_dostring(L, "assert(_G.__wintray_app_smoke_ok == true)") == LUA_OK) {
        printf("ok - Lua state still executable after app smoke script\n");
    } else {
        fprintf(stderr, "FAIL - post-app-script Lua check: %s\n",
                lua_tostring(L, -1));
        g_failures++;
    }

    /* Open a tray that stays open across both queue phases. */
    if (run_lua(L,
            "_G.__tray = assert(wintray.new{tooltip = 'queue phases'})",
            "queue-phase tray creation")) {

        /* --- Phase A: host-owned sentinel window message ---------------
         * The tray must not consume messages addressed to other windows. */
        PostMessageW(sentinel, WM_SENTINEL, 111, 222);
        check(PeekMessage(&msg, sentinel, WM_SENTINEL, WM_SENTINEL,
                          PM_NOREMOVE) != 0,
              "sentinel message queued before poll(0)");

        run_lua(L,
                "local e = __tray:poll(0);"
                "assert(e == nil or type(e) == 'table')",
                "tray:poll(0) during sentinel phase");

        check(PeekMessage(&msg, sentinel, WM_SENTINEL, WM_SENTINEL,
                          PM_NOREMOVE) != 0,
              "sentinel message still queued after poll(0)");

        /* Host explicitly drains: dispatch to its own window. */
        check(host_drain() == 0, "no WM_QUIT during sentinel phase");
        check(g_sentinel_hits == 1,
              "sentinel window received its message exactly once");

        /* --- Phase B: WM_QUIT with a known exit code -------------------
         * Drain all other queued work first so WM_QUIT is the only
         * message in the queue when it is posted. */
        check(host_drain() == 0, "queue clean before PostQuitMessage");
        PostQuitMessage(WM_QUIT_CODE);

        /* PM_NOREMOVE must surface exactly WM_QUIT with code 17. */
        check(PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE) != 0
              && msg.message == WM_QUIT && msg.wParam == WM_QUIT_CODE,
              "WM_QUIT (code 17) queued before poll(0)");

        run_lua(L,
                "local e = __tray:poll(0);"
                "assert(e == nil or type(e) == 'table')",
                "tray:poll(0) during WM_QUIT phase");

        /* The tray must leave WM_QUIT queued, code intact. */
        check(PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE) != 0
              && msg.message == WM_QUIT && msg.wParam == WM_QUIT_CODE,
              "WM_QUIT (code 17) still queued after poll(0)");

        /* Host explicitly consumes WM_QUIT. */
        check(PeekMessage(&msg, NULL, 0, 0, PM_REMOVE) != 0
              && msg.message == WM_QUIT && msg.wParam == WM_QUIT_CODE,
              "host explicitly consumed WM_QUIT (code 17)");

        run_lua(L, "if _G.__tray then __tray:close() end",
                "queue-phase tray close");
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
