# Prezent Windows Release Builder, Authoritative Code Signer & MSIX Packager
#
# Usage:
#   # Recommended — Microsoft Azure Artifact Signing (instant SmartScreen & Defender trust):
#   pwsh ./packaging/windows/package_msix.ps1 -Version 1.6.0 `
#       -AzureSigningEndpoint "https://eus.codesigning.azure.net/" `
#       -AzureSigningAccount "pinefall-signing" `
#       -AzureCertProfile "pinefall-public-trust" -RequireSigning
#
#   # Fallback — Authenticode PFX certificate:
#   pwsh ./packaging/windows/package_msix.ps1 -Version 1.6.0 -CertPfxPath cert.pfx -CertPassword ... -RequireSigning
#
# Produces:
#   dist\windows\                       Self-contained portable release (every Prezent/vcpkg PE signed)
#   dist\windows-msix\*.msix            Signed MSIX package (matching exact X.509 certificate Publisher)
#   dist\windows-msix\publisher.txt     Exact X.509 Publisher Subject used in AppxManifest (for .appinstaller)
param(
    [string]$Version = "1.6.0",
    [string]$AzureSigningEndpoint = $env:AZURE_SIGNING_ENDPOINT,
    [string]$AzureSigningAccount = $env:AZURE_SIGNING_ACCOUNT,
    [string]$AzureCertProfile = $env:AZURE_CERT_PROFILE,
    [string]$AzureDlibPath = $env:AZURE_CODE_SIGNING_DLIB,
    [string]$CertPfxPath = $env:WIN_CODESIGN_PFX,
    [string]$CertPassword = $env:WIN_CODESIGN_PASSWORD,
    [string]$PublisherDisplayName = $(if ($env:WIN_PUBLISHER_DISPLAY_NAME) { $env:WIN_PUBLISHER_DISPLAY_NAME } else { "Pinefall Studios LLC" }),
    [switch]$RequireSigning
)

$ErrorActionPreference = "Stop"
if ($env:PREZENT_REQUIRE_SIGNING -eq "1") { $RequireSigning = $true }

$RootDir = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$BuildDir = Join-Path $RootDir "build-release"
$DistDir = Join-Path $RootDir "dist\windows"

# Determine signing mode: Azure Artifact Signing (preferred) > PFX > Unsigned (dev only).
$UseAzureSigning = (-not [string]::IsNullOrWhiteSpace($AzureSigningEndpoint)) `
    -and (-not [string]::IsNullOrWhiteSpace($AzureSigningAccount)) `
    -and (-not [string]::IsNullOrWhiteSpace($AzureCertProfile))
$UsePfxSigning = (-not $UseAzureSigning) -and (-not [string]::IsNullOrWhiteSpace($CertPfxPath))

if ($RequireSigning -and -not $UseAzureSigning -and -not $UsePfxSigning) {
    throw "PREZENT_REQUIRE_SIGNING / -RequireSigning is set, but neither Azure Artifact Signing (AZURE_SIGNING_ENDPOINT, AZURE_SIGNING_ACCOUNT, AZURE_CERT_PROFILE) nor a PFX certificate (WIN_CODESIGN_PFX) is configured."
}
if ($UsePfxSigning -and -not (Test-Path $CertPfxPath)) {
    throw "Signing certificate not found: $CertPfxPath"
}

# The core needs sqlite3[fts5], harfbuzz and freetype from vcpkg. The vcpkg toolchain also places their runtime
# DLLs next to prezent_core.dll, which is where the app project picks them up.
$VcpkgRoot = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { $env:VCPKG_INSTALLATION_ROOT }
$Toolchain = if ($VcpkgRoot) { Join-Path $VcpkgRoot "scripts\buildsystems\vcpkg.cmake" } else { "" }
if (-not $Toolchain -or -not (Test-Path $Toolchain)) {
    throw "vcpkg not found. Set VCPKG_ROOT to a vcpkg checkout with sqlite3[fts5], harfbuzz and freetype installed for x64-windows."
}

if ($Version -notmatch '^\d+\.\d+\.\d+(\.\d+)?$') {
    throw "-Version must be a.b.c or a.b.c.d, got '$Version'."
}
$MsixVersion = if ($Version.Split('.').Count -eq 3) { "$Version.0" } else { $Version }

