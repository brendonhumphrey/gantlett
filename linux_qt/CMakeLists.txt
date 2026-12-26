cmake_minimum_required(VERSION 3.21)
project(Gantlett VERSION 1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg PrintSupport Xml Network Test)
# The desktop keyring, for the assistant's API key. Optional: without it the API-key backend
# says so, and the Claude Code CLI backend still works.
find_package(Qt6Keychain QUIET)

if(MSVC)
    # Sources are UTF-8 (the UI's curly quotes and ellipses are literals), and M_PI is behind
    # _USE_MATH_DEFINES on Windows.
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
    set(GANTLETT_WARNINGS /W3)
else()
    set(GANTLETT_WARNINGS -Wall -Wextra)
endif()

# The chart itself, without widgets or networking: the model, the assistant's operations,
# applier, and snapshot, and the layout geometry that settling anchored annotations needs.
# gantlett-mcp is built on this alone.
add_library(gantlett_model STATIC
    src/model/Platform.h
    src/model/Types.h src/model/Types.cpp
    src/model/GanttItem.h src/model/GanttItem.cpp
    src/model/Recurrence.h src/model/Recurrence.cpp
    src/model/External.h src/model/External.cpp
    src/model/GitLab.h src/model/GitLab.cpp
    src/model/Landing.h src/model/Landing.cpp
    src/model/FileImport.h src/model/FileImport.cpp
    src/model/ChartModel.h src/model/ChartModel.cpp
    src/model/Markers.h src/model/Markers.cpp
    src/model/Swimlanes.h src/model/Swimlanes.cpp
    src/model/PageSettings.h src/model/PageSettings.cpp
    src/model/TimeScale.h src/model/TimeScale.cpp
    src/model/Themes.h src/model/Themes.cpp
    src/model/ThemeLibrary.h src/model/ThemeLibrary.cpp
    src/model/TemplateLibrary.h src/model/TemplateLibrary.cpp
    src/model/Filter.h src/model/Filter.cpp
    src/model/ColorRules.h src/model/ColorRules.cpp
    src/model/ObjectStyle.h src/model/ObjectStyle.cpp
    src/model/Resource.h src/model/Resource.cpp
    src/model/ResourceUtilization.h src/model/ResourceUtilization.cpp
    src/model/ResourceLeveling.h src/model/ResourceLeveling.cpp
    src/model/PlanSummary.h src/model/PlanSummary.cpp
    src/model/CriticalPath.h src/model/CriticalPath.cpp
    src/model/Folding.h src/model/Folding.cpp
    src/model/Baseline.h src/model/Baseline.cpp
    src/model/Deadlines.h src/model/Deadlines.cpp
    src/model/ChartCommand.h src/model/ChartCommand.cpp
    src/model/Interchange.h src/model/Interchange.cpp src/model/CsvInterchange.cpp src/model/MspdiInterchange.cpp
    src/model/XlsxInterchange.cpp
    src/model/ZipReader.h src/model/ZipReader.cpp
    src/model/ChartProject.h src/model/ChartProject.cpp
    src/model/Scheduler.h src/model/Scheduler.cpp
    src/model/Operations.h src/model/Operations.cpp
    src/model/FileFormat.h src/model/FileFormat.cpp
    src/ai/PromptBuilder.h src/ai/PromptBuilder.cpp
    src/ai/ChartOperation.h src/ai/ChartOperation.cpp
    src/ai/ChartSnapshot.h src/ai/ChartSnapshot.cpp
    src/ai/Applier.h src/ai/Applier.cpp
    src/ai/Describer.h src/ai/Describer.cpp
    src/ai/JsonExtractor.h src/ai/JsonExtractor.cpp
    src/render/ChartMetrics.h src/render/ChartMetrics.cpp
    src/render/Geometry.h src/render/Geometry.cpp
    src/render/Anchors.h src/render/Anchors.cpp
    src/render/SmartGuides.h src/render/SmartGuides.cpp
    src/render/Grouping.h src/render/Grouping.cpp
    src/render/TextRender.h src/render/TextRender.cpp
    src/render/MarkerRender.h src/render/MarkerRender.cpp
    src/render/Timeline.h src/render/Timeline.cpp
    src/render/TitleBlock.h src/render/TitleBlock.cpp
    src/render/LabelPlacement.h src/render/LabelPlacement.cpp
    src/render/LabelColumn.h src/render/LabelColumn.cpp
    src/render/SwimlaneLayout.h src/render/SwimlaneLayout.cpp
    src/render/DeadlineMark.h src/render/DeadlineMark.cpp
    src/render/DesignReview.h src/render/DesignReview.cpp
    src/render/ResourceGraph.h src/render/ResourceGraph.cpp
    src/render/ChartRenderer.h src/render/ChartRenderer.cpp
    src/render/ChartPicture.h src/render/ChartPicture.cpp
    src/render/PptxPackage.h src/render/PptxPackage.cpp
    src/render/PptxDrawing.h src/render/PptxDrawing.cpp
    src/render/PptxChartRenderer.h src/render/PptxChartRenderer.cpp
)
target_include_directories(gantlett_model PUBLIC src)
target_link_libraries(gantlett_model PUBLIC Qt6::Core Qt6::Gui Qt6::Xml)
target_compile_options(gantlett_model PRIVATE ${GANTLETT_WARNINGS})

