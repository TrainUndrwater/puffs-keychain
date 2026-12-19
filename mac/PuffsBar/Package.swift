// swift-tools-version:5.9
// The Puffs menu bar app: runs the bridge and its switches (18 Dec). Build with ../build.sh.
import PackageDescription

let package = Package(
    name: "PuffsBar",
    platforms: [.macOS(.v13)],
    targets: [.executableTarget(name: "PuffsBar", path: "Sources/PuffsBar")]
)
