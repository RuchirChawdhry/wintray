param(
    [Parameter(Mandatory)][string]$Lua54Root,
    [Parameter(Mandatory)][string]$Lua55Root,
    [Parameter(Mandatory)][string]$LuaJitRoot,
    [string]$RockDir = '.artifacts/binary-rock'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$rocks = @(Get-ChildItem -LiteralPath ([IO.Path]::GetFullPath($RockDir,$repo)) -Filter 'wintray-*.win32-x86_64.rock' -File)
if ($rocks.Count -ne 1) { throw "Expected exactly one Windows x64 rock in $RockDir" }
foreach ($entry in @(@{Runtime='5.4';Root=$Lua54Root},@{Runtime='5.5';Root=$Lua55Root},@{Runtime='luajit';Root=$LuaJitRoot})) {
    & "$PSScriptRoot/verify-fat-binary.ps1" -Runtime $entry.Runtime -LuaRoot $entry.Root -RockPath $rocks[0].FullName
}
Write-Host ('All three runtimes passed; SHA256: ' + (Get-FileHash -LiteralPath $rocks[0].FullName -Algorithm SHA256).Hash)
