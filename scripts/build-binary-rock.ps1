param(
    [string]$Lua54Root = "$env:LOCALAPPDATA/Programs/Lua/5.4.9",
    [string]$Lua55Root = ".artifacts/lua55-probe",
    [string]$Lua55Headers = "",
    [string]$LuaJitRoot = ".artifacts/luajit-v2.1/src",
    [string]$Output = ".artifacts/binary-rock"
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
function Resolve-Root([string]$Path) {
    (Resolve-Path -LiteralPath ([IO.Path]::GetFullPath($Path, $repo))).Path
}
$Lua54Root = Resolve-Root $Lua54Root
$Lua55Root = Resolve-Root $Lua55Root
$LuaJitRoot = Resolve-Root $LuaJitRoot
if (!$Lua55Headers) {
    $Lua55Headers = @("$Lua55Root/include", "$Lua55Root/src", "$Lua55Root/lua-5.5.1/src", $Lua55Root) |
        Where-Object { Test-Path -LiteralPath "$_/lua.h" } | Select-Object -First 1
}
if (!$Lua55Headers) { throw "Lua 5.5 headers not found; supply -Lua55Headers" }
$Lua55Headers = Resolve-Root $Lua55Headers
$outDir = [IO.Path]::GetFullPath($Output, $repo)
$stage = Join-Path $repo (".artifacts/rock-stage-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage, $outDir -Force | Out-Null
$specs = @(Get-ChildItem -LiteralPath $repo -Filter 'wintray-*.rockspec' -File)
if ($specs.Count -ne 1 -or $specs[0].Name -notmatch '^wintray-(\d+\.\d+(?:\.\d+)?)-(\d+)\.rockspec$') {
    throw 'Expected exactly one versioned release rockspec'
}
$version = $Matches[1]; $revision = $Matches[2]; $rockVersion = "$version-$revision"
function Invoke-Checked([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed (exit $LASTEXITCODE)" }
}
function Build-Abi([string]$Runtime, [string]$Root, [string]$Headers = '') {
    $build = Join-Path $stage "build-$Runtime"
    $arguments = @('-S', $repo, '-B', $build, '-A', 'x64', "-DWINTRAY_LUA_ROOT=$Root", "-DWINTRAY_LUA_ABI=$Runtime")
    if ($Headers) { $arguments += "-DWINTRAY_LUA_HEADERS=$Headers" }
    Invoke-Checked cmake $arguments
    Invoke-Checked cmake @('--build', $build, '--config', 'Release', '--target', 'wintray', '--parallel')
    $dll = Join-Path $build 'Release/wintray.dll'
    if (!(Test-Path -LiteralPath $dll)) { throw "Missing DLL for $Runtime" }
    return $dll
}
$packageDir = Join-Path $stage 'package'
New-Item -ItemType Directory -Path $packageDir | Out-Null
Copy-Item -LiteralPath (Build-Abi '5.4' $Lua54Root) -Destination "$packageDir/core54.dll"
Copy-Item -LiteralPath (Build-Abi '5.5' $Lua55Root $Lua55Headers) -Destination "$packageDir/core55.dll"
Copy-Item -LiteralPath (Build-Abi 'luajit' $LuaJitRoot) -Destination "$packageDir/corejit.dll"
Copy-Item -LiteralPath "$repo/scripts/wintray-loader.lua" -Destination "$packageDir/wintray.lua"
Copy-Item -LiteralPath "$repo/lua/wintray/app.lua" -Destination "$packageDir/app.lua"
Copy-Item -LiteralPath "$repo/LICENSE" -Destination $packageDir
foreach ($dir in @('docs', 'examples', 'types')) { Copy-Item -LiteralPath "$repo/$dir" -Destination "$packageDir/$dir" -Recurse }
@"
rockspec_format = "3.0"
package = "wintray"
version = "$rockVersion"
source = { url = "git+https://github.com/RuchirChawdhry/wintray.git", tag = "v$version" }
description = { summary = "Native Windows notification-area icons and menus for Lua", homepage = "https://ruchirchawdhry.github.io/wintray/", license = "MIT" }
supported_platforms = { "windows" }
dependencies = { "lua >= 5.1, < 5.6" }
build = {
    type = "none",
    install = {
        lua = { wintray = "wintray.lua", ["wintray.app"] = "app.lua" },
        lib = { ["wintray.core54"] = "core54.dll", ["wintray.core55"] = "core55.dll", ["wintray.corejit"] = "corejit.dll" },
        conf = { "LICENSE" }
    },
    copy_directories = { "docs", "examples", "types" }
}
"@ | Set-Content -LiteralPath "$packageDir/$($specs[0].Name)" -Encoding utf8NoBOM
$tree = Join-Path $stage 'tree'
Push-Location -LiteralPath $packageDir
try {
    Invoke-Checked luarocks @("--tree=$tree", 'make', $specs[0].Name)
    Invoke-Checked luarocks @("--tree=$tree", 'pack', 'wintray', $rockVersion)
    $rock = Join-Path $packageDir "wintray-$rockVersion.win32-x86_64.rock"
    if (!(Test-Path -LiteralPath $rock)) { throw "LuaRocks did not produce the expected Windows x64 archive" }
    Copy-Item -LiteralPath $rock -Destination $outDir -Force
    Get-FileHash -LiteralPath (Join-Path $outDir (Split-Path $rock -Leaf)) -Algorithm SHA256 | Out-Host
} finally { Pop-Location }
