# ADR 0001: Native Win32 core and LuaRocks distribution

Status: Accepted.

The notification-area implementation calls native shell and user APIs in C. The module uses the caller's Lua state and matching Lua ABI instead of bundling a private runtime. CMake provides developer and embedded-host test builds; LuaRocks builtin compiles the two C sources against the target interpreter's headers and import library. The initial rock targets PUC Lua 5.4 on Windows x64; other runtime combinations are development validation, not published package compatibility claims.
