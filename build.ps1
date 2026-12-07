# Compila mod\bin\d3d12.dll com o Zig (clang + mingw-w64), sem Visual Studio.
#   powershell -ExecutionPolicy Bypass -File .\mod\build.ps1
$ErrorActionPreference = 'Stop'
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) {
    $zig = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter zig.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $zig) { throw "Zig nao encontrado. Instale com: winget install zig.zig" }
    $zig = $zig.FullName
} else { $zig = $zig.Source }

$raiz = $PSScriptRoot
New-Item -ItemType Directory -Force "$raiz\bin" | Out-Null
& $zig cc -target x86_64-windows-gnu -shared -O2 -std=c11 -Wall -Wno-unused-function `
    -o "$raiz\bin\d3d12.dll" "$raiz\src\tlou_fix.c" "$raiz\src\d3d12.def" -ldxgi -s
if ($LASTEXITCODE -ne 0) { throw "falha na compilacao" }
Remove-Item "$raiz\bin\d3d12.lib", "$raiz\bin\d3d12.pdb", "$raiz\bin\tlou_fix.lib" -ErrorAction SilentlyContinue
Copy-Item "$raiz\tlou-fix.ini" "$raiz\bin\" -Force

# Janela de instalacao (bin\TheFixOfUs.exe), com instalar.ps1 + d3d12.dll + ini embutidos.
# csc do .NET Framework 4.x, que ja vem no Windows.
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (-not (Test-Path $csc)) { throw "csc.exe do .NET Framework 4 nao encontrado" }
& $csc /nologo /target:winexe /optimize+ /out:"$raiz\bin\TheFixOfUs.exe" `
    /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Management.dll `
    "/resource:$raiz\instalar.ps1,instalar.ps1" "/resource:$raiz\tlou-fix.ini,tlou-fix.ini" "/resource:$raiz\bin\d3d12.dll,d3d12.dll" `
    "$raiz\gui\TheFixOfUs.cs"
if ($LASTEXITCODE -ne 0) { throw "falha na compilacao da janela" }
Get-Item "$raiz\bin\d3d12.dll", "$raiz\bin\TheFixOfUs.exe" | Select-Object Name, Length, LastWriteTime
