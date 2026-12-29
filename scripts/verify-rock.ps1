param([string]$LuaRoot = '.lua')
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$specs = @(Get-ChildItem -LiteralPath $repo -Filter 'wintray-*.rockspec' -File)
if ($specs.Count -ne 1) { throw "Expected one source rockspec" }
& luarocks lint $specs[0].FullName
if ($LASTEXITCODE -ne 0) { throw 'rockspec lint failed' }
& "$PSScriptRoot/verify-fat-binary.ps1" -Runtime '5.4' -LuaRoot $LuaRoot -RockPath $specs[0].FullName -Make
