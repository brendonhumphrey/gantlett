#include "ChatPane.h"

#include "Icons.h"
#include "InspectorWidgets.h"
#include "ai/Conversation.h"
#include "ai/Settings.h"
#include "model/Platform.h"

#include <QBuffer>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// Downscaled and re-encoded, so a phone photo of a whiteboard doesn't become megabytes of
// base64 in every request.
std::optional<AI::ImageAttachment> loadImage(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage img = reader.read();
    if (img.isNull())
        return std::nullopt;
    constexpr int kMaxEdge = 1568;
    if (std::max(img.width(), img.height()) > kMaxEdge)
        img = img.scaled(kMaxEdge, kMaxEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    const bool png = path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive);
    img.save(&buffer, png ? "PNG" : "JPEG", png ? -1 : 85);
    return AI::ImageAttachment{png ? QStringLiteral("image/png") : QStringLiteral("image/jpeg"), bytes.toBase64()};
}

} // namespace

ChatPane::ChatPane(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    m_header = new DisclosureHeader(QStringLiteral("Assistant"));
    m_header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_header, &QToolButton::toggled, this, &ChatPane::setExpanded);

    m_transcript = new QTextBrowser;
    m_transcript->setOpenLinks(false);
    m_transcript->setFrameShape(QFrame::NoFrame);
    m_transcript->viewport()->setAutoFillBackground(false);

    m_thinking = new QWidget;
    auto *tl = new QHBoxLayout(m_thinking);
    tl->setContentsMargins(6, 0, 6, 0);
    auto *spinner = new QProgressBar;
    spinner->setRange(0, 0);
    spinner->setMaximumHeight(6);
    spinner->setTextVisible(false);
    auto *cancel = new QPushButton(QStringLiteral("Cancel"));
    cancel->setFlat(true);
    connect(cancel, &QPushButton::clicked, this, [this] { conversation()->cancel(); });
    m_thinkingLabel = new QLabel(QStringLiteral("Thinking…"));
    m_thinkingLabel->setMinimumWidth(0);
    m_thinkingLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    tl->addWidget(m_thinkingLabel, 3);
    tl->addWidget(spinner, 1);
    tl->addWidget(cancel);

    m_attachment = new QLabel(QStringLiteral("Image attached"));
    m_attachment->setForegroundRole(QPalette::PlaceholderText);
    m_clearAttachment = new QToolButton;
    m_clearAttachment->setIcon(Icons::tool(Icons::Tool::Close));
    m_clearAttachment->setToolTip(QStringLiteral("Remove the image"));
    m_clearAttachment->setAutoRaise(true);
    connect(m_clearAttachment, &QToolButton::clicked, this, [this] { conversation()->clearAttachment(); });
    m_codebase = new QLabel;
    m_codebase->setForegroundRole(QPalette::PlaceholderText);
    m_codebase->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_clearCodebase = new QToolButton;
    m_clearCodebase->setIcon(Icons::tool(Icons::Tool::Close));
    m_clearCodebase->setToolTip(QStringLiteral("Stop planning against this folder"));
    m_clearCodebase->setAutoRaise(true);
    connect(m_clearCodebase, &QToolButton::clicked, this, [this] { conversation()->setCodebase({}); });
    auto *codebaseRow = new QHBoxLayout;
    codebaseRow->setContentsMargins(6, 0, 6, 0);
    codebaseRow->addWidget(m_codebase, 1);
    codebaseRow->addWidget(m_clearCodebase);

    auto *attachRow = new QHBoxLayout;
    attachRow->setContentsMargins(6, 0, 6, 0);
    attachRow->addWidget(m_attachment, 1);
    attachRow->addWidget(m_clearAttachment);

    auto *attach = toolButton(Icons::tool(Icons::Tool::AttachImage), QStringLiteral("Attach an image of a sketch"));
    connect(attach, &QToolButton::clicked, this, &ChatPane::pickImage);
    m_attachCodebase = toolButton(Icons::tool(Icons::Tool::AttachFolder),
                                  QStringLiteral("Attach a codebase to plan against (Claude Code CLI)"));
    connect(m_attachCodebase, &QToolButton::clicked, this, &ChatPane::pickCodebase);
    m_composer = new QPlainTextEdit;
    m_composer->setPlaceholderText(QStringLiteral("Describe the plan…"));
    m_composer->setFixedHeight(56);
    m_composer->installEventFilter(this);
    m_send = toolButton(Icons::tool(Icons::Tool::Send), QStringLiteral("Send (Enter). Shift+Enter starts a new line."));
    m_send->setAutoRaise(false);
    connect(m_send, &QToolButton::clicked, this, &ChatPane::sendIfPossible);
    connect(m_composer, &QPlainTextEdit::textChanged, this, &ChatPane::refresh);
    // The text takes the column's whole width, its buttons on a row beneath: the column is too
    // slender to give a line of text up to them.
    auto *composer = new QVBoxLayout;
    composer->setContentsMargins(6, 0, 6, 6);
    composer->setSpacing(4);
    composer->addWidget(m_composer);
    auto *composerButtons = new QHBoxLayout;
    composerButtons->setSpacing(2);
    composerButtons->addWidget(attach);
    composerButtons->addWidget(m_attachCodebase);
    composerButtons->addStretch(1);
    composerButtons->addWidget(m_send);
    composer->addLayout(composerButtons);

    m_body = new QWidget;
    auto *bl = new QVBoxLayout(m_body);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(4);
    bl->addWidget(m_transcript, 1);
    bl->addWidget(m_thinking);
    bl->addLayout(codebaseRow);
    bl->addLayout(attachRow);
    bl->addLayout(composer);

    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    l->addWidget(m_header);
    l->addWidget(m_body, 1);

    connect(m_doc, &Document::activeSheetChanged, this, &ChatPane::refresh);
    m_header->setChecked(AI::Settings::chatExpanded());
    setExpanded(m_header->isChecked());
    refresh();
}

