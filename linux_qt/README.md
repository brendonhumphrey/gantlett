Gantlett for Linux
==========================
This is the Linux port of Gantlett: a C++20 / Qt 6 Widgets reimplementation of the macOS app in `../gantlett/`. The same sources build for Windows (see Windows below) and for Macs older than macOS 27 (see Older Macs), and what's said of Linux here holds there unless it says otherwise. It reads and writes the same `.gantt` files.

What the product does is specified once for every platform, in [`../docs/spec/`](../docs/spec/). This file covers only what is specific to the port: how it's built and structured, how the specification's Swift names map onto Qt, and where the port deliberately differs. Where the two disagree about behaviour, the specification wins.

Build & test
==========================
```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/tst_model          # model/scheduler/file-format unit tests (QtTest)
./build/tst_ui             # builds the inspector for each kind of selection; set GANTLETT_SHOTS=dir to save pictures
./build/tst_gitlab         # the GitLab client, dialogs, and refresh, against a stub server
./build/tst_import         # Excel, CSV's table rules, and importing a file again, in the model and in a window
./build/tst_mcp            # gantlett-mcp's tools and protocol (the Mac's gantlett-mcp tests, case for case)
GANTLETT_LIVE_GITLAB=<scratch project's address> GANTLETT_LIVE_GITLAB_TOKEN=<file> ./build/tst_gitlab livePush liveCreate liveNest   # changes a real issue and puts it back; makes some and closes them
GANTLETT_LIVE_AI=1 ./build/tst_ui liveAssistantTurn   # one real turn through the Claude Code CLI
tests/libreoffice/paste_test.sh [chart.gantt]         # Ctrl+V a copied chart into Impress on a private X server
GANTLETT_LIVE_AI=1 ./build/tst_ui liveAssistantPlansAgainstCodebase   # a real turn reading this directory as the codebase
./build/gantlett [file.gantt ...]
./build/gantlett-mcp       # the MCP server, on stdio; see ../gantlett-mcp/README.md to connect a client
```
Run from this directory. Requires `qt6-qtbase-devel` and `qt6-qtsvg-devel` (Widgets, Svg, PrintSupport, Xml, Network, Test). Optional: `qtkeychain-qt6-devel`, which the assistant's API-key backend needs to keep the key in the desktop keyring.

Installing & packaging
==========================
`cmake --install build` puts the app and `gantlett-mcp` in place with the menu entry, the icon, and the `.gantt` file type (`packaging/`), which is all a distribution's package needs.

`packaging/build-appimage.sh` builds what's released: one file holding the app, the MCP server, and the Qt they need. It works in an Ubuntu container, so it runs on any Linux with podman or docker, and leaves `Gantlett-<version>-<architecture>.AppImage` and its checksum in `build-appimage/`. The tests run on the way, and the finished file is checked: its version, an answer from the MCP server, and that it stays open on X11. The script says why it's built on the Ubuntu it is, and pins everything it downloads. `Gantlett.AppImage --mcp` runs the MCP server (`packaging/AppRun`).

In an AppImage the app looks like Qt's own Fusion style rather than the desktop's (Breeze, say), since a desktop's style is made for that desktop's Qt. It still follows light and dark, and uses the desktop's file dialogs.

The icon is `packaging/gantlett.svg`, drawn as `Icons::app` draws it, and `packaging/gantlett.ico`, the same at 16 to 256 pixels for the Windows programs. Change them together.

Windows
==========================
`packaging/build-windows.ps1` builds the installer, `build-windows\Gantlett-<version>-windows-x64.exe`, and its checksum:
```
powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1
```
It needs Git, Inno Setup 6, and Qt's `mingw_64` kit with the MinGW, CMake, and Ninja its installer offers, and builds QtKeychain itself. On a machine without Qt's installer, `packaging/get-qt-windows.ps1` fetches the kit and MinGW first, which is how GitHub builds what's released. The tests run on the way, with one that puts an entry in Credential Manager and removes it, and what's to be installed is checked with Qt nowhere on `PATH`. The installer (`packaging/gantlett.iss`) puts Gantlett in for the person alone unless they ask for everyone, and opens `.gantt` files in it. It isn't signed, so Windows warns about it.

