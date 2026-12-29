/* lua-wintray shared native/Lua boundary. Windows only. All calls must be on the
 * creating thread. Native WndProc queues events; never enters the Lua VM. */
#ifndef WINTRAY_CORE_H
#define WINTRAY_CORE_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct wt_tray wt_tray;
typedef enum {
    WT_EVENT_ACTIVATE=1, WT_EVENT_CONTEXT=2, WT_EVENT_DOUBLE_CLICK=3,
    WT_EVENT_MENU=4, WT_EVENT_TASKBAR_CREATED=5
} wt_event_type;
typedef struct { wt_event_type type; int id; int x; int y; } wt_event;
typedef struct {
    int id;             /* positive unique command; 0 is separator */
    const char *label;  /* UTF-8; copied by set_menu */
    int enabled;
    int checked;
} wt_menu_item;

/* Typed icon source for wt_create_ex / wt_set_icon_ex. */
typedef enum {
    WT_ICON_PATH,      /* icon from a file path (ICO file or DLL/EXE) */
    WT_ICON_SYSTEM,    /* named shared system icon (never destroyed) */
    WT_ICON_RESOURCE   /* icon from a DLL/EXE resource by zero-based ordinal */
} wt_icon_type;

typedef enum {
    WT_SYSTEM_APPLICATION,
    WT_SYSTEM_INFORMATION,
    WT_SYSTEM_WARNING,
    WT_SYSTEM_ERROR,
    WT_SYSTEM_QUESTION,
    WT_SYSTEM_SHIELD
} wt_system_icon;

typedef struct {
    wt_icon_type type;
    union {
        struct { const char *path; } path;       /* WT_ICON_PATH: UTF-8 path;
                                                    NULL/empty = system app icon */
        struct { wt_system_icon name; } system;  /* WT_ICON_SYSTEM */
        struct {                                 /* WT_ICON_RESOURCE */
            const char *module;  /* UTF-8 DLL/EXE name or path; bare names
                                    resolve in System32 */
            int ordinal;         /* zero-based resource index, must be >= 0 */
        } resource;
    } u;
} wt_icon_source;

/* Tooltip UTF-8; NULL/empty icon_path uses shared system default icon.
 * Optional guid is a stable application-owned GUID string, or NULL to use
 * HWND + icon ID. Every icon operation preserves identity. */
wt_tray *wt_create(const char *tooltip, const char *icon_path, const char *guid);
/* Extended create with a typed icon source. icon may be NULL to use the
 * shared system application icon. */
wt_tray *wt_create_ex(const char *tooltip, const wt_icon_source *icon,
                      const char *guid);
/* All setters return nonzero on success, otherwise zero. */
int wt_set_tooltip(wt_tray *, const char *tooltip);
int wt_set_icon(wt_tray *, const char *icon_path);
/* Extended set icon with a typed icon source. Transactional: on failure the
 * previous icon is preserved unchanged. */
int wt_set_icon_ex(wt_tray *, const wt_icon_source *icon);
int wt_set_visible(wt_tray *, int visible);
int wt_set_menu(wt_tray *, const wt_menu_item *items, size_t count);
int wt_notify(wt_tray *, const char *title, const char *body);
/* Return 1 event, 0 timeout, or -1 error. timeout_ms=0 nonblocking, -1
 * wait indefinitely for the next event. Do not consume other HWND messages
 * or WM_QUIT in an embedded host. Normal host message dispatch may also
 * populate the queue. Only Lua/host owner thread polls. */
int wt_poll(wt_tray *, int timeout_ms, wt_event *event);
/* Destroy icon/window/owned handles; never quit or exit host. Returns 1
 * when destroyed (or t was already NULL), 0 on failure - wrong owner
 * thread, reentrant call while the context menu is open, or
 * DestroyWindow failure - with wt_last_error set; active window state
 * is never freed on failure. Owner thread only. */
int wt_destroy(wt_tray *);
const char *wt_last_error(void); /* thread-local readable diagnostic */

#ifdef __cplusplus
}
#endif
#endif
