// swift-tools-version: 6.0
import Foundation
import PackageDescription

let packageDir = URL(fileURLWithPath: #filePath).deletingLastPathComponent().path
let repoRoot = URL(fileURLWithPath: packageDir).deletingLastPathComponent().deletingLastPathComponent().path
let coreIncludeDir = "\(repoRoot)/core/include"
let nativeBuildDir = ProcessInfo.processInfo.environment["PREZENT_BUILD_DIR"] ?? "\(repoRoot)/build"
let isReleaseBundle = ProcessInfo.processInfo.environment["PREZENT_RELEASE_BUNDLE"] == "1"
let buildCoreDir = "\(nativeBuildDir)/core"
let buildEngineDir = "\(nativeBuildDir)/engine"

var appLinkerFlags: [String] = [
    "-L\(buildCoreDir)",
    "-L\(buildEngineDir)",
    "-Xlinker", "-rpath", "-Xlinker", "@executable_path/../Frameworks"
]
if !isReleaseBundle {
    appLinkerFlags += [
        "-Xlinker", "-rpath", "-Xlinker", buildCoreDir,
        "-Xlinker", "-rpath", "-Xlinker", buildEngineDir
    ]
}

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
                .unsafeFlags(appLinkerFlags),
                .linkedLibrary("prezent_core"),
                .linkedLibrary("prezent_engine"),
                .linkedFramework("AppKit"),
                .linkedFramework("AVFoundation"),
                .linkedFramework("CoreMIDI"),
                .linkedFramework("CoreVideo"),
                .linkedFramework("IOKit"),
                .linkedFramework("Metal"),
                .linkedFramework("QuartzCore"),
                .linkedFramework("Speech"),
                .linkedFramework("WebKit")
            ]
        ),
        .testTarget(
            name: "PrezentAppTests",
            dependencies: ["PrezentApp"],
            path: "Tests/PrezentAppTests",
            swiftSettings: [
                .swiftLanguageMode(.v5),
                .unsafeFlags(["-Xcc", "-I\(coreIncludeDir)"])
            ]
        )
    ]
)