To work on it by hand: the same sources build against Qt 6, linked dynamically, with its DLLs beside the programs. With Qt's `mingw_64` kit and the MinGW, CMake, and Ninja its installer offers, from this directory:
```
set PATH=C:\Qt\Tools\mingw1310_64\bin;C:\Qt\Tools\Ninja;C:\Qt\Tools\CMake_64\bin;%PATH%
cmake -S . -B build-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:\Qt\6.11.2\mingw_64
cmake --build build-mingw
ctest --test-dir build-mingw --output-on-failure      # finds Qt's DLLs by itself
cmake --install build-mingw --prefix C:\Gantlett      # bin\gantlett.exe, bin\gantlett-mcp.exe, Qt's DLLs and plugins
```
MSVC has its flags in `CMakeLists.txt` but hasn't been built. The installed folder runs anywhere, through `windeployqt`; the programs in the build folder need Qt's `bin` on `PATH`.
- The assistant's CLI backend runs only a real `claude.exe` (Claude Code's native installer), never npm's `claude.cmd`, since `cmd.exe` would re-parse its arguments. The prompt goes to it on stdin and the system prompt as a file on every platform, which also keeps it under Windows' 32K command line. The CLI names files natively (`C:\…\main.cpp`), so its progress lines are made relative to the codebase ignoring separators and case.
- `gantlett-mcp` runs on Qt's `windows` platform rather than `offscreen`, which finds no fonts there. It opens no windows. Its stdio is binary, so line endings aren't translated.
- The assistant's API key and a GitLab token are kept in Credential Manager, through QtKeychain, which Qt's installer doesn't provide, so a build made by hand goes without. Credential Manager files a secret under its key alone, so there the key starts with "Gantlett".

Older Macs
==========================
The SwiftUI app needs macOS 27. For macOS 13 to 26, on Intel and Apple silicon, `packaging/build-mac.sh` builds this port as `build-mac/Gantlett-<version>-mac-older.dmg`, and its checksum:
```
packaging/build-mac.sh                                                  # signed for this Mac only
SIGN_IDENTITY="Developer ID Application" NOTARY_PROFILE=<profile> packaging/build-mac.sh   # to give out
```
It needs Xcode, CMake, Ninja, and the Qt Company's own Qt for macOS (`QT_DIR` says where), which is built for both kinds of Mac. The tests run on the way. The finished app is checked for anything that needs a newer macOS, isn't built for both, or comes from the Mac it was built on.

What differs there is marked `Q_OS_MACOS`:
- Its identifier is `org.flatnet.gantlett.qt`, so it keeps its own settings and Keychain entries. The app's name is the SwiftUI app's, so dragging that one to Applications after moving to macOS 27 replaces it.
- Finder hands over a chart as an event, not an argument (`FileOpener`).
- Secrets go in the Keychain through Security.framework (`KeychainMac`), so it doesn't use QtKeychain.
- The clipboard carries a PDF first, then the SVG and a bitmap, under a Mac's names for them (`PasteboardMac`), and no LibreOffice drawing.
- `model/Platform.h` has the words that change ("Settings", ⌘Z), `MacLook` what Qt's Mac style leaves short, and `help-mac/` the help with a Mac's keys. All its text is measured in the system font, off screen too.
- `gantlett-mcp` is in the app's `Contents/MacOS`, where it finds the bundle's Qt plugins.

It has no Quick Look previews, Apple Intelligence, App Intents, or import of a picture of a plan.

