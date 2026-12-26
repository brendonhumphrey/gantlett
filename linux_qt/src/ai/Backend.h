#pragma once

#include "ChartOperation.h"

#include <QObject>

// What a backend needs for one turn, and what it hands back (the Mac's AITurnRequest,
// AITurnResponse, and AIBackend). The two Claude backends produce the same batch from the
// same schema, so the rest of the app never needs to know which one answered.
namespace AI {

struct ImageAttachment {
    QString mediaType; // "image/png" or "image/jpeg"
    QByteArray base64;
};

struct Message {
    enum class Role { User, Assistant };
    Role role;
    QString text;
};

struct TurnRequest {
    QString systemPrompt;
    QVector<Message> history; // what was said, never a previous turn's chart
    QString userText;
    QString chartStateJSON;   // this turn's chart, always current
    QVector<ImageAttachment> images;
    QString modelID;
    QString codebasePath; // a folder of source code to read, for a backend that readsCodebases()
};

struct TurnResponse {
    QString assistantText;
    std::optional<OperationBatch> batch;
};

class Backend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    virtual QString displayName() const = 0;
    // A cheap check (a key present, the CLI findable) run before sending, so a
    // misconfiguration shows up as a clear message rather than a hang. Empty when fine.
    virtual QString preflight() const = 0;
    // Whether the backend can read an attached folder of source code, read-only, to plan
    // work on it. Only the Claude Code CLI can: it brings its own file tools.
    virtual bool readsCodebases() const { return false; }
    // Answers with finished() or failed(), exactly once, unless cancelled first.
    virtual void send(const TurnRequest &request) = 0;
    virtual void cancel() = 0;

signals:
    void finished(const AI::TurnResponse &response);
    void failed(const QString &message);
    // What the backend is doing while a long turn runs ("Reading src/main.cpp").
    void progress(const QString &step);
};

} // namespace AI
