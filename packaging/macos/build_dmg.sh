#!/usr/bin/env bash
# Prezent macOS Release App Bundle, Code-Signing, Notarization & DMG Packager
# Usage: ./packaging/macos/build_dmg.sh [VERSION]
set -euo pipefail

VERSION="${1:-0.5.0}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
DIST_DIR="${ROOT_DIR}/dist/macos"
APP_BUNDLE="${DIST_DIR}/Prezent.app"

echo "==> Building prezent-core & prezent-engine (Release)..."
cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build-release" -DCMAKE_BUILD_TYPE=Release
cmake --build "${ROOT_DIR}/build-release" --parallel

echo "==> Building PrezentApp Swift Release binary..."
swift build --package-path "${ROOT_DIR}/apps/macos" -c release

echo "==> Assembling Prezent.app bundle..."
rm -rf "${APP_BUNDLE}"
mkdir -p "${APP_BUNDLE}/Contents/MacOS" "${APP_BUNDLE}/Contents/Frameworks" "${APP_BUNDLE}/Contents/Resources"

cp "${ROOT_DIR}/apps/macos/.build/release/PrezentApp" "${APP_BUNDLE}/Contents/MacOS/Prezent"
cp "${ROOT_DIR}/build-release/core/libprezent_core.dylib" "${APP_BUNDLE}/Contents/Frameworks/"
cp "${ROOT_DIR}/build-release/engine/libprezent_engine.dylib" "${APP_BUNDLE}/Contents/Frameworks/"
cp "${ROOT_DIR}/assets/brand/generated/macos/Prezent.icns" "${APP_BUNDLE}/Contents/Resources/Prezent.icns"

install_name_tool -add_rpath "@executable_path/../Frameworks" "${APP_BUNDLE}/Contents/MacOS/Prezent" || true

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
</dict>
</plist>
EOF

if [[ -n "${APPLE_DEVELOPER_ID:-}" ]]; then
  echo "==> Signing Prezent.app with Hardened Runtime..."
  codesign --deep --force --verify --verbose --options runtime --sign "${APPLE_DEVELOPER_ID}" "${APP_BUNDLE}"
fi

DMG_PATH="${DIST_DIR}/Prezent-${VERSION}-macOS.dmg"
echo "==> Creating DMG at ${DMG_PATH}..."
hdiutil create -volname "Prezent ${VERSION}" -srcfolder "${APP_BUNDLE}" -ov -format UDZO "${DMG_PATH}"

if [[ -n "${APPLE_NOTARY_PROFILE:-}" ]]; then
  echo "==> Submitting DMG for Apple Notarization..."
  xcrun notarytool submit "${DMG_PATH}" --keychain-profile "${APPLE_NOTARY_PROFILE}" --wait
  xcrun stapler staple "${DMG_PATH}"
fi

echo "==> Done: ${DMG_PATH}"