# The app, less main.cpp, in a static library so the tests can link it.
add_library(gantlett_core STATIC
    src/doc/Document.h src/doc/Document.cpp
    src/net/GitLabClient.h src/net/GitLabClient.cpp
    src/net/Keyring.h src/net/Keyring.cpp
    src/doc/FileWatcher.h src/doc/FileWatcher.cpp
    src/ui/FileOpener.h src/ui/FileOpener.cpp
    src/ai/Backend.h src/ai/Settings.h src/ai/Settings.cpp
    src/ai/ClaudeBackends.h src/ai/ClaudeBackends.cpp
    src/ai/Conversation.h src/ai/Conversation.cpp
    src/ui/ChatPane.h src/ui/ChatPane.cpp
    src/ui/PreferencesDialog.h src/ui/PreferencesDialog.cpp
    src/ui/GitLabDialogs.h src/ui/GitLabDialogs.cpp
    src/ui/GitLabSync.h src/ui/GitLabSync.cpp
    src/ui/Importer.h src/ui/Importer.cpp
    src/render/ClipboardExport.h src/render/ClipboardExport.cpp
    src/render/ChartPictureData.cpp
    src/ui/MainWindow.h src/ui/MainWindow.cpp
    src/ui/CanvasView.h src/ui/CanvasView.cpp
    src/ui/ChartTabBar.h src/ui/ChartTabBar.cpp
    src/ui/FindAndFilter.h src/ui/FindAndFilter.cpp
    src/ui/Navigator.h src/ui/Navigator.cpp
    src/ui/Palette.h src/ui/Palette.cpp
    src/ui/MarkerPalette.h src/ui/MarkerPalette.cpp
    src/ui/ResourcePalette.h src/ui/ResourcePalette.cpp
    src/ui/Inspector.h src/ui/Inspector.cpp
    src/ui/InspectorWidgets.h src/ui/InspectorWidgets.cpp
    src/ui/Icons.h src/ui/Icons.cpp
    src/ui/HelpWindow.h src/ui/HelpWindow.cpp
    src/ui/TemplateChooser.h src/ui/TemplateChooser.cpp
)
target_include_directories(gantlett_core PUBLIC src)
if(APPLE)
    # The system's own Keychain, and its names for what's copied.
    target_sources(gantlett_core PRIVATE
        src/net/KeychainMac.h src/net/KeychainMac.cpp
        src/render/PasteboardMac.h src/render/PasteboardMac.cpp
        src/ui/MacLook.h src/ui/MacLook.cpp)
    target_link_libraries(gantlett_core PUBLIC "-framework Security" "-framework CoreFoundation")
