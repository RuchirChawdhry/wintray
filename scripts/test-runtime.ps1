param(
    [Parameter(Mandatory)][ValidateSet("5.4", "5.5", "luajit")][string]$Runtime,
    [Parameter(Mandatory)][string]$LuaRoot,
    [string]$Headers = "",
    [string]$BuildRoot = ".artifacts/runtime-tests"
)
$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot -Parent
$root = (Resolve-Path -LiteralPath $LuaRoot).Path
$build = [IO.Path]::GetFullPath((Join-Path $BuildRoot $Runtime), $repo)
$exe = @("bin/lua.exe", "bin/luajit.exe", "lua.exe", "luajit.exe", "src/luajit.exe") |
  ForEach-Object { Join-Path $root $_ } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (!$exe) { throw "Lua interpreter missing in $root" }
$expected = if ($Runtime -eq "luajit") { "Lua 5.1" } else { "Lua $Runtime" }
$assertion = "assert(_VERSION == '$expected'); " + $(if ($Runtime -eq "luajit") { "assert(jit and jit.version:match('^LuaJIT 2%.1'))" } else { "assert(not jit)" })
& $exe -e $assertion
if ($LASTEXITCODE -ne 0) { throw "Wrong interpreter for $Runtime" }
& $exe -v
$args = @("-S", $repo, "-B", $build, "-A", "x64", "-DWINTRAY_LUA_ROOT=$root", "-DWINTRAY_LUA_ABI=$Runtime")
if ($Headers) { $args += "-DWINTRAY_LUA_HEADERS=$((Resolve-Path -LiteralPath $Headers).Path)" }
& cmake @args
if ($LASTEXITCODE -ne 0) { throw "Configure failed for $Runtime" }
& cmake --build $build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed for $Runtime" }
if (!(Test-Path (Join-Path $build "Release/wintray.dll")) -or !(Test-Path (Join-Path $build "Release/embedded_smoke.exe"))) { throw "Missing native test outputs" }
& ctest --test-dir $build -C Release --no-tests=error --output-on-failure
if ($LASTEXITCODE -ne 0) { throw "Tests failed for $Runtime" }
