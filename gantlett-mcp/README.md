# gantlett-mcp

An MCP server that reads and edits Gantlett charts (`.gantt` files), so Claude Desktop, Claude Code, or any other MCP client can build and change a plan directly. It compiles the Mac app's own model sources, and every edit goes through the same operations, applier, and scheduling as the app's built-in assistant, so a chart edited here is indistinguishable from one edited in the app. A chart open in the app picks up each edit as soon as it's saved.

It's built on the Mac from the app's Swift sources, and on Linux and Windows from the Qt port's own model (`linux_qt/src/mcp/`), with the same tools and the same answers on each. It speaks MCP over stdio and keeps no state between calls.

## Tools

| Tool | What it does |
|---|---|
| `read_chart` | The chart as the in-app assistant sees it (`chart_state`: items with `#n` handles, links, resources with `@n` handles, slack, baseline variance, and every tab with a `$n` handle), plus the file's `revision`. |
| `edit_chart` | Applies a batch of operations (the assistant's schema: add/update/delete items, links, resources and allocation, tabs, levelling, baselines, CSV/MSPDI import) and saves. It needs the `revision` it was planned against, and refuses if the file has changed since. A batch deleting many items, or importing over the chart, waits for `confirm_destructive: true`. |
| `create_chart` | A new, empty chart file. |
| `export_chart` | One tab as CSV or Microsoft Project XML, returned as text or written to a file, or as a PowerPoint slide, which is always written to a file. |

## Build

### Mac

Needs Xcode (for the SwiftUI macros in the app sources it compiles), from the repository root:

```
swift build -c release        # → .build/release/gantlett-mcp
swift test
```

If `xcode-select` points at the Command Line Tools, prefix both with `DEVELOPER_DIR=/path/to/Xcode.app/Contents/Developer`.

### Linux

The Qt port's CMake build makes it alongside the app, from `linux_qt/` (needs `qt6-qtbase-devel`):

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target gantlett-mcp tst_mcp   # → build/gantlett-mcp
./build/tst_mcp
```

It needs only QtCore, QtGui, and QtXml, and runs on Qt's offscreen platform, so it works without a display (over SSH, say). The Linux app doesn't yet notice a chart changing on disk, so a chart open there won't show an edit made here until it's reopened, and saving it from the app would overwrite the edit. The server's instructions tell the client to ask the person to close a chart before it's edited.

### Windows

Built with the rest of the Qt port (see `linux_qt/README.md`). `cmake --install` puts it beside the app with the Qt DLLs it needs, which is the copy to point a client at, since the one in the build folder only runs with Qt on `PATH`. It uses Qt's native Windows platform rather than the offscreen one, which finds no fonts on Windows; it opens no windows. The same caveat about open charts applies as on Linux.

## Connect it

Claude Code (on Linux, the path is `linux_qt/build/gantlett-mcp`; on Windows, `<install folder>\bin\gantlett-mcp.exe`):

```
claude mcp add --scope user gantlett -- /absolute/path/to/.build/release/gantlett-mcp
```

From a downloaded Gantlett there's nothing to build, since the server is inside it. On the Mac:

```
claude mcp add --scope user gantlett -- /Applications/Gantlett.app/Contents/Helpers/gantlett-mcp
```

On Linux, the AppImage runs it with `--mcp`:

```
claude mcp add --scope user gantlett -- /absolute/path/to/Gantlett-1.1-x86_64.AppImage --mcp
```

Claude Desktop: add it to `~/Library/Application Support/Claude/claude_desktop_config.json` (on Windows, `%APPDATA%\Claude\claude_desktop_config.json`, with the path's backslashes doubled) and restart Claude:

```json
{
  "mcpServers": {
    "gantlett": { "command": "/absolute/path/to/.build/release/gantlett-mcp" }
  }
}
```

Then ask for things like "read ~/Plans/Launch.gantt and tell me what's on the critical path", "add a two-week QA phase after Build", or "export the Overview tab as MS Project XML to ~/Desktop".

## Sources

On the Mac, `Package.swift` at the repository root lists the app sources the server compiles (`modelSources`). The server's own code is `Sources/MCPServer.swift` (the protocol), `Sources/ChartTools.swift` (the tools), and `Sources/ChartToolDefinitions.swift` (their descriptions and schemas, which reuse `AIPromptBuilder.chartGuide` and `operationsSchemaJSON`). Tests are in `Tests/`.

On Linux and Windows, the server is `linux_qt/src/mcp/` (`McpServer`, `ChartTools`, `ChartToolDefinitions`, whose text is the Mac's word for word; change the two together), built on the port's `gantlett_model` library. Its tests are `linux_qt/tests/tst_mcp.cpp`, the same cases as the Mac's.
