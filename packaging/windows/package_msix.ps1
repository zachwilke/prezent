# Prezent Windows Release Builder & MSIX Packager
# Usage: pwsh ./packaging/windows/package_msix.ps1 -Version 0.5.0
# Produces the unpackaged app in dist\windows and an .msix in dist\windows-msix. Every step either
# succeeds or throws: the script never ends normally without a package it has opened and checked.
# The .msix is signed only when a certificate (.pfx) is given; Windows refuses to install an unsigned one.
param(
    [string]$Version = "0.5.0",
    [string]$CertPfxPath = $env:WIN_CODESIGN_PFX,
    [string]$CertPassword = $env:WIN_CODESIGN_PASSWORD
)

$ErrorActionPreference = "Stop"
$RootDir = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$BuildDir = Join-Path $RootDir "build-release"
$DistDir = Join-Path $RootDir "dist\windows"

# The core needs sqlite3, harfbuzz and freetype from vcpkg. The vcpkg toolchain also places their runtime
# DLLs next to prezent_core.dll, which is where the app project picks them up.
$VcpkgRoot = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { $env:VCPKG_INSTALLATION_ROOT }
$Toolchain = if ($VcpkgRoot) { Join-Path $VcpkgRoot "scripts\buildsystems\vcpkg.cmake" } else { "" }
if (-not $Toolchain -or -not (Test-Path $Toolchain)) {
    throw "vcpkg not found. Set VCPKG_ROOT to a vcpkg checkout with sqlite3, harfbuzz and freetype installed for x64-windows."
}

Write-Host "==> Building prezent_core.dll & prezent_engine.dll (Release x64)..."
cmake -S $RootDir -B $BuildDir -A x64 -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$Toolchain"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }
cmake --build $BuildDir --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Native build failed." }

# The app project copies the native libraries (and fails if they are missing) from PrezentNativeBuildDir.
Write-Host "==> Publishing Prezent WinUI 3 Operator App (net10.0-windows10.0.19041.0)..."
dotnet publish (Join-Path $RootDir "apps\windows\Prezent.App\Prezent.App.csproj") `
    -c Release -r win-x64 -p:Platform=x64 --self-contained true -o $DistDir "-p:PrezentNativeBuildDir=$BuildDir/"
if ($LASTEXITCODE -ne 0) { throw "dotnet publish failed." }

foreach ($dll in "prezent_core.dll", "prezent_engine.dll", "sqlite3.dll") {
    if (-not (Test-Path (Join-Path $DistDir $dll))) { throw "$dll is missing from $DistDir." }
}

# Deploy MSVC C++ runtime DLLs alongside the unpackaged build so portable installs run on clean PCs
# without the VC++ 2015-2022 Redistributable preinstalled (MSIX declares Microsoft.VCLibs.140.00.UWPDesktop).
$VcRedistDirs = @()
if ($env:VCToolsRedistDir) {
    $VcRedistDirs += Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.CRT"
    $VcRedistDirs += Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC142.CRT"
}
$VcRedistDirs += Join-Path $env:SystemRoot "System32"
foreach ($crtDll in "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll") {
    $destPath = Join-Path $DistDir $crtDll
    if (Test-Path $destPath) { continue }
    $srcPath = $VcRedistDirs | ForEach-Object { Join-Path $_ $crtDll } | Where-Object { Test-Path $_ } | Select-Object -First 1
    if ($srcPath) { Copy-Item $srcPath $destPath -Force }
}

# A certificate that was asked for but cannot be found must not silently turn into an unsigned release.
if ($CertPfxPath -and -not (Test-Path $CertPfxPath)) { throw "Signing certificate not found: $CertPfxPath" }

function Invoke-SignTool([string[]]$Files) {
    $tool = (Get-Command signtool.exe -ErrorAction SilentlyContinue).Source
    if (-not $tool) {
        # The app's own build tools package (restored by the publish above) carries signtool.
        $tool = Get-ChildItem (Join-Path $HOME ".nuget\packages\microsoft.windows.sdk.buildtools") `
            -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\' } | Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $tool) { throw "signtool.exe not found (not on PATH, not in the Windows SDK build tools package)." }
    $signArgs = @("sign", "/fd", "SHA256", "/f", $CertPfxPath)
    if ($CertPassword) { $signArgs += @("/p", $CertPassword) }
    $signArgs += @("/tr", "http://timestamp.digicert.com", "/td", "SHA256")
    & $tool @signArgs @Files
    if ($LASTEXITCODE -ne 0) { throw "signtool failed (exit code $LASTEXITCODE) for: $($Files -join ', ')" }
}

