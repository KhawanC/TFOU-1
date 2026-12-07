# Testa o proxy fora do jogo (DX12 nativo), numa pasta temporaria.
#   powershell -ExecutionPolicy Bypass -File .\mod\test\testar.ps1
$ErrorActionPreference = 'Stop'
$mod = Split-Path $PSScriptRoot
$zig = (Get-Command zig -ErrorAction SilentlyContinue).Source
if (-not $zig) { $zig = (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter zig.exe | Select-Object -First 1).FullName }
$t = Join-Path $env:TEMP 'tlou-fix-teste'
Remove-Item $t -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory $t | Out-Null
& $zig cc -target x86_64-windows-gnu -O1 -o "$t\teste.exe" "$PSScriptRoot\teste_proxy.c" -ld3d12 -ldxgi
Copy-Item "$mod\bin\d3d12.dll", "$mod\tlou-fix.ini" $t
Push-Location $t
& "$t\teste.exe"
$falhou = $LASTEXITCODE -ne 0
Pop-Location
Write-Host '--- tlou-fix.log ---'
Get-Content "$t\tlou-fix.log"
Remove-Item $t -Recurse -Force -ErrorAction SilentlyContinue
Write-Host ("`nResultado: {0}" -f $(if ($falhou) { 'FALHOU' } else { 'OK' }))
exit [int]$falhou
