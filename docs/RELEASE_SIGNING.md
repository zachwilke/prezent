# Prezent Authoritative Code Signing, Notarization & Anti-Malware Trust Guide

Prezent ships **signed, notarized, timestamped, and provenance-attested** native installers for both macOS and Windows so church tech booths never face Gatekeeper blocks, Windows SmartScreen warnings, or antivirus false positives.

> **Fail-safe guarantee:** Tagged releases (`v*.*.*`) enforce `PREZENT_REQUIRE_SIGNING=1` in [`.github/workflows/release.yml`](../.github/workflows/release.yml). If any signing certificate, notarization credential, or timestamp verification is missing or invalid, the release pipeline **fails hard** instead of shipping an unsigned binary.

---

## 1. macOS: Developer ID Application + Dual-Stage Apple Notarization

### What Prezent's macOS packager guarantees ([`packaging/macos/build_dmg.sh`](../packaging/macos/build_dmg.sh))
1. **Zero Homebrew / developer path leakage** (`otool -L` / `LC_RPATH` strict gate).
2. **Inside-out Hardened Runtime signing** with Apple's secure timestamp (`--options runtime --timestamp`):
   - Every bundled `.dylib` in `Contents/Frameworks/`
   - `Contents/MacOS/Prezent` with [`packaging/macos/entitlements.plist`](../packaging/macos/entitlements.plist)
   - `Prezent.app` bundle seal
3. **Dual-stage Apple Notarization + Offline Stapling** (essential for church booth Macs without internet!):
   - **Stage 1:** Submits `Prezent.app` to `xcrun notarytool --wait`, staples the notarization ticket directly onto `Prezent.app`, and verifies with `xcrun stapler validate` + `spctl --assess --type execute`.
   - **Stage 2:** Packages the already-stapled `Prezent.app` + `/Applications` drag-to-install link into `Prezent-<ver>-macOS.dmg`, signs the `.dmg` container itself, notarizes & staples the `.dmg`, and verifies with `spctl --assess --type open --context context:primary-signature`.

### One-Time macOS Certificate & API Key Setup (`Pinefall Studios LLC` / Team `9U392G5YCV`)

> **Important:** An **`Apple Distribution`** certificate is for Mac App Store / TestFlight only and **cannot** pass Gatekeeper for direct `.dmg` downloads. Direct distribution requires a **`Developer ID Application`** certificate.

