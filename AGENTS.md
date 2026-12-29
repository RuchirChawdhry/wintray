# WinTray agent guidance

Build native Win32 functionality in C and expose a small Lua API. Prefer supported Windows APIs and the standard library. Use the existing CMake test targets and LuaRocks builtin backend; do not add a framework or duplicate a Lua runtime in the installed rock. Keep commits narrowly scoped. Do not add automated co-author trailers. Do not change repository settings, create releases or publish packages unless explicitly authorized.

Run `task configure`, `task build`, `task test` or equivalent CMake/CTest. Validate package installation using a clean rock tree and the matching runtime ABI. Update wiki source first; keep release and README claims aligned with verified results.