AI::Conversation *ChatPane::conversation()
{
    const QUuid sheet = m_doc->project().activeSheetID;
    if (!m_conversations.contains(sheet)) {
        auto *c = new AI::Conversation(m_doc, sheet, this);
        c->confirm = [this](const AI::ApplyReport &report) {
            QMessageBox box(QMessageBox::Warning,
                            report.replacesChart ? QStringLiteral("Replace the chart?")
                                                 : QStringLiteral("Delete %1 item(s)?").arg(report.destructiveCount),
                            QString(), QMessageBox::Cancel, window());
            box.setText(box.windowTitle());
            // Worded as File ▸ Import words its own, since an assistant import costs the same.
            box.setInformativeText(
                report.replacesChart
                    ? QStringLiteral("The assistant wants to replace everything on this chart with the imported plan, including "
                                     "text, callouts, and other decorations, which the file can't carry. You can undo this "
                                     "afterward with %1.").arg(Platform::keys("Ctrl+Z"))
                    : QStringLiteral("The assistant wants to delete %1 item(s) from the chart. You can undo this afterward "
                                     "with %2.")
                          .arg(QString::number(report.destructiveCount), Platform::keys("Ctrl+Z")));
            QPushButton *go = box.addButton(report.replacesChart ? QStringLiteral("Replace Chart") : QStringLiteral("Delete"),
                                            QMessageBox::DestructiveRole);
            box.exec();
            return box.clickedButton() == go;
        };
        connect(c, &AI::Conversation::changed, this, [this, c] {
            if (c == conversation())
                refresh();
        });
        m_conversations.insert(sheet, c);
    }
    return m_conversations.value(sheet);
}

void ChatPane::setExpanded(bool expanded)
{
    m_body->setVisible(expanded);
    AI::Settings::setChatExpanded(expanded);
    setMaximumHeight(expanded ? QWIDGETSIZE_MAX : m_header->sizeHint().height());
}

