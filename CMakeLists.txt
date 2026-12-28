cmake_minimum_required(VERSION 3.24)
project(wintray LANGUAGES C)

if(NOT WIN32)
    message(FATAL_ERROR "lua-wintray targets Windows only (notification-area icons).")
endif()

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Pinned PUC Lua 5.4.9 from lua.org.
# Fetched into the build tree (_deps/, project-local cache; no global
# installs) and verified against the pinned SHA256 at configure time.
# ---------------------------------------------------------------------------
set(LUA_VERSION "5.4.9")
set(LUA_URL "https://www.lua.org/ftp/lua-${LUA_VERSION}.tar.gz")
set(LUA_SHA256 "2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6")

set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps")
include(FetchContent)
FetchContent_Declare(lua
    URL "${LUA_URL}"
    URL_HASH "SHA256=${LUA_SHA256}"
)
FetchContent_MakeAvailable(lua)
set(LUA_SRC_DIR "${lua_SOURCE_DIR}/src")

# Source lists from the official lua-5.4.9 src/Makefile.
set(LUA_CORE_SOURCES
    lapi.c lcode.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c
    lmem.c lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c
    lundump.c lvm.c lzio.c
)
set(LUA_LIB_SOURCES
    lauxlib.c lbaselib.c lcorolib.c ldblib.c liolib.c lmathlib.c loadlib.c
    loslib.c lstrlib.c ltablib.c lutf8lib.c linit.c
)
set(LUA_ALL_SOURCES "")
foreach(src IN LISTS LUA_CORE_SOURCES LUA_LIB_SOURCES)
    list(APPEND LUA_ALL_SOURCES "${LUA_SRC_DIR}/${src}")
endforeach()

# Shared Lua runtime: lua54.dll. The wintray module and the standalone
# interpreter both link against this same DLL (one matching runtime).
# LUA_BUILD_AS_DLL makes luaconf.h export the API; every Lua core/lib
# source file defines LUA_CORE or LUA_LIB itself, so no further
# definitions are needed.
add_library(lua54 SHARED ${LUA_ALL_SOURCES})
target_include_directories(lua54 PUBLIC "${LUA_SRC_DIR}")
target_compile_definitions(lua54 PRIVATE
    LUA_BUILD_AS_DLL _CRT_SECURE_NO_WARNINGS)

# Static Lua runtime for fully static embedded hosts.
add_library(lua54_static STATIC ${LUA_ALL_SOURCES})
target_include_directories(lua54_static PUBLIC "${LUA_SRC_DIR}")
target_compile_definitions(lua54_static PRIVATE _CRT_SECURE_NO_WARNINGS)

# Standalone interpreter, linked to the same lua54.dll as the module.
add_executable(lua "${LUA_SRC_DIR}/lua.c")
target_link_libraries(lua PRIVATE lua54)
target_compile_definitions(lua PRIVATE _CRT_SECURE_NO_WARNINGS)

# ---------------------------------------------------------------------------
# wintray module. The native sources (src/wintray_core.c, src/wintray_lua.c)
# are provided by parallel work; until they exist the module targets and the
# tray smoke tests are skipped rather than faked.
# ---------------------------------------------------------------------------
set(WINTRAY_AVAILABLE OFF)
# Windows system libraries the native core needs, linked explicitly:
# shell32 (Shell_NotifyIcon), user32 (window/messages), ole32, gdi32 (icons).
set(WINTRAY_WIN32_LIBS shell32 user32 ole32 gdi32)
# Directory holding wintray_core.c/wintray_lua.c (default: src/). Can be
# overridden to build against read-only source copies (integration testing).
set(WINTRAY_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src" CACHE PATH
    "Directory containing wintray_core.c and wintray_lua.c")
if(EXISTS "${WINTRAY_SRC_DIR}/wintray_core.c"
   AND EXISTS "${WINTRAY_SRC_DIR}/wintray_lua.c")
    set(WINTRAY_AVAILABLE ON)

    # Dynamic module: wintray.dll linked to the same lua54.dll as the
    # interpreter. require("wintray") loads it and calls luaopen_wintray.
    # The module contains no Lua runtime of its own.
    add_library(wintray SHARED
        "${WINTRAY_SRC_DIR}/wintray_core.c"
        "${WINTRAY_SRC_DIR}/wintray_lua.c")
    target_include_directories(wintray PRIVATE "${WINTRAY_SRC_DIR}")
    target_link_libraries(wintray PRIVATE lua54 ${WINTRAY_WIN32_LIBS})
    # Safety net so luaopen_wintray is exported even if the binding does not
    # declare it with __declspec(dllexport) itself.
    set_target_properties(wintray PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

    # Static module for embedded hosts: linked into the host and registered
    # via luaL_requiref(L, "wintray", luaopen_wintray, 1). Still no Lua
    # runtime inside the module; the host supplies the lua_State.
    option(WINTRAY_HOST_STATIC_LUA
        "Link embedded hosts against static Lua instead of lua54.dll" OFF)
    add_library(wintray_static STATIC
        "${WINTRAY_SRC_DIR}/wintray_core.c"
        "${WINTRAY_SRC_DIR}/wintray_lua.c")
    target_include_directories(wintray_static PUBLIC "${WINTRAY_SRC_DIR}")
    if(WINTRAY_HOST_STATIC_LUA)
        target_link_libraries(wintray_static PUBLIC lua54_static ${WINTRAY_WIN32_LIBS})
    else()
        target_link_libraries(wintray_static PUBLIC lua54 ${WINTRAY_WIN32_LIBS})
    endif()
else()
    message(WARNING
        "wintray_core.c and/or wintray_lua.c not present in "
        "${WINTRAY_SRC_DIR}; skipping wintray module targets and tray "
        "smoke tests until the native sources land. Lua and the "
        "interpreter are still built.")
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
    # Syntax check of the shared Lua smoke script; always runnable once the
    # interpreter exists, even before the native module lands.
    add_test(NAME smoke_syntax
        COMMAND $<TARGET_FILE:lua> -e
            "assert(loadfile([==[${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.lua]==]))")

    if(WINTRAY_AVAILABLE)
        # Embedded host: static registration via luaL_requiref(luaopen_wintray).
        # Verifies create/tooltip/hide/poll(0)/close against a real tray icon,
        # that the host keeps executing afterwards, and that its Win32 message
        # loop keeps dispatching.
        add_executable(embedded_smoke tests/embedded_smoke.c)
        target_link_libraries(embedded_smoke PRIVATE wintray_static ${WINTRAY_WIN32_LIBS})
        add_test(NAME embedded_smoke
            COMMAND embedded_smoke "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.lua")

        # Standalone interpreter: same Lua API, dynamic wintray.dll loaded by
        # require("wintray") from the build output directory.
        add_test(NAME smoke_standalone
            COMMAND ${CMAKE_COMMAND} -E env
                "LUA_CPATH_5_4=$<TARGET_FILE_DIR:wintray>/?.dll;;"
                $<TARGET_FILE:lua> "${CMAKE_CURRENT_SOURCE_DIR}/tests/smoke.lua")
    endif()
endif()
