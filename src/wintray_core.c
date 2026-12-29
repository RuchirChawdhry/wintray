/* wintray_core.c - Native Win32 system tray core for lua-wintray.
 *
 * Implements the contract in wintray_core.h using only Windows SDK APIs:
 * a hidden top-level HWND (deliberately NOT HWND_MESSAGE, so it receives
 * the "TaskbarCreated" broadcast), Shell_NotifyIconW with optional stable
 * GUID identity and NIM_SETVERSION(VERSION_4), Unicode end to end, and an
 * event queue that the WndProc only appends to - it never enters Lua.
 *
 * Every public function must be called on the thread that created the
 * tray (owner thread). wt_poll pumps messages addressed only to the
 * tray's own HWND and never consumes WM_QUIT, so an embedded host keeps
 * control of its own message loop. No PostQuitMessage/ExitProcess anywhere.
 */
#include "wintray_core.h"

#ifndef _WIN32
#error "wintray_core.c must be compiled for Windows"
#endif

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601 /* Vista+ APIs: SRW locks, NIF_SHOWTIP */
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <objbase.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Struct size as of Vista (through guidItem, up to hBalloonIcon);
 * some shells want this size for NIM_SETVERSION. */
#ifndef NOTIFYICONDATAW_V3_SIZE
#define NOTIFYICONDATAW_V3_SIZE (FIELD_OFFSET(NOTIFYICONDATAW, hBalloonIcon))
#endif

#define WT_QUEUE_CAP 128
#define WT_UID 1
/* Mouse callbacks can arrive as a specific button message plus a generic
 * one (NIN_SELECT / WM_CONTEXTMENU) for the same click; events within
 * this window are treated as duplicates. */
#define WT_DEDUP_MS 400

typedef struct {
    UINT id;          /* 0 => separator */
    wchar_t *label;   /* NULL => separator */
    int enabled;
    int checked;
} wt_menu_entry;

struct wt_tray {
    HWND hwnd;
    DWORD owner_thread;
    UINT callback_msg;
    UINT taskbar_created_msg;
    UINT uid;
    GUID guid;
    int has_guid;
    int visible;      /* host intent: icon should be in the notification area */
    int version4;     /* NIM_SETVERSION(VERSION_4) succeeded */
    HICON icon;       /* icon currently assigned to the tray */
    int icon_owned;   /* nonzero if DestroyIcon is required for t->icon */
    wchar_t *tooltip;
    wchar_t *icon_path;
    wt_menu_entry *menu;
    size_t menu_count;
    wt_event queue[WT_QUEUE_CAP];
    size_t q_head;
    size_t q_count;
    /* Duplicate-suppression state for mouse callbacks (see WT_DEDUP_MS). */
    DWORD last_lclick;
    int has_lclick;
    DWORD last_rclick;
    int has_rclick;
    int in_popup;     /* nonzero while the context menu is being tracked */
};

static LRESULT CALLBACK wt_wnd_proc(HWND hwnd, UINT message,
                                    WPARAM wparam, LPARAM lparam);

static wchar_t g_class_name[] = L"lua-wintray-core-window";
static ATOM g_class_atom = 0;
static LONG g_class_refs = 0;
static SRWLOCK g_class_lock = SRWLOCK_INIT;
static HINSTANCE g_module_inst = NULL;
static __declspec(thread) char t_last_error[256];

/* ------------------------------------------------------------------ */
/* diagnostics (thread-local, readable via wt_last_error)             */

static void clear_error(void) { t_last_error[0] = '\0'; }

static void set_error(const char *message) {
    _snprintf_s(t_last_error, sizeof t_last_error, _TRUNCATE, "%s", message);
}

static void set_error_os(const char *what) {
    DWORD err = GetLastError();
    _snprintf_s(t_last_error, sizeof t_last_error, _TRUNCATE,
                "%s failed (GetLastError=%lu)", what, err);
}

const char *wt_last_error(void) {
    return t_last_error[0] ? t_last_error : NULL;
}

/* ------------------------------------------------------------------ */
/* helpers                                                            */

static int check_tray(const wt_tray *t) {
    if (!t) { set_error("null tray handle"); return 0; }
    if (GetCurrentThreadId() != t->owner_thread) {
        set_error("call must be made on the thread that created the tray");
        return 0;
    }
    return 1;
}

/* UTF-8 -> UTF-16, strictly: invalid UTF-8 is an error, never silently
 * replaced. Returns NULL on invalid input or OOM. */
