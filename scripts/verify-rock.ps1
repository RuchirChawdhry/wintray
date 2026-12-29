param([string]$Tree = ".artifacts/rocks")
$ErrorActionPreference = "Stop"
$treePath = [IO.Path]::GetFullPath($Tree)
$specs = @(Get-ChildItem -Filter "wintray-*.rockspec" -File)
if ($specs.Count -ne 1) { throw "Expected one current WinTray rockspec" }
$spec = $specs[0].FullName
luarocks lint $spec
if ($LASTEXITCODE -ne 0) { throw "rockspec lint failed" }
luarocks --tree=$treePath make $spec
if ($LASTEXITCODE -ne 0) { throw "rock build failed" }
$env:LUA_CPATH = "$treePath/lib/lua/5.4/?.dll"
lua tests/smoke.lua
if ($LASTEXITCODE -ne 0) { throw "rock smoke failed" }

lua tests/mailslot_smoke.lua (Get-Command lua -CommandType Application).Source
if ($LASTEXITCODE -ne 0) { throw "rock mailslot smoke failed" }
