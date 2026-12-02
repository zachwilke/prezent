# Prezent Windows Release Builder & Signed MSIX Packager
# Usage: pwsh ./packaging/windows/package_msix.ps1 -Version 0.5.0
param(
    [string]$Version = "0.5.0",
    [string]$CertPfxPath = $env:WIN_CODESIGN_PFX,
    [string]$CertPassword = $env:WIN_CODESIGN_PASSWORD
)

$ErrorActionPreference = "Stop"
$RootDir = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$BuildDir = Join-Path $RootDir "build-release"
$DistDir = Join-Path $RootDir "dist\windows"

Write-Host "==> Building prezent_core.dll & prezent_engine.dll (Release x64)..."
cmake -S $RootDir -B $BuildDir -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build $BuildDir --config Release --parallel

Write-Host "==> Publishing Prezent WinUI 3 Operator App (net10.0-windows10.0.22621.0)..."
dotnet publish (Join-Path $RootDir "apps\windows\Prezent.App\Prezent.App.csproj") `
    -c Release -r win-x64 --self-contained true -o $DistDir

Copy-Item (Join-Path $BuildDir "core\Release\prezent_core.dll") $DistDir -Force
Copy-Item (Join-Path $BuildDir "engine\Release\prezent_engine.dll") $DistDir -Force

if ($CertPfxPath -and (Test-Path $CertPfxPath)) {
    Write-Host "==> Authenticode signing Prezent binaries..."
    signtool sign /fd SHA256 /f $CertPfxPath /p $CertPassword /tr http://timestamp.digicert.com /td SHA256 `
        (Join-Path $DistDir "Prezent.App.exe") `
        (Join-Path $DistDir "prezent_core.dll") `
        (Join-Path $DistDir "prezent_engine.dll")
}

Write-Host "==> Release artifacts staged in: $DistDir"