static wchar_t *utf8_to_wide(const char *utf8) {
    int needed;
    wchar_t *wide;
    if (!utf8) return NULL;
    needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                 utf8, -1, NULL, 0);
    if (needed <= 0) return NULL;
    wide = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
    if (!wide) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            utf8, -1, wide, needed) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

static void copy_wide(wchar_t *dst, size_t dst_chars, const wchar_t *src) {
    if (dst_chars == 0) return;
    wcsncpy_s(dst, dst_chars, src ? src : L"", dst_chars - 1);
}

/* HINSTANCE of the module containing this code: the host executable
 * when statically linked, this DLL when loaded dynamically. Resolving
 * by address avoids GetModuleHandleW(NULL), which would always name
 * the host exe. */
static HINSTANCE module_instance(void) {
    if (!g_module_inst) {
        HINSTANCE h = NULL;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCWSTR)(ULONG_PTR)&wt_wnd_proc, &h))
            g_module_inst = h;
        else
            g_module_inst = GetModuleHandleW(NULL);
    }
    return g_module_inst;
}

/* ------------------------------------------------------------------ */
/* event queue (owner thread only; WndProc runs on this thread too)   */

static int queue_push(wt_tray *t, wt_event_type type, int id, int x, int y) {
    size_t tail;
    if (t->q_count == WT_QUEUE_CAP) {
        set_error("event queue overflow; host must poll more often");
        return 0;
    }
    tail = (t->q_head + t->q_count) % WT_QUEUE_CAP;
    t->queue[tail].type = type;
    t->queue[tail].id = id;
    t->queue[tail].x = x;
    t->queue[tail].y = y;
    t->q_count++;
    return 1;
}

