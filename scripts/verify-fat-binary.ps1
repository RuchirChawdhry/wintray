<#
.SYNOPSIS
    Verify the WinTray fat binary against a specific Lua runtime in an isolated tree.

.DESCRIPTION
    Tests the same fat binary DLL against Lua 5.4, 5.5, or LuaJIT 2.1 by:
    1. Finding the Lua interpreter in the given root
    2. Verifying the runtime version matches the expected ABI
    3. Copying the fat binary DLL to an isolated test directory (no repo path contamination)
    4. Running the smoke test with LUA_CPATH pointed only at the isolated directory
    5. Confirming the module loads and the tray lifecycle works

.PARAMETER Runtime
    The Lua ABI to test: 5.4, 5.5, or luajit.

.PARAMETER LuaRoot
    Root path of the Lua runtime installation (contains the interpreter executable).

.PARAMETER BinaryDir
    Directory containing the fat binary wintray DLL produced by build-binary-rock.ps1.

.PARAMETER Headers
    Optional override for the Lua headers directory (needed for LuaJIT source builds).

.PARAMETER TestRoot
    Base directory for isolated test artifacts. Defaults to .artifacts/fat-test.
#>
param(
    [Parameter(Mandatory)][ValidateSet("5.4", "5.5", "luajit")][string]$Runtime,
    [Parameter(Mandatory)][string]$LuaRoot,
    [Parameter(Mandatory)][string]$BinaryDir,
    [string]$Headers = "",
    [string]$TestRoot = ".artifacts/fat-test"
)
$ErrorActionPreference = "Stop"

$repo = Split-Path $PSScriptRoot -Parent
$root = (Resolve-Path -LiteralPath $LuaRoot).Path
$binDir = (Resolve-Path -LiteralPath $BinaryDir).Path
$testBase = [IO.Path]::GetFullPath((Join-Path $TestRoot $Runtime), $repo)

# --- Find the Lua interpreter ---
$exe = @("bin/lua.exe", "bin/luajit.exe", "lua.exe", "luajit.exe", "src/luajit.exe") |
  ForEach-Object { Join-Path $root $_ } |
  Where-Object { Test-Path -LiteralPath $_ } |
  Select-Object -First 1
if (!$exe) { throw "Lua interpreter missing in $root" }

# --- Verify the runtime version matches the expected ABI ---
$expected = if ($Runtime -eq "luajit") { "Lua 5.1" } else { "Lua $Runtime" }
$assertion = "assert(_VERSION == '$expected'); " +
  $(if ($Runtime -eq "luajit") {
      "assert(jit and jit.version:match('^LuaJIT 2%.1'))"
    } else {
      "assert(not jit)"
    })
& $exe -e $assertion
if ($LASTEXITCODE -ne 0) { throw "Wrong interpreter for $Runtime at $exe" }
Write-Host "ok - runtime verified: $($expected) at $exe"

# --- Locate the fat binary DLL ---
$dll = Get-ChildItem $binDir -Recurse -Filter "wintray.dll" -File | Select-Object -First 1
if (!$dll) { throw "wintray.dll not found in $binDir" }
Write-Host "ok - fat binary found: $($dll.FullName)"

# --- Set up isolated test directory (no repo path contamination) ---
if (Test-Path $testBase) { Remove-Item $testBase -Recurse -Force }
$isolatedLib = Join-Path $testBase "lib"
New-Item -ItemType Directory -Force -Path $isolatedLib | Out-Null
Copy-Item $dll.FullName $isolatedLib
Write-Host "ok - isolated test tree created at $testBase"

# --- Run smoke test with LUA_CPATH pointed only at the isolated directory ---
# Unset any repo-derived LUA_CPATH_5_1/5_4/5_5 to prevent contamination.
$env:LUA_CPATH_5_1 = ""
$env:LUA_CPATH_5_4 = ""
$env:LUA_CPATH_5_5 = ""
$env:LUA_CPATH = "$isolatedLib/?.dll"

# Also clear LUA_PATH to prevent picking up repo lua/ directory modules.
$env:LUA_PATH = ""
$env:LUA_PATH_5_1 = ""
$env:LUA_PATH_5_4 = ""
$env:LUA_PATH_5_5 = ""

Push-Location $repo
try {
    & $exe $repo/tests/smoke.lua
    if ($LASTEXITCODE -ne 0) { throw "smoke test failed for $Runtime" }
    Write-Host "ok - smoke test passed for $Runtime"

    # Run the mailslot smoke test if available (also verifies module loads cleanly)
    $mailslotScript = Join-Path $repo "tests/mailslot_smoke.lua"
    if (Test-Path $mailslotScript) {
        & $exe $mailslotScript $exe
        if ($LASTEXITCODE -ne 0) { throw "mailslot smoke test failed for $Runtime" }
        Write-Host "ok - mailslot smoke test passed for $Runtime"
    }
} finally {
    Pop-Location
}

Write-Host "verify-fat-binary: PASS ($Runtime)"
