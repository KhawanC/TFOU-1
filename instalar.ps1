# Instala / remove o The Fix Of Us (proxy proprio + shadcomp + upscaler conforme a placa).
# Normalmente chamado pelo TheFixOfUs.exe, que escolhe -Upscaler/-Placa pela placa de video.
#
#   ... instalar.ps1 -Upscaler cyboman -Placa rx7000   # AMD RX 7000: OptiScaler + FSR 4.1.2 cyboman
#   ... instalar.ps1 -Upscaler cyboman -Placa rx6000   # AMD RX 6000 (igpu-rdna3 / igpu-rdna2 para integradas)
#   ... instalar.ps1 -Upscaler fsr4                    # AMD RX 9000: OptiScaler + FSR 4 oficial da AMD
#   ... instalar.ps1 -Upscaler dlss                    # NVIDIA RTX: DLSS 310.9.16 + preset K forcado pelo OptiScaler
#   ... instalar.ps1 -Upscaler nativo                  # outras placas: upscaler do proprio jogo
#   ... instalar.ps1 -Remover                          # volta o jogo ao original
#   -SemShadcomp: so o proxy, exe original. -Upscaler manter (padrao): nao mexe no upscaler.
#
# Backups: <jogo>\tlou-fix\backup-* (SHA-256 conferido na restauracao).
param(
    [ValidateSet('manter', 'cyboman', 'fsr4', 'dlss', 'nativo')][string]$Upscaler = 'manter',
    [ValidateSet('rx7000', 'rx6000', 'igpu-rdna3', 'igpu-rdna2')][string]$Placa = 'rx7000',
    [ValidateSet('exact', 'lossy', '4.1.2l-exact', '4.1.2l-lossy')][string]$Fsr4 = 'exact',
    [switch]$SemShadcomp,
    [switch]$Remover,
    [string]$Jogo = "C:\Program Files (x86)\Steam\steamapps\common\The Last of Us Part I",
    [string]$Terceiros = 'E:\downloads\tlou-fix-terceiros'
)
$ErrorActionPreference = 'Stop'
if (Get-Process tlou-i, tlou-i-l, launcher -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$Jogo*" }) { throw "Feche o jogo antes." }

$mod = $PSScriptRoot
$pastaMod = Join-Path $Jogo 'tlou-fix'
$backup = Join-Path $pastaMod 'backup-original'
$manifesto = Join-Path $backup 'manifesto.json'
$shad = "$Terceiros\shadcomp-1.9.2\extraido"

# Exe original suportado pelo shadcomp (Steam build 18995818)
$exeOriginalSha = '088d37aff3b8e3f65715e7e325547c07e6c4d794966c0573cd0f7af5c6c3503a'

# arquivo no jogo -> origem no shadcomp. d3d12.dll/d3d12core.dll do shadcomp NAO entram: sao 32 bits.
$shadArquivos = [ordered]@{
    'tlou-i.exe'          = 'Windows\tlou-i.exe'
    'tlou-i-l.exe'        = 'Windows\tlou-i-l.exe'
    'dstorage.dll'        = 'Windows\dstorage.dll'
    'dstoragecore.dll'    = 'Windows\dstoragecore.dll'
    'launcher.exe'        = 'launcher.exe'
    'dxcompiler.dll'      = 'dxcompiler.dll'
    'dxil.dll'            = 'dxil.dll'
    'oo2core_9_win64.dll' = 'oo2core_9_win64.dll'
    'oo2ext_9_win64.dll'  = 'oo2ext_9_win64.dll'
    'pso-manifest.txt'    = 'pso-manifest.txt'
}

function Get-Sha([string]$p) { if (Test-Path $p) { (Get-FileHash $p -Algorithm SHA256).Hash.ToLower() } }
function Test-Contem([string]$p, [string]$marca) {
    (Test-Path $p) -and [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($p)).Contains($marca)
}
function Write-Passo([string]$t) { Write-Host "  - $t" }

function Save-Backup {
    if (Test-Path $manifesto) { return }   # backup ja existe (instalacao anterior)
    if ((Get-Sha "$Jogo\tlou-i.exe") -ne $exeOriginalSha) {
        throw "tlou-i.exe nao e o original esperado (SHA-256 $exeOriginalSha). Verifique a integridade na Steam antes de instalar."
    }
    New-Item -ItemType Directory -Force $backup | Out-Null
    $info = [ordered]@{ criado = (Get-Date).ToString('s'); arquivos = [ordered]@{}; novos = @() }
    foreach ($nome in $shadArquivos.Keys) {
        $p = Join-Path $Jogo $nome
        if (Test-Path $p) { Copy-Item $p $backup; $info.arquivos[$nome] = Get-Sha $p }
        else { $info.novos += $nome }
    }
    $info | ConvertTo-Json -Depth 4 | Set-Content $manifesto -Encoding utf8
    Write-Passo "backup dos originais em $backup"
}

function Restore-Originais {
    if (-not (Test-Path $manifesto)) { return }
    $info = Get-Content $manifesto -Raw | ConvertFrom-Json
    foreach ($p in $info.arquivos.PSObject.Properties) {
        $orig = Join-Path $backup $p.Name
        if ((Get-Sha $orig) -ne $p.Value) { throw "backup corrompido: $($p.Name). Use 'Verificar integridade' na Steam." }
        Copy-Item $orig (Join-Path $Jogo $p.Name) -Force
    }
    foreach ($n in $info.novos) { Remove-Item (Join-Path $Jogo $n) -ErrorAction SilentlyContinue }
    if (Test-Path "$backup\psolibs") {
        Remove-Item "$Jogo\psolibs" -Recurse -Force -ErrorAction SilentlyContinue
        Move-Item "$backup\psolibs" "$Jogo\psolibs"
    }
    Remove-Item $backup -Recurse -Force
    Write-Passo "arquivos originais do jogo restaurados (hash conferido)"
}

# Sobras das versoes 0.2.x (backend vkd3d/Vulkan, removido na 0.3.0: crasha no driver Vulkan da AMD)
function Remove-SobrasVulkan {
    $dxgi = Join-Path $Jogo 'dxgi.dll'
    if (Test-Contem $dxgi 'DXVK') { Remove-Item $dxgi; Write-Passo "dxgi.dll do DXVK (sobra da 0.2.x) removido" }
    if (Test-Path "$pastaMod\vkd3d") { Remove-Item "$pastaMod\vkd3d" -Recurse -Force; Write-Passo "pasta tlou-fix\vkd3d (sobra da 0.2.x) removida" }
    Remove-Item "$Jogo\tlou-fix-vkd3d.log", "$Jogo\vkd3d-proton.cache*" -ErrorAction SilentlyContinue
}

# ---- Upscaler ----
# OptiScaler entra como version.dll (o tlou-i.exe importa VERSION.dll e o launcher.exe nao; d3d12.dll e o nosso proxy).
$opti = "$Terceiros\optiscaler-0.9.5\extraido"
$cybPasta = @{ 'rx7000' = 'fsr4-cyboman-2026-11-22'; 'rx6000' = 'fsr4-cyboman-rx6000-2026-11-22'
    'igpu-rdna3' = 'fsr4-cyboman-igpu-rdna3-2026-11-22'; 'igpu-rdna2' = 'fsr4-cyboman-igpu-rdna2-2026-11-22' }
$dlssNovo = "$Terceiros\dlss-310.9.16\extraido\nvngx_dlss.dll"
$backupOpti = Join-Path $pastaMod 'backup-optiscaler'
$backupDlss = Join-Path $pastaMod 'backup-dlss'

function Test-OptiInstalado { Test-Contem (Join-Path $Jogo 'version.dll') 'OptiScaler' }

# Troca chave=valor no ini. Com -Secao, so dentro de [Secao] (chaves como RenderPresetOverride se repetem).
function Set-IniChave([string]$arq, [string]$chave, [string]$valor, [string]$Secao) {
    $atual = ''; $achou = $false
    $l = foreach ($linha in Get-Content -LiteralPath $arq) {
        if ($linha -match '^\[(.+)\]') { $atual = $matches[1] }
        if ($linha -match "^$chave=" -and (-not $Secao -or $atual -eq $Secao)) { $achou = $true; "$chave=$valor" } else { $linha }
    }
    if (-not $achou) { throw "chave $chave nao existe em $arq" }
    $l | Set-Content -LiteralPath $arq -Encoding utf8
}

function Restore-Ffx {
    $orig = "$backupOpti\amd_fidelityfx_dx12.dll"
    if (Test-Path $orig) {
        if ((Get-Sha $orig) -ne (Get-Content "$orig.sha256").Trim()) { throw "backup corrompido: amd_fidelityfx_dx12.dll" }
        Copy-Item $orig (Join-Path $Jogo 'amd_fidelityfx_dx12.dll') -Force
        Remove-Item $backupOpti -Recurse -Force
        Write-Passo "amd_fidelityfx_dx12.dll original restaurado"
    }
    Remove-Item (Join-Path $Jogo 'amd_fidelityfx_upscaler_dx12.dll') -ErrorAction SilentlyContinue
}

function Restore-Dlss {
    $orig = "$backupDlss\nvngx_dlss.dll"
    if (Test-Path $orig) {
        if ((Get-Sha $orig) -ne (Get-Content "$orig.sha256").Trim()) { throw "backup corrompido: nvngx_dlss.dll" }
        Copy-Item $orig (Join-Path $Jogo 'nvngx_dlss.dll') -Force
        Remove-Item $backupDlss -Recurse -Force
        Write-Passo "nvngx_dlss.dll original (DLSS 3.1.2) restaurado"
    }
}

function Remove-Upscaler {
    if ((Test-OptiInstalado) -or (Test-Path (Join-Path $Jogo 'OptiScaler.ini'))) {
        Remove-Item (Join-Path $Jogo 'version.dll'), (Join-Path $Jogo 'OptiScaler.ini') -ErrorAction SilentlyContinue
        Write-Passo "OptiScaler removido"
    }
    Restore-Ffx
    Restore-Dlss
}

function Install-Upscaler([string]$modo) {
    $ver = Join-Path $Jogo 'version.dll'
    if ((Test-Path $ver) -and -not (Test-OptiInstalado)) { throw "ja existe outro version.dll em $Jogo" }
    if ($modo -eq 'nativo') { Remove-Upscaler; Write-Passo "upscaler: o do proprio jogo"; return }

    $up = switch ($modo) {
        'cyboman' { "$Terceiros\$($cybPasta[$Placa])\extraido\$Fsr4\amd_fidelityfx_upscaler_dx12.dll" }
        'fsr4' { "$opti\amd_fidelityfx_upscaler_dx12.dll" }
        'dlss' { $dlssNovo }
    }
    foreach ($req in "$opti\OptiScaler.dll", $up) { if (-not (Test-Path $req)) { throw "faltando: $req (pasta de terceiros)" } }
    Remove-Upscaler   # parte sempre do jogo original, para poder trocar de modo

    Copy-Item "$opti\OptiScaler.dll" $ver -Force
    $ini = Join-Path $Jogo 'OptiScaler.ini'
    Copy-Item "$opti\OptiScaler.ini" $ini -Force
    # sem fingir ser outra placa, sem rede, log ligado, fora do launcher
    foreach ($kv in @(@('Dxgi', 'false'), @('StreamlineSpoofing', 'false'), @('CheckForUpdate', 'false'), @('LogToFile', 'true'),
            @('LogLevel', '2'), @('ProcessExclusionList', 'crs-handler.exe|crs-uploader.exe|launcher.exe'))) { Set-IniChave $ini $kv[0] $kv[1] }

    if ($modo -eq 'dlss') {
        # DLSS 310.9.16 (oficial NVIDIA) no lugar do 3.1.2 do jogo + preset K (transformer) forcado
        New-Item -ItemType Directory -Force $backupDlss | Out-Null
        $nv = Join-Path $Jogo 'nvngx_dlss.dll'
        Copy-Item $nv $backupDlss
        Get-Sha $nv | Set-Content "$backupDlss\nvngx_dlss.dll.sha256" -Encoding ascii
        Copy-Item $dlssNovo $nv -Force
        Set-IniChave $ini 'Dx12Upscaler' 'dlss'
        Set-IniChave $ini 'RenderPresetOverride' 'true' -Secao 'DLSS'
        Set-IniChave $ini 'RenderPresetForAll' '11' -Secao 'DLSS'
        Write-Passo "OptiScaler 0.9.5 como version.dll + DLSS 310.9.16 com preset K (transformer)"
        return
    }
    # FSR 4: o loader do FFX SDK 2.4 substitui o amd_fidelityfx_dx12.dll do jogo (FSR 3.1, SDK 1.1)
    $ffx = Join-Path $Jogo 'amd_fidelityfx_dx12.dll'
    New-Item -ItemType Directory -Force $backupOpti | Out-Null
    Copy-Item $ffx $backupOpti
    Get-Sha $ffx | Set-Content "$backupOpti\amd_fidelityfx_dx12.dll.sha256" -Encoding ascii
    Copy-Item "$opti\amd_fidelityfx_dx12.dll" $ffx -Force
    Copy-Item $up (Join-Path $Jogo 'amd_fidelityfx_upscaler_dx12.dll') -Force
    Set-IniChave $ini 'Dx12Upscaler' 'fsr31'          # entrada FSR 3.1 do jogo -> FSR 4
    Set-IniChave $ini 'Fsr4Update' 'true'
    Set-IniChave $ini 'Fsr4DoNotLoadAmdxc64' 'false'  # o FSR 4 usa a extensao DX12 do driver AMD (amdxc64.dll)
    if ($modo -eq 'fsr4') { Write-Passo "OptiScaler 0.9.5 como version.dll + FSR 4 oficial da AMD" }
    else { Write-Passo "OptiScaler 0.9.5 como version.dll + FSR 4.1.2 '$Fsr4' (cyboman $Placa)" }
}

$proxy = Join-Path $Jogo 'd3d12.dll'
if ((Test-Path $proxy) -and -not (Test-Contem $proxy 'TlouFixVersion')) { throw "Ja existe outro d3d12.dll em $Jogo (outro mod?). Remova-o antes." }

if ($Remover) {
    Write-Host "Removendo The Fix Of Us..."
    Restore-Originais
    Remove-Upscaler
    Remove-SobrasVulkan
    Remove-Item $proxy, "$Jogo\tlou-fix.ini" -ErrorAction SilentlyContinue
    if ((Test-Path $pastaMod) -and -not (Get-ChildItem $pastaMod)) { Remove-Item $pastaMod }
    Write-Host "Pronto: jogo original. (tlou-fix.log mantido para consulta)"
    return
}

Write-Host "Instalando The Fix Of Us (shadcomp: $(-not $SemShadcomp), upscaler: $Upscaler)..."
if (-not (Test-Path "$mod\bin\d3d12.dll")) { throw "Compile primeiro: .\mod\build.ps1" }
if (-not $SemShadcomp -and -not (Test-Path "$shad\Windows\tlou-i.exe")) { throw "faltando: $shad\Windows\tlou-i.exe (pasta de terceiros)" }

# 1. proxy + ini
Copy-Item "$mod\bin\d3d12.dll" $proxy -Force
$ini = Join-Path $Jogo 'tlou-fix.ini'
# ini ausente ou da 0.2.x (com [backend]/[ambiente] do Vulkan): usa o novo
if (-not (Test-Path $ini) -or (Select-String -LiteralPath $ini -Pattern '^\[(backend|ambiente)\]' -Quiet)) { Copy-Item "$mod\tlou-fix.ini" $ini -Force }
Write-Passo "proxy d3d12.dll ($((Get-Item $proxy).Length) bytes) + tlou-fix.ini"
Remove-SobrasVulkan

# 2. shadcomp (exe com DirectStorage + shaders por ato, Oodle, DXC, manifesto falso)
if ($SemShadcomp) {
    Restore-Originais
} else {
    Save-Backup
    foreach ($nome in $shadArquivos.Keys) { Copy-Item (Join-Path $shad $shadArquivos[$nome]) (Join-Path $Jogo $nome) -Force }
    Write-Passo "arquivos do shadcomp 1.9.2 aplicados ($($shadArquivos.Count))"
    # o shadcomp precisa do cache de PSO zerado para compilar por ato
    if ((Test-Path "$Jogo\psolibs") -and -not (Test-Path "$backup\psolibs")) {
        Move-Item "$Jogo\psolibs" "$backup\psolibs"
        Write-Passo "cache de shaders (psolibs) movido para o backup: sera recompilado por ato"
    }
}

# 3. upscaler
if ($Upscaler -ne 'manter') { Install-Upscaler $Upscaler }
Write-Host "Pronto. Log do mod: $Jogo\tlou-fix.log"