1. **Create your `Developer ID Application` certificate:**
   - Easiest: *Xcode › Settings › Accounts* → select the Pinefall Studios LLC team → **Manage Certificates…** → **+** →
     **Developer ID Application** (requires the Account Holder role). Or, on the web:
   - Sign in to [Apple Developer → Certificates](https://developer.apple.com/account/resources/certificates/list) under **Pinefall Studios LLC (`9U392G5YCV`)** (requires Account Holder role).
   - Click **+** → select **Developer ID Application** → choose **G2 Sub-CA (Xcode 11.4.1 or later)** → upload a CSR generated via *Keychain Access → Certificate Assistant → Request a Certificate From a Certificate Authority*.
   - Download `developerID_application.cer` and double-click to install it into your login keychain.
   - Verify locally:
     ```bash
     security find-identity -v -p codesigning
     # Look for: "Developer ID Application: Pinefall Studios LLC (9U392G5YCV)"
     ```
2. **Export the `.p12` for GitHub Actions:**
   - In *Keychain Access → My Certificates*, expand `Developer ID Application: Pinefall Studios LLC (9U392G5YCV)`, select **both** the certificate and its private key → *Export 2 items…* → save as `prezent_dev_id.p12` with a strong password.
   - After step 3, upload everything with one command, which first checks that the `.p12` opens and holds a
     Developer ID Application certificate and that Apple accepts the API key:
     ```bash
     packaging/macos/set_release_secrets.sh --p12 prezent_dev_id.p12 \
       --p8 AuthKey_XXXXXXXXXX.p8 --key-id XXXXXXXXXX --issuer-id xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx
     ```
   - Or by hand: base64-encode and upload as GitHub repository secrets (then delete the local `.p12`):
     ```bash
     base64 -i prezent_dev_id.p12 | tr -d '\n' | gh secret set MACOS_CERT_P12_BASE64
     gh secret set MACOS_CERT_PASSWORD
     gh secret set APPLE_DEVELOPER_ID --body "Developer ID Application: Pinefall Studios LLC (9U392G5YCV)"
     rm -P prezent_dev_id.p12
     ```
3. **Create an App Store Connect API Key for `notarytool` (recommended over Apple ID passwords):**
   - Open [App Store Connect → Users and Access → Integrations → App Store Connect API](https://appstoreconnect.apple.com/access/integrations/api).
   - Generate a new Team Key with the **Developer** (or **App Manager**) role.
   - Download `AuthKey_<KEY_ID>.p8` (one-time download) and note the **Key ID** and **Issuer ID**.
   - Upload with `set_release_secrets.sh` (step 2), or by hand (then delete the local `.p8`):
     ```bash
     base64 -i AuthKey_XXXXXXXXXX.p8 | tr -d '\n' | gh secret set APPLE_API_KEY_P8_BASE64
     gh secret set APPLE_API_KEY_ID --body "XXXXXXXXXX"
     gh secret set APPLE_API_ISSUER_ID --body "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
     rm -P AuthKey_XXXXXXXXXX.p8
     ```

---

## 2. Windows: Microsoft Azure Artifact Signing (Instant SmartScreen & Defender Trust)

### Why Microsoft Azure Artifact Signing?
- **Instant Windows SmartScreen trust** from release #1 (unlike standard OV certs that trigger *"Windows protected your PC"* for weeks/months until download reputation accumulates).
- **Cloud-hosted HSM** backed by Microsoft's own Public Trust root CA (~$9.99/month Basic tier) — no hardware USB dongles, no `.pfx` files to manage or leak.
- **Native GitHub Actions OIDC** (`azure/login@v2`) — zero long-lived Azure client secrets stored in GitHub.

### What Prezent's Windows packager guarantees ([`packaging/windows/package_msix.ps1`](../packaging/windows/package_msix.ps1))
1. **Rich PE `VS_VERSION_INFO` & Assembly Metadata** on `Prezent.App.exe`, `Prezent.CoreInterop.dll`, `prezent_core.dll`, and `prezent_engine.dll` (eliminates AV missing-metadata heuristics).
2. **Every non-Microsoft PE binary is Authenticode-signed + RFC 3161 timestamped** (`http://timestamp.acs.microsoft.com`):
   - `Prezent.App.exe`, `Prezent.App.dll`, `Prezent.CoreInterop.dll`
   - `prezent_core.dll`, `prezent_engine.dll`
   - All vcpkg-compiled runtime DLLs (`sqlite3.dll`, `harfbuzz.dll`, `freetype.dll`, `zlib1.dll`, `libpng16.dll`, `bz2.dll`, `brotli*.dll`, etc.)
   - Already-valid Microsoft-signed system/WinUI assemblies are preserved intact.
3. **Zero MSIX Publisher mismatches:** After signing `Prezent.App.exe`, `package_msix.ps1` reads the exact X.509 `SignerCertificate.Subject` issued by Azure Artifact Signing and stamps it byte-for-byte into `Package.appxmanifest` and `Prezent.appinstaller`.
4. **Strict post-sign cryptographic verification:** Runs `signtool verify /pa` + checks `Get-AuthenticodeSignature` `Status == Valid` and non-null `TimeStamperCertificate` on both PE binaries and the final `.msix`.

### One-Time Azure Artifact Signing Setup (`Pinefall Studios LLC`)
1. **Create an Artifact Signing Account** in the [Azure Portal](https://portal.azure.com/) (search **Artifact Signing** / **Trusted Signing**):
   - Choose a supported region (e.g. **East US** → endpoint `https://eus.codesigning.azure.net/`).
   - Select the **Basic** tier (~$9.99/mo, 5,000 signatures/month).
2. **Complete Organization Identity Validation** for **Pinefall Studios LLC** (typically verified in 1–3 business days; requires legal entity registration + domain/business verification).
3. **Create a Public Trust Certificate Profile** inside your Artifact Signing account (e.g. `pinefall-public-trust`) linked to your validated `Pinefall Studios LLC` identity.
4. **Configure Passwordless GitHub Actions OIDC:**
   - In **Microsoft Entra ID → App registrations**, create an app (e.g. `prezent-github-release`).
   - Under **Certificates & secrets → Federated credentials → Add credential → GitHub Actions deploying Azure resources**:
     - Organization: `zachwilke`
     - Repository: `prezent`
     - Entity type: **Tag** (or **Branch `main`** for `workflow_dispatch` dry-runs — add both if you want to trigger signed `workflow_dispatch` runs from `main`).
   - On your **Artifact Signing Certificate Profile → Access control (IAM)**, assign the app registration the **`Trusted Signing Certificate Profile Signer`** (or **`Artifact Signing Certificate Profile Signer`**) role.
5. **Upload the GitHub Repository Secrets:**
   ```bash
   gh secret set AZURE_SIGNING_ENDPOINT --body "https://eus.codesigning.azure.net/"
   gh secret set AZURE_SIGNING_ACCOUNT  --body "<your-signing-account-name>"
   gh secret set AZURE_CERT_PROFILE     --body "<your-public-trust-profile-name>"
   gh secret set AZURE_CLIENT_ID        --body "<entra-app-client-id>"
   gh secret set AZURE_TENANT_ID        --body "<entra-tenant-id>"
   gh secret set AZURE_SUBSCRIPTION_ID  --body "<azure-subscription-id>"
   ```

*(Fallback: if you ever prefer a local/commercial `.pfx`, set `WIN_CODESIGN_PFX_BASE64` + `WIN_CODESIGN_PASSWORD` instead — the pipeline automatically supports it too.)*

---

## 3. In-App Updates (optional automatic updates)

Both apps check the **latest GitHub release** themselves. Defaults: check once a day and tell the operator;
nothing downloads or installs until they choose to, unless they turn on automatic installs in
*Settings › General › Software Updates*. While a show is in progress (audience output open, recording or
streaming) no scheduled check runs and no update prompt appears, and an update only ever installs when Prezent
quits; it never restarts Prezent by itself. *Check for Updates…* (the Prezent menu on macOS, the Edit menu on
Windows) is always available.

| | macOS | Windows |
| --- | --- | --- |
| Feed (stable URL) | `releases/latest/download/appcast.xml` | `releases/latest/download/Prezent.appinstaller` |
| Updater | Sparkle 2.10.1 (embedded by `build_dmg.sh`) | Prezent itself (`MainWindow.Updates.cs`), staged with `PackageManager.AddPackageByAppInstallerFileAsync` |
| Trust | EdDSA signature on every DMG, checked against `SUPublicEDKey` in the app, plus Developer ID | MSIX Authenticode signature (publisher must match the installed package) |
| Portable ZIP | — | Notified only; the button opens the download page |

### Sparkle key (macOS)

**Done** (December 2026): the key pair is in the release maintainer's login keychain, the public key is committed as
`packaging/macos/sparkle_public_ed_key.txt` and the private key is the `SPARKLE_PRIVATE_KEY` secret.

The private key signs each release; the public key ships in every copy of the app. **Losing the private key
means installed copies can never update again**, so keep a copy in your password manager:

```bash
apps/macos/.build/artifacts/sparkle/Sparkle/bin/generate_keys -x sparkle_private_key.txt
# store the file's contents in your password manager, then:
rm -P sparkle_private_key.txt
```

To set it up from scratch (new maintainer machine or a new repository):

```bash
# 1. Sparkle's tools (same version as the app; fetched by any `swift build` of apps/macos).
swift build --package-path apps/macos
SPARKLE_BIN=apps/macos/.build/artifacts/sparkle/Sparkle/bin

# 2. Create the key pair (private key goes into your login keychain; macOS may ask to allow it).
"$SPARKLE_BIN/generate_keys"

# 3. Commit the public key: the release build refuses to run without it.
"$SPARKLE_BIN/generate_keys" -p > packaging/macos/sparkle_public_ed_key.txt

# 4. Give the private key to the release workflow, then back it up and delete the export.
"$SPARKLE_BIN/generate_keys" -x sparkle_private_key.txt
gh secret set SPARKLE_PRIVATE_KEY < sparkle_private_key.txt
#    (store sparkle_private_key.txt in your password manager)
rm -P sparkle_private_key.txt
```

Each tagged release then signs the DMG with `sign_update`, checks that signature against
`packaging/macos/sparkle_public_ed_key.txt` (`packaging/macos/verify_update_signature.swift`; a mismatched
secret fails the release instead of shipping an update nobody can install) and writes it into `appcast.xml`.

### Windows

No extra secret. `Prezent.appinstaller` names its stable `latest` URL and carries no `UpdateSettings`, so Windows
never updates Prezent on its own; Prezent reads it, compares `MainPackage/@Version` with its own version and
stages the update, which Windows applies when Prezent is closed. The package declares the `packageManagement`
capability for this.

### Windows in releases

Releases are **macOS-only** until the repository variable `PREZENT_RELEASE_WINDOWS` is `true`. Set it once
Azure Artifact Signing (section 2) is configured; from then on a tag also fails if Windows signing is missing:

```bash
gh variable set PREZENT_RELEASE_WINDOWS --body true
```

---

## 4. Antivirus & SmartScreen Zero-Warning Launch Checklist

Even with authoritative Apple Notarization and Microsoft Azure Artifact Signing, follow these two quick steps on your **very first public release** (`v1.6.0`) to eliminate third-party heuristic AV flags before announcing:

1. **Microsoft Security Intelligence (WDSI) Pre-Submission (Free, ~24h):**
   - Submit `Prezent-<ver>-win-x64.msix` and `Prezent.App.exe` as **Software Developer** at <https://www.microsoft.com/en-us/wdsi/filesubmission> (choose *"Microsoft Defender Antivirus"* + *"Incorrectly detected / preventative verification"*).
2. **Verify Zero Detections & Signatures Before Announcing:**
   - **macOS (on a clean Mac):**
     ```bash
     spctl --assess --type open --context context:primary-signature --verbose=4 Prezent-1.6.0-macOS.dmg
     spctl --assess --type execute --verbose=4 /Volumes/Prezent\ 1.6.0/Prezent.app
     xcrun stapler validate Prezent-1.6.0-macOS.dmg
     ```
   - **Windows (PowerShell):**
     ```powershell
     Get-AuthenticodeSignature .\Prezent-1.6.0-win-x64.msix | Format-List Status, SignerCertificate, TimeStamperCertificate
     signtool verify /pa /v .\Prezent.App.exe .\prezent_core.dll .\prezent_engine.dll
     ```
   - **SLSA Provenance Verification (GitHub CLI):**
     ```bash
     gh attestation verify Prezent-1.6.0-macOS.dmg --repo zachwilke/prezent
     gh attestation verify Prezent-1.6.0-win-x64.msix --repo zachwilke/prezent
     ```
   - Optional: scan the signed `.msix` / `.dmg` on [VirusTotal](https://www.virustotal.com/) to confirm `0/70+` detections across third-party AV vendors (Norton, Bitdefender, Avast, Kaspersky, Malwarebytes); if any minor vendor shows a heuristic false positive, report it immediately via their vendor whitelist link with your signed MSIX.

---

## 5. Secret Inventory Summary

| Platform | GitHub Repository Secret | Purpose |
| --- | --- | --- |
| **macOS** | `MACOS_CERT_P12_BASE64` | Base64-encoded `Developer ID Application` `.p12` |
| **macOS** | `MACOS_CERT_PASSWORD` | Export password for the `.p12` |
| **macOS** | `APPLE_DEVELOPER_ID` | Exact signing identity string (`Developer ID Application: Pinefall Studios LLC (9U392G5YCV)`) |
| **macOS** | `APPLE_API_KEY_P8_BASE64` | Base64-encoded App Store Connect `.p8` key for `notarytool` |
| **macOS** | `APPLE_API_KEY_ID` | App Store Connect API Key ID |
| **macOS** | `APPLE_API_ISSUER_ID` | App Store Connect API Issuer UUID |
| **macOS** | `SPARKLE_PRIVATE_KEY` | Sparkle EdDSA private key (`generate_keys -x`) that signs each update; its public key is `packaging/macos/sparkle_public_ed_key.txt` |
| **Windows** | `AZURE_SIGNING_ENDPOINT` | Azure Artifact Signing regional endpoint (e.g. `https://eus.codesigning.azure.net/`) |
| **Windows** | `AZURE_SIGNING_ACCOUNT` | Azure Artifact Signing account name |
| **Windows** | `AZURE_CERT_PROFILE` | Public Trust certificate profile name |
| **Windows** | `AZURE_CLIENT_ID` | Entra ID App Registration Client ID (OIDC) |
| **Windows** | `AZURE_TENANT_ID` | Entra ID Tenant ID |
| **Windows** | `AZURE_SUBSCRIPTION_ID` | Azure Subscription ID |
