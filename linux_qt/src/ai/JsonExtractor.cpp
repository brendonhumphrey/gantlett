#include "JsonExtractor.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace AI::JsonExtractor {

namespace {

QStringList fencedBlocks(const QString &text)
{
    QStringList blocks, current;
    bool inFence = false;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.trimmed().startsWith(QLatin1String("```"))) {
            if (inFence)
                blocks << current.join(QLatin1Char('\n'));
            current.clear();
            inFence = !inFence;
        } else if (inFence) {
            current << line;
        }
    }
    return blocks;
}

// Depth-walks from an opening brace, tracking strings and escapes so a brace inside a
// string literal doesn't throw off the count.
int matchingBraceEnd(const QString &s, int start)
{
    int depth = 0;
    bool inString = false, escaped = false;
    for (int i = start; i < s.size(); ++i) {
        const QChar c = s[i];
        if (inString) {
            if (escaped)
                escaped = false;
            else if (c == QLatin1Char('\\'))
                escaped = true;
            else if (c == QLatin1Char('"'))
                inString = false;
        } else if (c == QLatin1Char('"')) {
            inString = true;
        } else if (c == QLatin1Char('{')) {
            ++depth;
        } else if (c == QLatin1Char('}') && --depth == 0) {
            return i;
        }
    }
    return -1;
}

QStringList braceBalanced(const QString &s)
{
    QStringList out;
    for (int i = 0; i < s.size(); ++i) {
        if (s[i] != QLatin1Char('{'))
            continue;
        const int end = matchingBraceEnd(s, i);
        if (end < 0)
            continue;
        out << s.mid(i, end - i + 1);
        i = end;
    }
    return out;
}

std::optional<OperationBatch> decode(const QString &text)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject() || !doc.object().value(QStringLiteral("operations")).isArray())
        return std::nullopt;
    return OperationBatch::fromJson(doc.object());
}

} // namespace

std::optional<OperationBatch> firstBatch(const QString &text)
{
    const QStringList blocks = fencedBlocks(text);
    for (auto it = blocks.crbegin(); it != blocks.crend(); ++it)
        if (auto b = decode(*it))
            return b;
    const QStringList candidates = braceBalanced(text);
    for (auto it = candidates.crbegin(); it != candidates.crend(); ++it)
        if (auto b = decode(*it))
            return b;
    return std::nullopt;
}

QString prose(const QString &text)
{
    QStringList kept, fence;
    bool inFence = false;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.trimmed().startsWith(QLatin1String("```"))) {
            if (inFence) {
                if (!decode(fence.mid(1).join(QLatin1Char('\n'))))
                    kept << fence << line;
                inFence = false;
            } else {
                fence = {line};
                inFence = true;
            }
        } else if (inFence) {
            fence << line;
        } else {
            kept << line;
        }
    }
    if (inFence)
        kept << fence;
    QString result = kept.join(QLatin1Char('\n'));
    const QStringList candidates = braceBalanced(result);
    for (auto it = candidates.crbegin(); it != candidates.crend(); ++it) {
        if (decode(*it)) {
            result.remove(result.lastIndexOf(*it), it->size());
            break;
        }
    }
    return result.trimmed();
}

} // namespace AI::JsonExtractor
