#include "Conversation.h"

#include "ChartSnapshot.h"
#include "ClaudeBackends.h"
#include "JsonExtractor.h"
#include "PromptBuilder.h"
#include "Settings.h"
#include "doc/Document.h"
#include "model/Platform.h"
#include "model/Scheduler.h"
#include "model/ThemeLibrary.h"

namespace AI {

Conversation::Conversation(Document *doc, QUuid sheetID, QObject *parent) : QObject(parent), m_doc(doc), m_sheetID(sheetID) {}

void Conversation::attachImage(const ImageAttachment &image)
{
    m_image = image;
    emit changed();
}

void Conversation::setCodebase(const QString &path)
{
    m_codebase = path;
    emit changed();
}

void Conversation::clearAttachment()
{
    m_image.reset();
    emit changed();
}

QVector<Message> Conversation::history() const
{
    // What was said, folding in what the applier refused so the model learns from it
    // rather than repeating it. Never a previous turn's chart: only this turn's is sent.
    QVector<Message> out;
    for (const Turn &t : m_turns) {
        if (t.role == Turn::Role::User) {
            out.push_back({Message::Role::User, t.text});
        } else if (t.role == Turn::Role::Assistant) {
            QString text = t.text;
            if (!t.problems.isEmpty())
                text += QStringLiteral("\n[Not applied: %1]").arg(t.problems.join(QStringLiteral("; ")));
            out.push_back({Message::Role::Assistant, text});
        }
    }
    return out.mid(std::max<qsizetype>(0, out.size() - kMaxHistoryTurns));
}

void Conversation::send(const QString &raw)
{
    const QString text = raw.trimmed();
    if (text.isEmpty() || m_sending)
        return;
    const int index = m_doc->project().indexOf(m_sheetID);
    if (index < 0)
        return;
    const QVector<Message> previous = history();
    m_turns.push_back({Turn::Role::User, text, {}, false, m_image.has_value()});

    Backend *backend = nullptr;
    if (Settings::backendKind() == Settings::BackendKind::ApiKey)
        backend = new AnthropicBackend(Settings::apiKey(), Settings::modelID(), this);
    else
        backend = new ClaudeCliBackend(Settings::cliPathOverride(), Settings::modelID(), this);
    if (const QString problem = backend->preflight(); !problem.isEmpty()) {
        backend->deleteLater();
        fail(problem);
        return;
    }

    if (!m_codebase.isEmpty() && !backend->readsCodebases()) {
        const QString name = backend->displayName();
        backend->deleteLater();
        fail(QStringLiteral("%1 can't read a codebase. Choose the Claude Code CLI in %2, or remove the attached folder.").arg(name, Platform::settingsName()));
        return;
    }

    // Both backends here are Claude, which reads and writes other tabs.
    const ChartSnapshot::ProjectResult snapshot =
        ChartSnapshot::encode(m_doc->project(), m_sheetID, true, ChartSnapshot::kMaxEncodedLength, true, ThemeLibrary().themes());
    m_handles = snapshot.sheetHandles;
    TurnRequest request{PromptBuilder::systemPrompt(), previous, text, snapshot.json, {}, Settings::modelID(), m_codebase};
    if (m_image)
        request.images.push_back(*m_image);
    m_image.reset();

    m_backend = backend;
    m_sending = true;
    m_progress.clear();
    connect(backend, &Backend::progress, this, [this, backend](const QString &step) {
        if (m_backend == backend) {
            m_progress = step;
            emit changed();
        }
    });
    connect(backend, &Backend::finished, this, [this, backend](const TurnResponse &r) {
        backend->deleteLater();
        if (m_backend == backend)
            handleResponse(r);
    });
    connect(backend, &Backend::failed, this, [this, backend](const QString &message) {
        backend->deleteLater();
        if (m_backend == backend)
            fail(message);
    });
    emit changed();
    backend->send(request);
}

void Conversation::cancel()
{
    if (!m_sending)
        return;
    if (m_backend) {
        m_backend->cancel();
        m_backend->deleteLater();
    }
    m_backend = nullptr;
    m_sending = false;
    m_progress.clear();
    m_turns.push_back({Turn::Role::System, QStringLiteral("Cancelled."), {}, false, false});
    emit changed();
}

void Conversation::fail(const QString &message)
{
    m_backend = nullptr;
    m_sending = false;
    m_progress.clear();
    m_turns.push_back({Turn::Role::System, message, {}, true, false});
    emit changed();
}

void Conversation::handleResponse(const TurnResponse &response)
{
    m_backend = nullptr;
    m_sending = false;
    m_progress.clear();
    const int index = m_doc->project().indexOf(m_sheetID);
    // A reply shows its own summary when it has one; the CLI's raw text also carries the
    // JSON it was read from.
    const QString said = response.batch && !response.batch->summary.isEmpty() ? response.batch->summary
                                                                              : JsonExtractor::prose(response.assistantText);

    if (!response.batch || response.batch->operations.isEmpty() || index < 0 || !m_handles) {
        m_turns.push_back({Turn::Role::Assistant, said.isEmpty() ? QStringLiteral("(No changes.)") : said, {}, false, false});
        emit changed();
        return;
    }

    // Applied to the project as it is now, resolving references by the ids this turn's
    // snapshot handed out, so edits made while waiting aren't overwritten.
    const ChartModel &current = m_doc->project().sheets[index].chart;
    const ProjectApplyResult result =
        AI::apply(response.batch->operations, m_doc->project(), m_sheetID, *m_handles, ThemeLibrary().themes());
    const ApplyReport &report = result.report;

    if (report.isDestructive(current.items.size()) && confirm && !confirm(report)) {
        const QString declined = report.replacesChart
                                   ? QStringLiteral("Not applied: you declined to replace the chart with the imported plan.")
                                   : QStringLiteral("Not applied: you declined to confirm deleting %1 item(s).").arg(report.destructiveCount);
        m_turns.push_back({Turn::Role::Assistant, said, {declined}, false, false});
        emit changed();
        return;
    }

    if (report.applied > 0) {
        // One undo step however many tabs it reached. The conversation's own tab is in front
        // afterwards, so the conversation stays on screen; a tab it added appears in the strip.
        const QUuid sheet = m_sheetID;
        m_doc->applyProject(QStringLiteral("AI Edit"), [&](ChartProject &p) {
            p = result.project;
            for (ChartSheet &s : p.sheets)
                Scheduler::normalize(s.chart);
            p.activeSheetID = sheet;
        });
        QList<QUuid> selectable;
        for (const QUuid &id : report.created)
            if (m_doc->model().find(id))
                selectable << id;
        if (!selectable.isEmpty())
            m_doc->setSelection(Selection::ofItems(selectable));
    }
    const QString text = said.isEmpty() ? QStringLiteral("Applied %1 change(s).").arg(report.applied) : said;
    m_turns.push_back({Turn::Role::Assistant, text, report.problems, false, false});
    emit changed();
}

} // namespace AI
