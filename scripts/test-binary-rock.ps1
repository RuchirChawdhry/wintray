# Test the WinTray binary rock in fresh install trees for Lua 5.4, 5.5, LuaJIT.
# Extracts the rock manually and runs the app smoke test per runtime.
#
# Usage: ./scripts/test-binary-rock.ps1 [-Rock <path>]

param(
    [string]$Rock = ".artifacts/binary-rock/wintray-0.2-1.win32-x86_64.rock"
)

$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot -Parent
$repo = (Resolve-Path -LiteralPath $repo).Path

# Resolve rock path.
if ($Rock -match "^[A-Za-z]:") {
    $rockPath = $Rock
} else {
    $rockPath = Join-Path $repo $Rock
}
if (!(Test-Path $rockPath)) { throw "Rock not found: $rockPath" }
$rockPath = (Resolve-Path -LiteralPath $rockPath).Path

# Runtime definitions.
$runtimes = @(
    @{ Name = "5.4";    Exe = "C:/Users/Ruchir/AppData/Local/Programs/Lua/5.4.9/bin/lua.exe";    Abi = "core54" },
    @{ Name = "5.5";    Exe = "$repo/.artifacts/lua55-probe/lua.exe";                              Abi = "core55" },
    @{ Name = "luajit"; Exe = "$repo/.artifacts/luajit-v2.1/src/luajit.exe";                      Abi = "corejit" }
)

$testRoot = Join-Path $repo ".artifacts/binary-rock-test"
if (Test-Path $testRoot) { Remove-Item -Recurse -Force $testRoot }
New-Item -ItemType Directory -Force -Path $testRoot | Out-Null

$allPassed = $true

foreach ($rt in $runtimes) {
    $rtName = $rt["Name"]
    $rtExe = $rt["Exe"]
    $rtAbi = $rt["Abi"]
    Write-Host "=== Testing $rtName ==="

    # Extract the rock into a fresh tree.
    $tree = Join-Path $testRoot $rtName
    New-Item -ItemType Directory -Force -Path $tree | Out-Null

    # Use Python to extract the rock (simulates LuaRocks install layout).
    # All runtimes use the 5.4 directory since the rock contains all ABI DLLs
    # and the loader picks the right one via package.cpath.
    $extractScript = @"
import zipfile, os, sys
rock = sys.argv[1]
tree = sys.argv[2]
z = zipfile.ZipFile(rock)
# Extract DLLs to lib/lua/5.4/wintray/
for name in ('core54.dll', 'core55.dll', 'corejit.dll'):
    data = z.read('lib/wintray/' + name)
    outdir = os.path.join(tree, 'lib', 'lua', '5.4', 'wintray')
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, name), 'wb') as f:
        f.write(data)
# Extract Lua files to share/lua/5.4/
for name in ('lua/wintray.lua', 'lua/wintray/app.lua'):
    data = z.read(name)
    rel = name[len('lua/'):]
    outpath = os.path.join(tree, 'share', 'lua', '5.4', rel)
    os.makedirs(os.path.dirname(outpath), exist_ok=True)
    with open(outpath, 'wb') as f:
        f.write(data)
print('extracted')
"@
    $extractScript | Set-Content -Path (Join-Path $testRoot "extract.py") -Encoding ASCII
    & python (Join-Path $testRoot "extract.py") $rockPath $tree $rtAbi
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL: extraction failed for $rtName"
        $allPassed = $false
        continue
    }

    # Set up paths for the installed rock.
    $libDir = Join-Path $tree "lib/lua/5.4"
    $shareDir = Join-Path $tree "share/lua/5.4"

    # Run the rock smoke test (does not modify package.path/cpath).
    $env:LUA_CPATH = "$libDir/?.dll"
    $env:LUA_PATH = "$shareDir/?.lua;$shareDir/?/init.lua"
    Push-Location $repo
    try {
        & $rtExe tests/rock_smoke.lua
        if ($LASTEXITCODE -ne 0) {
            Write-Host "FAIL: rock_smoke.lua failed for $rtName"
            $allPassed = $false
        } else {
            Write-Host "PASS: rock_smoke.lua succeeded for $rtName"
        }
    }
    finally {
        Pop-Location
        Remove-Item Env:LUA_CPATH -ErrorAction SilentlyContinue
        Remove-Item Env:LUA_PATH -ErrorAction SilentlyContinue
    }
}

# Cleanup extraction script.
Remove-Item (Join-Path $testRoot "extract.py") -ErrorAction SilentlyContinue

if ($allPassed) {
    Write-Host ""
    Write-Host "All runtime tests PASSED"
} else {
    Write-Host ""
    Write-Host "Some runtime tests FAILED"
    exit 1
}
