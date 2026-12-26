#include "McpServer.h"

#include "ChartTools.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>
#include <iostream>
#include <string>

namespace {

QString encode(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString error(const QJsonValue &id, int code, const QString &message)
{
    return encode({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                   {QStringLiteral("id"), id},
                   {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}});
}

QJsonObject initialize(const QJsonObject &params)
{
    const QString requested = params.value(QStringLiteral("protocolVersion")).toString();
    const QStringList &versions = McpServer::supportedProtocolVersions();
    return {
        {QStringLiteral("protocolVersion"), versions.contains(requested) ? requested : versions.first()},
        {QStringLiteral("capabilities"),
         QJsonObject{{QStringLiteral("tools"), QJsonObject{{QStringLiteral("listChanged"), false}}}}},
        {QStringLiteral("serverInfo"),
         QJsonObject{{QStringLiteral("name"), McpServer::kServerName}, {QStringLiteral("version"), McpServer::kServerVersion}}},
        {QStringLiteral("instructions"), ChartTools::instructions()},
    };
}

} // namespace

const QStringList &McpServer::supportedProtocolVersions()
{
    static const QStringList s{QStringLiteral("2025-11-25"), QStringLiteral("2025-06-18"), QStringLiteral("2025-03-26"),
                               QStringLiteral("2024-11-05")};
    return s;
}

void McpServer::run()
{
    std::string line;
    while (std::getline(std::cin, line)) {
        const QString text = QString::fromStdString(line).trimmed();
        if (text.isEmpty())
            continue;
        if (const auto reply = handle(text)) {
            const QByteArray out = reply->toUtf8() + '\n';
            std::fwrite(out.constData(), 1, size_t(out.size()), stdout);
            std::fflush(stdout);
        }
    }
}

std::optional<QString> McpServer::handle(const QString &line) const
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return error(QJsonValue::Null, -32700, QStringLiteral("Parse error: expected one JSON-RPC message per line"));
    const QJsonObject message = document.object();
    const QString method = message.value(QStringLiteral("method")).toString();
    if (method.isEmpty())
        return std::nullopt;
    const QJsonValue id = message.value(QStringLiteral("id"));
    if (id.isUndefined() || id.isNull())
        return std::nullopt;
    const QJsonObject params = message.value(QStringLiteral("params")).toObject();

    QJsonObject result;
    if (method == QLatin1String("initialize")) {
        result = initialize(params);
    } else if (method == QLatin1String("ping")) {
        // An empty result.
    } else if (method == QLatin1String("tools/list")) {
        result = {{QStringLiteral("tools"), ChartTools::definitions()}};
    } else if (method == QLatin1String("tools/call")) {
        const QString name = params.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            return error(id, -32602, QStringLiteral("tools/call needs a tool name"));
        if (!ChartTools::names().contains(name))
            return error(id, -32602, QStringLiteral("Unknown tool: %1").arg(name));
        const ChartTools::Outcome outcome = ChartTools::call(name, params.value(QStringLiteral("arguments")).toObject());
        result = {{QStringLiteral("content"),
                   QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("text")}, {QStringLiteral("text"), outcome.text}}}},
                  {QStringLiteral("isError"), outcome.isError}};
    } else {
        return error(id, -32601, QStringLiteral("Method not found: %1").arg(method));
    }
    return encode({{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}, {QStringLiteral("id"), id}, {QStringLiteral("result"), result}});
}