endif()
# The help pages, generated from help/ at the repository's root by help/build.py
# and compiled in under :/help.
# A Mac's have its own keys and menus.
set(GANTLETT_HELP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/help)
if(APPLE)
    set(GANTLETT_HELP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/help-mac)
endif()
file(GLOB GANTLETT_HELP_FILES CONFIGURE_DEPENDS
    ${GANTLETT_HELP_DIR}/*.html ${GANTLETT_HELP_DIR}/*.css ${GANTLETT_HELP_DIR}/contents.json)
qt_add_resources(gantlett_core gantlett_help PREFIX "/help" BASE ${GANTLETT_HELP_DIR} FILES ${GANTLETT_HELP_FILES})
# The built-in templates, the same files the Mac app is built with, compiled in under
# :/templates.
set(GANTLETT_TEMPLATES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../gantlett/Templates)
file(GLOB GANTLETT_TEMPLATE_FILES CONFIGURE_DEPENDS ${GANTLETT_TEMPLATES_DIR}/*.gantt)
qt_add_resources(gantlett_core gantlett_templates PREFIX "/templates" BASE ${GANTLETT_TEMPLATES_DIR}
    FILES ${GANTLETT_TEMPLATE_FILES})
target_link_libraries(gantlett_core PUBLIC gantlett_model Qt6::Widgets Qt6::Svg Qt6::PrintSupport Qt6::Network)
if(APPLE)
    message(STATUS "Assistant API key: stored in the Keychain")
elseif(Qt6Keychain_FOUND)
    target_link_libraries(gantlett_core PUBLIC Qt6Keychain::Qt6Keychain)
    target_compile_definitions(gantlett_core PUBLIC GANTLETT_HAVE_QTKEYCHAIN)
    message(STATUS "Assistant API key: stored with QtKeychain")
else()
    message(STATUS "Assistant API key: QtKeychain not found; only the Claude Code CLI backend can be used")
endif()
target_compile_options(gantlett_core PRIVATE ${GANTLETT_WARNINGS})
target_compile_definitions(gantlett_core PUBLIC GANTLETT_VERSION="${PROJECT_VERSION}")

add_executable(gantlett WIN32 src/main.cpp)
if(WIN32)
    enable_language(RC)
    configure_file(packaging/gantlett.rc.in gantlett.rc @ONLY)
    target_sources(gantlett PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gantlett.rc)
endif()
if(APPLE)
    # What packaging/build-mac.sh signs and puts in the disk image. Its identifier isn't the
    # SwiftUI app's, so the two keep their own settings and Keychain entries.
    set(GANTLETT_BUNDLE_ID org.flatnet.gantlett.qt CACHE STRING "The Mac app's bundle identifier")
    set(GANTLETT_ICON ${CMAKE_CURRENT_SOURCE_DIR}/packaging/gantlett.icns)
    target_sources(gantlett PRIVATE ${GANTLETT_ICON})
    set_source_files_properties(${GANTLETT_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(gantlett PROPERTIES
        MACOSX_BUNDLE ON
        OUTPUT_NAME Gantlett
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/Info.plist.in)
endif()
target_link_libraries(gantlett PRIVATE gantlett_core)

# gantlett-mcp: an MCP server (stdio) that reads and edits .gantt files for MCP clients,
# through the same operations and applier as the app's assistant. See ../gantlett-mcp/README.md.
add_library(gantlett_mcp STATIC
    src/mcp/McpServer.h src/mcp/McpServer.cpp
    src/mcp/ChartTools.h src/mcp/ChartTools.cpp src/mcp/ChartToolDefinitions.cpp
)
target_link_libraries(gantlett_mcp PUBLIC gantlett_model)
target_compile_options(gantlett_mcp PRIVATE ${GANTLETT_WARNINGS})
add_executable(gantlett-mcp src/mcp/main.cpp)
target_link_libraries(gantlett-mcp PRIVATE gantlett_mcp)

# `cmake --install`: the programs, and what tells the desktop about them and .gantt files.
# packaging/build-appimage.sh starts from this too.
include(GNUInstallDirs)
install(TARGETS gantlett gantlett-mcp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} BUNDLE DESTINATION .)
if(APPLE)
    # The rest is in the bundle, which packaging/build-mac.sh finishes.
elseif(WIN32)
    # Windows has none of that; instead what the programs need goes beside them (Qt's DLLs and
    # plugins, and the compiler's runtime), with windeployqt, so the folder runs anywhere.
    qt_generate_deploy_script(TARGET gantlett OUTPUT_SCRIPT gantlett_deploy_script CONTENT "
qt_deploy_runtime_dependencies(
    EXECUTABLE \"${CMAKE_INSTALL_BINDIR}/$<TARGET_FILE_NAME:gantlett>\"
    ADDITIONAL_EXECUTABLES \"${CMAKE_INSTALL_BINDIR}/$<TARGET_FILE_NAME:gantlett-mcp>\"
    GENERATE_QT_CONF
    NO_TRANSLATIONS)
")
    install(SCRIPT ${gantlett_deploy_script})
    if(Qt6Keychain_FOUND)   # which windeployqt doesn't know
        install(FILES $<TARGET_FILE:Qt6Keychain::Qt6Keychain> DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
else()
    install(FILES packaging/gantlett.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/gantlett.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)
    install(FILES packaging/gantlett.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()
install(FILES ../LICENSE ../NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/gantlett)

enable_testing()
add_executable(tst_model tests/tst_model.cpp)
target_link_libraries(tst_model PRIVATE gantlett_core Qt6::Test)
target_compile_definitions(tst_model PRIVATE GANTLETT_SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../samples")
add_test(NAME tst_model COMMAND tst_model)

add_executable(tst_ui tests/tst_ui.cpp)
target_link_libraries(tst_ui PRIVATE gantlett_core Qt6::Test)
target_compile_definitions(tst_ui PRIVATE GANTLETT_SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../samples")
add_test(NAME tst_ui COMMAND tst_ui)
if(WIN32)
    # What it runs instead of claude.exe, copied elsewhere, so it needs no DLLs of the compiler's.
    add_executable(stand_in_cli tests/stand_in_cli.cpp)
    if(MINGW)
        target_link_options(stand_in_cli PRIVATE -static)
    endif()
    add_dependencies(tst_ui stand_in_cli)
    target_compile_definitions(tst_ui PRIVATE GANTLETT_STAND_IN_CLI="$<TARGET_FILE:stand_in_cli>")
endif()

add_executable(tst_mcp tests/tst_mcp.cpp)
target_link_libraries(tst_mcp PRIVATE gantlett_mcp Qt6::Test)
target_compile_definitions(tst_mcp PRIVATE GANTLETT_SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../samples")
add_test(NAME tst_mcp COMMAND tst_mcp)

add_executable(tst_import tests/tst_import.cpp)
target_link_libraries(tst_import PRIVATE gantlett_core Qt6::Test)
target_compile_definitions(tst_import PRIVATE GANTLETT_SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../samples")
add_test(NAME tst_import COMMAND tst_import)

add_executable(tst_gitlab tests/tst_gitlab.cpp)
target_link_libraries(tst_gitlab PRIVATE gantlett_core Qt6::Test)
target_compile_definitions(tst_gitlab PRIVATE GANTLETT_SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../samples")
add_test(NAME tst_gitlab COMMAND tst_gitlab)

if(WIN32)
    # Windows finds DLLs on PATH, not by rpath, so the tests are pointed at Qt's.
    set_tests_properties(tst_model tst_ui tst_mcp tst_import tst_gitlab PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}")
endif()
