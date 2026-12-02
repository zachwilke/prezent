// swift-tools-version: 6.0
import Foundation
import PackageDescription

let packageDir = URL(fileURLWithPath: #filePath).deletingLastPathComponent().path
let repoRoot = URL(fileURLWithPath: packageDir).deletingLastPathComponent().deletingLastPathComponent().path
let coreIncludeDir = "\(repoRoot)/core/include"
let buildCoreDir = "\(repoRoot)/build/core"
let buildEngineDir = "\(repoRoot)/build/engine"

let package = Package(
    name: "PrezentMacOS",
    platforms: [
        .macOS(.v14)
    ],
    products: [
        .executable(name: "PrezentApp", targets: ["PrezentApp"])
    ],
    targets: [
        .systemLibrary(
            name: "CPrezentCore",
            path: "Sources/CPrezentCore"
        ),
        .systemLibrary(
            name: "CPrezentEngine",
            path: "Sources/CPrezentEngine"
        ),
        .executableTarget(
            name: "PrezentApp",
            dependencies: ["CPrezentCore", "CPrezentEngine"],
            path: "Sources/PrezentApp",
            swiftSettings: [
                .swiftLanguageMode(.v5),
                .unsafeFlags(["-Xcc", "-I\(coreIncludeDir)"])
            ],
            linkerSettings: [
                .unsafeFlags([
                    "-L\(buildCoreDir)",
                    "-L\(buildEngineDir)",
                    "-Xlinker", "-rpath", "-Xlinker", buildCoreDir,
                    "-Xlinker", "-rpath", "-Xlinker", buildEngineDir
                ]),
                .linkedLibrary("prezent_core"),
                .linkedLibrary("prezent_engine"),
                .linkedFramework("AppKit"),
                .linkedFramework("CoreMIDI"),
                .linkedFramework("CoreVideo"),
                .linkedFramework("IOKit"),
                .linkedFramework("Metal"),
                .linkedFramework("QuartzCore"),
                .linkedFramework("WebKit")
            ]
        )
    ]
)
