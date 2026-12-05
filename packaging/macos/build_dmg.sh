#!/usr/bin/env bash
# Prezent macOS Release App Bundle, Self-Contained Dylib Bundler, Developer ID Signing,
# Dual-Stage Apple Notarization + Offline Stapling & DMG Packager.
#
# Usage: ./packaging/macos/build_dmg.sh [VERSION]
#
# Signing & Notarization Environment Variables:
#   PREZENT_REQUIRE_SIGNING=1        Fail hard if Developer ID signing or Notarization is missing
#   APPLE_DEVELOPER_ID               "Developer ID Application: Pinefall Studios LLC (9U392G5YCV)"
#   APPLE_API_KEY_PATH               Path to App Store Connect AuthKey_*.p8 (preferred for notarytool)
#   APPLE_API_KEY_ID                 App Store Connect Key ID (e.g. ABC123DEF4)
#   APPLE_API_ISSUER_ID              App Store Connect Issuer UUID
#   APPLE_NOTARY_PROFILE             Alternative: notarytool keychain profile name
#
# In-app updates (Sparkle):
#   SPARKLE_PUBLIC_ED_KEY            Overrides packaging/macos/sparkle_public_ed_key.txt (the EdDSA public key the
#                                    app trusts). Without a key the app is built with updates turned off, which
#                                    PREZENT_REQUIRE_SIGNING=1 refuses.
set -euo pipefail

VERSION="${1:-1.6.0}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-release"
DIST_DIR="${ROOT_DIR}/dist/macos"
APP_BUNDLE="${DIST_DIR}/Prezent.app"
FRAMEWORKS_DIR="${APP_BUNDLE}/Contents/Frameworks"
MAIN_BIN="${APP_BUNDLE}/Contents/MacOS/Prezent"
ENTITLEMENTS="${ROOT_DIR}/packaging/macos/entitlements.plist"
REQUIRE_SIGNING="${PREZENT_REQUIRE_SIGNING:-0}"
SPARKLE_FRAMEWORK_SRC="${ROOT_DIR}/apps/macos/.build/artifacts/sparkle/Sparkle/Sparkle.xcframework/macos-arm64_x86_64/Sparkle.framework"
SPARKLE_FRAMEWORK="${FRAMEWORKS_DIR}/Sparkle.framework"
UPDATE_FEED_URL="https://github.com/zachwilke/prezent/releases/latest/download/appcast.xml"
SPARKLE_KEY_FILE="${ROOT_DIR}/packaging/macos/sparkle_public_ed_key.txt"
SPARKLE_PUBLIC_ED_KEY="${SPARKLE_PUBLIC_ED_KEY:-}"
if [[ -z "${SPARKLE_PUBLIC_ED_KEY}" && -f "${SPARKLE_KEY_FILE}" ]]; then
  SPARKLE_PUBLIC_ED_KEY="$(tr -d '[:space:]' < "${SPARKLE_KEY_FILE}")"
fi

HAS_API_KEY=0
if [[ -n "${APPLE_API_KEY_PATH:-}" && -n "${APPLE_API_KEY_ID:-}" && -n "${APPLE_API_ISSUER_ID:-}" ]]; then
  HAS_API_KEY=1
fi
HAS_NOTARY=0
if (( HAS_API_KEY == 1 )) || [[ -n "${APPLE_NOTARY_PROFILE:-}" ]]; then
  HAS_NOTARY=1
fi

if [[ "${REQUIRE_SIGNING}" == "1" ]]; then
  if [[ -z "${APPLE_DEVELOPER_ID:-}" ]]; then
    echo "ERROR: PREZENT_REQUIRE_SIGNING=1 but APPLE_DEVELOPER_ID is not set." >&2
    exit 1
  fi
  if (( HAS_NOTARY == 0 )); then
    echo "ERROR: PREZENT_REQUIRE_SIGNING=1 but no Apple Notarization credentials are configured." >&2
    echo "       Provide APPLE_API_KEY_PATH/ID/ISSUER_ID or APPLE_NOTARY_PROFILE." >&2
    exit 1
  fi
  if [[ -z "${SPARKLE_PUBLIC_ED_KEY}" ]]; then
    echo "ERROR: PREZENT_REQUIRE_SIGNING=1 but no Sparkle public key (packaging/macos/sparkle_public_ed_key.txt)." >&2
    echo "       A release without it could never update itself. See docs/RELEASE_SIGNING.md." >&2
    exit 1
  fi
