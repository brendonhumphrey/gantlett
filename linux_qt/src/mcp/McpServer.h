#pragma once

#include <QString>
#include <QStringList>
#include <optional>

// The Model Context Protocol over stdio, as the Mac's MCPServer: one JSON-RPC 2.0 message
// per line on stdin, each response as one line on stdout, and anything for a person on
// stderr (where Qt's own messages already go). It knows the lifecycle (initialize, ping) and
// the tools capability, and hands tool calls to ChartTools; everything about charts lives
// there.
class McpServer
{
public:
    // Newest first. A client asking for one of these gets it back; anything else is offered
    // the newest, per the spec's negotiation.
    static const QStringList &supportedProtocolVersions();
    static inline const QString kServerName = QStringLiteral("gantlett");
    static inline const QString kServerVersion = QStringLiteral("1.1");

    // Reads requests until stdin closes.
    void run();

    // One message in, at most one message out: notifications, and responses the client sent
    // us, get no reply.
    std::optional<QString> handle(const QString &line) const;
};