void ChatPane::refresh()
{
    AI::Conversation *c = conversation();
    QString html;
    if (c->turns().isEmpty()) {
        html = QStringLiteral("<p style='color:#8E8E93'>Describe a plan as you would to a colleague: \"three week design "
                              "phase, then a six week build, with a go-live milestone at the end.\" You can attach a "
                              "sketch or a codebase too.</p>");
    }
    for (const AI::Turn &t : c->turns()) {
        const QString text = t.text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        switch (t.role) {
        case AI::Turn::Role::User:
            html += QStringLiteral("<p style='margin:6px 0'><b>You</b>%1<br>%2</p>")
                        .arg(t.hasImage ? QStringLiteral(" <span style='color:#8E8E93'>(image attached)</span>") : QString(), text);
            break;
        case AI::Turn::Role::Assistant:
            html += QStringLiteral("<p style='margin:6px 0'>%1</p>").arg(text);
            for (const QString &p : t.problems)
                html += QStringLiteral("<p style='margin:0 0 0 10px; color:#8E8E93; font-size:small'>⚠ %1</p>").arg(p.toHtmlEscaped());
            break;
        case AI::Turn::Role::System:
            html += QStringLiteral("<p style='margin:6px 0; color:%1'>%2</p>").arg(t.isError ? QStringLiteral("#D92923") : QStringLiteral("#8E8E93"), text);
            break;
        }
    }
    m_transcript->setHtml(html);
    m_transcript->verticalScrollBar()->setValue(m_transcript->verticalScrollBar()->maximum());
    m_thinking->setVisible(c->isSending());
    m_thinkingLabel->setText(c->progress().isEmpty() ? QStringLiteral("Thinking…") : c->progress() + QStringLiteral("…"));
    m_codebase->setVisible(!c->codebase().isEmpty());
    m_clearCodebase->setVisible(!c->codebase().isEmpty());
    m_clearCodebase->setEnabled(!c->isSending());
    m_attachCodebase->setEnabled(!c->isSending());
    m_codebase->setText(QStringLiteral("Codebase: ") + QFileInfo(c->codebase()).fileName());
    m_codebase->setToolTip(QStringLiteral("Plans are grounded in this folder, which the assistant can read but not change: %1")
                               .arg(c->codebase()));
    m_attachment->setVisible(c->hasAttachment());
    m_clearAttachment->setVisible(c->hasAttachment());
    m_composer->setReadOnly(c->isSending());
    m_send->setEnabled(!c->isSending() && !m_composer->toPlainText().trimmed().isEmpty());
}

void ChatPane::sendIfPossible()
{
    AI::Conversation *c = conversation();
    const QString text = m_composer->toPlainText().trimmed();
    if (text.isEmpty() || c->isSending())
        return;
    // Declined, nothing is sent and the message stays where it is.
    if (!allowedToSend())
        return;
    m_composer->clear();
    c->send(text);
}

bool ChatPane::allowedToSend()
{
    if (AI::Settings::consentGiven())
        return true;
    QMessageBox box(QMessageBox::Question, AI::Settings::kConsentTitle, AI::Settings::kConsentTitle, QMessageBox::NoButton, window());
    box.setInformativeText(AI::Settings::kConsentMessage);
    QPushButton *allow = box.addButton(QStringLiteral("Allow"), QMessageBox::AcceptRole);
    QPushButton *decline = box.addButton(QStringLiteral("Don't Allow"), QMessageBox::RejectRole);
    // Enter is what sent the message, so a second one mustn't agree to this unread.
    box.setDefaultButton(decline);
    box.setEscapeButton(decline);
    box.exec();
    if (box.clickedButton() != allow)
        return false;
    AI::Settings::setConsentGiven(true);
    return true;
}

void ChatPane::pickImage()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Attach a Sketch"), QString(),
                                                      QStringLiteral("Images (*.png *.jpg *.jpeg *.heic *.webp)"));
    if (path.isEmpty())
        return;
    if (const auto image = loadImage(path))
        conversation()->attachImage(*image);
    else
        QMessageBox::warning(this, QStringLiteral("Couldn't Attach That"), QStringLiteral("That file couldn't be read as an image."));
}

void ChatPane::pickCodebase()
{
    const QString path = QFileDialog::getExistingDirectory(this, QStringLiteral("Attach a Codebase"), conversation()->codebase());
    if (!path.isEmpty())
        conversation()->setCodebase(path);
}

bool ChatPane::eventFilter(QObject *watched, QEvent *event)
{
    // Enter sends; Shift+Enter is a new line.
    if (watched == m_composer && event->type() == QEvent::KeyPress) {
        const auto *k = static_cast<QKeyEvent *>(event);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && !(k->modifiers() & Qt::ShiftModifier)) {
            sendIfPossible();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
