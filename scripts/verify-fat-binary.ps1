<#
.SYNOPSIS
    Verify the WinTray fat binary rock against a specific Lua runtime.

.DESCRIPTION
    Installs the exact .rock file into a fresh isolated LuaRocks tree using
    the target Lua runtime, then runs a verification test from a fresh
    location (not the repository) with fully isolated LUA_PATH/LUA_CPATH.

    The test verifies:
      - require("wintray") native module loads
      - Typed icon sources (system, dll) work
      - require("wintray.app") pure-Lua layer (if packaged in the rock)
      - Mailslot API works

.PARAMETER Runtime
    The Lua ABI to test: 5.4, 5.5, or luajit.

.PARAMETER LuaRoot
    Root path of the Lua runtime installation (the .lua directory or
    LuaJIT src directory). The interpreter and headers are found within.

.PARAMETER RockPath
    Full path to the .rock file to install and test.

.PARAMETER Headers
    Optional override for the Lua headers directory.

.PARAMETER WorkRoot
    Base directory for isolated test artifacts. Defaults to .artifacts/fat-test.
#>
param(
    [Parameter(Mandatory)][ValidateSet("5.4", "5.5", "luajit")][string]$Runtime,
    [Parameter(Mandatory)][string]$LuaRoot,
    [Parameter(Mandatory)][string]$RockPath,
    [string]$Headers = "",
    [string]$WorkRoot = ".artifacts/fat-test"
)
$ErrorActionPreference = "Stop"

$repo = Split-Path $PSScriptRoot -Parent
$root = (Resolve-Path -LiteralPath $LuaRoot).Path
$rock = (Resolve-Path -LiteralPath $RockPath).Path

# --- Map runtime to LuaRocks ABI version ---
$abi = switch ($Runtime) {
    "5.4"    { "5.4" }
    "5.5"    { "5.5" }
    "luajit" { "5.1" }  # LuaJIT uses the 5.1 API
}

# --- Find the Lua interpreter in the given root ---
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
Write-Host "ok - runtime verified: $expected at $exe"

# --- Create a unique fresh test directory (no recursive deletes) ---
$timestamp = Get-Date -Format "yyyyMMdd-HHmmss"
$uniqueId = [Guid]::NewGuid().ToString("N").Substring(0, 8)
$testDir = Join-Path $repo (Join-Path $WorkRoot "$Runtime-$timestamp-$uniqueId")
$treeDir = Join-Path $testDir "tree"
$freshDir = Join-Path $testDir "fresh"
New-Item -ItemType Directory -Force -Path $treeDir | Out-Null
New-Item -ItemType Directory -Force -Path $freshDir | Out-Null
Write-Host "ok - fresh test directory: $testDir"

# --- Install the exact .rock into the fresh tree using LuaRocks ---
# Use the proven command form:
#   luarocks --lua-version=$abi --lua-dir=$root --tree=$fresh install $rock
$treeFull = [IO.Path]::GetFullPath($treeDir)
$rootFull = [IO.Path]::GetFullPath($root)

# Build the luarocks command with explicit ABI and Lua dir
$luarocksArgs = @(
    "--lua-version=$abi"
    "--lua-dir=$rootFull"
    "--tree=$treeFull"
    "install"
    $rock
)
Write-Host "Running: luarocks $($luarocksArgs -join ' ')"
& luarocks @luarocksArgs
if ($LASTEXITCODE -ne 0) { throw "luarocks install failed for $Runtime" }
Write-Host "ok - rock installed into fresh tree"

# --- Copy the verification test script to the fresh location ---
# This ensures the test runs from a location that does NOT contain the
# repository's lua/ directory, preventing path contamination.
$testScript = Join-Path $repo "tests/fat_binary_verify.lua"
if (!(Test-Path $testScript)) { throw "Test script not found: $testScript" }
Copy-Item $testScript (Join-Path $freshDir "fat_binary_verify.lua")
Write-Host "ok - test script copied to fresh location"

# --- Set up fully isolated environment ---
# Clear ALL LUA_PATH and LUA_CPATH variants (base + version-specific)
# so the test can only resolve modules from the fresh tree.
$env:LUA_PATH = ""
$env:LUA_PATH_5_1 = ""
$env:LUA_PATH_5_4 = ""
$env:LUA_PATH_5_5 = ""
$env:LUA_CPATH = ""
$env:LUA_CPATH_5_1 = ""
$env:LUA_CPATH_5_4 = ""
$env:LUA_CPATH_5_5 = ""

# Build isolated paths pointing ONLY at the fresh tree.
# LuaRocks installs to <tree>/lib/lua/<abi>/ for C modules and
# <tree>/share/lua/<abi>/ for Lua modules.
$libLua = Join-Path $treeFull "lib/lua/$abi"
$shareLua = Join-Path $treeFull "share/lua/$abi"

$env:LUA_CPATH = "$libLua/?.dll;;"
$env:LUA_PATH = "$shareLua/?.lua;$shareLua/?/init.lua;;"

# Also set version-specific variants to match the ABI
switch ($Runtime) {
    "5.4" {
        $env:LUA_CPATH_5_4 = "$libLua/?.dll;;"
        $env:LUA_PATH_5_4 = "$shareLua/?.lua;$shareLua/?/init.lua;;"
    }
    "5.5" {
        $env:LUA_CPATH_5_5 = "$libLua/?.dll;;"
        $env:LUA_PATH_5_5 = "$shareLua/?.lua;$shareLua/?/init.lua;;"
    }
    "luajit" {
        $env:LUA_CPATH_5_1 = "$libLua/?.dll;;"
        $env:LUA_PATH_5_1 = "$shareLua/?.lua;$shareLua/?/init.lua;;"
    }
}

Write-Host "ok - isolated LUA_PATH=$env:LUA_PATH"
Write-Host "ok - isolated LUA_CPATH=$env:LUA_CPATH"

# --- Run the verification test from the fresh location ---
Push-Location $freshDir
try {
    $testScriptFresh = Join-Path $freshDir "fat_binary_verify.lua"
    $output = & $exe $testScriptFresh 2>&1
    $exitCode = $LASTEXITCODE
    $output | ForEach-Object { Write-Host $_ }
    if ($exitCode -ne 0) { throw "Verification test failed for $Runtime (exit $exitCode)" }

    # Assert the success marker appears in stdout
    $outputText = $output -join "`n"
    if ($outputText -notmatch "fat_binary_verify\.lua: PASS") {
        throw "Success marker not found in test output for $Runtime"
    }
    Write-Host "ok - success marker found in output"

    # Assert app marker if wintray.app was expected (informational only)
    if ($outputText -match "__fat_binary_app_ok" -or $outputText -match "app: True") {
        Write-Host "ok - wintray.app layer verified"
    } elseif ($outputText -match "app: False") {
        Write-Host "warn - wintray.app not packaged in rock (expected if rockspec lacks lua/)"
    }
} finally {
    Pop-Location
}

Write-Host "verify-fat-binary: PASS ($Runtime)"
Write-Host "Test artifacts retained at: $testDir"
