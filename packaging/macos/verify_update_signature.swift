// Checks a Sparkle EdDSA signature against the public key the app ships with, so a release can never publish
// an update its users would reject (for example after the private-key secret was replaced by another key).
//
// Usage: swift packaging/macos/verify_update_signature.swift <public-key-base64> <signature-base64> <file>
import CryptoKit
import Foundation

let args = CommandLine.arguments
guard args.count == 4 else {
    FileHandle.standardError.write("usage: verify_update_signature.swift <public-key-base64> <signature-base64> <file>\n".data(using: .utf8)!)
    exit(2)
}
guard let keyData = Data(base64Encoded: args[1].trimmingCharacters(in: .whitespacesAndNewlines)),
      let key = try? Curve25519.Signing.PublicKey(rawRepresentation: keyData) else {
    FileHandle.standardError.write("ERROR: not an Ed25519 public key in base64\n".data(using: .utf8)!)
    exit(1)
}
guard let signature = Data(base64Encoded: args[2].trimmingCharacters(in: .whitespacesAndNewlines)) else {
    FileHandle.standardError.write("ERROR: the signature is not base64\n".data(using: .utf8)!)
    exit(1)
}
let file = try Data(contentsOf: URL(fileURLWithPath: args[3]), options: .alwaysMapped)
if key.isValidSignature(signature, for: file) {
    print("Sparkle signature OK for \(args[3])")
} else {
    FileHandle.standardError.write("ERROR: \(args[3]) is not signed by the key in the app (packaging/macos/sparkle_public_ed_key.txt)\n".data(using: .utf8)!)
    exit(1)
}