fi

echo "==> Building prezent-core & prezent-engine (Release)..."
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release -DPREZENT_BUILD_TESTS=OFF
cmake --build "${BUILD_DIR}" --parallel

echo "==> Building PrezentApp Swift Release binary (against ${BUILD_DIR})..."
PREZENT_BUILD_DIR="${BUILD_DIR}" PREZENT_RELEASE_BUNDLE=1 \
  swift build --package-path "${ROOT_DIR}/apps/macos" -c release

echo "==> Assembling Prezent.app bundle..."
rm -rf "${APP_BUNDLE}"
mkdir -p "${APP_BUNDLE}/Contents/MacOS" "${FRAMEWORKS_DIR}" "${APP_BUNDLE}/Contents/Resources"

cp "${ROOT_DIR}/apps/macos/.build/release/PrezentApp" "${MAIN_BIN}"
# Copy the real SONAME library (libprezent_core.0.dylib) that both Prezent and libprezent_engine link against.
cp -L "${BUILD_DIR}/core/libprezent_core.0.dylib" "${FRAMEWORKS_DIR}/libprezent_core.0.dylib"
ln -sf "libprezent_core.0.dylib" "${FRAMEWORKS_DIR}/libprezent_core.dylib"
cp -L "${BUILD_DIR}/engine/libprezent_engine.dylib" "${FRAMEWORKS_DIR}/libprezent_engine.dylib"
cp "${ROOT_DIR}/assets/brand/generated/macos/Prezent.icns" "${APP_BUNDLE}/Contents/Resources/Prezent.icns"
# Sparkle (in-app updates) is embedded whole; the app links @rpath/Sparkle.framework/Versions/B/Sparkle.
# Its XPC services exist only for sandboxed apps, and Prezent is not sandboxed.
ditto "${SPARKLE_FRAMEWORK_SRC}" "${SPARKLE_FRAMEWORK}"
rm -rf "${SPARKLE_FRAMEWORK}/Versions/B/XPCServices" "${SPARKLE_FRAMEWORK}/XPCServices"
chmod u+w "${MAIN_BIN}" "${FRAMEWORKS_DIR}/libprezent_core.0.dylib" "${FRAMEWORKS_DIR}/libprezent_engine.dylib"

