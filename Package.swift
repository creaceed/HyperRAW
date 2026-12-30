// swift-tools-version: 6.3
// The swift-tools-version declares the minimum version of Swift required to build this package.

import PackageDescription

let package = Package(
	name: "HyperRAW",
	products: [
		.library(
			name: "HyperRaw",
			targets: ["HyperRaw"]
		),
		.library(
			name: "libjxl",
			targets: ["libjxl"]
		),
	],
	targets: [
		.binaryTarget(
			name: "libjxl",
			path: "Vendor/libjxl.xcframework"
		),
		.binaryTarget(
			name: "libdng",
			path: "Vendor/libdng.xcframework"
		),
		.target(
			name: "HyperRawC",
			dependencies: [
				"libjxl",
				"libdng",
			],
			path: "Sources/HyperRawC",
			publicHeadersPath: "_public",
			cxxSettings: [
				.headerSearchPath("."),
				.headerSearchPath("_public"),
			]
		),
		.target(
			name: "HyperRaw",
			dependencies: [
				"HyperRawC",
			],
			path: "Sources/HyperRaw"
		),
	],
	swiftLanguageModes: [.v6],
	cxxLanguageStandard: .gnucxx20
)