Architecture
==========================
- Libraries: `gantlett_model` is the chart without widgets or networking (`src/model/`, the assistant's operations, applier, snapshot, and describer in `src/ai/`, and the layout geometry in `src/render/` that settling anchors needs), needing only QtCore, QtGui, and QtXml. `gantlett_core` is the rest of the app on top of it, and `gantlett_mcp` the MCP server's, so a model file used by the server belongs in `gantlett_model`.
- `src/model/`: pure value types and functions, no widgets. `ChartModel` (one chart), `GanttItem`/`Dependency`, `Scheduler` (dependency floors over the four relationship types, summary rollup, cycle checks, connected chains), `Operations` (every edit: move, group, align, paste, delete, unique naming…), and `FileFormat` (versioned JSON).
- `src/doc/Document`: owns the model, a `QUndoStack`, and the selection. Every edit goes through `Document::apply(name, lambda, mergeKey)`. The lambda mutates a copy, the copy is normalised (rollup, then dependency floors), and a snapshot command is pushed. Edits sharing a `mergeKey` (a slider drag, wheel zoom) collapse into one undo step. This is the counterpart of `ContentView.setChart`/`setProject` on macOS.
- `src/render/`: `ChartMetrics` (date/row ↔ page coordinates and header resolution), `Geometry` (frames, handles, hit tests, dependency routing), `TextRender` (the single label-typography resolver), `ChartRenderer` (paints a chart with QPainter), `ClipboardExport` (SVG / PDF / PNG), and `ChartPicture` (the cropped picture Copy Chart, Print, and Export share). The same renderer paints the canvas, the clipboard formats, and print, so they can't drift. This is stronger than the macOS app, which draws each of those twice (SwiftUI and SVG) from shared geometry.
- `src/net/`: `GitLabClient`, which reads a project's issues for `model/GitLab` to settle, and changes or makes the ones the person ticked. It's the only thing that talks to a tracker, and a token goes nowhere but the server it was given for. `Keyring` keeps those tokens and the assistant's API key; tests call `Keyring::useMemoryForTests()`.
- `src/mcp/`: `gantlett-mcp`. `McpServer` (JSON-RPC over stdio), `ChartTools` (the four tools), and `ChartToolDefinitions` (their descriptions and schemas, word for word from the Mac's). It runs a `QGuiApplication` on the offscreen platform (the native one on Windows), since laying a chart out measures text.
- `src/ui/`: `CanvasView` (floating page, all mouse and keyboard gestures, in-place editing, palette drops), `Inspector` (tabbed format panel), `Palette`, `GitLabSync` (connecting and refreshing, and the strip that reports it) with its `GitLabDialogs`, `Importer` (importing a file, updating from it, and its strip), `MainWindow`, and `Icons` (drawn in code).

Gesture rule: a live drag preview and its commit are produced by the same `compute*` function in `CanvasView`, which calls `Operations`/`Scheduler`. The preview model is simply what gets painted.

Mapping from the macOS app
==========================
| macOS | Qt port |
|---|---|
| `Codable` / `ChartFileFormat` (FileFormatMigration.swift) | `FileFormat`: `QJsonDocument`, read with `QFile`, written atomically with `QSaveFile`, in the Mac's schema key for key. `FileFormat::kCurrentVersion` and `FileFormat::migrations()` mirror `currentVersion` and `migrations`. Each `GanttItem` and `ChartModel` keeps the JSON it was read from (`source`), and saving starts from it, so fields the port doesn't model yet survive and a field it didn't change keeps its exact value. The port's own earlier format (`.gantlett`, whole-day dates, hex colours) is still read by `FileFormat::Legacy`, and saving such a chart writes a `.gantt` beside it |
| `decodeIfPresent` defaults | Readers use `QJsonValue::toX(default)`, so an absent key gets its default and needs no version bump. Same rule as the Mac's |
| `ChartProject` / `ChartSheet` (tabs) | `ChartProject` / `ChartSheet`, with the same names and rules. `Document` holds the project and snapshots all of it per undo step, so an undo brings back the tab it was made on. `ChartTabBar` is the strip, and `CanvasView` keeps each tab's scroll position |
| `Resource`, `WorkCalendar`, `ChartModel.effortDrivenDuration` and friends | Same names in `model/Resource.h` and on `ChartModel`. Effort-driven spans settle against dependency floors inside `Scheduler::normalize` |
| `ResourceUtilization`, `ResourceGraphGeometry`, `ResourceGraphLayer` | `ResourceUtilization` (model), and `ResourceGraph::Geometry` / `ResourceGraph::paint` (render), drawn by `ChartRenderer` with the page background so the canvas, clipboard, and print all carry it. `ChartMetrics::chartBottom()` is where the rows end and the band begins |
| `ChartModel.levelResources(scope:)` | `ResourceLeveling::level`, with the same ordering, floors, horizon, and whole-day placement, so both platforms pack a chart identically |
| `ChartInterchange`, `CSVInterchange`, `MSPDIInterchange` | `Interchange` (the shared intermediate form and coordinator), `Interchange::Csv`, and `Interchange::Mspdi`. MSPDI reads with `QDomDocument` (namespace-aware, matched on local names) and writes with `QXmlStreamWriter`, so unlike the Mac's `XMLDocument` version it isn't tied to one platform |
| `XLSXInterchange`, `ZipReader` | `Interchange::Xlsx` (`XlsxInterchange.cpp`) and `ZipReader`, which has its own inflate: `qUncompress` wants zlib's wrapping and unpacks without limit |
| `FileImport`, `ImportedFiles`, `ImportViews` | `FileImport` (`model/FileImport.h`), and `ImportedFiles` (paths in `QSettings`) and the question and strip in `ui/Importer`. The Mac's `ChartModel.setSpan`, `openRow`, `foot`, and `settleAfterRefresh` are `Landing` (`model/Landing.h`) |
| `GanttItem.baselineStart` / `baselineFinish`, `ChartModel.showsBaseline` / `baselineSetAt`, `BaselineVariance`, `BaselineMark` | The same fields (dates rather than instants for an item's span), `Baseline::set`, `clear`, `variance`, and `summary`, and marks drawn by `ChartRenderer` beneath the items |
| `ChartBaseline`, `ChartModel.baselines`, `allBaselines`, `addBaseline`, `compareBaseline`, `renameBaseline`, `removeBaseline`, `repairBaselines` | `ChartBaseline` and `ChartModel::baselines`, with `Baseline::all`, `add`, `compare`, `rename`, `remove`, and `repair` (`model/Baseline.h`) |
| `Recurrence`, `ChartModel.occurrences(of:)`, `seriesEnd(of:)`, `ChartMetrics.laterOccurrences` | `Recurrence` (`model/Recurrence.h`), `ChartModel::occurrences`, `seriesFinish`, and `Geometry::laterOccurrences`. `Geometry::hitAny` and `anyTouchedByMarquee` are hits on any of them |
| `CriticalPathAnalysis` | `CriticalPathAnalysis` (model), drawn by `ChartRenderer` as a halo behind each critical task and milestone and red links, so the canvas, clipboard, and print agree |
| `TimelineLayout`, `TimelineLayer` | `Timeline::Layout` / `Timeline::paint`, drawn by `ChartRenderer` with the page. `ChartMetrics::timelineHeight` pushes the header and rows down by the band (`headerTop()`, `gridTop()`), so everything placed through `yForRow` follows. The band is drawn translated to `timelineTop()`, below any title block |
| `NavigatorView`, `NavigatorMap`, `CanvasViewport` | `Navigator` (a widget between the tab strip and the canvas) with its own `Map`; `CanvasView::visiblePageRect`, `scrollToPage`, and `viewportChanged` stand in for the shared viewport object. Shown or hidden by a `QSettings` preference (`view/navigatorShown`) |
| `ResourceBadgeLayout` | `Geometry::BadgeLayout` / `Geometry::badgeLayout` |
| `ResourcePaletteView`, `ChartSelection.resource` | `ResourcePalette` (with `PaletteSection` for the collapsible headings), `Selection::resource` |
| `MarkerDefinition`, `MarkerValue`, `ChartModel.setMarker` and friends | Same names in `model/Markers.h`, with the operations on `ChartModel` (`Markers.cpp`) |
| `MarkerChipLayout`, `MarkerChipStyle`, `MarkerGlyphGeometry`, `MarkerLegendLayout` | `MarkerRender` (render), drawn by `ChartRenderer`, so the canvas, clipboard, and print all carry chips and legend. A milestone's or summary's label placed beside it moves along past its chips, as on the Mac |
| `LabelPosition`, `LabelPlacement`, `GanttItem.labelText(in:)` | `LabelPosition` (`model/PageSettings.h`) and `render/LabelPlacement` (`place`, `labelText`, `besideColor`). An inside label that won't fit at 40% ends in "…" through `TextRender::drawFitted` |
| `MarkerPaletteView`, `ChartSelection.marker` | `MarkerPalette`, `Selection::marker` |
| `Swimlane`, `[Swimlane].openRows`/`closeRows`, `ChartModel.addSwimlane` and friends | `Swimlane`, `namespace Swimlanes`, and the same names on `ChartModel`, in `model/Swimlanes.h`. Whatever opens or closes rows calls `openRows`/`closeRows` in the same step |
| `SwimlaneLayout`, `SwimlaneBandLayer`, `SwimlaneHeadingsView`, `ChartModel.swimlaneDrag` | `render/SwimlaneLayout` (`layout`, `wrap`, `paintTint`, `paintEdges`, `paintHeadings`, `drag`). `ChartMetrics::swimlaneWidth` is the headings' column, within `leadingWidth`. The canvas draws its own headings over its handles, as it does the label column (`RenderOptions::leadingBands`) |
| `GanttItem.anchorItemID`/`anchorOffsetPoints`, `updateImplicitAnchor`, `resyncAnchoredItems`, `ChartMetrics.resolvedRect` | `GanttItem::anchorItem`/`anchorOffset`, and `render/Anchors` (`reevaluate`, `settle`, `resolve`). An anchored item's position is resolved into `ChartMetrics::anchoredOrigins`, which `Geometry::frame` honours, so every renderer and hit test places it without knowing about anchors. `Anchors::settle` runs after every edit (`Document::apply`) and on a drag's preview |
| `ObjectStyle`, `ChartModel.pasteStyle`, `StyleClipboard` | `ObjectStyle` and `Styles::paste`/`Styles::copied` in `model/ObjectStyle.h`; `CanvasView::copyStyle`/`pasteStyle` |
| `ColorRule`, `ItemStatus`, `ChartModel.ruleColor` and friends, `GanttItem.phaseSlot` | Same names in `model/ColorRules.h`, the functions in `namespace ColorRules`; `ChartModel::resolveThemeColors` lives in `ColorRules.cpp`. The legend's rule line is drawn by `MarkerRender::paintLegend` |
| `ChartFilter`, `ChartFind`, `ChartModel.keepInView`, `FindStrip`, `FilterStrip` | Same names: `model/Filter.h`, with the chart's part on `ChartModel` (`matching` for `matches`, `shownBy`), and `ui/FindAndFilter` for the strips. `Folding::filteredOut` is what a filter hides. `Document::setSelection` brings anything hidden that's gone to into view |
| `PlanSummary` | `PlanSummary` (`model/PlanSummary.h`, `compute`, `spanText`, `format`), shown by `Inspector::buildBackground` and encoded by `AI::ChartSnapshot` |
| `ChartTheme`, `ThemeColor`, `ThemeGeometry`, `GanttItem.themeColor` | Same names in `model/Themes.h` (`Themes::milestone`/`summary` for the geometry). Colours resolve in `Scheduler::normalize`, as the Mac's do in `settleDerivedFields()`. The Style tab's gallery is `Inspector::buildChartStyle`; the swatches are `SwatchGrid` |
| `TemplateLibrary`, `ChartProject.newChart(inWeekOf:)` and `withoutRecord()`, `TemplateChooserView`, `ChartPreview.thumbnailDocument` | `TemplateLibrary` and `namespace Templates` (`model/TemplateLibrary.h`), `TemplateChooser` (one reused window), `ChartPicture::thumbnail`. There's no `TemplateStart`: `MainWindow::startFrom` makes the window itself |
| `GanttItem.labelFont` / `GanttItem.labelStyle` | `TextRender::labelStyle`, used by every renderer |
| `GanttItem.defaultFontSize/Weight/TextColor` | Same names on `GanttItem` |
| `ChartMetrics.compute(for:zoom:rowScale:)` | `ChartMetrics::forModel` |
| `public.svg` + `image/svg+xml` + WebKit-converted PDF | LibreOffice's own "Drawing Format" wrapping the SVG, `image/svg+xml` (QSvgGenerator), and a PNG fallback capped at 8192 pixels a side. No PDF: see Port-specific behaviour. `ClipboardExport::renderPdf` still makes a true vector PDF for other uses |
| `ChartPicture`, `ChartPictureFormat` | `ChartPicture` (`rect`, `contentRect`, `framed`, `make`, `data`, `paintFitted`, `Format`), in `src/render/`. A framed PDF's slide page comes from `ClipboardExport::renderPdf`'s `pageSize` |
| `PageSettings`, `TitleDate`, `SlideFrame`, `ChartModel.tabName`, `resolvedPageTitle`, `pageTitleDate` | Same names in `model/PageSettings.h` and on `ChartModel`. `tabName` isn't saved: `ChartProject::syncTabNames` keeps it in step with the tab (after every project edit, on load, and `Document::apply` for a chart replaced outright) |
| `TitleBlockLayout`, `TitleBlockLayer`, `SlideFrameOutline` | `TitleBlock::Layout` / `TitleBlock::paint`, drawn by `ChartRenderer` with the page, its text anchored to `RenderOptions::anchor`: the picture's content before any frame (`ChartPicture::Picture::content`, the Mac's `anchorRect`), so a frame's added page never carries the title away from the chart; `ChartMetrics::titleBlockHeight` and `timelineTop()` put it above the timeline. The outline is painted by `CanvasView::paintEvent` over the page, so no render carries it |
| `@AppStorage` preferences | `QSettings` (also holds recent files). Default folder from `QStandardPaths` |
| ⌘ / ⌥ shortcuts | Ctrl / Alt: Group Ctrl+Alt+G, Ungroup Ctrl+Shift+Alt+G, Copy Chart Ctrl+Shift+C. Translate new macOS shortcuts the same way |
| `ChartCommand` | `ChartCommand` (model), run by the canvas's menus and context menus, File ▸ Import, and the assistant |
| `ChartOperation`, `ChartOperationApplier`, `ChartHandleTable`, `ChartSnapshotEncoder`, `JSONExtractor` | `AI::ChartOperation`, `AI::apply`, `AI::HandleTable`, `AI::ChartSnapshot`, `AI::JsonExtractor` in `src/ai/` |
| `AIPromptBuilder` (`assistantPreamble`, `chartGuide`) | `AI::PromptBuilder` (the same two parts), generated word for word from the Swift source so both assistants are instructed identically; change the two together |
| `ChartOperationDescriber` | `AI::Describer` |
| `gantlett-mcp` (`MCPServer`, `ChartTools`, `ChartToolDefinitions`) | `gantlett-mcp` (`McpServer`, `ChartTools`, `ChartToolDefinitions`), in `src/mcp/`. |
| `AIConversation`, `AIChatPaneView`, `AISettingsView` | `AI::Conversation` (one per tab), `ChatPane` under the palettes, and `PreferencesDialog` (Edit ▸ Preferences…, Ctrl+,) |
| `AnthropicAPIBackend`, `ClaudeCLIBackend` via `ProcessRunner` | `AI::AnthropicBackend` (`QNetworkAccessManager`) and `AI::ClaudeCliBackend` (`QProcess`), in `ClaudeBackends` |
| `FileChangeMonitor`, `GanttDocument.externalChange(to:)` | `FileWatcher` (`QFileSystemWatcher` on the file and its folder), `Document::externalChange`, `reload`, and `keepOver`. Projects are compared as they'd be saved, since a model keeps the JSON it was read from |
| Keychain (assistant API key) | The desktop keyring through QtKeychain, when the build finds it (`qtkeychain-qt6-devel`); the Keychain itself on a Mac. Without it the API-key backend explains itself and the CLI still works |

Port-specific behaviour
==========================
Things the port does that the macOS app has no equivalent of, or does differently for platform reasons. Linux has no trackpad-first convention, so the scroll wheel and middle button do more work:
- A canvas unit is a Mac point: at 100%, a day is 36 wide and a row 44 tall, as on the Mac. The header is 44 rather than the Mac's 32, since it also carries weekday letters. As on the Mac, text keeps its point size at every zoom, and so do the shapes sized in points (a text box's, callout's, or arrow's `widthPoints`, a callout's tail); only a task's label shrinks, to fit its bar, down to 40%.
- Ctrl+wheel zooms horizontally, and Ctrl+Shift+wheel changes row height. A trackpad pinch previews live and commits once, as on macOS.
- Middle-drag pans the canvas.
- Shift+arrow nudges by a week (a plain arrow nudges by a day, as on macOS).
- Multi-line labels (text, callout, text box) take Return as a line break. Ctrl+Return or clicking away commits, and Escape cancels.
- Copy and Copy Chart reach LibreOffice as its own clipboard format, `application/x-openoffice-drawing;windows_formatname="Drawing Format"`: a flat OpenDocument drawing holding the chart's SVG in one picture frame. On Linux, Impress's Ctrl+V ignores `image/svg+xml` from another application, and inserts `application/pdf` at zero size (a Cairo-made PDF doesn't paste at all). Because it ranks a PDF above everything else, the clipboard offers none, or the working formats would never be chosen. So the chart lands as a scalable SVG graphic, with LibreOffice making its own bitmap fallback. The frame is shrunk to fit a 16:9 slide (25 × 14 cm), since Impress doesn't shrink a pasted drawing the way it does a pasted bitmap, and a long plan would otherwise land mostly off the slide. It's vector, so enlarging it loses nothing. `tests/libreoffice/paste_test.sh` checks all this for real: a Ctrl+V into Impress on a private X server.
- Every palette drags through `Palette::startDrag`, which offers a copy. Resources and markers used to offer a link, which works on X11, but Wayland has no such action, so the drop never arrived.
- For the drop-to-nest highlight, a palette drag's kind is read synchronously from the drag's mime data on enter. The macOS app had to decode it asynchronously, which is where its "positively confirmed" rule comes from; the rule still holds here, it's just immediate.

Divergences to resolve
==========================
Places where the port and the macOS app still disagree. Each is resolved by changing the port, or by changing the specification so both follow the same rule.
- **When relationships apply.** The Mac applies a relationship's floor to the items an edit moves (`rescheduleAfterMove`), so a chart that breaks its own links, such as an imported one, stays as drawn until something moves. The port's `Scheduler::normalize` runs a full forward pass on every edit, so the first edit of any kind clamps every link at once, and an import is clamped as it lands. The results agree once a chart satisfies its links, which is the usual case.
- **A summary above its children.** The Mac moves a summary's bar to the row above its first child whenever a chart settles (`enforceSummaryRowOrdering`), opening a row in that child's swimlane when there's none. The port puts the bar there when it's made, and settling moves no rows, so a bar dragged beneath its children stays there.
- **Assistant default.** The CLI is the default backend, since it needs no key and the API key needs a keyring; the Mac defaults to the API key.