static int queue_pop(wt_tray *t, wt_event *event) {
    if (t->q_count == 0) return 0;
    *event = t->queue[t->q_head];
    t->q_head = (t->q_head + 1) % WT_QUEUE_CAP;
    t->q_count--;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Shell_NotifyIconW wrappers                                         */

static void fill_notify_data(const wt_tray *t, NOTIFYICONDATAW *nfd,
                             UINT flags) {
    ZeroMemory(nfd, sizeof *nfd);
    nfd->cbSize = sizeof *nfd;
    nfd->hWnd = t->hwnd;
    nfd->uID = t->uid;
    nfd->uFlags = flags;
    if (t->has_guid) {
        nfd->uFlags |= NIF_GUID;
        nfd->guidItem = t->guid;
    }
}

static void tray_set_version(wt_tray *t);

static int shell_add(wt_tray *t) {
    NOTIFYICONDATAW nfd;
    fill_notify_data(t, &nfd, NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP);
    nfd.uCallbackMessage = t->callback_msg;
    nfd.hIcon = t->icon;
    copy_wide(nfd.szTip, ARRAYSIZE(nfd.szTip), t->tooltip);
    return Shell_NotifyIconW(NIM_ADD, &nfd) != 0;
}

static int shell_modify_all(wt_tray *t) {
    NOTIFYICONDATAW nfd;
    fill_notify_data(t, &nfd, NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP);
    nfd.uCallbackMessage = t->callback_msg;
    nfd.hIcon = t->icon;
    copy_wide(nfd.szTip, ARRAYSIZE(nfd.szTip), t->tooltip);
    return Shell_NotifyIconW(NIM_MODIFY, &nfd) != 0;
}

static int tray_add(wt_tray *t) {
    if (shell_add(t)) {
        t->visible = 1;
        /* The shell drops the version on delete/re-add cycles, so every
         * successful ADD (create, visibility restore, TaskbarCreated)
         * must be followed by NIM_SETVERSION. */
        tray_set_version(t);
        return 1;
    }
    set_error_os("Shell_NotifyIconW(NIM_ADD)");
    return 0;
}

static int tray_delete(wt_tray *t) {
    NOTIFYICONDATAW nfd;
    fill_notify_data(t, &nfd, 0);
    if (!Shell_NotifyIconW(NIM_DELETE, &nfd)) {
        set_error_os("Shell_NotifyIconW(NIM_DELETE)");
        return 0;
    }
    t->visible = 0;
    return 1;
}

/* Version 4 changes the callback layout (wParam anchor coords, NIN_*
 * and WM_CONTEXTMENU codes) and balloon behavior. Some shells require
 * the V3 struct size for NIM_SETVERSION, so retry with it; failure is
 * non-fatal (legacy callback decoding is used). Must be called after
 * every successful NIM_ADD. */
static void tray_set_version(wt_tray *t) {
    NOTIFYICONDATAW nfd;
    fill_notify_data(t, &nfd, 0);
    nfd.uVersion = NOTIFYICON_VERSION_4;
    if (Shell_NotifyIconW(NIM_SETVERSION, &nfd)) { t->version4 = 1; return; }
    nfd.cbSize = NOTIFYICONDATAW_V3_SIZE;
    if (Shell_NotifyIconW(NIM_SETVERSION, &nfd)) { t->version4 = 1; return; }
    t->version4 = 0;
}

/* Strictly resolve a module path for WT_ICON_RESOURCE. An explicit path
 * (containing a directory separator) is used as-is. A bare DLL/EXE name
 * is ALWAYS resolved under the Windows System32 directory, even if a
 * same-name file exists in the current directory. Returns a newly
 * allocated wide string the caller must free, or NULL. */
static wchar_t *resolve_module_path_strict(const wchar_t *path) {
    wchar_t sys32[MAX_PATH];
    UINT len;
    size_t total;
    wchar_t *result;
    if (wcschr(path, L'\\') || wcschr(path, L'/')) {
        result = (wchar_t *)malloc((wcslen(path) + 1) * sizeof(wchar_t));
        if (result) wcscpy(result, path);
        return result;
    }
    len = GetSystemDirectoryW(sys32, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return NULL;
    total = (size_t)len + 1 + wcslen(path) + 1;
    result = (wchar_t *)malloc(total * sizeof(wchar_t));
    if (!result) return NULL;
    _snwprintf_s(result, total, _TRUNCATE, L"%s\\%s", sys32, path);
    return result;
}

/* Map a WT_SYSTEM_* enum to the Win32 IDI_* resource name. */
static LPCTSTR system_icon_id(wt_system_icon name) {
    switch (name) {
    case WT_SYSTEM_APPLICATION: return IDI_APPLICATION;
    case WT_SYSTEM_INFORMATION: return IDI_INFORMATION;
    case WT_SYSTEM_WARNING:     return IDI_WARNING;
    case WT_SYSTEM_ERROR:       return IDI_ERROR;
    case WT_SYSTEM_QUESTION:    return IDI_QUESTION;
    case WT_SYSTEM_SHIELD:      return IDI_SHIELD;
    default:                    return NULL;
    }
}

/* Load an icon from a typed source. Sets *owned nonzero when the caller
 * must DestroyIcon the result (LoadImageW / ExtractIconExW handles);
 * LoadIconW shared handles are never owned. Returns NULL on failure and
 * sets the thread-local error. ExtractIconExW reads resources without
 * executing the module's code. */
static HICON load_icon_source(const wt_icon_source *src, int *owned) {
    HICON icon;
    *owned = 0;
    if (!src) { set_error("null icon source"); return NULL; }
    switch (src->type) {
    case WT_ICON_SYSTEM: {
        LPCTSTR id = system_icon_id(src->u.system.name);
        if (!id) { set_error("invalid system icon name"); return NULL; }
        /* Shared handle: never DestroyIcon. */
        icon = LoadIconW(NULL, id);
        if (!icon) { set_error_os("LoadIconW"); return NULL; }
        return icon;
    }
    case WT_ICON_PATH: {
        const char *p = src->u.path.path;
        wchar_t *wide;
        if (!p || !p[0]) {
            icon = LoadIconW(NULL, IDI_APPLICATION);
            if (!icon) { set_error_os("LoadIconW(IDI_APPLICATION)"); return NULL; }
            return icon;
        }
        wide = utf8_to_wide(p);
        if (!wide) { set_error("invalid UTF-8 in icon path"); return NULL; }
        icon = (HICON)LoadImageW(NULL, wide, IMAGE_ICON, 0, 0,
                                 LR_LOADFROMFILE | LR_DEFAULTSIZE);
        if (icon) { free(wide); *owned = 1; return icon; }
        /* Not a standalone ICO file; try as a DLL/EXE icon resource
         * using the path exactly as given (legacy string path behavior). */
        icon = NULL;
        if (ExtractIconExW(wide, 0, &icon, NULL, 1) == 1 &&
            icon && (ULONG_PTR)icon > 1) {
            free(wide);
            *owned = 1;
            return icon;
        }
        if (icon && (ULONG_PTR)icon > 1) DestroyIcon(icon);
        free(wide);
        set_error("icon path is neither a loadable ICO nor a DLL/EXE "
                  "with an icon resource");
        return NULL;
    }
    case WT_ICON_RESOURCE: {
        const char *mod = src->u.resource.module;
        int ord = src->u.resource.ordinal;
        wchar_t *wide, *resolved;
        if (!mod || !mod[0]) {
            set_error("null or empty module name in resource icon source");
            return NULL;
        }
        if (ord < 0) {
            set_error("negative ordinal in resource icon source");
            return NULL;
        }
        wide = utf8_to_wide(mod);
        if (!wide) { set_error("invalid UTF-8 in module name"); return NULL; }
        resolved = resolve_module_path_strict(wide);
        free(wide);
        if (!resolved) { set_error("out of memory"); return NULL; }
        icon = NULL;
        if (ExtractIconExW(resolved, (UINT)ord, &icon, NULL, 1) == 1 &&
            icon && (ULONG_PTR)icon > 1) {
            free(resolved);
            *owned = 1;
            return icon;
        }
        if (icon && (ULONG_PTR)icon > 1) DestroyIcon(icon);
        free(resolved);
        set_error("resource icon ordinal not found in module");
        return NULL;
    }
    default:
        set_error("unknown icon source type");
        return NULL;
    }
}

/* Build a human-readable wide-string description of an icon source for
 * the tray's diagnostic icon_path field. Returns a newly allocated
 * string (never NULL on success). */
static wchar_t *describe_icon_source(const wt_icon_source *src) {
    if (!src) {
        wchar_t *empty = (wchar_t *)malloc(sizeof(wchar_t));
        if (empty) empty[0] = L'\0';
        return empty;
    }
    switch (src->type) {
    case WT_ICON_PATH: {
        const char *p = src->u.path.path;
        if (!p || !p[0]) {
            wchar_t *empty = (wchar_t *)malloc(sizeof(wchar_t));
            if (empty) empty[0] = L'\0';
            return empty;
        }
        return utf8_to_wide(p);
    }
    case WT_ICON_SYSTEM: {
        const char *name = "unknown";
        size_t n;
        wchar_t *out;
        switch (src->u.system.name) {
        case WT_SYSTEM_APPLICATION: name = "application"; break;
        case WT_SYSTEM_INFORMATION: name = "information"; break;
        case WT_SYSTEM_WARNING:     name = "warning"; break;
        case WT_SYSTEM_ERROR:       name = "error"; break;
        case WT_SYSTEM_QUESTION:    name = "question"; break;
        case WT_SYSTEM_SHIELD:      name = "shield"; break;
        }
        n = strlen(name) + 8;
        out = (wchar_t *)malloc(n * sizeof(wchar_t));
        if (out) _snwprintf_s(out, n, _TRUNCATE, L"system:%hs", name);
        return out;
    }
    case WT_ICON_RESOURCE: {
        wchar_t *wide = utf8_to_wide(src->u.resource.module
                                     ? src->u.resource.module : "");
        wchar_t *out;
        size_t n;
        if (!wide) return NULL;
        n = wcslen(wide) + 32;
        out = (wchar_t *)malloc(n * sizeof(wchar_t));
        if (out)
            _snwprintf_s(out, n, _TRUNCATE, L"resource:%s:%d",
                         wide, src->u.resource.ordinal);
        free(wide);
        return out;
    }
    default: {
        wchar_t *empty = (wchar_t *)malloc(sizeof(wchar_t));
        if (empty) empty[0] = L'\0';
        return empty;
    }
    }
}

/* ------------------------------------------------------------------ */
/* context menu                                                       */

static void free_menu(wt_menu_entry *menu, size_t count) {
    size_t i;
    if (!menu) return;
    for (i = 0; i < count; i++)
        free(menu[i].label);
    free(menu);
}

static void show_context_menu(wt_tray *t, int x, int y) {
    HMENU menu;
    HWND previous;
    UINT command;
    size_t i;
    if (t->menu_count == 0 || t->in_popup) return; /* no nested popups */
    menu = CreatePopupMenu();
    if (!menu) { set_error_os("CreatePopupMenu"); return; }
    for (i = 0; i < t->menu_count; i++) {
        const wt_menu_entry *e = &t->menu[i];
        if (!e->label) {
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        } else {
            UINT flags = MF_STRING;
            flags |= e->enabled ? MF_ENABLED : MF_GRAYED;
            flags |= e->checked ? MF_CHECKED : MF_UNCHECKED;
            AppendMenuW(menu, flags, e->id, e->label);
        }
    }
    previous = GetForegroundWindow();
    SetForegroundWindow(t->hwnd);
    t->in_popup = 1;
    command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                             x, y, 0, t->hwnd, NULL);
    t->in_popup = 0;
    DestroyMenu(menu);
    /* Documented epilogue after tracking a popup: flush with WM_NULL,
     * then let the shell rebalance focus (NIM_SETFOCUS), and finally
     * return focus to whatever owned it before the popup came up. */
    PostMessageW(t->hwnd, WM_NULL, 0, 0);
    {
        NOTIFYICONDATAW nfd;
        fill_notify_data(t, &nfd, 0);
        Shell_NotifyIconW(NIM_SETFOCUS, &nfd);
    }
    if (previous && previous != t->hwnd)
        SetForegroundWindow(previous);
    if (command != 0)
        queue_push(t, WT_EVENT_MENU, (int)command, x, y);
}

/* ------------------------------------------------------------------ */
/* WndProc: only enqueues events, never calls into a scripting host   */

/* Returns nonzero when the click duplicates one already handled within
 * WT_DEDUP_MS (the shell reports one click as both a specific button
 * message and a generic NIN_SELECT / WM_CONTEXTMENU code). */
static int dedup_mouse(wt_tray *t, int context) {
    DWORD now = GetTickCount();
    DWORD *last = context ? &t->last_rclick : &t->last_lclick;
    int *has = context ? &t->has_rclick : &t->has_lclick;
    if (*has && (now - *last) < WT_DEDUP_MS) return 1;
    *last = now;
    *has = 1;
    return 0;
}

static void on_tray_callback(wt_tray *t, WPARAM wparam, LPARAM lparam) {
    UINT icon_id;
    UINT code;
    int x;
    int y;
    if (t->version4) {
        /* VERSION_4 layout: wParam holds the signed anchor coordinates,
         * LOWORD(lParam) the event code (mouse message, NIN_SELECT,
         * NIN_KEYSELECT or WM_CONTEXTMENU), HIWORD(lParam) the icon id. */
        code = (UINT)LOWORD(lparam);
        icon_id = (UINT)HIWORD(lparam);
        x = GET_X_LPARAM(wparam);
        y = GET_Y_LPARAM(wparam);
    } else {
        POINT point;
        code = (UINT)lparam;
        icon_id = (UINT)wparam;
        point.x = GET_X_LPARAM(GetMessagePos());
        point.y = GET_Y_LPARAM(GetMessagePos());
        x = point.x;
        y = point.y;
    }
    switch (code) {
    case WM_LBUTTONUP:
    case NIN_SELECT:
        if (!dedup_mouse(t, 0))
            queue_push(t, WT_EVENT_ACTIVATE, (int)icon_id, x, y);
        break;
    case NIN_KEYSELECT:
        /* Keyboard activation of the focused icon; no mouse twin. */
        queue_push(t, WT_EVENT_ACTIVATE, (int)icon_id, x, y);
        break;
    case WM_LBUTTONDBLCLK:
        queue_push(t, WT_EVENT_DOUBLE_CLICK, (int)icon_id, x, y);
        break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        if (!dedup_mouse(t, 1)) {
            queue_push(t, WT_EVENT_CONTEXT, (int)icon_id, x, y);
            show_context_menu(t, x, y);
        }
        break;
    default:
        break;
    }
}

static LRESULT CALLBACK wt_wnd_proc(HWND hwnd, UINT message,
                                    WPARAM wparam, LPARAM lparam) {
    wt_tray *t;
    if (message == WM_NCCREATE) {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lparam;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    }
    t = (wt_tray *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (message == WM_NCDESTROY) {
        /* Detach so no stale tray pointer can be reached afterwards. */
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
    if (!t) return DefWindowProcW(hwnd, message, wparam, lparam);
    if (message == t->callback_msg) {
        on_tray_callback(t, wparam, lparam);
        return 0;
    }
    if (message == t->taskbar_created_msg) {
        /* Explorer restarted and forgot the icon: re-add it quietly
         * (restoring the version, which the shell drops) and let the
         * host know so it can refresh owned resources. */
        if (t->visible) {
            if (shell_add(t) || shell_modify_all(t))
                tray_set_version(t);
        }
        queue_push(t, WT_EVENT_TASKBAR_CREATED, 0, 0, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

/* ------------------------------------------------------------------ */
/* window class (process-wide, refcounted)                            */

static int ensure_class(void) {
    int ok = 0;
    AcquireSRWLockExclusive(&g_class_lock);
    if (g_class_atom) {
        g_class_refs++;
        ok = 1;
    } else {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = wt_wnd_proc;
        wc.hInstance = module_instance();
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = g_class_name;
        g_class_atom = RegisterClassExW(&wc);
        if (g_class_atom) {
            g_class_refs = 1;
            ok = 1;
        }
    }
    ReleaseSRWLockExclusive(&g_class_lock);
    return ok;
}

static void release_class(void) {
    AcquireSRWLockExclusive(&g_class_lock);
    if (g_class_refs > 0 && --g_class_refs == 0 && g_class_atom) {
        UnregisterClassW(MAKEINTATOM(g_class_atom), module_instance());
        g_class_atom = 0;
    }
    ReleaseSRWLockExclusive(&g_class_lock);
}

/* ------------------------------------------------------------------ */
/* public API                                                         */

static void free_fields(wt_tray *t) {
    if (t->icon_owned && t->icon) DestroyIcon(t->icon);
    free_menu(t->menu, t->menu_count);
    free(t->tooltip);
    free(t->icon_path);
}

/* Internal create: resolves the typed icon source, then performs the
 * full tray construction. */
static wt_tray *wt_create_internal(const char *tooltip,
                                    const wt_icon_source *icon_src,
                                    const char *guid) {
    wt_tray *t;
    int owned = 0;
    HICON icon;
    clear_error();
    if (icon_src) {
        icon = load_icon_source(icon_src, &owned);
        if (!icon) return NULL; /* error already set by load_icon_source */
    } else {
        icon = LoadIconW(NULL, IDI_APPLICATION);
        if (!icon) { set_error_os("LoadIconW(IDI_APPLICATION)"); return NULL; }
        owned = 0;
    }
    t = (wt_tray *)calloc(1, sizeof *t);
    if (!t) {
        if (owned && icon) DestroyIcon(icon);
        set_error("out of memory");
        return NULL;
    }
    t->owner_thread = GetCurrentThreadId();
    t->uid = WT_UID;
    t->tooltip = utf8_to_wide(tooltip ? tooltip : "");
    t->icon_path = describe_icon_source(icon_src);
    if (!t->tooltip || !t->icon_path) {
        if (owned && icon) DestroyIcon(icon);
        set_error("out of memory or invalid UTF-8 in tooltip/icon source");
        free_fields(t);
        free(t);
        return NULL;
    }
    if (guid && guid[0]) {
        wchar_t *wide_guid = utf8_to_wide(guid);
        if (!wide_guid ||
            CLSIDFromString(wide_guid, &t->guid) != S_OK) {
            set_error("invalid GUID string");
            free(wide_guid);
            if (owned && icon) DestroyIcon(icon);
            free_fields(t);
            free(t);
            return NULL;
        }
        free(wide_guid);
        t->has_guid = 1;
    }
    t->callback_msg = RegisterWindowMessageW(L"lua-wintray.tray.callback");
    t->taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    if (!t->callback_msg || !t->taskbar_created_msg) {
        set_error_os("RegisterWindowMessageW");
        if (owned && icon) DestroyIcon(icon);
        free_fields(t);
        free(t);
        return NULL;
    }
    if (!ensure_class()) {
        set_error_os("RegisterClassExW");
        if (owned && icon) DestroyIcon(icon);
        free_fields(t);
        free(t);
        return NULL;
    }
    /* Hidden top-level window (no WS_VISIBLE). Deliberately NOT
     * HWND_MESSAGE: message-only windows do not receive the
     * TaskbarCreated broadcast. */
    t->hwnd = CreateWindowExW(0, g_class_name, L"lua-wintray",
                              WS_OVERLAPPED, 0, 0, 0, 0,
                              NULL, NULL, module_instance(), t);
    if (!t->hwnd) {
        set_error_os("CreateWindowExW");
        if (owned && icon) DestroyIcon(icon);
        release_class();
        free_fields(t);
        free(t);
        return NULL;
    }
    t->icon = icon;
    t->icon_owned = owned;
    if (!tray_add(t)) {
        DestroyWindow(t->hwnd);
        release_class();
        free_fields(t);
        free(t);
        return NULL;
    }
    return t;
}

wt_tray *wt_create_ex(const char *tooltip, const wt_icon_source *icon,
                      const char *guid) {
    return wt_create_internal(tooltip, icon, guid);
}

wt_tray *wt_create(const char *tooltip, const char *icon_path,
                   const char *guid) {
    wt_icon_source src;
    src.type = WT_ICON_PATH;
    src.u.path.path = icon_path;
    return wt_create_internal(tooltip, &src, guid);
}

int wt_set_tooltip(wt_tray *t, const char *tooltip) {
    wchar_t *wide;
    clear_error();
    if (!check_tray(t)) return 0;
    wide = utf8_to_wide(tooltip ? tooltip : "");
    if (!wide) { set_error("out of memory or invalid UTF-8"); return 0; }
    free(t->tooltip);
    t->tooltip = wide;
    if (t->visible) {
        NOTIFYICONDATAW nfd;
        fill_notify_data(t, &nfd, NIF_TIP);
        copy_wide(nfd.szTip, ARRAYSIZE(nfd.szTip), t->tooltip);
        if (!Shell_NotifyIconW(NIM_MODIFY, &nfd)) {
            set_error_os("Shell_NotifyIconW(NIM_MODIFY tip)");
            return 0;
        }
    }
    return 1;
}

int wt_set_icon_ex(wt_tray *t, const wt_icon_source *icon_src) {
    HICON icon;
    int owned = 0;
    wchar_t *desc;
    clear_error();
    if (!check_tray(t)) return 0;
    if (icon_src) {
        icon = load_icon_source(icon_src, &owned);
        if (!icon) return 0; /* error already set, old icon untouched */
    } else {
        icon = LoadIconW(NULL, IDI_APPLICATION);
        if (!icon) { set_error_os("LoadIconW(IDI_APPLICATION)"); return 0; }
        owned = 0;
    }
    desc = describe_icon_source(icon_src);
    if (!desc) {
        if (owned && icon) DestroyIcon(icon);
        set_error("out of memory");
        return 0;
    }
    if (t->visible) {
        NOTIFYICONDATAW nfd;
        fill_notify_data(t, &nfd, NIF_ICON);
        nfd.hIcon = icon;
        if (!Shell_NotifyIconW(NIM_MODIFY, &nfd)) {
            /* Transactional: destroy the new icon and keep the old one. */
            if (owned && icon) DestroyIcon(icon);
            free(desc);
            set_error_os("Shell_NotifyIconW(NIM_MODIFY icon)");
            return 0;
        }
    }
    if (t->icon_owned && t->icon) DestroyIcon(t->icon);
    t->icon = icon;
    t->icon_owned = owned;
    free(t->icon_path);
    t->icon_path = desc;
    return 1;
}

int wt_set_icon(wt_tray *t, const char *icon_path) {
    wt_icon_source src;
    src.type = WT_ICON_PATH;
    src.u.path.path = icon_path;
    return wt_set_icon_ex(t, &src);
}

int wt_set_visible(wt_tray *t, int visible) {
    clear_error();
    if (!check_tray(t)) return 0;
    visible = !!visible;
    if (visible == t->visible) return 1;
    return visible ? tray_add(t) : tray_delete(t);
}

int wt_set_menu(wt_tray *t, const wt_menu_item *items, size_t count) {
    wt_menu_entry *menu = NULL;
    size_t i;
    clear_error();
    if (!check_tray(t)) return 0;
    if (count > 0) {
        if (!items) { set_error("null menu items"); return 0; }
        menu = (wt_menu_entry *)calloc(count, sizeof *menu);
        if (!menu) { set_error("out of memory"); return 0; }
        for (i = 0; i < count; i++) {
            menu[i].id = (UINT)items[i].id;
            menu[i].enabled = items[i].enabled;
            menu[i].checked = items[i].checked;
            if (items[i].id == 0) {
                menu[i].label = NULL; /* separator */
            } else {
                menu[i].label =
                    utf8_to_wide(items[i].label ? items[i].label : "");
                if (!menu[i].label) {
                    free_menu(menu, i + 1);
                    set_error("out of memory or invalid UTF-8 in label");
                    return 0;
                }
            }
        }
    }
    free_menu(t->menu, t->menu_count);
    t->menu = menu;
    t->menu_count = count;
    return 1;
}

int wt_notify(wt_tray *t, const char *title, const char *body) {
    wchar_t *wtitle;
    wchar_t *wbody;
    NOTIFYICONDATAW nfd;
    int ok;
    clear_error();
    if (!check_tray(t)) return 0;
    if (!t->visible) { set_error("tray icon is not visible"); return 0; }
    wtitle = utf8_to_wide(title ? title : "");
    wbody = utf8_to_wide(body ? body : "");
    if (!wtitle || !wbody) {
        free(wtitle);
        free(wbody);
        set_error("out of memory or invalid UTF-8");
        return 0;
    }
    fill_notify_data(t, &nfd, NIF_INFO);
    copy_wide(nfd.szInfo, ARRAYSIZE(nfd.szInfo), wbody);
    copy_wide(nfd.szInfoTitle, ARRAYSIZE(nfd.szInfoTitle), wtitle);
    /* Honor the user's quiet hours / focus settings; the shell picks
     * the display duration (uTimeout is deprecated). */
    nfd.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    ok = Shell_NotifyIconW(NIM_MODIFY, &nfd) != 0;
    free(wtitle);
    free(wbody);
    if (!ok) { set_error_os("Shell_NotifyIconW(NIM_MODIFY info)"); return 0; }
    return 1;
}

/* Peeks the next message for this tray without removing it. PeekMessage
 * can surface WM_QUIT (a thread message) even with an HWND filter, and
 * it must never be consumed here: if it is next, return -1 and leave it
 * queued for the host's own message loop.
 * Returns 1 = message pending, 0 = none for this tray, -1 = WM_QUIT. */
static int poll_peek(wt_tray *t, MSG *msg) {
    if (!PeekMessageW(msg, t->hwnd, 0, 0, PM_NOREMOVE)) return 0;
    if (msg->message == WM_QUIT) {
        set_error("WM_QUIT is next in queue; leaving it for the host "
                  "message loop");
        return -1;
    }
    return 1;
}

int wt_poll(wt_tray *t, int timeout_ms, wt_event *event) {
    MSG msg;
    DWORD start;
    int r;
    clear_error();
    if (!event) { set_error("null event pointer"); return -1; }
    if (!check_tray(t)) return -1;
    if (queue_pop(t, event)) return 1;
    if (timeout_ms == 0) {
        for (;;) {
            r = poll_peek(t, &msg);
            if (r < 0) return -1;
            if (r == 0) return 0;
            PeekMessageW(&msg, t->hwnd, 0, 0, PM_REMOVE);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (queue_pop(t, event)) return 1;
        }
    }
    start = GetTickCount();
    for (;;) {
        DWORD wait = INFINITE;
        if (timeout_ms > 0) {
            DWORD elapsed = GetTickCount() - start;
            if (elapsed >= (DWORD)timeout_ms) return 0;
            wait = (DWORD)timeout_ms - elapsed;
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, wait, QS_ALLINPUT);
        /* The HWND filter restricts the pump to this tray's window;
         * poll_peek additionally guarantees WM_QUIT is never removed. */
        for (;;) {
            r = poll_peek(t, &msg);
            if (r < 0) return -1;
            if (r == 0) break;
            PeekMessageW(&msg, t->hwnd, 0, 0, PM_REMOVE);
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (queue_pop(t, event)) return 1;
        }
        if (timeout_ms > 0 &&
            GetTickCount() - start >= (DWORD)timeout_ms)
            return 0;
    }
}

int wt_destroy(wt_tray *t) {
    clear_error();
    if (!t) return 1; /* already destroyed */
    if (GetCurrentThreadId() != t->owner_thread) {
        set_error("wt_destroy must be called on the thread that created "
                  "the tray");
        return 0;
    }
    if (t->in_popup) {
        set_error("wt_destroy called reentrantly while the context menu "
                  "is open");
        return 0;
    }
    if (t->visible) tray_delete(t); /* best effort */
    if (t->hwnd) {
        if (!DestroyWindow(t->hwnd)) {
            /* The HWND may still be alive: keep every byte of state so
             * the host can retry instead of leaking a live window. */
            set_error_os("DestroyWindow");
            return 0;
        }
        t->hwnd = NULL;
    }
    release_class();
    free_fields(t);
    free(t);
    return 1;
}
