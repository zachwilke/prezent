#!/usr/bin/env bash
# Prezent macOS Release App Bundle, Self-Contained Dylib Bundler, Code-Signing, Notarization & DMG Packager
# Usage: ./packaging/macos/build_dmg.sh [VERSION]
set -euo pipefail

VERSION="${1:-1.3.0}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD_DIR="${ROOT_DIR}/build-release"
DIST_DIR="${ROOT_DIR}/dist/macos"
APP_BUNDLE="${DIST_DIR}/Prezent.app"
FRAMEWORKS_DIR="${APP_BUNDLE}/Contents/Frameworks"
MAIN_BIN="${APP_BUNDLE}/Contents/MacOS/Prezent"
ENTITLEMENTS="${ROOT_DIR}/packaging/macos/entitlements.plist"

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

# Iteratively discover and copy all non-system transitive dylibs until fixed point.
declare -a SCAN_QUEUE=("${MAIN_BIN}" "${FRAMEWORKS_DIR}/libprezent_core.0.dylib" "${FRAMEWORKS_DIR}/libprezent_engine.dylib")
idx=0
while (( idx < ${#SCAN_QUEUE[@]} )); do
  target="${SCAN_QUEUE[$idx]}"
  idx=$((idx + 1))

  while IFS= read -r dep; do
    [[ -z "${dep}" ]] && continue
    if is_system_dep "${dep}"; then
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
# Strip all non-@executable_path LC_RPATHs from a Mach-O binary.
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

# Rewrite main executable: ensure @executable_path/../Frameworks rpath and rewrite any non-system deps to @rpath/<base>.
strip_dev_rpaths "${MAIN_BIN}"
if ! otool -l "${MAIN_BIN}" | awk '/cmd LC_RPATH/{f=1;next} f && /path /{print $2; f=0}' | grep -qx '@executable_path/../Frameworks'; then
  install_name_tool -add_rpath "@executable_path/../Frameworks" "${MAIN_BIN}"
fi
while IFS= read -r dep; do
  [[ -z "${dep}" ]] && continue
  if is_system_dep "${dep}"; then
    continue
  fi
  base="$(basename "${dep}")"
  if [[ "${dep}" != "@rpath/${base}" ]]; then
    install_name_tool -change "${dep}" "@rpath/${base}" "${MAIN_BIN}"
  fi
done < <(otool -L "${MAIN_BIN}" | tail -n +2 | awk '{print $1}')

# Rewrite every real dylib in Contents/Frameworks/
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
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSCameraUsageDescription</key><string>Prezent uses live camera input for Stage and Audience Video Layer 2.</string>
  <key>NSMicrophoneUsageDescription</key><string>Prezent uses audio input for live speech captions and production monitoring.</string>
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

if [[ -n "${APPLE_DEVELOPER_ID:-}" ]]; then
  echo "==> Signing Prezent.app inside-out with Hardened Runtime (${APPLE_DEVELOPER_ID})..."
  for lib in "${FRAMEWORKS_DIR}"/*.dylib; do
    [[ -L "${lib}" ]] && continue
    codesign --force --options runtime --timestamp --sign "${APPLE_DEVELOPER_ID}" "${lib}"
  done
  codesign --force --options runtime --timestamp --entitlements "${ENTITLEMENTS}" --sign "${APPLE_DEVELOPER_ID}" "${APP_BUNDLE}"
else
  echo "==> Ad-hoc signing Prezent.app (APPLE_DEVELOPER_ID not set; required after install_name_tool on Apple Silicon)..."
  for lib in "${FRAMEWORKS_DIR}"/*.dylib; do
    [[ -L "${lib}" ]] && continue
    codesign --force --sign - "${lib}"
  done
  codesign --force --entitlements "${ENTITLEMENTS}" --sign - "${APP_BUNDLE}"
fi
codesign --verify --deep --strict --verbose=2 "${APP_BUNDLE}"

DMG_PATH="${DIST_DIR}/Prezent-${VERSION}-macOS.dmg"
echo "==> Creating DMG at ${DMG_PATH}..."
hdiutil create -volname "Prezent ${VERSION}" -srcfolder "${APP_BUNDLE}" -ov -format UDZO "${DMG_PATH}"

if [[ -n "${APPLE_NOTARY_PROFILE:-}" ]]; then
  echo "==> Submitting DMG for Apple Notarization..."
  xcrun notarytool submit "${DMG_PATH}" --keychain-profile "${APPLE_NOTARY_PROFILE}" --wait
  xcrun stapler staple "${DMG_PATH}"
fi

echo "==> Done: ${DMG_PATH}"
