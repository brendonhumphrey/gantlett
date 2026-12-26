// gantlett-mcp: reads and edits Gantlett charts for MCP clients over stdio.
// See ChartTools for the tools and McpServer for the protocol.
#include "McpServer.h"

#include <QGuiApplication>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#endif

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    // The protocol is newline-delimited JSON, byte for byte: no CRLF translation either way.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // Laying a chart out (which settling anchored annotations does) measures text, which
    // needs a QGuiApplication; the offscreen platform gives it one without a display, so the
    // server never touches the desktop session it was started from. On Windows the offscreen
    // platform finds no fonts (it looks in Qt's own lib/fonts), so the native platform stands
    // in: it opens no windows, and measures text with the same fonts the app does.
#ifdef Q_OS_WIN
    qputenv("QT_QPA_PLATFORM", "windows");
#else
    qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("gantlett-mcp"));
    QGuiApplication::setApplicationVersion(McpServer::kServerVersion);
    McpServer().run();
    return 0;
}
