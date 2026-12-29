param(
    [Parameter(Mandatory)][ValidateSet('5.4','5.5','luajit')][string]$Runtime,
    [Parameter(Mandatory)][string]$LuaRoot,
    [Parameter(Mandatory)][string]$RockPath,
    [string]$WorkRoot = '.artifacts/fat-test',
    [switch]$Make
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$root = (Resolve-Path -LiteralPath ([IO.Path]::GetFullPath($LuaRoot, $repo))).Path
$rock = (Resolve-Path -LiteralPath ([IO.Path]::GetFullPath($RockPath, $repo))).Path
$abi = if ($Runtime -eq 'luajit') { '5.1' } else { $Runtime }
$exe = @('bin/lua.exe','bin/luajit.exe','lua.exe','luajit.exe','src/luajit.exe') |
    ForEach-Object { Join-Path $root $_ } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (!$exe) { throw "No Lua interpreter at $root" }
$expected = "assert(_VERSION == 'Lua $abi'); " + $(if ($Runtime -eq 'luajit') { "assert(jit and jit.version:match('^LuaJIT 2%.1'))" } else { "assert(not jit)" })
& $exe -e $expected
if ($LASTEXITCODE -ne 0) { throw "Wrong Lua ABI at $exe" }
$base = Join-Path ([IO.Path]::GetFullPath($WorkRoot,$repo)) "$Runtime-$([guid]::NewGuid().ToString('N'))"
$tree = Join-Path $base 'tree'
$fresh = Join-Path $base 'fresh'
New-Item -ItemType Directory -Path $tree,$fresh -Force | Out-Null
$vars = @('LUA_PATH','LUA_CPATH','LUA_INIT','LUA_PATH_5_1','LUA_PATH_5_2','LUA_PATH_5_3','LUA_PATH_5_4','LUA_PATH_5_5','LUA_CPATH_5_1','LUA_CPATH_5_2','LUA_CPATH_5_3','LUA_CPATH_5_4','LUA_CPATH_5_5','LUA_INIT_5_1','LUA_INIT_5_2','LUA_INIT_5_3','LUA_INIT_5_4','LUA_INIT_5_5')
$old = @{}
foreach ($name in $vars) { $old[$name] = [Environment]::GetEnvironmentVariable($name); [Environment]::SetEnvironmentVariable($name,$null) }
Push-Location -LiteralPath $repo
try {
    $action = if ($Make) { 'make' } else { 'install' }
    & luarocks "--lua-version=$abi" "--lua-dir=$root" "--tree=$tree" $action $rock
    if ($LASTEXITCODE -ne 0) { throw "LuaRocks $action failed for $Runtime" }
    $env:LUA_PATH = "$tree/share/lua/$abi/?.lua;$tree/share/lua/$abi/?/init.lua"
    $env:LUA_CPATH = "$tree/lib/lua/$abi/?.dll"
    $suffix = $abi.Replace('.','_')
    [Environment]::SetEnvironmentVariable("LUA_PATH_$suffix", $env:LUA_PATH)
    [Environment]::SetEnvironmentVariable("LUA_CPATH_$suffix", $env:LUA_CPATH)
    Copy-Item -LiteralPath "$repo/tests/fat_binary_verify.lua" -Destination "$fresh/fat_binary_verify.lua"
    Push-Location -LiteralPath $fresh
    try {
        $result = & $exe "$fresh/fat_binary_verify.lua" 2>&1
        $exit = $LASTEXITCODE
        $result | Out-Host
        if ($exit -ne 0 -or ($result -join "\n") -notmatch 'fat_binary_verify\.lua: PASS' -or ($result -join "\n") -notmatch 'app: true') {
            throw "Installed rock verification failed for $Runtime"
        }
    } finally { Pop-Location }
} finally {
    Pop-Location
    foreach ($name in $vars) { [Environment]::SetEnvironmentVariable($name,$old[$name]) }
}
Write-Host "Installed rock PASS: $Runtime ($rock)"
