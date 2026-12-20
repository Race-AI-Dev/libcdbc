// swift-tools-version:5.9
// libcdbc — Compiled DBC for CAN signal decoding.
// Copyright (c) 2026 Race-AI. MIT License. See LICENSE file.

import PackageDescription

let package = Package(
    name: "RaceAICDBC",
    platforms: [.macOS(.v14), .iOS(.v17)],
    products: [
        .library(name: "RaceAICDBC", targets: ["RaceAICDBC"]),
    ],
    targets: [
        .target(
            name: "Clibcdbc",
            path: ".",
            exclude: [
                "bindings", "tools", "tests", "data", "examples",
                "Makefile", "CMakeLists.txt", "README.md", "CONTRIBUTING.md", "LICENSE",
                "Package.swift",
            ],
            sources: [
                "src/cdbc_allocator.c", "src/cdbc_binary.c", "src/cdbc_bit_extractor.c",
                "src/cdbc_compiler.c", "src/cdbc_data.c", "src/cdbc_dbc_parser.c",
                "src/cdbc_decoder.c", "src/cdbc_adapter.c", "src/cdbc_sha256.c",
                "src/cdbc_json.c",
            ],
            publicHeadersPath: "include",
            cSettings: [
                .headerSearchPath("src"),
            ]
        ),
        .target(
            name: "RaceAICDBC",
            dependencies: ["Clibcdbc"],
            path: "bindings/swift/Sources/CDBC"
        ),
        .testTarget(
            name: "CDBCTests",
            dependencies: ["RaceAICDBC"],
            path: "bindings/swift/Tests"
        ),
    ]
)
