#pragma once

#include "doc/Document.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QTextBrowser;
class QToolButton;

namespace AI {
class Conversation;
}

// The assistant's collapsible pane under the palettes (the Mac's AIChatPaneView). Talking
// to it is like explaining a plan to a colleague, in free text with an optional sketch
// attached, and its replies land on the canvas as one undoable edit. Each tab keeps its own
// conversation, as it keeps its own zoom and scroll position.
class ChatPane : public QWidget
{
    Q_OBJECT
public:
    explicit ChatPane(Document *doc, QWidget *parent = nullptr);

    AI::Conversation *conversation();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void setExpanded(bool expanded);
    void refresh();
    void sendIfPossible();
    // Whether the chart may go to Anthropic, asking when it hasn't been allowed yet.
    bool allowedToSend();
    void pickImage();
    void pickCodebase();

    Document *m_doc;
    QHash<QUuid, AI::Conversation *> m_conversations;
    QToolButton *m_header;
    QWidget *m_body;
    QTextBrowser *m_transcript;
    QWidget *m_thinking;
    QLabel *m_thinkingLabel;
    QLabel *m_codebase;
    QToolButton *m_clearCodebase;
    QToolButton *m_attachCodebase;
    QLabel *m_attachment;
    QToolButton *m_clearAttachment;
    QPlainTextEdit *m_composer;
    QToolButton *m_send;
};