Write-Host "==> Building prezent_core.dll & prezent_engine.dll (Release x64)..."
cmake -S $RootDir -B $BuildDir -A x64 -DCMAKE_BUILD_TYPE=Release -DPREZENT_BUILD_TESTS=OFF "-DCMAKE_TOOLCHAIN_FILE=$Toolchain"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }
cmake --build $BuildDir --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Native build failed." }

# ---- Signing Tooling Setup --------------------------------------------------------------------------
$script:SignToolPath = $null
$script:AzureDlibResolved = $null
$script:AzureMetadataJson = $null

function Resolve-SignTool {
    if ($script:SignToolPath -and (Test-Path $script:SignToolPath)) { return $script:SignToolPath }
    $tool = (Get-Command signtool.exe -ErrorAction SilentlyContinue).Source
    if (-not $tool) {
        $tool = Get-ChildItem (Join-Path $HOME ".nuget\packages\microsoft.windows.sdk.buildtools") `
            -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\' } |
            Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $tool) {
        $kitsRoot = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"
        if (Test-Path $kitsRoot) {
            $tool = Get-ChildItem $kitsRoot -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match '\\x64\\' } |
                Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
        }
    }
    if (-not $tool) { throw "signtool.exe not found (not on PATH, not in NuGet Windows SDK BuildTools, not in Windows Kits)." }
    $script:SignToolPath = $tool
    return $tool
}

function Initialize-AzureArtifactSigning {
    if ($script:AzureDlibResolved -and $script:AzureMetadataJson) { return }

    # Clear empty Azure env vars (e.g. unset GitHub Actions secrets) so DefaultAzureCredential
    # cleanly falls through to OIDC / AzureCliCredential without tripping on blank secrets.
    foreach ($v in @("AZURE_CLIENT_SECRET", "AZURE_CLIENT_ID", "AZURE_TENANT_ID")) {
        $val = [Environment]::GetEnvironmentVariable($v)
        if ($null -ne $val -and [string]::IsNullOrWhiteSpace($val)) {
            Remove-Item "Env:$v" -ErrorAction SilentlyContinue
        }
    }

    # Stage in a short, space-free folder (Azure.CodeSigning.Dlib.dll is sensitive to spaces/long paths).
    $stageDir = if ($env:RUNNER_TEMP) { Join-Path $env:RUNNER_TEMP "azsign" } else { Join-Path $BuildDir "azsign" }
    New-Item -ItemType Directory -Force $stageDir | Out-Null

    if ($AzureDlibPath -and (Test-Path $AzureDlibPath)) {
        $script:AzureDlibResolved = (Resolve-Path $AzureDlibPath).Path
    } else {
        # Acquire Microsoft.ArtifactSigning.Client (fallback to legacy Microsoft.Trusted.Signing.Client) via NuGet/dotnet.
        $nuget = (Get-Command nuget.exe -ErrorAction SilentlyContinue).Source
        foreach ($pkg in @("Microsoft.ArtifactSigning.Client", "Microsoft.Trusted.Signing.Client")) {
            $found = Get-ChildItem $stageDir -Recurse -Filter "Azure.CodeSigning.Dlib.dll" -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match '\\x64\\' } | Select-Object -First 1 -ExpandProperty FullName
            if ($found) { $script:AzureDlibResolved = $found; break }

            if ($nuget) {
                Write-Host "==> Installing $pkg via nuget..."
                & $nuget install $pkg -OutputDirectory $stageDir -ExcludeVersion -NonInteractive | Out-Null
            } else {
                Write-Host "==> Restoring $pkg via dotnet..."
                $probeProj = Join-Path $stageDir "probe.csproj"
                @"
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net8.0</TargetFramework></PropertyGroup>
  <ItemGroup><PackageReference Include="$pkg" Version="*" /></ItemGroup>
</Project>
"@ | Set-Content -Path $probeProj -Encoding utf8
                dotnet restore $probeProj --packages (Join-Path $stageDir "pkgs") | Out-Null
            }
            $found = Get-ChildItem $stageDir -Recurse -Filter "Azure.CodeSigning.Dlib.dll" -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match '\\x64\\' } | Select-Object -First 1 -ExpandProperty FullName
            if ($found) { $script:AzureDlibResolved = $found; break }
        }
    }

    if (-not $script:AzureDlibResolved -or -not (Test-Path $script:AzureDlibResolved)) {
        throw "Could not locate Azure.CodeSigning.Dlib.dll. Install Microsoft.ArtifactSigning.Client or set AZURE_CODE_SIGNING_DLIB."
    }

    $metaPath = Join-Path $stageDir "metadata.json"
    $metaObj = [ordered]@{
        Endpoint               = $AzureSigningEndpoint.Trim()
        CodeSigningAccountName = $AzureSigningAccount.Trim()
        CertificateProfileName = $AzureCertProfile.Trim()
    }
    ($metaObj | ConvertTo-Json -Depth 3) | Set-Content -Path $metaPath -Encoding utf8
    $script:AzureMetadataJson = $metaPath
    Write-Host "==> Azure Artifact Signing ready: $($script:AzureDlibResolved) ($AzureSigningAccount / $AzureCertProfile)"
}

function Invoke-SignTool([string[]]$Files, [switch]$IsMsix) {
    $validFiles = @($Files | Where-Object { $_ -and (Test-Path $_) })
    if ($validFiles.Count -eq 0) { return }

    $tool = Resolve-SignTool
    $batchSize = 12
    for ($i = 0; $i -lt $validFiles.Count; $i += $batchSize) {
        $end = [Math]::Min($i + $batchSize - 1, $validFiles.Count - 1)
        $batch = @($validFiles[$i..$end])

        if ($UseAzureSigning) {
            Initialize-AzureArtifactSigning
            $signArgs = @("sign", "/v", "/fd", "SHA256")
            if (-not $IsMsix) {
                $signArgs += @("/d", "Prezent", "/du", "https://github.com/zachwilke/prezent")
            }
            $signArgs += @(
                "/tr", "http://timestamp.acs.microsoft.com",
                "/td", "SHA256",
                "/dlib", $script:AzureDlibResolved,
                "/dmdf", $script:AzureMetadataJson
            )
            & $tool @signArgs @batch
            if ($LASTEXITCODE -ne 0) {
                throw "Azure Artifact Signing failed (exit code $LASTEXITCODE) for: $($batch -join ', ')"
            }
        } elseif ($UsePfxSigning) {
            $signedOk = $false
            foreach ($tsa in @("http://timestamp.digicert.com", "http://timestamp.sectigo.com")) {
                $signArgs = @("sign", "/fd", "SHA256", "/f", $CertPfxPath)
                if ($CertPassword) { $signArgs += @("/p", $CertPassword) }
                if (-not $IsMsix) {
                    $signArgs += @("/d", "Prezent", "/du", "https://github.com/zachwilke/prezent")
                }
                $signArgs += @("/tr", $tsa, "/td", "SHA256")
                & $tool @signArgs @batch
                if ($LASTEXITCODE -eq 0) { $signedOk = $true; break }
                Write-Warning "Timestamp server $tsa failed; retrying fallback TSA..."
            }
            if (-not $signedOk) {
                throw "signtool PFX signing failed for: $($batch -join ', ')"
            }
        }
    }
}

function Get-UnsignedShippedPeFiles([string]$Directory) {
    # Sign every Prezent & vcpkg-built binary (.exe/.dll) while leaving Microsoft-signed runtime
    # assemblies (WindowsAppSDK, WinRT, .NET runtime, VC++ CRT) untouched with their Microsoft signatures.
    $targets = New-Object System.Collections.Generic.List[string]
    Get-ChildItem $Directory -File | Where-Object { $_.Extension -in ".exe", ".dll" } | ForEach-Object {
        $sig = Get-AuthenticodeSignature -FilePath $_.FullName
        $subj = if ($sig.SignerCertificate) { $sig.SignerCertificate.Subject } else { "" }
        $isTrustedMicrosoft = ($sig.Status -eq "Valid") -and ($subj -match "O=Microsoft Corporation|CN=Microsoft ")
        if (-not $isTrustedMicrosoft) {
            $targets.Add($_.FullName)
        }
    }
    return @($targets)
}

function Assert-SignedAndTimestamped([string[]]$Files, [switch]$IsMsix) {
    $tool = Resolve-SignTool
    foreach ($file in $Files) {
        if (-not (Test-Path $file)) { throw "Expected signed artifact missing: $file" }
        $sig = Get-AuthenticodeSignature -FilePath $file
        if ($sig.Status -ne "Valid") {
            throw "Authenticode signature verification FAILED for $file (Status=$($sig.Status), Message=$($sig.StatusMessage))"
        }
        if ($null -eq $sig.TimeStamperCertificate) {
            throw "RFC 3161 countersignature timestamp is MISSING on $file — signatures would expire when the signing cert rotates!"
        }
        if (-not $IsMsix) {
            & $tool verify /pa /q $file
            if ($LASTEXITCODE -ne 0) {
                throw "signtool verify /pa FAILED for $file (exit code $LASTEXITCODE)"
            }
        }
    }
}

# ---- Step 1: Sign Native Core, Engine & vcpkg DLLs BEFORE dotnet publish / MSIX ---------------------
# Signing in build-release ensures BOTH the portable build AND the MSIX payload embed Authenticode-signed
# C++ / vcpkg native DLLs with zero unsigned third-party DLLs inside the package.
if ($UseAzureSigning -or $UsePfxSigning) {
    Write-Host "==> Authenticode signing native C++ core, engine & vcpkg runtime DLLs..."
    $nativeDlls = @()
    $nativeDlls += Get-UnsignedShippedPeFiles (Join-Path $BuildDir "core\Release")
    $nativeDlls += Get-UnsignedShippedPeFiles (Join-Path $BuildDir "engine\Release")
    if ($nativeDlls.Count -gt 0) {
        Invoke-SignTool $nativeDlls
        Assert-SignedAndTimestamped @(
            (Join-Path $BuildDir "core\Release\prezent_core.dll"),
            (Join-Path $BuildDir "engine\Release\prezent_engine.dll")
        )
    }
}

# ---- Step 2: Publish Self-Contained Unpackaged WinUI 3 App ------------------------------------------
Write-Host "==> Publishing Prezent WinUI 3 Operator App v$Version (net10.0-windows10.0.19041.0)..."
dotnet publish (Join-Path $RootDir "apps\windows\Prezent.App\Prezent.App.csproj") `
    -c Release -r win-x64 -p:Platform=x64 --self-contained true -o $DistDir `
    "-p:Version=$Version" "-p:PrezentNativeBuildDir=$BuildDir/"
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

# ---- Step 3: Sign EVERY remaining unsigned PE in dist\windows & extract exact Publisher DN ----------
$Publisher = "CN=Prezent"
if ($UseAzureSigning -or $UsePfxSigning) {
    Write-Host "==> Authenticode signing Prezent.App.exe, managed assemblies & remaining unsigned PE binaries..."
    $distUnsigned = Get-UnsignedShippedPeFiles $DistDir
    if ($distUnsigned.Count -gt 0) {
        Invoke-SignTool $distUnsigned
    }
    Assert-SignedAndTimestamped @(
        (Join-Path $DistDir "Prezent.App.exe"),
        (Join-Path $DistDir "Prezent.App.dll"),
        (Join-Path $DistDir "Prezent.CoreInterop.dll"),
        (Join-Path $DistDir "prezent_core.dll"),
        (Join-Path $DistDir "prezent_engine.dll"),
        (Join-Path $DistDir "sqlite3.dll")
    )

    # Read the exact X.509 Subject issued by Azure Artifact Signing (or the PFX) so the MSIX
    # Identity/@Publisher matches byte-for-byte with zero risk of 0x8007000B mismatch errors!
    $appSig = Get-AuthenticodeSignature -FilePath (Join-Path $DistDir "Prezent.App.exe")
    $Publisher = $appSig.SignerCertificate.Subject
    if ($Publisher -match '(?:^|,\s*)O=([^,]+)') {
        $PublisherDisplayName = $Matches[1].Trim('"')
    } elseif ($Publisher -match '(?:^|,\s*)CN=([^,]+)') {
        $PublisherDisplayName = $Matches[1].Trim('"')
    }
    Write-Host "==> Verified Publisher Subject: $Publisher (DisplayName: $PublisherDisplayName)"
}

Write-Host "==> Unpackaged release staged in: $DistDir"

# ---- Step 4: Build & Sign MSIX Package --------------------------------------------------------------
$NoMsix = "No MSIX was produced (the unpackaged build in $DistDir is complete)."

$MsixWorkDir = Join-Path $BuildDir "msix"
$MsixDir = Join-Path $RootDir "dist\windows-msix"
if (Test-Path $MsixDir) { Remove-Item $MsixDir -Recurse -Force }
New-Item -ItemType Directory -Force $MsixWorkDir, $MsixDir | Out-Null

$Manifest = [xml](Get-Content (Join-Path $PSScriptRoot "Package.appxmanifest") -Raw)
$Manifest.Package.Identity.SetAttribute("Version", $MsixVersion)
$Manifest.Package.Identity.SetAttribute("Publisher", $Publisher)
if ($Manifest.Package.Properties -and $Manifest.Package.Properties.PublisherDisplayName) {
    $Manifest.Package.Properties.PublisherDisplayName = $PublisherDisplayName
}
$StampedManifest = Join-Path $MsixWorkDir "Package.appxmanifest"
$Manifest.Save($StampedManifest)

Write-Host "==> Building MSIX $MsixVersion (publisher '$Publisher')..."
dotnet build (Join-Path $RootDir "apps\windows\Prezent.App\Prezent.App.csproj") `
    -c Release -r win-x64 -p:Platform=x64 --self-contained true --no-incremental `
    "-p:Version=$Version" "-p:PrezentNativeBuildDir=$BuildDir/" `
    -p:WindowsPackageType=MSIX "-p:PrezentAppxManifest=$StampedManifest" `
    -p:GenerateAppxPackageOnBuild=true -p:AppxBundle=Never -p:UapAppxPackageBuildMode=SideloadOnly `
    -p:AppxPackageSigningEnabled=false "-p:AppxPackageDir=$MsixDir/"
if ($LASTEXITCODE -ne 0) { throw "$NoMsix The MSIX build failed (exit code $LASTEXITCODE)." }

$Msix = Get-ChildItem $MsixDir -Recurse -Filter *.msix | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $Msix) { throw "$NoMsix The build succeeded but left no .msix under $MsixDir." }

# Open the package and verify every required native library & asset is packed inside.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$Zip = [System.IO.Compression.ZipFile]::OpenRead($Msix.FullName)
try { $Entries = @($Zip.Entries | ForEach-Object { [uri]::UnescapeDataString($_.FullName).Replace('\', '/') }) }
finally { $Zip.Dispose() }

$Required = @("AppxManifest.xml", "resources.pri", "Prezent.App.exe", "prezent_engine.dll",
    "Assets/StoreLogo.png", "Assets/Square150x150Logo.png", "Assets/Square44x44Logo.png", "Assets/SplashScreen.png")
$Required += @(Get-ChildItem (Join-Path $BuildDir "core\Release") -Filter *.dll | ForEach-Object { $_.Name })
$Missing = @($Required | Where-Object { $Entries -notcontains $_ })
if ($Missing.Count -gt 0) {
    throw "$NoMsix $($Msix.FullName) is incomplete and must not be shipped; missing: $($Missing -join ', ')"
}

# Persist exact Publisher DN for generate_appinstaller.py.
Set-Content -Path (Join-Path $MsixDir "publisher.txt") -Value $Publisher -Encoding utf8 -NoNewline

if ($UseAzureSigning -or $UsePfxSigning) {
    Write-Host "==> Signing $($Msix.Name)..."
    Invoke-SignTool @($Msix.FullName) -IsMsix
    Assert-SignedAndTimestamped @($Msix.FullName) -IsMsix
    Write-Host "==> Verified Signed MSIX: $($Msix.FullName)"
} else {
    Write-Host "==> MSIX: $($Msix.FullName)"
    Write-Warning "The MSIX is NOT signed, so Windows will refuse to install it. Configure Azure Artifact Signing or pass -CertPfxPath to sign it."
}
