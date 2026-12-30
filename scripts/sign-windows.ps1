# Assinatura Authenticode dos binários do Arestrix (Windows).
#
# Requer um certificado de assinatura de código. Nenhum segredo é gravado no repositório:
# use ARESTRIX_SIGN_PFX + ARESTRIX_SIGN_PFX_PASSWORD ou ARESTRIX_SIGN_THUMBPRINT.
#
# Opções para open source: SignPath Foundation oferece assinatura gratuita para projetos
# qualificados (publisher = SignPath Foundation); Certum Open Source é uma opção paga de
# baixo custo. Certificado autoassinado é gratuito, mas não é confiável pelo Windows em
# outras máquinas. Para distribuição comercial, use OV/EV ou Azure Trusted Signing.
#
# Exemplos:
#   $env:ARESTRIX_SIGN_PFX = "C:\secrets\arestrix.pfx"
#   $env:ARESTRIX_SIGN_PFX_PASSWORD = "..."
#   pwsh scripts/sign-windows.ps1
#
#   $env:ARESTRIX_SIGN_THUMBPRINT = "AB12..."
#   pwsh scripts/sign-windows.ps1 -RuntimePath "$env:LOCALAPPDATA\Arestrix\runtime"
#
# Observação: o manifesto do llama.cpp verifica o SHA-256 do arquivo compactado baixado.
# Assinar o llama-server.exe extraído é opcional e não altera essa verificação.

param(
    [string[]]$Path = @(
        "build\arestrix.exe",
        "build\arestrix-cli.exe",
        "build\arestrix-gateway.exe",
        "build\arestrix-memory.exe",
        "build\arestrix-mcp-biblioteca.exe"
    ),
    [string]$RuntimePath = "",
    [string]$PfxPath = $env:ARESTRIX_SIGN_PFX,
    [string]$PfxPassword = $env:ARESTRIX_SIGN_PFX_PASSWORD,
    [string]$Thumbprint = $env:ARESTRIX_SIGN_THUMBPRINT,
    [string]$CertStore = $(if ($env:ARESTRIX_SIGN_CERT_STORE) { $env:ARESTRIX_SIGN_CERT_STORE } else { "My" }),
    [switch]$MachineStore = ($env:ARESTRIX_SIGN_MACHINE_STORE -in @("1", "true", "TRUE", "ON", "on")),
    [string]$TimestampUrl = $(if ($null -ne $env:ARESTRIX_SIGN_TIMESTAMP_URL) { $env:ARESTRIX_SIGN_TIMESTAMP_URL } else { "http://timestamp.digicert.com" }),
    [switch]$SkipVerify = ($env:ARESTRIX_SIGN_VERIFY -in @("0", "false", "FALSE", "OFF", "off"))
)

$ErrorActionPreference = "Stop"

function Find-SignTool {
    $command = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }

    $kits = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin" -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending
    foreach ($kit in $kits) {
        $candidate = Join-Path $kit.FullName "x64\signtool.exe"
        if (Test-Path $candidate) { return $candidate }
    }

    throw "signtool.exe não encontrado. Instale o Windows SDK (Signing Tools)."
}

$signTool = Find-SignTool
$files = @()
foreach ($item in $Path) {
    if (Test-Path $item) {
        $files += (Resolve-Path $item).Path
    } else {
        Write-Warning "Ignorando arquivo inexistente: $item"
    }
}

if ($RuntimePath) {
    if (Test-Path $RuntimePath) {
        $files += Get-ChildItem $RuntimePath -Recurse -File -Include "llama-server.exe", "*.dll" |
            Select-Object -ExpandProperty FullName
    } else {
        Write-Warning "RuntimePath inexistente: $RuntimePath"
    }
}

if ($files.Count -eq 0) { throw "Nenhum arquivo para assinar." }

if ($Thumbprint) {
    $certArgs = @("/sha1", $Thumbprint, "/s", $CertStore)
    if ($MachineStore) { $certArgs += "/sm" }
} elseif ($PfxPath) {
    if (-not (Test-Path $PfxPath)) { throw "PFX não encontrado: $PfxPath" }
    $certArgs = @("/f", (Resolve-Path $PfxPath).Path)
    if ($PfxPassword) { $certArgs += @("/p", $PfxPassword) }
} else {
    throw "Defina ARESTRIX_SIGN_PFX/ARESTRIX_SIGN_PFX_PASSWORD ou ARESTRIX_SIGN_THUMBPRINT."
}

$timestampArgs = @()
if ($TimestampUrl -and ($TimestampUrl.Trim().ToUpperInvariant() -ne "NONE")) {
    $timestampArgs = @("/tr", $TimestampUrl.Trim(), "/td", "SHA256")
}

foreach ($file in $files) {
    Write-Host "Assinando $file"
    & $signTool sign /fd SHA256 @timestampArgs @certArgs $file
    if ($LASTEXITCODE -ne 0) { throw "Falha ao assinar $file (código $LASTEXITCODE)." }
    if (-not $SkipVerify) {
        & $signTool verify /pa /v $file
        if ($LASTEXITCODE -ne 0) { throw "Falha ao verificar a assinatura de $file." }
    }
}

Write-Host "Assinatura concluída: $($files.Count) arquivo(s)."
