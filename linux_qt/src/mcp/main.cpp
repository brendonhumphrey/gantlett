// gantlett-mcp: reads and edits Gantlett charts for MCP clients over stdio.
// See ChartTools for the tools and McpServer for the protocol.
#include "McpServer.h"

#include <QGuiApplication>

int main(int argc, char *argv[])
{
    // Laying a chart out (which settling anchored annotations does) measures text, which
    // needs a QGuiApplication; the offscreen platform gives it one without a display, so the
    // server never touches the desktop session it was started from.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("gantlett-mcp"));
    QGuiApplication::setApplicationVersion(McpServer::kServerVersion);
    McpServer().run();
    return 0;
}
