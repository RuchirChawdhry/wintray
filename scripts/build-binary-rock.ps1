# Build a single fat binary rock for WinTray containing native DLLs for
# LuaJIT (5.1), PUC Lua 5.4, and PUC Lua 5.5, plus the pure-Lua wintray.app
# layer, docs, types, and license.
#
# Usage:
#   ./scripts/build-binary-rock.ps1 [-Lua54Root <path>] [-Lua55Root <path>]
#                                   [-LuaJitRoot <path>] [-Output <path>]
#
# Defaults use the local development runtime roots. Each runtime root must
# contain a matching lua.exe/luajit.exe, headers, import library and DLL.
#
# The script performs three FRESH CMake builds (one per ABI) into
# .artifacts/binary-rock-build/, then assembles a type=none rockspec and
# produces a single .rock file via "luarocks make".

param(
    [string]$Lua54Root = "C:/Users/Ruchir/AppData/Local/Programs/Lua/5.4.9",
    [string]$Lua55Root = ".artifacts/lua55-probe",
    [string]$Lua55Headers = ".artifacts/lua55-probe/lua-5.5.1/src",
    [string]$LuaJitRoot = ".artifacts/luajit-v2.1/src",
    [string]$Output = ".artifacts/binary-rock"
)

$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot -Parent
$repo = (Resolve-Path -LiteralPath $repo).Path
$buildRoot = Join-Path $repo ".artifacts/binary-rock-build"
$stage = Join-Path $repo ".artifacts/binary-rock-stage"
if ($Output -match "^[A-Za-z]:") {
    $outDir = $Output
} else {
    $outDir = Join-Path $repo $Output
}

if (Test-Path $buildRoot) { Remove-Item -Recurse -Force $buildRoot }
if (Test-Path $stage)     { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $buildRoot, $stage, $outDir | Out-Null

# Resolve runtime roots to absolute paths.
function Resolve-Root([string]$p) {
    if ($p -match "^[A-Za-z]:") { return (Resolve-Path -LiteralPath $p).Path }
    return (Resolve-Path -LiteralPath (Join-Path $repo $p)).Path
}
$Lua54Root  = Resolve-Root $Lua54Root
$Lua55Root  = Resolve-Root $Lua55Root
$LuaJitRoot = Resolve-Root $LuaJitRoot
$Lua55Headers = Resolve-Root $Lua55Headers

# ---------------------------------------------------------------------------
# 1. Fresh CMake build per ABI
# ---------------------------------------------------------------------------

function Build-Abi([string]$runtime, [string]$root, [string]$headers = "") {
    $build = Join-Path $buildRoot $runtime
    Write-Host "=== Building $runtime from $root ==="
    $args = @("-S", $repo, "-B", $build, "-A", "x64",
              "-DWINTRAY_LUA_ROOT=$root", "-DWINTRAY_LUA_ABI=$runtime")
    if ($headers) { $args += "-DWINTRAY_LUA_HEADERS=$headers" }
    & cmake @args | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $runtime" }
    & cmake --build $build --config Release --target wintray | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed for $runtime" }
    $dll = Join-Path $build "Release/wintray.dll"
    if (!(Test-Path $dll)) { throw "Missing wintray.dll for $runtime" }
    return $dll
}

$dll54  = Build-Abi "5.4"   $Lua54Root
$dll55  = Build-Abi "5.5"   $Lua55Root  $Lua55Headers
$dllJit = Build-Abi "luajit" $LuaJitRoot

# ---------------------------------------------------------------------------
# 2. Stage files for the type=none rock
# ---------------------------------------------------------------------------

Write-Host "=== Staging files ==="
Copy-Item $dll54  (Join-Path $stage "core54.dll")
Copy-Item $dll55  (Join-Path $stage "core55.dll")
Copy-Item $dllJit (Join-Path $stage "corejit.dll")
Copy-Item (Join-Path $repo "scripts/wintray-loader.lua") (Join-Path $stage "wintray.lua")
Copy-Item (Join-Path $repo "lua/wintray/app.lua") (Join-Path $stage "app.lua")
Copy-Item (Join-Path $repo "LICENSE") (Join-Path $stage "LICENSE")

# Copy docs and types directories.
foreach ($dir in @("docs", "types")) {
    $src = Join-Path $repo $dir
    if (Test-Path $src) {
        Copy-Item -Recurse $src (Join-Path $stage $dir)
    }
}

# ---------------------------------------------------------------------------
# 3. Create the binary rock
# ---------------------------------------------------------------------------

Write-Host "=== Creating binary rock ==="
$createRockScript = Join-Path $repo "scripts/create-rock.py"
$outputRock = Join-Path $outDir "wintray-0.2-1.win32-x86_64.rock"

& python $createRockScript $stage $outputRock
if ($LASTEXITCODE -ne 0) { throw "create-rock.py failed" }

Write-Host "Binary rock: $outputRock"
Write-Host "Done. Build artifacts in $buildRoot, staging in $stage, output in $outDir"