if ($CertPfxPath) {
    Write-Host "==> Authenticode signing Prezent binaries..."
    Invoke-SignTool @(
        (Join-Path $DistDir "Prezent.App.exe"),
        (Join-Path $DistDir "prezent_core.dll"),
        (Join-Path $DistDir "prezent_engine.dll"))
}

Write-Host "==> Unpackaged release staged in: $DistDir"

# ---- MSIX -------------------------------------------------------------------------------------------
# From here on a failure means: the unpackaged build above is complete, but there is no MSIX.
$NoMsix = "No MSIX was produced (the unpackaged build in $DistDir is complete)."

if ($Version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') { throw "$NoMsix -Version must be a.b.c or a.b.c.d, got '$Version'." }
$MsixVersion = if ($Version.Split('.').Count -eq 3) { "$Version.0" } else { $Version }

# A package can only be signed by a certificate whose subject equals the manifest's Publisher.
$Publisher = "CN=Prezent"
if ($CertPfxPath) {
    $Publisher = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new(
        (Resolve-Path $CertPfxPath).Path, $CertPassword).Subject
}

$MsixWorkDir = Join-Path $BuildDir "msix"
$MsixDir = Join-Path $RootDir "dist\windows-msix"
# Start empty so an older package can never be mistaken for this run's output.
if (Test-Path $MsixDir) { Remove-Item $MsixDir -Recurse -Force }
New-Item -ItemType Directory -Force $MsixWorkDir, $MsixDir | Out-Null

$Manifest = [xml](Get-Content (Join-Path $PSScriptRoot "Package.appxmanifest") -Raw)
$Manifest.Package.Identity.SetAttribute("Version", $MsixVersion)
$Manifest.Package.Identity.SetAttribute("Publisher", $Publisher)
$StampedManifest = Join-Path $MsixWorkDir "Package.appxmanifest"
$Manifest.Save($StampedManifest)

Write-Host "==> Building MSIX $MsixVersion (publisher '$Publisher')..."
# Forward slashes end the folder properties: a trailing backslash before a closing quote is mangled.
dotnet build (Join-Path $RootDir "apps\windows\Prezent.App\Prezent.App.csproj") `
    -c Release -r win-x64 -p:Platform=x64 --self-contained true --no-incremental `
    "-p:PrezentNativeBuildDir=$BuildDir/" -p:WindowsPackageType=MSIX "-p:PrezentAppxManifest=$StampedManifest" `
    -p:GenerateAppxPackageOnBuild=true -p:AppxBundle=Never -p:UapAppxPackageBuildMode=SideloadOnly `
    -p:AppxPackageSigningEnabled=false "-p:AppxPackageDir=$MsixDir/"
if ($LASTEXITCODE -ne 0) { throw "$NoMsix The MSIX build failed (exit code $LASTEXITCODE)." }

$Msix = Get-ChildItem $MsixDir -Recurse -Filter *.msix | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $Msix) { throw "$NoMsix The build succeeded but left no .msix under $MsixDir." }

# Open the package and check what the app cannot start without: a package missing the native
# libraries installs fine and then fails on its first native call.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$Zip = [System.IO.Compression.ZipFile]::OpenRead($Msix.FullName)
try { $Entries = @($Zip.Entries | ForEach-Object { [uri]::UnescapeDataString($_.FullName).Replace('\', '/') }) }
finally { $Zip.Dispose() }

$Required = @("AppxManifest.xml", "resources.pri", "Prezent.App.exe", "prezent_engine.dll",
    "Assets/StoreLogo.png", "Assets/Square150x150Logo.png", "Assets/Square44x44Logo.png", "Assets/SplashScreen.png")
# prezent_core.dll and every vcpkg runtime DLL deployed next to it (sqlite3, harfbuzz, freetype, ...).
$Required += @(Get-ChildItem (Join-Path $BuildDir "core\Release") -Filter *.dll | ForEach-Object { $_.Name })
$Missing = @($Required | Where-Object { $Entries -notcontains $_ })
if ($Missing.Count -gt 0) {
    throw "$NoMsix $($Msix.FullName) is incomplete and must not be shipped; missing: $($Missing -join ', ')"
}

if ($CertPfxPath) {
    Write-Host "==> Signing $($Msix.Name)..."
    Invoke-SignTool @($Msix.FullName)
    Write-Host "==> Signed MSIX: $($Msix.FullName)"
} else {
    Write-Host "==> MSIX: $($Msix.FullName)"
    Write-Warning "The MSIX is NOT signed, so Windows will not install it. Pass -CertPfxPath (or set WIN_CODESIGN_PFX) to sign it."
}
