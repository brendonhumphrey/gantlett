// swift-tools-version: 6.2
import PackageDescription

// gantlett-mcp: an MCP server that reads and edits .gantt files through the
// app's own model, so Claude Desktop and Claude Code edit a plan exactly as the
// in-app assistant does. It compiles the app's model sources directly rather
// than a copy of them. The app itself is built by gantlett.xcodeproj, not here.
//
// Build: swift build -c release  (needs Xcode, for the SwiftUI macros some of
// those sources use: DEVELOPER_DIR=/path/to/Xcode.app/Contents/Developer)
// Test:  swift test

/// The app sources the server needs: the model, scheduling, file format,
/// interchange, and the assistant's operations, applier, and snapshot. A new
/// model file the server comes to depend on is added here.
let modelSources = [
    "Baseline.swift",
    "ChartCommand.swift",
    "ChartInterchange.swift",
    "ChartMetrics.swift",
    "ChartModel.swift",
    "ChartPicture.swift",
    "ChartProject.swift",
    "CriticalPath.swift",
    "CSVInterchange.swift",
    "Deadlines.swift",
    "DependencyRoute.swift",
    "DesignReview.swift",
    "External.swift",
    "FileFormatMigration.swift",
    "Filter.swift",
    "Folding.swift",
    "Grouping.swift",
    "Markers.swift",
    "Themes.swift",
    "ThemeLibrary.swift",
    "ColorRules.swift",
    "ObjectStyle.swift",
    "Layout.swift",
    "LabelColumn.swift",
    "LabelPlacement.swift",
    "MSPDIInterchange.swift",
    "PageSetup.swift",
    "PlanSummary.swift",
    "PlatformSupport.swift",
    "PPTXChartRenderer.swift",
    "PPTXDrawing.swift",
    "PPTXPackage.swift",
    "Recurrence.swift",
    "ResourceLeveling.swift",
    "ResourceUtilization.swift",
    "SVGChartRenderer.swift",
    "SVGToPDF.swift",
    "Swimlanes.swift",
    "Timeline.swift",
    "TimeScale.swift",
    "UnknownKeys.swift",
    "XLSXInterchange.swift",
    "ZipReader.swift",
    "AI/AIPromptBuilder.swift",
    "AI/ChartHandleTable.swift",
    "AI/ChartOperation.swift",
    "AI/ChartOperationApplier.swift",
    "AI/ChartOperationDescriber.swift",
    "AI/ChartSnapshotEncoder.swift",
].map { "gantlett/" + $0 }

/// The app target's Swift settings, which its sources are written against.
let appSwiftSettings: [SwiftSetting] = [
    .swiftLanguageMode(.v5),
    .defaultIsolation(MainActor.self),
    .enableUpcomingFeature("MemberImportVisibility"),
    .enableUpcomingFeature("NonisolatedNonsendingByDefault"),
    .enableUpcomingFeature("InferIsolatedConformances"),
]

let package = Package(
    name: "gantlett-mcp",
    platforms: [.macOS("27.0")],
    products: [
        .executable(name: "gantlett-mcp", targets: ["gantlett-mcp"]),
    ],
    targets: [
        .executableTarget(
            name: "gantlett-mcp",
            path: ".",
            // The app's localized Info.plist strings, Help Book, and templates aren't the server's.
            exclude: ["gantlett/en.lproj", "gantlett/Gantlett.help", "gantlett/Templates"],
            sources: modelSources + ["gantlett-mcp/Sources"],
            swiftSettings: appSwiftSettings
        ),
        .testTarget(
            name: "gantlett-mcpTests",
            dependencies: ["gantlett-mcp"],
            path: "gantlett-mcp/Tests",
            swiftSettings: appSwiftSettings
        ),
    ]
)
