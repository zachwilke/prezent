#!/usr/bin/env bash
# Uploads the Apple signing and notarization secrets the release workflow needs, after checking them.
#
#   packaging/macos/set_release_secrets.sh --p12 prezent_dev_id.p12 \
#       --p8 AuthKey_XXXXXXXXXX.p8 --key-id XXXXXXXXXX --issuer-id xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx
#
# --p12  "Developer ID Application" certificate + private key exported from Keychain Access (asks for its password)
# --p8   App Store Connect API key for notarytool, with its Key ID and Issuer ID
#
# Checks before uploading: the .p12 opens with the password and holds a Developer ID Application certificate,
# and Apple accepts the API key (notarytool history). Nothing is printed except names. Delete both files after
# storing them in your password manager. See docs/RELEASE_SIGNING.md.
set -euo pipefail

P12="" P8="" KEY_ID="" ISSUER_ID=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --p12) P12="$2"; shift 2 ;;
    --p8) P8="$2"; shift 2 ;;
    --key-id) KEY_ID="$2"; shift 2 ;;
    --issuer-id) ISSUER_ID="$2"; shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
  esac
done
if [[ -z "$P12" || -z "$P8" || -z "$KEY_ID" || -z "$ISSUER_ID" ]]; then
  sed -n '2,12p' "$0" >&2
  exit 2
fi
[[ -f "$P12" ]] || { echo "ERROR: $P12 not found" >&2; exit 1; }
[[ -f "$P8" ]] || { echo "ERROR: $P8 not found" >&2; exit 1; }

read -r -s -p "Password for $(basename "$P12"): " P12_PASSWORD
echo

# 1. The certificate: must open with this password and be a Developer ID Application certificate.
SUBJECT="$(openssl pkcs12 -in "$P12" -passin fd:3 -nokeys -clcerts 3<<<"$P12_PASSWORD" 2>/dev/null \
  | openssl x509 -noout -subject -nameopt multiline 2>/dev/null | sed -n 's/^ *commonName *= *//p' | head -1)" || true
if [[ -z "$SUBJECT" ]]; then
  # OpenSSL 3 needs -legacy for .p12 files exported by Keychain Access.
  SUBJECT="$(openssl pkcs12 -legacy -in "$P12" -passin fd:3 -nokeys -clcerts 3<<<"$P12_PASSWORD" 2>/dev/null \
    | openssl x509 -noout -subject -nameopt multiline 2>/dev/null | sed -n 's/^ *commonName *= *//p' | head -1)" || true
fi
if [[ "$SUBJECT" != "Developer ID Application: "* ]]; then
  echo "ERROR: the .p12 did not open with that password, or its certificate is not a Developer ID Application" >&2
  echo "       certificate (found: '${SUBJECT:-nothing}'). Apple Development/Distribution certificates cannot sign DMGs." >&2
  exit 1
fi
echo "Certificate: $SUBJECT"

# 2. The API key: Apple must accept it.
if ! xcrun notarytool history --key "$P8" --key-id "$KEY_ID" --issuer "$ISSUER_ID" >/dev/null 2>&1; then
  echo "ERROR: Apple rejected the API key (check the Key ID, the Issuer ID and that the key is active)." >&2
  exit 1
fi
echo "Notarization API key: accepted by Apple"

# 3. Upload.
base64 -i "$P12" | tr -d '\n' | gh secret set MACOS_CERT_P12_BASE64
printf '%s' "$P12_PASSWORD" | gh secret set MACOS_CERT_PASSWORD
gh secret set APPLE_DEVELOPER_ID --body "$SUBJECT"
base64 -i "$P8" | tr -d '\n' | gh secret set APPLE_API_KEY_P8_BASE64
gh secret set APPLE_API_KEY_ID --body "$KEY_ID"
gh secret set APPLE_API_ISSUER_ID --body "$ISSUER_ID"
echo
echo "Done. Secrets now set:"
gh secret list
echo
echo "Store $(basename "$P12") (and its password) and $(basename "$P8") in your password manager, then delete them:"
echo "  rm -P '$P12' '$P8'"