echo "==> Bundling transitive non-system dylibs (HarfBuzz, FreeType, etc.)..."
# Resolve a Mach-O dependency path into a real file path on disk (handles @rpath / @loader_path inside Homebrew trees).
resolve_dep_path() {
  local dep="$1"
  local source_file="$2"
  local src_dir
  src_dir="$(dirname "${source_file}")"

  if [[ "${dep}" == /* ]]; then
    if [[ -e "${dep}" ]]; then
      echo "${dep}"
      return 0
    fi
    return 1
  fi

  local base
  base="$(basename "${dep}")"
  if [[ -e "${FRAMEWORKS_DIR}/${base}" ]]; then
    echo "${FRAMEWORKS_DIR}/${base}"
    return 0
  fi

  if [[ "${dep}" == @loader_path/* ]]; then
    local rel="${dep#@loader_path/}"
    if [[ -e "${src_dir}/${rel}" ]]; then
      echo "${src_dir}/${rel}"
      return 0
    fi
  fi

  if [[ "${dep}" == @rpath/* ]]; then
    local rel="${dep#@rpath/}"
    local rpath
    while IFS= read -r rpath; do
      [[ -z "${rpath}" ]] && continue
      local cand="${rpath}/${rel}"
      if [[ "${rpath}" == @loader_path* ]]; then
        cand="${src_dir}${rpath#@loader_path}/${rel}"
      fi
      if [[ -e "${cand}" ]]; then
        echo "${cand}"
        return 0
      fi
    done < <(otool -l "${source_file}" | awk '/cmd LC_RPATH/{f=1;next} f && /path /{print $2; f=0}')

    for prefix in "${BUILD_DIR}/core" "${BUILD_DIR}/engine" "/opt/homebrew/lib" "/usr/local/lib"; do
      if [[ -e "${prefix}/${rel}" ]]; then
        echo "${prefix}/${rel}"
        return 0
      fi
    done
  fi

  return 1
}

is_system_dep() {
  local dep="$1"
  [[ "${dep}" == /System/Library/* || "${dep}" == /usr/lib/* ]]
}

# A framework copied into Contents/Frameworks as a whole (Sparkle): its install name is already right.
is_embedded_framework_dep() {
  [[ "$1" == @rpath/*.framework/* ]]
}

# Iteratively discover and copy all non-system transitive dylibs until fixed point.
declare -a SCAN_QUEUE=("${MAIN_BIN}" "${FRAMEWORKS_DIR}/libprezent_core.0.dylib" "${FRAMEWORKS_DIR}/libprezent_engine.dylib")
idx=0
while (( idx < ${#SCAN_QUEUE[@]} )); do
  target="${SCAN_QUEUE[$idx]}"
  idx=$((idx + 1))

  while IFS= read -r dep; do
    [[ -z "${dep}" ]] && continue
    if is_system_dep "${dep}" || is_embedded_framework_dep "${dep}"; then
      continue
    fi
    # Skip self-references or already-bundled libs
    base="$(basename "${dep}")"
    if [[ -e "${FRAMEWORKS_DIR}/${base}" ]]; then
      continue
    fi
    resolved="$(resolve_dep_path "${dep}" "${target}" || true)"
    if [[ -z "${resolved}" || ! -e "${resolved}" ]]; then
      echo "ERROR: Could not resolve non-system dependency '${dep}' required by '${target}'" >&2
      exit 1
    fi
    cp -L "${resolved}" "${FRAMEWORKS_DIR}/${base}"
    chmod u+w "${FRAMEWORKS_DIR}/${base}"
    SCAN_QUEUE+=("${FRAMEWORKS_DIR}/${base}")
  done < <(otool -L "${target}" | tail -n +2 | awk '{print $1}')
done

echo "==> Rewriting Mach-O install names and stripping developer rpaths..."
strip_dev_rpaths() {
  local bin="$1"
  local rpath
  while IFS= read -r rpath; do
    [[ -z "${rpath}" ]] && continue
    if [[ "${rpath}" != "@executable_path/../Frameworks" ]]; then
      install_name_tool -delete_rpath "${rpath}" "${bin}" 2>/dev/null || true
    fi
  done < <(otool -l "${bin}" | awk '/cmd LC_RPATH/{f=1;next} f && /path /{print $2; f=0}')
}

strip_dev_rpaths "${MAIN_BIN}"
if ! otool -l "${MAIN_BIN}" | awk '/cmd LC_RPATH/{f=1;next} f && /path /{print $2; f=0}' | grep -qx '@executable_path/../Frameworks'; then
  install_name_tool -add_rpath "@executable_path/../Frameworks" "${MAIN_BIN}"
fi
while IFS= read -r dep; do
  [[ -z "${dep}" ]] && continue
  if is_system_dep "${dep}" || is_embedded_framework_dep "${dep}"; then
    continue
  fi
  base="$(basename "${dep}")"
  if [[ "${dep}" != "@rpath/${base}" ]]; then
    install_name_tool -change "${dep}" "@rpath/${base}" "${MAIN_BIN}"
  fi
done < <(otool -L "${MAIN_BIN}" | tail -n +2 | awk '{print $1}')

for lib in "${FRAMEWORKS_DIR}"/*.dylib; do
  [[ -L "${lib}" ]] && continue
  base="$(basename "${lib}")"
  if [[ "${base}" == "libprezent_core.0.dylib" || "${base}" == "libprezent_engine.dylib" ]]; then
    install_name_tool -id "@rpath/${base}" "${lib}"
  else
    install_name_tool -id "@loader_path/${base}" "${lib}"
  fi
  strip_dev_rpaths "${lib}"
  while IFS= read -r dep; do
    [[ -z "${dep}" ]] && continue
    if is_system_dep "${dep}"; then
      continue
    fi
    dep_base="$(basename "${dep}")"
    if [[ "${dep}" != "@loader_path/${dep_base}" ]]; then
      install_name_tool -change "${dep}" "@loader_path/${dep_base}" "${lib}"
    fi
  done < <(otool -L "${lib}" | tail -n +2 | awk '{print $1}')
done

echo "==> Verifying zero developer / Homebrew linkage in Prezent.app..."
BAD_LINKAGE=0
for bin in "${MAIN_BIN}" "${FRAMEWORKS_DIR}"/*.dylib; do
  [[ -L "${bin}" ]] && continue
  if otool -L "${bin}" | tail -n +2 | awk '{print $1}' | grep -E '(/opt/homebrew|/usr/local|/Users/|build-release|/build/)' ; then
    echo "ERROR: Forbidden non-relocatable dylib reference in ${bin}" >&2
    BAD_LINKAGE=1
  fi
  if otool -l "${bin}" | awk '/cmd LC_RPATH/{f=1;next} f && /path /{print $2; f=0}' | grep -E '(/opt/homebrew|/usr/local|/Users/|build-release|/build/)' ; then
    echo "ERROR: Forbidden absolute LC_RPATH in ${bin}" >&2
    BAD_LINKAGE=1
  fi
done
if (( BAD_LINKAGE != 0 )); then
  exit 1
fi
echo "    Linkage verification PASSED (0 Homebrew/developer paths)."

# Sparkle: check daily and notify; downloading and installing stay opt-in (Settings > General).
SPARKLE_PLIST_KEYS=""
if [[ -n "${SPARKLE_PUBLIC_ED_KEY}" ]]; then
  SPARKLE_PLIST_KEYS="  <key>SUFeedURL</key><string>${UPDATE_FEED_URL}</string>
  <key>SUPublicEDKey</key><string>${SPARKLE_PUBLIC_ED_KEY}</string>
  <key>SUEnableAutomaticChecks</key><true/>
  <key>SUAutomaticallyUpdate</key><false/>
  <key>SUScheduledCheckInterval</key><integer>86400</integer>
"
else
  echo "WARNING: no Sparkle public key; this build has in-app updates turned off." >&2
fi

cat > "${APP_BUNDLE}/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Prezent</string>
  <key>CFBundleDisplayName</key><string>Prezent</string>
  <key>CFBundleIdentifier</key><string>org.prezent.app</string>
  <key>CFBundleVersion</key><string>${VERSION}</string>
  <key>CFBundleShortVersionString</key><string>${VERSION}</string>
  <key>CFBundleExecutable</key><string>Prezent</string>
  <key>CFBundleIconFile</key><string>Prezent</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.productivity</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><true/>
${SPARKLE_PLIST_KEYS}  <key>NSHumanReadableCopyright</key><string>Copyright © Pinefall Studios LLC. Licensed under Apache-2.0.</string>
  <key>NSCameraUseContinuityCameraDeviceType</key><true/>
  <key>NSCameraUsageDescription</key><string>Prezent uses live camera input for Stage and Audience Video Layer 2, and a camera at an audience seat to measure audio/video sync.</string>
  <key>NSMicrophoneUsageDescription</key><string>Prezent uses audio input for live speech captions, production monitoring, and measuring audio/video sync from an audience seat.</string>
  <key>NSSpeechRecognitionUsageDescription</key><string>Prezent uses Apple on-device Speech Recognition for free, offline real-time live captions.</string>
  <key>NSLocalNetworkUsageDescription</key><string>Prezent hosts the local Stage Display, Wi-Fi Web Remote, NDI broadcast output, LAN multi-machine sync, and OSC/Art-Net lighting bridges on your local network.</string>
  <!-- Private pasteboard type for drags inside Prezent (PrezentDragCoordinator.internalDragType). -->
  <key>UTExportedTypeDeclarations</key>
  <array>
    <dict>
      <key>UTTypeIdentifier</key><string>org.prezent.internal-drag</string>
      <key>UTTypeDescription</key><string>Prezent internal drag</string>
      <key>UTTypeConformsTo</key><array><string>public.data</string></array>
    </dict>
  </array>
</dict>
</plist>
EOF

# Remove any extended attributes (FinderInfo/quarantine/resource forks) that break strict codesign seals.
xattr -cr "${APP_BUNDLE}"

submit_for_notarization() {
  local artifact="$1"
  local label="$2"
  local -a auth_args=()
  if (( HAS_API_KEY == 1 )); then
    auth_args=(--key "${APPLE_API_KEY_PATH}" --key-id "${APPLE_API_KEY_ID}" --issuer "${APPLE_API_ISSUER_ID}")
  else
    auth_args=(--keychain-profile "${APPLE_NOTARY_PROFILE}")
  fi

  echo "==> Submitting ${label} to Apple Notary Service..."
  local json_out
  json_out="$(mktemp)"
  set +e
  xcrun notarytool submit "${artifact}" "${auth_args[@]}" --wait --output-format json > "${json_out}"
  local rc=$?
  set -e

  local sub_id status
  sub_id="$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get("id",""))' "${json_out}" 2>/dev/null || true)"
  status="$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d.get("status",""))' "${json_out}" 2>/dev/null || true)"
  cat "${json_out}"
  rm -f "${json_out}"

  if (( rc != 0 )) || [[ "${status}" != "Accepted" ]]; then
    echo "ERROR: Apple Notarization failed for ${label} (status=${status:-unknown}, id=${sub_id:-none})." >&2
    if [[ -n "${sub_id}" ]]; then
      echo "==> Fetching Apple Notary diagnostic log (${sub_id})..." >&2
      xcrun notarytool log "${sub_id}" "${auth_args[@]}" >&2 || true
    fi
    exit 1
  fi
  echo "    Apple Notarization ACCEPTED for ${label} (submission ${sub_id})."
}

# Sparkle's helpers inside-out, then the framework (arguments: the codesign identity options).
sign_sparkle() {
  codesign --force "$@" "${SPARKLE_FRAMEWORK}/Versions/B/Autoupdate"
  codesign --force "$@" "${SPARKLE_FRAMEWORK}/Versions/B/Updater.app"
  codesign --force "$@" "${SPARKLE_FRAMEWORK}"
}

if [[ -n "${APPLE_DEVELOPER_ID:-}" ]]; then
  echo "==> Signing Prezent.app inside-out with Developer ID + Hardened Runtime (${APPLE_DEVELOPER_ID})..."
  for lib in "${FRAMEWORKS_DIR}"/*.dylib; do
    [[ -L "${lib}" ]] && continue
    codesign --force --options runtime --timestamp --sign "${APPLE_DEVELOPER_ID}" "${lib}"
  done
  sign_sparkle --options runtime --timestamp --sign "${APPLE_DEVELOPER_ID}"
  codesign --force --options runtime --timestamp --entitlements "${ENTITLEMENTS}" --sign "${APPLE_DEVELOPER_ID}" "${MAIN_BIN}"
  codesign --force --options runtime --timestamp --entitlements "${ENTITLEMENTS}" --sign "${APPLE_DEVELOPER_ID}" "${APP_BUNDLE}"

  echo "==> Verifying Hardened Runtime signature & secure timestamp on Prezent.app..."
  codesign --verify --deep --strict --verbose=2 "${APP_BUNDLE}"
  SIG_INFO="$(codesign -dvvv "${APP_BUNDLE}" 2>&1)"
  if ! grep -q "flags=.*runtime" <<< "${SIG_INFO}"; then
    echo "ERROR: Prezent.app is missing the Hardened Runtime flag!" >&2
    exit 1
  fi
  if ! grep -q "Timestamp=" <<< "${SIG_INFO}"; then
    echo "ERROR: Prezent.app is missing a secure Apple timestamp!" >&2
    exit 1
  fi
else
  echo "==> Ad-hoc signing Prezent.app (APPLE_DEVELOPER_ID not set; development build only)..."
  for lib in "${FRAMEWORKS_DIR}"/*.dylib; do
    [[ -L "${lib}" ]] && continue
    codesign --force --sign - "${lib}"
  done
  sign_sparkle --sign -
  codesign --force --entitlements "${ENTITLEMENTS}" --sign - "${MAIN_BIN}"
  codesign --force --entitlements "${ENTITLEMENTS}" --sign - "${APP_BUNDLE}"
  codesign --verify --deep --strict --verbose=2 "${APP_BUNDLE}"
fi

# Stage 1 Notarization: notarize & staple Prezent.app BEFORE building the DMG so dragged apps
# open cleanly even on 100% offline church booth Macs with no Wi-Fi!
if [[ -n "${APPLE_DEVELOPER_ID:-}" ]] && (( HAS_NOTARY == 1 )); then
  APP_ZIP="${DIST_DIR}/Prezent-${VERSION}-notary-app.zip"
  rm -f "${APP_ZIP}"
  ditto -c -k --keepParent "${APP_BUNDLE}" "${APP_ZIP}"
  submit_for_notarization "${APP_ZIP}" "Prezent.app"
  rm -f "${APP_ZIP}"

  echo "==> Stapling notarization ticket directly to Prezent.app..."
  xcrun stapler staple "${APP_BUNDLE}"
  xcrun stapler validate "${APP_BUNDLE}"
  spctl --assess --type execute --verbose=4 "${APP_BUNDLE}"
fi

DMG_STAGE="${DIST_DIR}/dmg-stage"
DMG_PATH="${DIST_DIR}/Prezent-${VERSION}-macOS.dmg"
rm -rf "${DMG_STAGE}" "${DMG_PATH}"
mkdir -p "${DMG_STAGE}"
cp -R "${APP_BUNDLE}" "${DMG_STAGE}/Prezent.app"
ln -s /Applications "${DMG_STAGE}/Applications"

# The disk's own icon when it is opened (desktop, Finder sidebar): .VolumeIcon.icns at the root plus the
# volume's "has custom icon" Finder flag, which needs a writable image, so build read-write, set the flag on
# the mounted volume, then compress. (The .dmg file's own icon cannot be set: downloads strip it.)
cp "${ROOT_DIR}/assets/brand/generated/macos/Prezent.icns" "${DMG_STAGE}/.VolumeIcon.icns"

echo "==> Creating DMG at ${DMG_PATH}..."
DMG_RW="${DIST_DIR}/Prezent-${VERSION}-rw.dmg"
DMG_MOUNT="${DIST_DIR}/dmg-mount"
rm -rf "${DMG_RW}" "${DMG_MOUNT}"
hdiutil create -volname "Prezent ${VERSION}" -srcfolder "${DMG_STAGE}" -ov -format UDRW "${DMG_RW}"
mkdir -p "${DMG_MOUNT}"
hdiutil attach -readwrite -nobrowse -noautoopen -mountpoint "${DMG_MOUNT}" "${DMG_RW}" >/dev/null
SetFile -a C "${DMG_MOUNT}"
sync
hdiutil detach "${DMG_MOUNT}" >/dev/null || hdiutil detach -force "${DMG_MOUNT}" >/dev/null
rmdir "${DMG_MOUNT}" 2>/dev/null || true
hdiutil convert "${DMG_RW}" -format UDZO -imagekey zlib-level=9 -ov -o "${DMG_PATH}"
rm -f "${DMG_RW}"
rm -rf "${DMG_STAGE}"

# Stage 2: Sign, Notarize, Staple & Gatekeeper-verify the DMG container itself.
if [[ -n "${APPLE_DEVELOPER_ID:-}" ]]; then
  echo "==> Signing DMG container with Developer ID + secure timestamp..."
  codesign --force --timestamp --sign "${APPLE_DEVELOPER_ID}" "${DMG_PATH}"
  codesign --verify --verbose=2 "${DMG_PATH}"

  if (( HAS_NOTARY == 1 )); then
    submit_for_notarization "${DMG_PATH}" "$(basename "${DMG_PATH}")"
    echo "==> Stapling notarization ticket to DMG..."
    xcrun stapler staple "${DMG_PATH}"
    xcrun stapler validate "${DMG_PATH}"
    spctl --assess --type open --context context:primary-signature --verbose=4 "${DMG_PATH}"
  fi
fi

echo "==> Done: ${DMG_PATH}"
