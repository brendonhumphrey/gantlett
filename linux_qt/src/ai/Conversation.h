#pragma once

#include "Applier.h"
#include "Backend.h"

#include <QPointer>
#include <functional>

class Document;

// One assistant conversation, belonging to one tab (the Mac's AIConversation). A turn:
// snapshot the tab's chart, call whichever backend is configured, apply the reply through
// the applier, and commit the result as one undo step ("AI Edit"), so one Ctrl+Z reverts
// the whole reply. A reply that deletes many items or replaces the chart is confirmed first,
// and declining leaves the chart untouched.
namespace AI {

struct Turn {
    enum class Role { User, Assistant, System };
    Role role;
    QString text;
    QStringList problems; // parts of a reply the applier couldn't make, and why
    bool isError = false;
    bool hasImage = false;
};

class Conversation : public QObject
{
    Q_OBJECT
public:
    static constexpr int kMaxHistoryTurns = 12;

    Conversation(Document *doc, QUuid sheetID, QObject *parent = nullptr);

    const QVector<Turn> &turns() const { return m_turns; }
    bool isSending() const { return m_sending; }
    bool hasAttachment() const { return m_image.has_value(); }
    void attachImage(const ImageAttachment &image);
    void clearAttachment();
    // A folder of source code this conversation plans against, read-only, until removed.
    // Belongs to the conversation, not the document, since a path means nothing elsewhere.
    QString codebase() const { return m_codebase; }
    void setCodebase(const QString &path);
    // What the backend last said it was doing, while a turn runs.
    QString progress() const { return m_progress; }

    // Asked before a destructive-looking batch lands; returns whether to go ahead.
    std::function<bool(const ApplyReport &)> confirm;

    void send(const QString &text);
    void cancel();

signals:
    void changed();

private:
    void handleResponse(const TurnResponse &response);
    void fail(const QString &message);
    QVector<Message> history() const;

    Document *m_doc;
    QUuid m_sheetID;
    QVector<Turn> m_turns;
    std::optional<ImageAttachment> m_image;
    QString m_codebase, m_progress;
    bool m_sending = false;
    QPointer<Backend> m_backend;
    // The references this turn's snapshot handed out, for every tab.
    std::optional<QHash<QUuid, HandleTable>> m_handles;
};

} // namespace AI
