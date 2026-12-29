# Validation and runtime compatibility

Verified on Windows 11 x64 with MSVC 19.51 / Windows SDK 10.0.26100, December 29, 2026.

| Host/runtime | Build/load method | Verified |
| --- | --- | --- |
| PUC Lua 5.4.9 x64 | CMake shared lua54.dll + wintray.dll | Standalone smoke lifecycle, including argument validation |
| C host, Lua 5.4.9 | Statically linked WinTray, shared Lua DLL; luaL_requiref | Embedded lifecycle, same Lua VM still usable, host HWND sentinel and WM_QUIT preserved, no foreground change |
| C host, Lua 5.4.9 | Static WinTray and static Lua, luaL_requiref | Same embedded smoke |
| .NET 10 C# host | NativeLibrary loads actual lua54.dll; host opens Lua state and requires matching wintray.dll | Real lifecycle; same Lua VM and CLR host continue after close; host survives lua_close |
| PUC Lua 5.5.1 x64 | Separate module against lua55.dll built from official source | Standalone smoke + embedded host lifecycle, sentinel/WM_QUIT and focus checks |
| LuaJIT 2.1 x64 | Separate module against lua51.dll from LuaJIT v2.1 | Standalone smoke + embedded host lifecycle, sentinel/WM_QUIT and focus checks |

No claim of x86/ARM64, Lua 5.1 PUC/5.2/5.3, until tested. A DLL compiled for one Lua ABI is not interchangeable with another ABI. Default CMake build uses pinned 5.4.9. LuaJIT does not require an FFI-enabled host, but native module loading must be allowed. For a Lua host using static linking or restricting DLL loading, the host must compile WinTray into its executable and register the module instead.

## Reproduce

```powershell
task configure
task build
task test
dotnet run --project tests/embedded_dotnet/EmbedProbe.csproj -c Release -- "$PWD/build/Release/lua54.dll" "$PWD/build/Release"
```

Fully static C host:

```powershell
cmake -S . -B build -DWINTRAY_HOST_STATIC_LUA=ON
cmake --build build --config Release --target embedded_smoke
ctest --test-dir build -C Release -R '^embedded_smoke$' --output-on-failure
cmake -S . -B build -DWINTRAY_HOST_STATIC_LUA=OFF
cmake --build build --config Release --target embedded_smoke
```

The optional alternative runtime tests were built in gitignored `.artifacts/` using the official sources:

- Lua 5.5.1: https://www.lua.org/ftp/lua-5.5.1.tar.gz — SHA-256 `1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce`.
- LuaJIT v2.1: https://github.com/LuaJIT/LuaJIT at `b82d612fe6d4d9901e63cb9fb9d7ddd201b03180`; built using its Windows x64 `msvcbuild.bat` under the VS developer environment.

For a compatible host that already supplies Lua headers and its Windows import library, use a VS x64 Developer Command Prompt, a separate output folder for each ABI, and link the WinTray C sources to that runtime (replace paths/ABI import lib):

```cmd
cl /nologo /O2 /LD /MD /W4 /D_CRT_SECURE_NO_WARNINGS /I"path-to-lua-headers" path-to-project\src\wintray_core.c path-to-project\src\wintray_lua.c /link /LIBPATH:"path-to-lua-lib" lua54.lib user32.lib shell32.lib ole32.lib gdi32.lib /OUT:wintray.dll
```

Run `tests/smoke.lua` from the corresponding interpreter with its `package.cpath` pointing to the matching WinTray DLL. For LuaJIT use the lua51 import library; for Lua 5.5 use lua55. Never substitute a differently named ABI DLL to force loading.

## Integration scope

The normal CTest suite covers syntax, standalone native lifecycle and embedded host regression. It does not prove a balloon is visibly displayed, because Windows may suppress it. Real interactive clicking, keyboard navigation, native popup menu selection, DPI changes and Explorer restart/re-registration remain manual tests; we have not modified the system shell or display settings. Native menus are rendered by Windows, not a custom themed menu implementation.

The module DLL itself is approximately 30–31 KiB (x64 Release; the Lua runtime is separate). The 0.01-1 LuaRocks release is live for Lua 5.4. Other ABIs are tested source builds on main; no new package has been published.


## Repeatable runtime matrix

CI uses the same PowerShell entry point for each runtime. Supply a matching MSVC-compatible x64 interpreter, headers, import library and DLL. The build checks the runtime version and header ABI, then executes syntax, standalone DLL load and embedded-host tests.

```powershell
./scripts/test-runtime.ps1 -Runtime '5.4' -LuaRoot C:/path/to/lua54
./scripts/test-runtime.ps1 -Runtime '5.5' -LuaRoot C:/path/to/lua55
./scripts/test-runtime.ps1 -Runtime 'luajit' -LuaRoot C:/path/to/LuaJIT/src
```

Use -Headers for nonstandard header directories. Build outputs are separated under .artifacts/runtime-tests. The GitHub release workflow requires all three jobs and the LuaRocks package smoke check to succeed before publishing.

Mailslot regression tests cover actual cross-process send/receive, FIFO, binary payloads, empty polls, duplicate receivers, bounded messages, invalid names, close and GC on each supported runtime.
