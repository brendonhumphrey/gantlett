#include "Inspector.h"

#include "Icons.h"
#include "ResourcePalette.h"
#include "InspectorWidgets.h"
#include "MarkerPalette.h"
#include "model/Operations.h"
#include "model/Baseline.h"
#include "model/Deadlines.h"
#include "model/ChartCommand.h"
#include "model/CriticalPath.h"
#include "model/FileImport.h"
#include "model/GitLab.h"
#include "model/PlanSummary.h"
#include "model/ResourceUtilization.h"
#include "model/Scheduler.h"
#include "model/ThemeLibrary.h"
#include "net/GitLabClient.h"
#include "render/ChartMetrics.h"
#include "render/Geometry.h"
#include "render/LabelPlacement.h"
#include "render/TextRender.h"

#include <memory>
#include <QButtonGroup>
#include <QCheckBox>
#include <QLocale>
#include <QToolButton>
#include <QComboBox>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDial>
#include <QListWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>
#include <cmath>

namespace {

QDateEdit *dateEdit()
{
    auto *d = new QDateEdit;
    d->setCalendarPopup(true);
    d->setKeyboardTracking(false);
    d->setDisplayFormat(QStringLiteral("d MMM yyyy"));
    return d;
}

// The date `d` shows, committing any typing first: without keyboard tracking, date() lags
// the text until the field loses focus, which a click on a button beside it doesn't always
// cause (on the Mac a push button takes no focus), so what was added wasn't what was shown.
QDate committedDate(QDateEdit *d)
{
    d->interpretText();
    return d->date();
}

QSpinBox *intSpin(int min, int max, const QString &suffix = {})
{
    auto *s = new QSpinBox;
    s->setRange(min, max);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

QDoubleSpinBox *doubleSpin(double min, double max, double step, int decimals, const QString &suffix = {})
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setSingleStep(step);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

QWidget *hbox(std::initializer_list<QWidget *> widgets, bool stretch = true)
{
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(2);
    for (QWidget *c : widgets)
        l->addWidget(c);
    if (stretch)
        l->addStretch(1);
    return w;
}

// Combos size to their longest entry by default (e.g. a font name); keep them panel-width.
QComboBox *combo()
{
    auto *c = new QComboBox;
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setMinimumContentsLength(6);
    return c;
}

template <typename W, typename C, typename V, typename A>
void setQuietly(W *w, void (C::*setter)(V), A &&value)
{
    const QSignalBlocker b(w);
    (w->*setter)(std::forward<A>(value));
}

double maxSizeScale(ItemKind k)
{
    switch (k) {
    case ItemKind::Summary: return 0.96 / 0.5;
    case ItemKind::Separator: return 0.96 / 0.14;
    default: return 0.96 / 0.64;
    }
}

} // namespace

Inspector::Inspector(Document *doc, QWidget *parent)
    : QWidget(parent), m_doc(doc), m_title(new QLabel(this)), m_tabs(new QTabBar(this)), m_stack(new QStackedWidget(this))
{
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(0, 6, 0, 0);
    l->setSpacing(4);
    QFont tf = m_title->font();
    tf.setBold(true);
    m_title->setFont(tf);
    m_title->setAlignment(Qt::AlignHCenter);
    l->addWidget(m_title);
    m_tabs->setExpanding(true);
    m_tabs->setDocumentMode(true);
    m_tabs->setDrawBase(true);
    l->addWidget(m_tabs); // pinned to the top; only the page below scrolls
    l->addWidget(m_stack, 1);

    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        if (i < 0 || i >= m_pages.size())
            return;
        m_stack->setCurrentIndex(i);
        m_rememberedTab = m_tabNames.value(i);
        placeScroll();
    });
    connect(m_doc, &Document::selectionChanged, this, &Inspector::rebuild);
    connect(m_doc, &Document::modelChanged, this, [this] {
        if (structureKey() != m_key)
            rebuild();
        else
            refresh();
    });
    rebuild();
}

QString Inspector::structureKey() const
{
    const Selection &s = m_doc->selection();
    QStringList parts;
    const ChartModel &m = m_doc->model();
    for (const QUuid &id : s.items)
        if (const GanttItem *it = m.find(id))
            parts << id.toString() + Kinds::key(it->kind);
    // A lone task's allocation and effort mode decide which rows its Schedule tab has.
    if (s.items.size() == 1)
        if (const GanttItem *it = m.find(s.items.first()); it && ChartModel::canAllocate(*it)) {
            parts << QString::number(it->isEffortDriven());
            for (const Resource *r : m.assignedResources(*it))
                parts << r->id.toString() + r->name;
        }
    // A lone item's Deadline group has its date only while it has one.
    if (s.items.size() == 1)
        if (const GanttItem *it = m.find(s.items.first()); it && Deadlines::canHave(it->kind))
            parts << QString::number(it->deadline.has_value());
    // Its Repeat group has rows for how often and until when only while it repeats.
    if (s.items.size() == 1)
        if (const GanttItem *it = m.find(s.items.first()); it && Recurrences::canRepeat(it->kind))
            parts << (it->isRepeating() ? Recurrence::unitName(it->recurrence->unit) + QString::number(it->recurrence->end.isByCount())
                                        : QString());
    // The chart's Summary has a line for deadlines only while there are any.
    if (s.background)
        parts << QString::number(PlanSummary::compute(m).deadlines > 0);
    // Its Baseline group says which is compared, and has a name and buttons for it, only while
    // there's something to say; a lone item's says which once there are two.
    if (s.background || s.items.size() == 1)
        parts << QString::number(m.baselines.size() > 1) << QString::number(s.background && m.hasBaseline());
    // A lone box's Style tab has its gradient's rows only while it has one, and its opacity
    // and gradient only while it's filled.
    if (s.items.size() == 1)
        if (const GanttItem *it = m.find(s.items.first()); it && it->kind == ItemKind::Box)
            parts << QString::number(it->gradient.has_value()) << QString::number(it->isFilled);
    // A lone object's GitLab group is there only while it stands for something.
    if (s.items.size() == 1)
        if (const GanttItem *it = m.find(s.items.first()); it && it->external)
            parts << it->external->connection.toString() + it->external->kind + it->external->id + it->external->part;
    // The chart's has one for each connection.
    if (s.background) {
        if (const Connection *file = FileImport::connectionOn(m_doc->project(), m_doc->project().activeSheetID))
            parts << file->id.toString();
        for (const Connection &c : GitLab::connectionsOn(m_doc->project(), m_doc->project().activeSheetID))
            parts << c.id.toString();
    }
    parts << s.dependency.toString() << QString::number(s.background);
    // The chart's Holidays group has a row per holiday.
    if (s.background)
        for (const Holiday &h : m.holidays)
            parts << h.date.toString(Qt::ISODate) + h.name;
    if (const Resource *r = m.findResource(s.resource)) {
        parts << s.resource.toString();
        // Its Leave group has a row per period.
        for (const LeavePeriod &p : r->leave)
            parts << p.from.toString(Qt::ISODate) + p.to.toString(Qt::ISODate) + p.note;
    }
    if (m.findMarker(s.marker))
        parts << s.marker.toString();
    if (m.findSwimlane(s.swimlane))
        parts << s.swimlane.toString();
    // A lone item's Markers group has a row per marker, of a kind and with levels of its own.
    if (s.items.size() == 1 || !s.marker.isNull())
        for (const MarkerDefinition &d : m.markers)
            parts << d.id.toString() + Markers::kindKey(d.kind) + d.levels.join(QLatin1Char('/'));
    return parts.join(QLatin1Char('|'));
}

const GanttItem *Inspector::primary() const
{
    const QList<QUuid> sel = ids();
    return sel.isEmpty() ? nullptr : m_doc->model().find(sel.first());
}

void Inspector::edit(const QString &name, const std::function<void(GanttItem &)> &fn, const QString &mergeKey)
{
    const QList<QUuid> targets = ids();
    QStringList idKeys;
    for (const QUuid &id : targets)
        idKeys << id.toString();
    m_doc->apply(
        name,
        [&](ChartModel &m) {
            for (const QUuid &id : targets)
                if (GanttItem *it = m.find(id))
                    fn(*it);
            Ops::extendBounds(m);
        },
        mergeKey.isEmpty() ? QString() : mergeKey + idKeys.join(QString()));
}

void Inspector::refresh()
{
    for (FormPage *p : m_pages)
        p->refresh();
}

void Inspector::rebuild()
{
    const QString key = structureKey();
    if (key == m_key && !m_pages.isEmpty())
        return;
    m_key = key;

    for (int i = 0; i < m_stack->count(); ++i)
        if (auto *old = qobject_cast<QScrollArea *>(m_stack->widget(i)); old && old->property("placed").toBool())
            m_scrolls[m_title->text() + QLatin1Char('/') + m_tabNames.value(i)] = old->verticalScrollBar()->value();
    while (m_stack->count() > 0) {
        QWidget *w = m_stack->widget(0);
        m_stack->removeWidget(w);
        w->deleteLater();
    }
    m_pages.clear();
    m_tabNames.clear();
    {
        const QSignalBlocker b(m_tabs);
        while (m_tabs->count() > 0)
            m_tabs->removeTab(0);
    }

    const Selection &sel = m_doc->selection();
    const GanttItem *it = primary();
    QList<QPair<QString, FormPage *>> pages;
    if (sel.items.size() > 1) {
        m_title->setText(QStringLiteral("%1 Objects").arg(sel.items.size()));
        pages = {{QStringLiteral("Style"), buildStyle(true)}, {QStringLiteral("Arrange"), buildArrange(true)}};
    } else if (it) {
        m_title->setText(Kinds::displayName(it->kind));
        if (Kinds::isSchedule(it->kind))
            pages = {{QStringLiteral("Schedule"), buildSchedule()},
                     {QStringLiteral("Text"), buildText()},
                     {QStringLiteral("Style"), buildStyle(false)}};
        else
            pages = {{QStringLiteral("Text"), buildText()},
                     {QStringLiteral("Style"), buildStyle(false)},
                     {QStringLiteral("Arrange"), buildArrange(false)}};
    } else if (m_doc->model().findResource(sel.resource)) {
        m_title->setText(QStringLiteral("Resource"));
        pages = {{QStringLiteral("Resource"), buildResource()}};
    } else if (m_doc->model().findMarker(sel.marker)) {
        m_title->setText(QStringLiteral("Marker"));
        pages = {{QStringLiteral("Marker"), buildMarker()}};
    } else if (m_doc->model().findSwimlane(sel.swimlane)) {
        m_title->setText(QStringLiteral("Swimlane"));
        pages = {{QStringLiteral("Swimlane"), buildSwimlane()}};
    } else if (!sel.dependency.isNull() && m_doc->model().findDependency(sel.dependency)) {
        m_title->setText(QStringLiteral("Relationship"));
        pages = {{QStringLiteral("Relationship"), buildDependency()}};
    } else {
        m_title->setText(QStringLiteral("Chart"));
        pages = {{QStringLiteral("Chart"), buildBackground()}, {QStringLiteral("Style"), buildChartStyle()}};
    }

    const QSignalBlocker b(m_tabs);
    int needed = minimumWidth();
    for (const auto &[name, page] : pages) {
        page->finish();
        guardWheel(page);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(page);
        // Room for the page and the scroll bar beside it, since there's no scrolling sideways:
        // a wide font or a long marker name would otherwise cut the controls off at the edge.
        needed = std::max(needed, page->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width() + 2);
        m_stack->addWidget(scroll);
        m_tabs->addTab(name);
        m_tabNames << name;
        m_pages << page;
    }
    m_tabs->setVisible(pages.size() > 1);
    // Keynote behaviour: keep the remembered tab when the new selection offers it.
    int index = std::max<int>(0, int(m_tabNames.indexOf(m_rememberedTab)));
    m_tabs->setCurrentIndex(index);
    m_stack->setCurrentIndex(index);
    refresh();
    // It only ever grows, so the canvas doesn't shift about as the selection changes.
    setMinimumWidth(std::min(needed, maximumWidth()));
    placeScroll();
}

void Inspector::placeScroll()
{
    // A page has no height to scroll until it's been shown and laid out, so each is put back
    // where it was the first time it comes forward.
    QTimer::singleShot(0, this, [this] {
        auto *scroll = qobject_cast<QScrollArea *>(m_stack->currentWidget());
        if (!scroll || scroll->property("placed").toBool())
            return;
        scroll->setProperty("placed", true);
        scroll->verticalScrollBar()->setValue(m_scrolls.value(m_title->text() + QLatin1Char('/') + m_tabNames.value(m_stack->currentIndex())));
    });
}

void Inspector::addDelete(FormPage *page, const QString &label)
{
    page->group(QString());
    auto *del = new QPushButton(label);
    connect(del, &QPushButton::clicked, this, &Inspector::deleteRequested);
    page->wide(del);
    // A locked object isn't deleted by hand, nor a selection that's all locked.
    page->onRefresh([this, del] {
        bool allLocked = !ids().isEmpty();
        for (const QUuid &id : ids())
            if (const GanttItem *it = m_doc->model().find(id); it && !it->isLocked)
                allLocked = false;
        del->setEnabled(!allLocked);
    });
}

QList<QWidget *> Inspector::lockableFields(FormPage *page)
{
    // Every field on the page so far is position, size, or rotation, which a lock freezes.
    QList<QWidget *> guarded;
    for (QAbstractSpinBox *w : page->findChildren<QAbstractSpinBox *>())
        guarded.push_back(w);
    for (QDial *w : page->findChildren<QDial *>())
        guarded.push_back(w);
    return guarded;
}

void Inspector::addLock(FormPage *page, std::optional<QList<QWidget *>> fields)
{
    // The fields a lock freezes: those given, or everything on the page so far.
    const QList<QWidget *> guarded = fields ? *fields : lockableFields(page);
    auto *locked = new QCheckBox(QStringLiteral("Locked"));
    locked->setToolTip(QStringLiteral("A locked object can't be moved, resized, or deleted by hand."));
    page->wide(locked); // its group is headed "Lock"
    connect(locked, &QCheckBox::toggled, this, [this](bool on) {
        edit(on ? QStringLiteral("Lock") : QStringLiteral("Unlock"), [&](GanttItem &g) { g.isLocked = on; });
    });
    page->onRefresh([this, locked, guarded] {
        const GanttItem *p = primary();
        if (!p)
            return;
        setQuietly(locked, &QCheckBox::setChecked, p->isLocked);
        for (QWidget *w : guarded)
            w->setEnabled(!p->isLocked);
    });
}

// ---------------------------------------------------------------------------------------
// Schedule tab (task, milestone, summary)

FormPage *Inspector::buildSchedule()
{
    auto *page = new FormPage;
    const GanttItem *it = primary();
    const ItemKind kind = it->kind;
    const bool summary = kind == ItemKind::Summary;

    page->group(QStringLiteral("Timing"));
    if (summary) {
        auto *span = new QLabel;
        span->setWordWrap(true);
        page->row(QStringLiteral("Span"), span);
        auto *note = new QLabel(QStringLiteral("Derived from its children."));
        note->setForegroundRole(QPalette::PlaceholderText);
        page->wide(note);
        page->onRefresh([this, span] {
            if (const GanttItem *p = primary())
                span->setText(QStringLiteral("%1 – %2\n%3 days")
                                  .arg(QLocale().toString(p->start, QStringLiteral("d MMM yyyy")),
                                       QLocale().toString(p->finish().addDays(-1), QStringLiteral("d MMM yyyy")))
                                  .arg(p->duration));
        });
    } else {
        auto *start = dateEdit();
        page->row(kind == ItemKind::Milestone ? QStringLiteral("Date") : QStringLiteral("Start"), start);
        connect(start, &QDateEdit::dateChanged, this, [this](const QDate &d) {
            edit(QStringLiteral("Change Start"), [&](GanttItem &g) { g.start = d; });
        });
        page->onRefresh([this, start] {
            if (const GanttItem *p = primary())
                setQuietly(start, &QDateEdit::setDate, p->start);
        });
        if (kind == ItemKind::Task && it->isEffortDriven()) {
            // Derived from the hours, like a summary's span: shown, not set.
            auto *end = new QLabel;
            auto *dur = new QLabel;
            page->row(QStringLiteral("End"), end);
            page->row(QStringLiteral("Duration"), dur);
            page->onRefresh([this, end, dur] {
                if (const GanttItem *p = primary()) {
                    end->setText(QLocale().toString(p->finish().addDays(-1), QStringLiteral("d MMM yyyy")));
                    dur->setText(QStringLiteral("%1 days (from hours)").arg(p->duration));
                }
            });
        } else if (kind == ItemKind::Task && m_doc->model().isWorkingDayTask(*it)) {
            // A task with resources counts working days; its calendar span follows from them.
            const QUuid id = it->id;
            auto *end = dateEdit();
            auto *dur = intSpin(1, 100000, QString());
            auto *span = new QLabel;
            span->setForegroundRole(QPalette::PlaceholderText);
            span->setObjectName(QStringLiteral("workingDaySpan"));
            page->row(QStringLiteral("End"), end);
            page->row(QStringLiteral("Duration"), dur);
            page->wide(span);
            connect(end, &QDateEdit::dateChanged, this, [this, id](const QDate &d) {
                m_doc->apply(QStringLiteral("Change End"), [&](ChartModel &mm) {
                    if (GanttItem *g = mm.find(id)) {
                        g->duration = std::max<int>(1, int(g->start.daysTo(d)) + 1);
                        g->workDays = std::max(1, mm.workingDayCount(*g));
                    }
                });
            });
            connect(dur, &QSpinBox::valueChanged, this, [this, id](int v) {
                m_doc->apply(QStringLiteral("Change Duration"), [&](ChartModel &mm) {
                    if (GanttItem *g = mm.find(id))
                        g->workDays = std::max(1, v);
                }, QStringLiteral("duration") + id.toString());
            });
            page->onRefresh([this, end, dur, span] {
                if (const GanttItem *p = primary()) {
                    setQuietly(end, &QDateEdit::setDate, p->finish().addDays(-1));
                    setQuietly(dur, &QSpinBox::setValue, p->workDays.value_or(p->duration));
                    span->setText(QStringLiteral("working days · %1 calendar day%2").arg(p->duration).arg(p->duration == 1 ? "" : "s"));
                }
            });
        } else if (kind == ItemKind::Task) {
            auto *end = dateEdit();
            auto *dur = intSpin(1, 100000, QStringLiteral(" days"));
            page->row(QStringLiteral("End"), end);
            page->row(QStringLiteral("Duration"), dur);
            connect(end, &QDateEdit::dateChanged, this, [this](const QDate &d) {
                edit(QStringLiteral("Change End"), [&](GanttItem &g) { g.duration = std::max<int>(1, int(g.start.daysTo(d)) + 1); });
            });
            connect(dur, &QSpinBox::valueChanged, this, [this](int v) {
                edit(QStringLiteral("Change Duration"), [&](GanttItem &g) { g.duration = v; }, QStringLiteral("duration"));
            });
            page->onRefresh([this, end, dur] {
                if (const GanttItem *p = primary()) {
                    setQuietly(end, &QDateEdit::setDate, p->finish().addDays(-1));
                    setQuietly(dur, &QSpinBox::setValue, p->duration);
                }
            });
        }
    }

    {
        auto *onTimeline = new QCheckBox(QStringLiteral("On timeline band"));
        page->row(QStringLiteral("Timeline"), onTimeline);
        connect(onTimeline, &QCheckBox::toggled, this, [this](bool on) {
            edit(on ? QStringLiteral("Add to Timeline") : QStringLiteral("Remove from Timeline"),
                 [&](GanttItem &g) { g.showsOnTimeline = on; });
        });
        page->onRefresh([this, onTimeline] {
            if (const GanttItem *p = primary())
                setQuietly(onTimeline, &QCheckBox::setChecked, p->showsOnTimeline);
        });
    }
    // The timing fields a lock freezes; the Lock group itself sits at the end of the tab,
    // above Delete, since it's rarely needed (v0.68).
    const QList<QWidget *> lockedFields = lockableFields(page);

    if (Kinds::isConnectable(kind)) {
        // Shown whether or not the outline is on: it's a fact about the schedule.
        auto *slack = new QLabel;
        page->row(QStringLiteral("Slack"), slack);
        page->onRefresh([this, slack] {
            const GanttItem *p = primary();
            if (!p)
                return;
            const CriticalPathAnalysis analysis = CriticalPathAnalysis::compute(m_doc->model());
            const auto days = analysis.slack(p->id);
            const bool working = analysis.workingDaySlack.contains(p->id);
            if (!days) {
                slack->setText(QStringLiteral("—")); // caught in a dependency cycle
                slack->setStyleSheet(QString());
            } else if (*days <= 0) {
                // Past a deadline, or a link already broken.
                slack->setText(*days < 0 ? QStringLiteral("%1 day%2 over (critical)").arg(-*days).arg(*days == -1 ? "" : "s")
                                         : QStringLiteral("None (critical)"));
                slack->setStyleSheet(QStringLiteral("color: %1").arg(CriticalPathAnalysis::highlightColor().name()));
            } else {
                slack->setText(QStringLiteral("%1 %2day%3").arg(*days).arg(working ? QStringLiteral("working ") : QString()).arg(*days == 1 ? "" : "s"));
                slack->setStyleSheet(QString());
            }
        });
    }

    if (kind != ItemKind::Milestone) {
        page->group(QStringLiteral("Progress"));
        if (summary) {
            auto *pct = new QLabel;
            page->row(QStringLiteral("Complete"), pct);
            page->onRefresh([this, pct] {
                if (const GanttItem *p = primary())
                    pct->setText(QStringLiteral("%1%").arg(std::lround(p->percentComplete * 100)));
            });
        } else {
            auto *pct = new SliderField(0, 100, 0, QStringLiteral("%"));
            page->wide(pct);
            connect(pct, &SliderField::edited, this, [this](double v) {
                edit(QStringLiteral("Change Progress"), [&](GanttItem &g) { g.percentComplete = v / 100.0; },
                     QStringLiteral("progress"));
            });
            page->onRefresh([this, pct] {
                if (const GanttItem *p = primary())
                    pct->setValue(p->percentComplete * 100);
            });
        }
    }

    page->group(QStringLiteral("Placement"));
    auto *row = intSpin(0, 100000);
    page->row(QStringLiteral("Row"), row);
    connect(row, &QSpinBox::valueChanged, this, [this](int v) {
        const QList<QUuid> sel = ids();
        m_doc->apply(QStringLiteral("Change Row"), [&](ChartModel &m) {
            const GanttItem *p = m.find(sel.first());
            if (!p)
                return;
            // A summary carries its children with it.
            QSet<QUuid> moving{p->id};
            if (p->kind == ItemKind::Summary)
                moving.unite(Scheduler::descendants(m, p->id));
            Ops::moveItems(m, moving, 0, v - p->row);
        }, QStringLiteral("row") + sel.first().toString());
    });

    auto *parent = combo();
    page->row(QStringLiteral("Parent"), parent);
    connect(parent, &QComboBox::activated, this, [this, parent](int index) {
        const QUuid target = QUuid::fromString(parent->itemData(index).toString());
        const QUuid id = ids().first();
        m_doc->apply(QStringLiteral("Change Parent"), [&](ChartModel &m) { Ops::setParent(m, id, target); });
    });
    page->onRefresh([this, row, parent] {
        const GanttItem *p = primary();
        if (!p)
            return;
        setQuietly(row, &QSpinBox::setValue, p->row);
        const QSignalBlocker b(parent);
        parent->clear();
        parent->addItem(QStringLiteral("None"), QString());
        for (const GanttItem &s : m_doc->model().items)
            if (s.kind == ItemKind::Summary && Scheduler::canNest(m_doc->model(), p->id, s.id))
                parent->addItem(s.name, s.id.toString());
        const int i = parent->findData(p->parent.isNull() ? QString() : p->parent.toString());
        parent->setCurrentIndex(std::max(0, i));
    });

    addRepeatGroup(page);
    addDeadlineGroup(page);

    // Planned dates and variance, whether or not the chart draws its baseline: like slack,
    // a fact about the schedule.
    page->group(QStringLiteral("Baseline"));
    {
        // A milestone has no Finish row, and a label left out of the page would have no parent.
        auto *plannedStart = new QLabel, *varianceLabel = new QLabel;
        auto *plannedFinish = kind != ItemKind::Milestone ? new QLabel : nullptr;
        if (m_doc->model().baselines.size() > 1) {
            auto *comparedWith = new QLabel;
            comparedWith->setObjectName(QStringLiteral("comparedWith"));
            comparedWith->setForegroundRole(QPalette::PlaceholderText);
            page->row(QStringLiteral("Compared With"), comparedWith);
            page->onRefresh([this, comparedWith] {
                const QString name = Baseline::compared(m_doc->model()).value_or(ChartBaseline()).name;
                comparedWith->setText(comparedWith->fontMetrics().elidedText(name, Qt::ElideRight, 130));
                comparedWith->setToolTip(name);
            });
        }
        auto *none = new QLabel(QStringLiteral("Not baselined. Set one to record its planned dates."));
        none->setWordWrap(true);
        none->setForegroundRole(QPalette::PlaceholderText);
        page->row(QStringLiteral("Start"), plannedStart);
        if (plannedFinish)
            page->row(QStringLiteral("Finish"), plannedFinish);
        page->row(QStringLiteral("Variance"), varianceLabel);
        page->wide(none);
        auto *setButton = new QPushButton;
        page->wide(setButton);
        connect(setButton, &QPushButton::clicked, this, [this] {
            const QSet<QUuid> scope{ids().first()};
            m_doc->apply(QStringLiteral("Set Baseline"), [&](ChartModel &m) { Baseline::set(m, &scope); });
        });
        page->onRefresh([this, plannedStart, plannedFinish, varianceLabel, none, setButton] {
            const GanttItem *p = primary();
            if (!p)
                return;
            const auto v = Baseline::variance(*p);
            for (QLabel *label : {plannedStart, plannedFinish, varianceLabel})
                if (label)
                    label->setEnabled(v.has_value());
            none->setVisible(!v);
            setButton->setText(v ? QStringLiteral("Update Baseline") : QStringLiteral("Set Baseline"));
            if (!v) {
                plannedStart->setText(QStringLiteral("—"));
                if (plannedFinish)
                    plannedFinish->setText(QStringLiteral("—"));
                varianceLabel->setText(QStringLiteral("—"));
                varianceLabel->setStyleSheet(QString());
                return;
            }
            plannedStart->setText(QLocale().toString(*p->baselineStart, QStringLiteral("d MMM yyyy")));
            // The last day planned, not the midnight after it.
            if (plannedFinish)
                plannedFinish->setText(QLocale().toString(p->baselineFinish->addDays(-1), QStringLiteral("d MMM yyyy")));
            varianceLabel->setText(Baseline::Variance::describe(v->finish));
            varianceLabel->setStyleSheet(v->isLate()    ? QStringLiteral("color: #D92923")
                                         : v->isEarly() ? QStringLiteral("color: #2E9E45")
                                                        : QString());
        });
    }

    if (Markers::canCarry(kind))
        addMarkerGroups(page);

    if (ChartModel::canAllocate(*it))
        addResourceGroups(page);

    if (summary) {
        auto *ungroup = new QPushButton(QStringLiteral("Ungroup"));
        connect(ungroup, &QPushButton::clicked, this, &Inspector::ungroupRequested);
        page->wide(ungroup);
    }
    addGitLabGroup(page);
    page->group(QStringLiteral("Lock"));
    addLock(page, lockedFields);
    addDelete(page);
    return page;
}

// How often this happens, and until when. The dates above are the first occurrence's.
void Inspector::addRepeatGroup(FormPage *page)
{
    const GanttItem *it = primary();
    if (!it || !Recurrences::canRepeat(it->kind))
        return;
    const QUuid id = it->id;
    page->group(QStringLiteral("Repeat"));
    QList<QWidget *> fields;
    auto combo = [&](const QString &label, const char *name, const QStringList &choices) {
        auto *box = new QComboBox;
        box->setObjectName(QLatin1String(name));
        box->setAccessibleName(label);
        box->addItems(choices);
        page->row(label, box);
        fields << box;
        return box;
    };
    // Applies a change to the rule as it stands, as one step.
    auto change = [this, id](const std::function<Recurrence(const ChartModel &, const GanttItem &)> &to, const QString &mergeKey = {}) {
        const ChartModel &now = m_doc->model();
        const GanttItem *g = now.find(id);
        if (!g || !g->isRepeating())
            return;
        const Recurrence rule = to(now, *g);
        if (rule == *g->recurrence)
            return;
        m_doc->apply(QStringLiteral("Set Repeat"), [&](ChartModel &m) { m.setRecurrence(id, rule); },
                     mergeKey.isEmpty() ? QString() : mergeKey + id.toString());
    };

    auto *repeats = combo(QStringLiteral("Repeats"), "repeats",
                          {QStringLiteral("Never"), QStringLiteral("Daily"), QStringLiteral("Weekly"), QStringLiteral("Monthly")});
    // Changing the unit keeps the rest of the rule.
    connect(repeats, &QComboBox::activated, this, [this, id](int index) {
        const ChartModel &now = m_doc->model();
        const GanttItem *g = now.find(id);
        if (!g || index == (g->isRepeating() ? int(g->recurrence->unit) + 1 : 0))
            return;
        std::optional<Recurrence> rule;
        if (index > 0) {
            const auto unit = Recurrence::Unit(index - 1);
            rule = g->isRepeating() ? Recurrence::make(unit, g->recurrence->end, g->recurrence->every) : now.startingRecurrence(*g, unit);
        }
        m_doc->apply(rule ? QStringLiteral("Set Repeat") : QStringLiteral("Stop Repeating"), [&](ChartModel &m) { m.setRecurrence(id, rule); });
    });

    QSpinBox *every = nullptr, *times = nullptr;
    QComboBox *on = nullptr, *ends = nullptr;
    QDateEdit *until = nullptr;
    QLabel *result = nullptr;
    if (it->isRepeating()) {
        const Recurrence rule = *it->recurrence;
        every = intSpin(Recurrence::kMinEvery, Recurrence::kMaxEvery);
        every->setObjectName(QStringLiteral("repeatEvery"));
        page->row(QStringLiteral("Every (%1)").arg(Recurrence::unitName(rule.unit)), every);
        fields << every;
        connect(every, &QSpinBox::valueChanged, this, [change](int v) {
            change([v](const ChartModel &, const GanttItem &g) {
                return Recurrence::make(g.recurrence->unit, g.recurrence->end, v, g.recurrence->byWeekday);
            }, QStringLiteral("repeatEvery"));
        });
        if (rule.unit == Recurrence::Unit::Months) {
            on = combo(QStringLiteral("On"), "repeatOn", {QString(), QString()});
            connect(on, &QComboBox::activated, this, [change](int index) {
                change([index](const ChartModel &, const GanttItem &g) {
                    return Recurrence::make(g.recurrence->unit, g.recurrence->end, g.recurrence->every, index == 1);
                });
            });
        }
        ends = combo(QStringLiteral("Ends"), "repeatEnds", {QStringLiteral("On Date"), QStringLiteral("After")});
        // Switching how it ends keeps the occurrences there are.
        connect(ends, &QComboBox::activated, this, [change](int index) {
            change([index](const ChartModel &m, const GanttItem &g) {
                if (g.recurrence->end.isByCount() == (index == 1))
                    return *g.recurrence;
                const QVector<GanttItem> series = m.occurrences(g);
                return Recurrence::make(g.recurrence->unit,
                                        index == 1 ? Recurrence::End::after(int(series.size())) : Recurrence::End::onDate(series.last().start),
                                        g.recurrence->every, g.recurrence->byWeekday);
            });
        });
        if (rule.end.isByCount()) {
            times = intSpin(1, Recurrence::kLimit);
            times->setObjectName(QStringLiteral("repeatTimes"));
            page->row(QStringLiteral("Times"), times);
            fields << times;
            connect(times, &QSpinBox::valueChanged, this, [change](int v) {
                change([v](const ChartModel &, const GanttItem &g) {
                    return Recurrence::make(g.recurrence->unit, Recurrence::End::after(v), g.recurrence->every, g.recurrence->byWeekday);
                }, QStringLiteral("repeatTimes"));
            });
        } else {
            until = dateEdit();
            until->setObjectName(QStringLiteral("repeatUntil"));
            page->row(QStringLiteral("Date"), until);
            fields << until;
            connect(until, &QDateEdit::dateChanged, this, [change](const QDate &d) {
                change([d](const ChartModel &, const GanttItem &g) {
                    return Recurrence::make(g.recurrence->unit, Recurrence::End::onDate(d), g.recurrence->every, g.recurrence->byWeekday);
                });
            });
        }
        result = new QLabel;
        result->setObjectName(QStringLiteral("repeatResult"));
        result->setForegroundRole(QPalette::PlaceholderText);
        result->setWordWrap(true);
        page->wide(result);
        auto *separate = new QPushButton(QStringLiteral("Separate Occurrences"));
        separate->setObjectName(QStringLiteral("separateOccurrences"));
        separate->setToolTip(QStringLiteral("Make each one an object of its own, to move or change by itself"));
        page->wide(separate);
        fields << separate;
        connect(separate, &QPushButton::clicked, this, [this, id] {
            const ChartCommand command = ChartCommand::separateOccurrences({id});
            if (const auto done = command.run(m_doc->model()))
                m_doc->apply(done->actionName, [&](ChartModel &m) { m = done->chart; });
        });
    }

    page->onRefresh([=, this] {
        const GanttItem *p = primary();
        if (!p)
            return;
        setQuietly(repeats, &QComboBox::setCurrentIndex, p->isRepeating() ? int(p->recurrence->unit) + 1 : 0);
        for (QWidget *w : fields)
            w->setEnabled(!p->isLocked);
        if (!p->isRepeating() || !every)
            return;
        setQuietly(every, &QSpinBox::setValue, p->recurrence->every);
        if (on) {
            static const QStringList which{QStringLiteral("First"), QStringLiteral("Second"), QStringLiteral("Third"),
                                           QStringLiteral("Fourth"), QStringLiteral("Last")};
            on->setItemText(0, QStringLiteral("Day %1").arg(p->start.day()));
            on->setItemText(1, which[(p->start.day() - 1) / 7] + QLatin1Char(' ') + QLocale().dayName(p->start.dayOfWeek()));
            setQuietly(on, &QComboBox::setCurrentIndex, p->recurrence->byWeekday ? 1 : 0);
        }
        setQuietly(ends, &QComboBox::setCurrentIndex, p->recurrence->end.isByCount() ? 1 : 0);
        if (times && p->recurrence->end.isByCount())
            setQuietly(times, &QSpinBox::setValue, p->recurrence->end.times);
        if (until && !p->recurrence->end.isByCount())
            setQuietly(until, &QDateEdit::setDate, p->recurrence->end.until);
        const QVector<GanttItem> series = m_doc->model().occurrences(*p);
        result->setText(series.size() > 1 ? QStringLiteral("%1 times, the last on %2")
                                                .arg(series.size())
                                                .arg(QLocale().toString(series.last().start, QStringLiteral("d MMM yyyy")))
                                          : QStringLiteral("Ends before it can repeat."));
    });
}

// The day this must be finished by, and whether it is. Works on a locked item, as a baseline
// does: lock is about handling.
void Inspector::addDeadlineGroup(FormPage *page)
{
    const GanttItem *it = primary();
    if (!it || !Deadlines::canHave(it->kind))
        return;
    const QUuid id = it->id;
    page->group(QStringLiteral("Deadline"));
    auto *has = new QCheckBox;
    has->setObjectName(QStringLiteral("hasDeadline"));
    has->setAccessibleName(QStringLiteral("Finish By"));
    page->row(QStringLiteral("Finish By"), has);
    // Switched on, a deadline starts at the item's own last day, so met.
    connect(has, &QCheckBox::toggled, this, [this, id](bool on) {
        m_doc->apply(on ? QStringLiteral("Set Deadline") : QStringLiteral("Remove Deadline"), [&](ChartModel &m) {
            if (const GanttItem *g = m.find(id))
                Deadlines::set(m, id, on ? std::optional(Deadlines::lastDay(*g)) : std::nullopt);
        });
    });
    QDateEdit *date = nullptr;
    QLabel *status = nullptr;
    if (it->deadline) {
        date = dateEdit();
        date->setObjectName(QStringLiteral("deadlineDate"));
        page->row(QStringLiteral("Date"), date);
        status = new QLabel;
        status->setObjectName(QStringLiteral("deadlineStatus"));
        page->wide(status);
        connect(date, &QDateEdit::dateChanged, this, [this, id](const QDate &d) {
            m_doc->apply(QStringLiteral("Set Deadline"), [&](ChartModel &m) { Deadlines::set(m, id, d); });
        });
    }
    page->onRefresh([this, has, date, status] {
        const GanttItem *p = primary();
        if (!p)
            return;
        setQuietly(has, &QCheckBox::setChecked, p->deadline.has_value());
        const auto s = Deadlines::status(m_doc->model(), *p);
        if (!date || !s)
            return;
        setQuietly(date, &QDateEdit::setDate, *p->deadline);
        status->setText(s->description());
        status->setForegroundRole(s->isMissed() ? QPalette::WindowText : QPalette::PlaceholderText);
        status->setStyleSheet(s->isMissed() ? QStringLiteral("color: %1").arg(CriticalPathAnalysis::highlightColor().name()) : QString());
    });
}

// ---------------------------------------------------------------------------------------
// Text tab

FormPage *Inspector::buildText()
{
    auto *page = new FormPage;
    const GanttItem *it = primary();
    const ItemKind kind = it->kind;

    auto addNotes = [this, page] {
        page->group(QStringLiteral("Notes"));
        auto *notes = new CommitTextEdit;
        notes->setPlaceholderText(QStringLiteral("Notes"));
        page->wide(notes);
        connect(notes, &CommitTextEdit::committed, this, [this](const QString &s) {
            edit(QStringLiteral("Edit Notes"), [&](GanttItem &g) { g.notes = s; });
        });
        page->onRefresh([this, notes] {
            if (const GanttItem *p = primary())
                notes->setTextIfIdle(p->notes);
        });
    };

    // A box draws no label, so its name is only what identifies it: no type controls.
    page->group(kind == ItemKind::Box ? QStringLiteral("Name") : QStringLiteral("Label"));
    if (Kinds::isMultiline(kind)) {
        auto *text = new CommitTextEdit;
        page->wide(text);
        connect(text, &CommitTextEdit::committed, this, [this](const QString &s) {
            edit(QStringLiteral("Rename"), [&](GanttItem &g) { g.name = s; });
        });
        page->onRefresh([this, text] {
            if (const GanttItem *p = primary())
                text->setTextIfIdle(p->name);
        });
    } else {
        auto *text = new QLineEdit;
        page->wide(text);
        connect(text, &QLineEdit::editingFinished, this, [this, text] {
            edit(QStringLiteral("Rename"), [&](GanttItem &g) { g.name = text->text(); });
        });
        page->onRefresh([this, text] {
            if (const GanttItem *p = primary(); p && !text->hasFocus())
                setQuietly(text, &QLineEdit::setText, p->name);
        });
    }

    // Where a schedule item's label goes; Automatic follows the chart's default, and says
    // what that chose for this item.
    if (Kinds::isSchedule(kind)) {
        auto *position = combo();
        position->setObjectName(QStringLiteral("labelPosition"));
        for (LabelPosition p : LabelPositions::kAll)
            position->addItem(LabelPositions::displayName(p), int(p));
        page->row(QStringLiteral("Position"), position);
        connect(position, &QComboBox::activated, this, [this, position](int index) {
            const auto p = LabelPosition(position->itemData(index).toInt());
            edit(QStringLiteral("Change Label Position"),
                 [&](GanttItem &g) { g.labelPosition = p == LabelPosition::Automatic ? std::nullopt : std::optional(p); });
        });
        page->onRefresh([this, position] {
            const GanttItem *p = primary();
            if (!p)
                return;
            GanttItem automatic = *p;
            automatic.labelPosition.reset();
            const ChartModel &m = m_doc->model();
            const auto placed = LabelPlacement::place(m, automatic, ChartMetrics::forModel(m));
            QString spot = QStringLiteral("Inside");
            if (placed) {
                switch (placed->spot) {
                case LabelPlacement::Spot::Inside: spot = QStringLiteral("Inside"); break;
                case LabelPlacement::Spot::Beside: spot = QStringLiteral("Beside"); break;
                case LabelPlacement::Spot::Before: spot = QStringLiteral("Before"); break;
                case LabelPlacement::Spot::Above: spot = QStringLiteral("Above"); break;
                case LabelPlacement::Spot::Hidden: spot = QStringLiteral("Hidden"); break;
                }
            }
            position->setItemText(0, QStringLiteral("Automatic (%1)").arg(spot));
            setQuietly(position, &QComboBox::setCurrentIndex,
                       position->findData(int(p->labelPosition.value_or(LabelPosition::Automatic))));
        });
    }

    if (kind == ItemKind::Box) {
        addNotes();
        addDelete(page);
        return page;
    }

    // Font.
    page->group(QStringLiteral("Font"));
    auto *family = combo();
    family->addItem(QStringLiteral("Default"), QString());
    for (const QString &f : QFontDatabase::families())
        family->addItem(f, f);
    family->setMaxVisibleItems(20);
    page->wide(family);

    auto *typeface = combo();
    auto *size = doubleSpin(0, 400, 1, 1, QStringLiteral(" pt"));
    size->setSpecialValueText(QStringLiteral("Auto"));
    page->wide(captionedPair(typeface, QStringLiteral("Typeface"), size, QStringLiteral("Size")));

    auto *bold = toolButton(QIcon(), QStringLiteral("Bold"), true);
    bold->setText(QStringLiteral("B"));
    auto *italic = toolButton(QIcon(), QStringLiteral("Italic"), true);
    italic->setText(QStringLiteral("I"));
    auto *underline = toolButton(QIcon(), QStringLiteral("Underline"), true);
    underline->setText(QStringLiteral("U"));
    auto *strike = toolButton(QIcon(), QStringLiteral("Strikethrough"), true);
    strike->setText(QStringLiteral("S"));
    {
        QFont f = bold->font();
        f.setBold(true);
        bold->setFont(f);
        f = italic->font();
        f.setItalic(true);
        italic->setFont(f);
        f = underline->font();
        f.setUnderline(true);
        underline->setFont(f);
        f = strike->font();
        f.setStrikeOut(true);
        strike->setFont(f);
    }
    auto *textColor = new ColorWell;
    auto *resetColor = new QToolButton;
    resetColor->setText(QStringLiteral("Default"));
    resetColor->setAutoRaise(true);
    page->row(QStringLiteral("Style"), hbox({bold, italic, underline, strike}));
    page->row(QStringLiteral("Colour"), hbox({textColor, resetColor}, false));

    connect(family, &QComboBox::activated, this, [this, family](int i) {
        const QString f = family->itemData(i).toString();
        edit(QStringLiteral("Change Font"), [&](GanttItem &g) {
            if (f.isEmpty())
                g.text.fontFamily.reset();
            else
                g.text.fontFamily = f;
            if (g.text.typeface && !QFontDatabase::styles(TextRender::effectiveFamily(g.text)).contains(*g.text.typeface))
                g.text.typeface.reset();
        });
    });
    connect(typeface, &QComboBox::activated, this, [this, typeface](int i) {
        const QString t = typeface->itemData(i).toString();
        edit(QStringLiteral("Change Typeface"), [&](GanttItem &g) {
            if (t.isEmpty())
                g.text.typeface.reset();
            else
                g.text.typeface = t;
        });
    });
    connect(size, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        edit(QStringLiteral("Change Font Size"), [&](GanttItem &g) {
            if (v <= 0)
                g.text.pointSize.reset();
            else
                g.text.pointSize = v;
        }, QStringLiteral("fontSize"));
    });
    // Bold is the typeface's Bold entry, so the two controls can never disagree.
    connect(bold, &QToolButton::toggled, this, [this](bool on) {
        edit(on ? QStringLiteral("Bold") : QStringLiteral("Remove Bold"), [&](GanttItem &g) {
            if (on)
                g.text.typeface = QStringLiteral("Bold");
            else if (g.defaultFontWeight() >= QFont::DemiBold)
                g.text.typeface = QStringLiteral("Regular");
            else
                g.text.typeface.reset();
        });
    });
    connect(italic, &QToolButton::toggled, this, [this](bool on) {
        edit(QStringLiteral("Italic"), [&](GanttItem &g) { g.text.italic = on; });
    });
    connect(underline, &QToolButton::toggled, this, [this](bool on) {
        edit(QStringLiteral("Underline"), [&](GanttItem &g) { g.text.underline = on; });
    });
    connect(strike, &QToolButton::toggled, this, [this](bool on) {
        edit(QStringLiteral("Strikethrough"), [&](GanttItem &g) { g.text.strikethrough = on; });
    });
    connect(textColor, &ColorWell::colorPicked, this, [this](const QColor &c) {
        edit(QStringLiteral("Change Text Colour"), [&](GanttItem &g) { g.text.textColor = c; });
    });
    connect(resetColor, &QToolButton::clicked, this, [this] {
        edit(QStringLiteral("Reset Text Colour"), [&](GanttItem &g) { g.text.textColor.reset(); });
    });
    page->onRefresh([=, this] {
        const GanttItem *p = primary();
        if (!p)
            return;
        {
            const QSignalBlocker b(family);
            family->setCurrentIndex(std::max(0, family->findData(p->text.fontFamily.value_or(QString()))));
        }
        {
            const QSignalBlocker b(typeface);
            typeface->clear();
            typeface->addItem(QStringLiteral("Default"), QString());
            for (const QString &s : QFontDatabase::styles(TextRender::effectiveFamily(p->text)))
                typeface->addItem(s, s);
            if (p->text.typeface && typeface->findData(*p->text.typeface) < 0)
                typeface->addItem(*p->text.typeface, *p->text.typeface);
            typeface->setCurrentIndex(std::max(0, typeface->findData(p->text.typeface.value_or(QString()))));
        }
        setQuietly(size, &QDoubleSpinBox::setValue, p->text.pointSize.value_or(0.0));
        setQuietly(bold, &QToolButton::setChecked, TextRender::resolvedWeight(*p) >= QFont::DemiBold);
        setQuietly(italic, &QToolButton::setChecked, p->text.italic);
        setQuietly(underline, &QToolButton::setChecked, p->text.underline);
        setQuietly(strike, &QToolButton::setChecked, p->text.strikethrough);
        textColor->setColor(p->text.textColor.value_or(p->defaultTextColor(m_doc->model().theme)));
        resetColor->setEnabled(p->text.textColor.has_value());
    });

    // Alignment.
    const bool hasHAlign = kind == ItemKind::Task || kind == ItemKind::Separator || Kinds::hasBoxText(kind);
    if (hasHAlign) {
        page->group(QStringLiteral("Alignment"));
        auto *hGroup = new QButtonGroup(page);
        auto *left = toolButton(Icons::tool(Icons::Tool::TextLeft), QStringLiteral("Align Left"), true);
        auto *center = toolButton(Icons::tool(Icons::Tool::TextCenter), QStringLiteral("Centre"), true);
        auto *right = toolButton(Icons::tool(Icons::Tool::TextRight), QStringLiteral("Align Right"), true);
        hGroup->addButton(left, int(HAlign::Left));
        hGroup->addButton(center, int(HAlign::Center));
        hGroup->addButton(right, int(HAlign::Right));
        QWidget *row = nullptr;
        QButtonGroup *vGroup = nullptr;
        if (Kinds::hasBoxText(kind)) {
            vGroup = new QButtonGroup(page);
            auto *top = toolButton(Icons::tool(Icons::Tool::TextTop), QStringLiteral("Top"), true);
            auto *mid = toolButton(Icons::tool(Icons::Tool::TextMiddle), QStringLiteral("Middle"), true);
            auto *bot = toolButton(Icons::tool(Icons::Tool::TextBottom), QStringLiteral("Bottom"), true);
            vGroup->addButton(top, int(VAlign::Top));
            vGroup->addButton(mid, int(VAlign::Middle));
            vGroup->addButton(bot, int(VAlign::Bottom));
            auto *spacer = new QWidget;
            spacer->setFixedWidth(10);
            row = hbox({left, center, right, spacer, top, mid, bot});
        } else {
            row = hbox({left, center, right});
        }
        page->wide(row);
        connect(hGroup, &QButtonGroup::idClicked, this, [this](int id) {
            edit(QStringLiteral("Align Text"), [&](GanttItem &g) { g.text.hAlign = HAlign(id); });
        });
        if (vGroup)
            connect(vGroup, &QButtonGroup::idClicked, this, [this](int id) {
                edit(QStringLiteral("Align Text"), [&](GanttItem &g) { g.text.vAlign = VAlign(id); });
            });
        page->onRefresh([this, hGroup, vGroup] {
            const GanttItem *p = primary();
            if (!p)
                return;
            hGroup->button(int(p->effectiveHAlign()))->setChecked(true);
            if (vGroup)
                vGroup->button(int(p->effectiveVAlign()))->setChecked(true);
        });
    }

    if (Kinds::isMultiline(kind)) {
        page->group(QStringLiteral("Spacing"));
        auto *spacing = doubleSpin(0, 4, 0.1, 2, QStringLiteral("×"));
        spacing->setSpecialValueText(QStringLiteral("Auto"));
        page->row(QStringLiteral("Lines"), spacing);
        connect(spacing, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            edit(QStringLiteral("Change Line Spacing"), [&](GanttItem &g) {
                if (v <= 0)
                    g.text.lineSpacing.reset();
                else
                    g.text.lineSpacing = std::max(0.5, v);
            }, QStringLiteral("lineSpacing"));
        });
        page->onRefresh([this, spacing] {
            if (const GanttItem *p = primary())
                setQuietly(spacing, &QDoubleSpinBox::setValue, p->text.lineSpacing.value_or(0.0));
        });
    }

    addNotes();
    addDelete(page);
    return page;
}

// ---------------------------------------------------------------------------------------
// Style tab

FormPage *Inspector::buildStyle(bool multi)
{
    auto *page = new FormPage;

    page->group(QStringLiteral("Shape Styles"));
    auto *swatches = new SwatchGrid;
    page->wide(swatches);
    connect(swatches, &SwatchGrid::picked, this, [this](const ThemeColor &ref) {
        // The colour itself is resolved from the theme as the edit lands (Scheduler::normalize).
        edit(QStringLiteral("Change Colour"), [&](GanttItem &g) { g.themeColor = ref; });
    });

    page->group(QStringLiteral("Colour"));
    auto *well = new ColorWell;
    page->row(QStringLiteral("Fill"), well);
    connect(well, &ColorWell::colorPicked, this, [this](const QColor &c) {
        edit(QStringLiteral("Change Colour"), [&](GanttItem &g) {
            g.themeColor = ThemeColor::custom();
            g.color = c;
        });
    });

    // A box's fill can be switched off, leaving an outline-only frame.
    const GanttItem *lone = multi ? nullptr : primary();
    const bool unfilledBox = lone && lone->kind == ItemKind::Box && !lone->isFilled;
    if (lone && lone->kind == ItemKind::Box) {
        page->group(QStringLiteral("Fill"));
        auto *filled = new QCheckBox(QStringLiteral("Fill"));
        page->wide(filled);
        connect(filled, &QCheckBox::toggled, this, [this](bool v) {
            edit(v ? QStringLiteral("Fill Box") : QStringLiteral("Remove Fill"), [&](GanttItem &g) { g.setFilled(v); });
        });
        page->onRefresh([this, filled] {
            if (const GanttItem *p = primary())
                setQuietly(filled, &QCheckBox::setChecked, p->isFilled);
        });
    }

    // Opacity fades only a box's fill, so an unfilled box has none.
    SliderField *opacity = nullptr;
    if (!unfilledBox) {
        page->group(QStringLiteral("Opacity"));
        opacity = new SliderField(0, 100, 0, QStringLiteral("%"));
        page->wide(opacity);
        connect(opacity, &SliderField::edited, this, [this](double v) {
            edit(QStringLiteral("Change Opacity"), [&](GanttItem &g) { g.opacity = v / 100.0; }, QStringLiteral("opacity"));
        });
    }
    page->onRefresh([this, well, opacity, swatches] {
        // The selection's shared colour reference, for the swatch ring and caption.
        std::optional<std::pair<ThemeColor, QColor>> shared;
        const ChartModel &m = m_doc->model();
        bool first = true;
        for (const QUuid &id : ids()) {
            const GanttItem *it = m.find(id);
            if (!it)
                continue;
            if (first)
                shared = std::make_pair(it->themeColor, it->color);
            else if (shared && !(shared->first == it->themeColor && Themes::matchesRgb(shared->second, it->color)))
                shared.reset();
            first = false;
        }
        // A phase's summary while colouring by phase shows the phase's slot; an item the rule
        // colours says so.
        QString ruleCaption;
        if (const GanttItem *p = primary(); p && ids().size() == 1 && m.colorRule) {
            if (m.colorRule->kind == ColorRule::Kind::Phase && p->kind == ItemKind::Summary && p->parent.isNull()
                && p->themeColor.source == ThemeColor::Source::KindDefault) {
                ruleCaption = QStringLiteral("Phase colour");
                if (p->phaseSlot)
                    shared = std::make_pair(ThemeColor::palette(*p->phaseSlot), p->color);
            } else if (ColorRules::isColoredByRule(m, *p)) {
                ruleCaption = QStringLiteral("Coloured by %1").arg(m.colorRule->displayName().toLower());
            }
        }
        swatches->setTheme(m.theme, shared, ruleCaption);
        if (const GanttItem *p = primary()) {
            well->setColor(p->color);
            if (opacity)
                opacity->setValue(std::lround(p->opacity * 100));
        }
    });

    // An arrow's stroke width.
    if (const GanttItem *arrow = primary(); !multi && arrow && arrow->kind == ItemKind::Arrow) {
        page->group(QStringLiteral("Line"));
        auto *weight = new SliderField(0.5, 12, 1, QStringLiteral("pt"));
        page->row(QStringLiteral("Weight"), weight);
        connect(weight, &SliderField::edited, this, [this](double v) {
            edit(QStringLiteral("Change Line Weight"), [&](GanttItem &g) { g.lineWeight = std::clamp(v, 0.5, 12.0); },
                 QStringLiteral("lineWeight"));
        });
        page->onRefresh([this, weight] {
            if (const GanttItem *p = primary())
                weight->setValue(p->lineWeight);
        });
    }

    // A box's outline, and its gradient: a switch, then the second colour and the angle
    // while it's on.
    if (const GanttItem *box = primary(); !multi && box && box->kind == ItemKind::Box) {
        page->group(QStringLiteral("Outline"));
        auto *weight = new SliderField(0, 12, 1, QStringLiteral("pt"));
        page->row(QStringLiteral("Weight"), weight);
        connect(weight, &SliderField::edited, this, [this](double v) {
            edit(QStringLiteral("Change Line Weight"), [&](GanttItem &g) { g.lineWeight = std::clamp(v, g.minimumBoxOutline(), 12.0); },
                 QStringLiteral("lineWeight"));
        });
        page->onRefresh([this, weight] {
            if (const GanttItem *p = primary())
                weight->setValue(p->lineWeight);
        });

        if (box->isFilled) {
            page->group(QStringLiteral("Gradient"));
            auto *on = new QCheckBox(QStringLiteral("Blend to a second colour"));
            page->wide(on);
            connect(on, &QCheckBox::toggled, this, [this](bool v) {
                edit(QStringLiteral("Change Gradient"), [&](GanttItem &g) {
                    if (!v)
                        g.gradient.reset();
                    else if (!g.gradient)
                        g.gradient = BoxGradient{GanttItem::seededGradientColor(g.color), 90};
                });
            });
            page->onRefresh([this, on] {
                if (const GanttItem *p = primary())
                    setQuietly(on, &QCheckBox::setChecked, p->gradient.has_value());
            });
            if (box->gradient) {
                auto *second = new ColorWell;
                page->row(QStringLiteral("Colour"), second);
                connect(second, &ColorWell::colorPicked, this, [this](const QColor &c) {
                    edit(QStringLiteral("Change Gradient"), [&](GanttItem &g) {
                        if (g.gradient)
                            g.gradient->color = c;
                    });
                });
                auto *angle = new SliderField(0, 360, 0, QStringLiteral("°"));
                page->row(QStringLiteral("Angle"), angle);
                connect(angle, &SliderField::edited, this, [this](double v) {
                    edit(QStringLiteral("Change Gradient"), [&](GanttItem &g) {
                        if (g.gradient)
                            g.gradient->angle = std::clamp(v, 0.0, 360.0);
                    }, QStringLiteral("gradientAngle"));
                });
                page->onRefresh([this, second, angle] {
                    if (const GanttItem *p = primary(); p && p->gradient) {
                        second->setColor(p->gradient->color);
                        angle->setValue(p->gradient->angle);
                    }
                });
            }
        }
    }

    // A scheduling primitive's one size multiplier (it has no Arrange tab).
    const GanttItem *it = primary();
    if (!multi && it && Kinds::isSchedule(it->kind)) {
        page->group(QStringLiteral("Size"));
        auto *size = new SliderField(25, std::floor(maxSizeScale(it->kind) * 100), 0, QStringLiteral("%"));
        page->wide(size);
        connect(size, &SliderField::edited, this, [this](double v) {
            edit(QStringLiteral("Change Size"), [&](GanttItem &g) { g.sizeScale = v / 100.0; }, QStringLiteral("size"));
        });
        page->onRefresh([this, size] {
            if (const GanttItem *p = primary())
                size->setValue(std::lround(p->sizeScale * 100));
        });
    }
    addDelete(page, multi ? QStringLiteral("Delete Objects") : QStringLiteral("Delete"));
    return page;
}

// ---------------------------------------------------------------------------------------
// Arrange tab

FormPage *Inspector::buildArrange(bool multi)
{
    auto *page = new FormPage;

    if (multi) {
        page->group(QStringLiteral("Align"));
        struct A { Icons::Tool icon; const char *tip; Ops::Align how; };
        const A aligns[] = {
            {Icons::Tool::AlignLeft, "Align Left Edges", Ops::Align::Left},
            {Icons::Tool::AlignHCenter, "Align Centres", Ops::Align::HCenter},
            {Icons::Tool::AlignRight, "Align Right Edges", Ops::Align::Right},
            {Icons::Tool::AlignTop, "Align Top Rows", Ops::Align::Top},
            {Icons::Tool::AlignMiddle, "Align Middle Rows", Ops::Align::Middle},
            {Icons::Tool::AlignBottom, "Align Bottom Rows", Ops::Align::Bottom},
        };
        auto *row = new QWidget;
        auto *l = new QHBoxLayout(row);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(2);
        for (const A &a : aligns) {
            auto *b = toolButton(Icons::tool(a.icon), QString::fromLatin1(a.tip));
            const Ops::Align how = a.how;
            const QString name = QString::fromLatin1(a.tip);
            connect(b, &QToolButton::clicked, this, [this, how, name] {
                const QList<QUuid> sel = ids();
                m_doc->apply(name, [&](ChartModel &m) {
                    Ops::align(m, sel, how);
                    Ops::extendBounds(m);
                });
            });
            l->addWidget(b);
        }
        l->addStretch(1);
        page->wide(row);

        if (ids().size() >= 3) {
            page->group(QStringLiteral("Distribute"));
            auto *dh = new QPushButton(QStringLiteral("Horizontally"));
            auto *dv = new QPushButton(QStringLiteral("Vertically"));
            dh->setToolTip(QStringLiteral("Space the selected objects' start dates evenly between the outermost two"));
            dv->setToolTip(QStringLiteral("Space the selected objects' rows evenly between the outermost two"));
            page->wide(hbox({dh, dv}));
            // In a filtered chart the rows between them aren't all in view.
            page->onRefresh([this, dv] { dv->setEnabled(!m_doc->model().isFiltered()); });
            auto distribute = [this](bool horizontal) {
                const QList<QUuid> &sel = ids();
                const QSet<QUuid> set(sel.begin(), sel.end());
                const ChartCommand command = horizontal ? ChartCommand::distributeHorizontally(set)
                                                        : ChartCommand::distributeVertically(set);
                if (auto result = command.run(m_doc->model()))
                    m_doc->apply(result->actionName, [&](ChartModel &m) { m = result->chart; });
            };
            connect(dh, &QPushButton::clicked, this, [distribute] { distribute(true); });
            connect(dv, &QPushButton::clicked, this, [distribute] { distribute(false); });
        }

        page->group(QStringLiteral("Size"));
        auto *mw = new QPushButton(Icons::tool(Icons::Tool::MatchWidth), QStringLiteral("Match Width"));
        auto *mh = new QPushButton(Icons::tool(Icons::Tool::MatchHeight), QStringLiteral("Match Height"));
        mw->setToolTip(QStringLiteral("Give every selected object the first-selected object's width"));
        mh->setToolTip(QStringLiteral("Give every selected object the first-selected object's height"));
        page->wide(hbox({mw, mh}));
        connect(mw, &QPushButton::clicked, this, [this] {
            const QList<QUuid> sel = ids();
            m_doc->apply(QStringLiteral("Match Width"), [&](ChartModel &m) { Ops::matchWidth(m, sel); });
        });
        connect(mh, &QPushButton::clicked, this, [this] {
            const QList<QUuid> sel = ids();
            m_doc->apply(QStringLiteral("Match Height"), [&](ChartModel &m) { Ops::matchHeight(m, sel); });
        });

        page->group(QStringLiteral("Group"));
        auto *group = new QPushButton(QStringLiteral("Group as Summary Task"));
        page->wide(group);
        connect(group, &QPushButton::clicked, this, &Inspector::groupRequested);
        page->onRefresh([this, group] { group->setEnabled(Ops::canGroup(m_doc->model(), ids())); });
        addDelete(page, QStringLiteral("Delete Objects"));
        return page;
    }

    const GanttItem *it = primary();
    const ItemKind kind = it->kind;

    page->group(QStringLiteral("Position"));
    auto *start = dateEdit();
    page->row(kind == ItemKind::TimeBar ? QStringLiteral("Date") : QStringLiteral("Start"), start);
    connect(start, &QDateEdit::dateChanged, this, [this](const QDate &d) {
        edit(QStringLiteral("Move"), [&](GanttItem &g) { g.start = d; });
    });
    QSpinBox *row = nullptr;
    if (kind != ItemKind::TimeBar) {
        row = intSpin(0, 100000);
        page->row(QStringLiteral("Row"), row);
        connect(row, &QSpinBox::valueChanged, this, [this](int v) {
            edit(QStringLiteral("Move"), [&](GanttItem &g) { g.row = v; }, QStringLiteral("row"));
        });
    }
    page->onRefresh([this, start, row] {
        if (const GanttItem *p = primary()) {
            setQuietly(start, &QDateEdit::setDate, p->start);
            if (row)
                setQuietly(row, &QSpinBox::setValue, p->row);
        }
    });

    QSpinBox *width = nullptr;
    QDoubleSpinBox *height = nullptr;
    const bool pointWidth = Kinds::hasPointWidth(kind);
    if (Kinds::hasHorizontalResize(kind)) {
        width = pointWidth ? intSpin(20, 10000, QStringLiteral(" pt")) : intSpin(1, 100000, QStringLiteral(" d"));
        connect(width, &QSpinBox::valueChanged, this, [this, pointWidth](int v) {
            edit(QStringLiteral("Resize"), [&](GanttItem &g) {
                if (pointWidth)
                    g.widthPoints = v;
                else
                    g.duration = v;
            }, QStringLiteral("width"));
        });
    }
    QSpinBox *boxRows = nullptr;
    if (kind == ItemKind::Box) {
        // Whole rows, at least one.
        boxRows = intSpin(1, 1000, QStringLiteral(" rows"));
        connect(boxRows, &QSpinBox::valueChanged, this, [this](int v) {
            edit(QStringLiteral("Resize"), [&](GanttItem &g) { g.heightRows = std::max(1, v); }, QStringLiteral("height"));
        });
        page->group(QStringLiteral("Size"));
        page->wide(captionedPair(width, QStringLiteral("Duration (days)"), boxRows, QStringLiteral("Height (rows)")));
        page->onRefresh([this, width, boxRows] {
            if (const GanttItem *p = primary()) {
                setQuietly(width, &QSpinBox::setValue, p->duration);
                setQuietly(boxRows, &QSpinBox::setValue, int(std::lround(p->heightRows)));
            }
        });
    } else if (Kinds::hasVerticalResize(kind)) {
        if (Kinds::isRowLocked(kind)) {
            height = doubleSpin(25, std::floor(maxSizeScale(kind) * 100), 5, 0, QStringLiteral("%"));
            connect(height, &QDoubleSpinBox::valueChanged, this, [this](double v) {
                edit(QStringLiteral("Resize"), [&](GanttItem &g) { g.sizeScale = v / 100.0; }, QStringLiteral("height"));
            });
        } else {
            height = doubleSpin(0.3, 60, 0.5, 1, QStringLiteral(" rows")); // the Mac's "Height (rows)"
            connect(height, &QDoubleSpinBox::valueChanged, this, [this](double v) {
                edit(QStringLiteral("Resize"), [&](GanttItem &g) { g.heightRows = v; }, QStringLiteral("height"));
            });
        }
    }
    if (!boxRows && (width || height)) {
        page->group(QStringLiteral("Size"));
        page->wide(captionedPair(width, QStringLiteral("Width"), height,
                                 Kinds::isRowLocked(kind) ? QStringLiteral("Thickness") : QStringLiteral("Height")));
        page->onRefresh([this, width, height] {
            const GanttItem *p = primary();
            if (!p)
                return;
            if (width)
                setQuietly(width, &QSpinBox::setValue,
                           Kinds::hasPointWidth(p->kind) ? int(std::lround(p->widthPoints)) : p->duration);
            if (height)
                setQuietly(height, &QDoubleSpinBox::setValue,
                           Kinds::isRowLocked(p->kind) ? p->sizeScale * 100 : p->heightRows);
        });
    }

    if (Kinds::isRotatable(kind)) {
        page->group(QStringLiteral("Rotate"));
        auto *dial = new QDial;
        dial->setRange(0, 359);
        dial->setWrapping(true);
        dial->setNotchesVisible(true);
        dial->setFixedSize(52, 52);
        auto *angle = doubleSpin(-180, 180, 1, 0, QStringLiteral("°"));
        angle->setWrapping(true);
        page->wide(hbox({dial, angle}));
        // QDial's zero points down; offset so the pointer matches the object's angle.
        connect(dial, &QDial::valueChanged, this, [this](int v) {
            const double a = std::remainder(double(v) - 180.0, 360.0);
            edit(QStringLiteral("Rotate"), [&](GanttItem &g) { g.rotation = a; }, QStringLiteral("rotation"));
        });
        connect(angle, &QDoubleSpinBox::valueChanged, this, [this](double v) {
            edit(QStringLiteral("Rotate"), [&](GanttItem &g) { g.rotation = v; }, QStringLiteral("rotation"));
        });
        page->onRefresh([this, dial, angle] {
            if (const GanttItem *p = primary()) {
                setQuietly(angle, &QDoubleSpinBox::setValue, p->rotation);
                setQuietly(dial, &QDial::setValue, int(std::lround(p->rotation + 180.0)) % 360);
            }
        });
    }

    page->group(QStringLiteral("Lock"));
    addLock(page);
    addDelete(page);
    return page;
}

// ---------------------------------------------------------------------------------------
// Relationship and chart background

FormPage *Inspector::buildDependency()
{
    auto *page = new FormPage;
    page->group(QStringLiteral("Relationship"));
    auto *from = new QLabel;
    auto *to = new QLabel;
    page->row(QStringLiteral("From"), from);
    page->row(QStringLiteral("To"), to);
    auto *type = combo();
    for (DependencyType t : {DependencyType::FinishToStart, DependencyType::StartToStart, DependencyType::FinishToFinish,
                             DependencyType::StartToFinish})
        type->addItem(DependencyTypes::displayName(t), int(t));
    page->row(QStringLiteral("Type"), type);
    connect(type, &QComboBox::activated, this, [this, type](int i) {
        const QUuid id = m_doc->selection().dependency;
        const auto t = DependencyType(type->itemData(i).toInt());
        m_doc->apply(QStringLiteral("Change Relationship Type"), [&](ChartModel &m) {
            if (Dependency *d = m.findDependency(id))
                d->type = t;
        });
    });
    // The gap as the chart places it, so it follows every drag; setting it moves the
    // successor to exactly that gap.
    auto *lag = intSpin(ChartModel::kLagMin, ChartModel::kLagMax);
    page->row(QStringLiteral("Lag (days)"), lag);
    connect(lag, &QSpinBox::valueChanged, this, [this](int v) {
        const QUuid id = m_doc->selection().dependency;
        m_doc->apply(QStringLiteral("Change Dependency Lag"), [&](ChartModel &m) {
            m.setDependencyLag(id, v);
            Ops::extendBounds(m);
        });
    });
    // The type's rule, then what the gap is, in the same plain terms.
    auto *explanation = new QLabel;
    explanation->setWordWrap(true);
    explanation->setForegroundRole(QPalette::PlaceholderText);
    page->wide(explanation);
    page->onRefresh([this, from, to, type, lag, explanation] {
        const Dependency *d = m_doc->model().findDependency(m_doc->selection().dependency);
        if (!d)
            return;
        const GanttItem *a = m_doc->model().find(d->from);
        const GanttItem *b = m_doc->model().find(d->to);
        from->setText(a ? a->name : QString());
        to->setText(b ? b->name : QString());
        const QSignalBlocker bl(type);
        type->setCurrentIndex(type->findData(int(d->type)));
        const int measured = m_doc->model().lagDays(*d).value_or(0);
        {
            // A successor sitting before its floor reads negative, so the range stretches to
            // show it; setting a value still clamps to the range from 0.
            const QSignalBlocker blockLag(lag);
            lag->setRange(std::min(ChartModel::kLagMin, measured), ChartModel::kLagMax);
            lag->setValue(measured);
        }
        const int days = std::abs(measured);
        const QString unit = days == 1 ? QStringLiteral("working day") : QStringLiteral("working days");
        const QString lagText = measured > 0 ? QStringLiteral("There are %1 %2 between them.").arg(days).arg(unit)
                              : measured < 0 ? QStringLiteral("It sits %1 %2 earlier than the rule allows.").arg(days).arg(unit)
                                             : QStringLiteral("They butt up, with no working day between them.");
        // One line standing for several, into a collapsed summary.
        const int others = int(Folding::compute(m_doc->model()).mergedInto.value(d->id).size());
        const QString standsFor = others == 0 ? QString()
            : QStringLiteral("\n\nThis line stands for %1 relationships, and this is the last of them. Expand the summary to see the rest.").arg(others + 1);
        explanation->setText(DependencyTypes::explanation(d->type) + QLatin1Char(' ') + lagText + standsFor);
    });
    addDelete(page, QStringLiteral("Delete Relationship"));
    return page;
}

// ---------------------------------------------------------------------------------------
// Chart style: the theme

namespace {

// A theme's gallery thumbnail: the same small plan drawn in each theme, so they compare like
// for like, as the Mac's ThemeThumbnail. A summary over two linked tasks and a milestone.
QPixmap themeThumbnail(const ChartTheme &t, const QSize &size, qreal dpr)
{
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const double w = size.width(), h = size.height();
    p.fillRect(QRectF(0, 0, w, h), t.pageBackground.value_or(Qt::white));
    const QRectF header(0, 0, w, h * 0.16);
    p.fillRect(header, t.headerBackground.value_or(QColor(0xF7, 0xF8, 0xFA)));
    QColor grid = t.gridColor.value_or(QColor(0x9A, 0x9F, 0xA8));
    grid.setAlphaF(float(std::clamp(0.3 * t.gridStrength, 0.0, 1.0)));
    p.setPen(QPen(grid, 0.5));
    for (int i = 1; i < 6; ++i)
        p.drawLine(QPointF(w * i / 6, header.bottom()), QPointF(w * i / 6, h));
    const double row = (h - header.height()) / 4;
    p.setPen(Qt::NoPen);
    p.setBrush(t.kindColor(ItemKind::Summary));
    p.drawPolygon(QPolygonF(Themes::summary(t.summaryStyle, QRectF(w * 0.08, header.bottom() + row * 0.3, w * 0.62, row * 0.4))));
    auto bar = [&](double x, double width, int index) {
        const double bh = row * 0.62 * t.barHeight;
        return QRectF(w * x, header.bottom() + row * (index + 0.5) - bh / 2, w * width, bh);
    };
    const QRectF first = bar(0.08, 0.3, 1), second = bar(0.42, 0.28, 2);
    for (const auto &[rect, color] : {std::pair{first, t.kindColor(ItemKind::Task)}, std::pair{second, t.palette.value(1)}}) {
        const double radius = Themes::barRadius(t.barCorners, rect.height());
        p.setBrush(color);
        p.drawRoundedRect(rect, radius, radius);
    }
    QPolygonF link;
    link << QPointF(first.right(), first.center().y()) << QPointF(first.right() + 4, first.center().y())
         << QPointF(first.right() + 4, second.center().y()) << QPointF(second.left(), second.center().y());
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(t.linkColor.value_or(QColor(0x5B, 0x62, 0x70)), 0.8));
    p.drawPolyline(link);
    const double ms = row * 0.55;
    p.setPen(Qt::NoPen);
    p.setBrush(t.kindColor(ItemKind::Milestone));
    p.drawPolygon(QPolygonF(Themes::milestone(t.milestoneShape, QRectF(w * 0.8 - ms / 2, header.bottom() + row * 3.5 - ms / 2, ms, ms))));
    return pm;
}

template <typename E> QComboBox *choiceCombo(std::initializer_list<E> values)
{
    QComboBox *c = combo();
    for (E v : values)
        c->addItem(Themes::displayName(v), int(v));
    return c;
}

} // namespace

void Inspector::applyTheme(const QString &name, const ChartTheme &theme, bool restyle, const QString &mergeKey)
{
    m_doc->applyProject(name, [&](ChartProject &p) { p.applyTheme(theme, restyle, p.activeSheetID); }, mergeKey);
}

void Inspector::editTheme(const QString &name, const std::function<void(ChartTheme &)> &fn, const QString &mergeKey)
{
    ChartTheme theme = m_doc->model().theme;
    const ChartTheme before = theme;
    fn(theme);
    if (theme == before)
        return;
    theme.isModified = true;
    applyTheme(name, theme, false, mergeKey);
}

void Inspector::chooseTheme(const ChartTheme &candidate)
{
    if (candidate == m_doc->model().theme)
        return;
    bool restyle = false;
    if (m_doc->model().hasCustomColors()) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Change Theme"),
                        QStringLiteral("Keep the colours chosen for individual objects?"), QMessageBox::NoButton, this);
        box.setInformativeText(QStringLiteral("Some objects have colours of their own. Keeping them leaves those "
                                              "objects as they are; restyling gives everything the new theme's colours."));
        QPushButton *keep = box.addButton(QStringLiteral("Keep Custom Colours"), QMessageBox::AcceptRole);
        QPushButton *all = box.addButton(QStringLiteral("Restyle Everything"), QMessageBox::DestructiveRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(keep);
        box.exec();
        if (box.clickedButton() != keep && box.clickedButton() != all) {
            refresh();
            return;
        }
        restyle = box.clickedButton() == all;
    }
    applyTheme(QStringLiteral("Change Theme"), candidate, restyle);
}

QString Inspector::saveThemeAs(const QString &name)
{
    QString error;
    const auto saved = ThemeLibrary().save(m_doc->model().theme, name, &error);
    if (!saved)
        return error;
    applyTheme(QStringLiteral("Save Theme"), *saved, false);
    refresh();
    return {};
}

void Inspector::saveTheme()
{
    const ThemeLibrary library;
    const ChartTheme &current = m_doc->model().theme;
    // Offered the saved theme the chart's came from, so saving again updates it.
    QString suggested;
    if (current.savedID && library.theme(*current.savedID))
        suggested = current.name;
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Save Theme"), QStringLiteral("Save the chart's theme as:"),
                                               QLineEdit::Normal, suggested, &ok)
                             .trimmed();
    if (!ok || name.isEmpty())
        return;
    for (const ChartTheme &t : library.themes())
        if (t.name.compare(name, Qt::CaseInsensitive) == 0) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Save Theme"), QStringLiteral("Replace “%1”?").arg(t.name),
                            QMessageBox::NoButton, this);
            box.setInformativeText(QStringLiteral("Charts already using it keep their copy until it's chosen again."));
            QPushButton *replace = box.addButton(QStringLiteral("Replace"), QMessageBox::AcceptRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() != replace)
                return;
            break;
        }
    if (const QString error = saveThemeAs(name); !error.isEmpty())
        QMessageBox::warning(this, QStringLiteral("Save Theme"), error);
}

void Inspector::importTheme()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Import Theme"), QString(),
                                                      QStringLiteral("Gantlett Themes (*.gantlett-theme)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!ThemeLibrary().importFile(path, &error))
        QMessageBox::warning(this, QStringLiteral("Import Theme"), error);
    refresh();
}

void Inspector::exportTheme(const ChartTheme &theme)
{
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export Theme"),
                                                      theme.name + QStringLiteral(".gantlett-theme"),
                                                      QStringLiteral("Gantlett Themes (*.gantlett-theme)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!ThemeLibrary::exportFile(theme, path, &error))
        QMessageBox::warning(this, QStringLiteral("Export Theme"), error);
}

FormPage *Inspector::buildChartStyle()
{
    auto *page = new FormPage;

    page->group(QStringLiteral("Theme"));
    auto *gallery = new QWidget;
    auto *gl = new QGridLayout(gallery);
    gl->setContentsMargins(0, 0, 0, 0);
    gl->setSpacing(6);
    // The built-ins, then the machine's saved themes in name order. Rebuilt only when the
    // saved themes change, which each refresh checks.
    struct Gallery {
        QVector<ChartTheme> saved;
        bool built = false;
        QVector<std::pair<QToolButton *, ChartTheme>> buttons;
    };
    auto state = std::make_shared<Gallery>();
    auto populate = [this, gl, state] {
        const QVector<ChartTheme> saved = ThemeLibrary().themes();
        if (state->built && saved == state->saved)
            return;
        state->built = true;
        state->saved = saved;
        for (const auto &entry : state->buttons) {
            gl->removeWidget(entry.first);
            entry.first->hide();
            entry.first->deleteLater(); // it may be the button whose click led here
        }
        state->buttons.clear();
        QVector<ChartTheme> all = ChartTheme::builtIn();
        all += saved;
        for (int i = 0; i < all.size(); ++i) {
            const ChartTheme candidate = all[i];
            auto *b = new QToolButton;
            b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
            b->setText(candidate.name);
            b->setToolTip(candidate.name);
            b->setIcon(QIcon(themeThumbnail(candidate, QSize(88, 50), devicePixelRatioF())));
            b->setIconSize(QSize(88, 50));
            b->setCheckable(true);
            b->setAutoRaise(true);
            b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); // two equal columns, whatever the names
            b->setMinimumWidth(96);
            connect(b, &QToolButton::clicked, this, [this, candidate] { chooseTheme(candidate); });
            if (candidate.savedID) {
                // A saved theme's own commands.
                b->setContextMenuPolicy(Qt::CustomContextMenu);
                connect(b, &QWidget::customContextMenuRequested, this, [this, b, candidate](const QPoint &at) {
                    QMenu menu;
                    QAction *rename = menu.addAction(QStringLiteral("Rename…"));
                    QAction *exportAction = menu.addAction(QStringLiteral("Export…"));
                    QAction *remove = menu.addAction(QStringLiteral("Delete…"));
                    QAction *picked = menu.exec(b->mapToGlobal(at));
                    if (picked == rename) {
                        bool ok = false;
                        const QString name = QInputDialog::getText(this, QStringLiteral("Rename Theme"), QStringLiteral("Name:"),
                                                                   QLineEdit::Normal, candidate.name, &ok);
                        QString error;
                        if (ok && !ThemeLibrary().rename(*candidate.savedID, name, &error))
                            QMessageBox::warning(this, QStringLiteral("Rename Theme"), error);
                    } else if (picked == exportAction) {
                        exportTheme(candidate);
                    } else if (picked == remove) {
                        QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete Theme"),
                                        QStringLiteral("Delete “%1”?").arg(candidate.name), QMessageBox::NoButton, this);
                        box.setInformativeText(QStringLiteral("Charts already using it keep their copy. This can't be undone."));
                        QPushButton *del = box.addButton(QStringLiteral("Delete"), QMessageBox::DestructiveRole);
                        box.addButton(QMessageBox::Cancel);
                        box.exec();
                        if (box.clickedButton() == del)
                            ThemeLibrary().remove(*candidate.savedID);
                    }
                    refresh();
                });
            }
            gl->addWidget(b, i / 2, i % 2);
            state->buttons.push_back({b, candidate});
        }
    };
    populate();
    page->wide(gallery);
    {
        // The saved theme this chart's came from, when it has changed since.
        auto *updateRow = new QWidget;
        auto *ul = new QHBoxLayout(updateRow);
        ul->setContentsMargins(0, 0, 0, 0);
        auto *updateNote = new QLabel;
        updateNote->setWordWrap(true);
        auto *updateButton = new QPushButton(QStringLiteral("Update"));
        ul->addWidget(updateNote, 1);
        ul->addWidget(updateButton);
        page->wide(updateRow);
        updateRow->hide();
        connect(updateButton, &QPushButton::clicked, this, [this] {
            if (const auto update = savedThemeUpdate(m_doc->model().theme, ThemeLibrary().themes()))
                chooseTheme(*update);
        });
        page->onRefresh([this, updateRow, updateNote] {
            const auto update = savedThemeUpdate(m_doc->model().theme, ThemeLibrary().themes());
            updateRow->setVisible(update.has_value());
            if (update)
                updateNote->setText(QStringLiteral("“%1” has changed since this chart used it.").arg(update->name));
        });
    }
    {
        auto *saveButton = new QPushButton(QStringLiteral("Save Theme…"));
        page->wide(saveButton);
        connect(saveButton, &QPushButton::clicked, this, [this] { saveTheme(); });
        auto *files = new QWidget;
        auto *fl = new QHBoxLayout(files);
        fl->setContentsMargins(0, 0, 0, 0);
        auto *importButton = new QPushButton(QStringLiteral("Import Theme…"));
        auto *exportButton = new QPushButton(QStringLiteral("Export Theme…"));
        fl->addWidget(importButton);
        fl->addWidget(exportButton);
        page->wide(files);
        connect(importButton, &QPushButton::clicked, this, [this] { importTheme(); });
        connect(exportButton, &QPushButton::clicked, this, [this] { exportTheme(m_doc->model().theme); });
    }
    auto *themeName = new QLabel;
    themeName->setForegroundRole(QPalette::PlaceholderText);
    page->wide(themeName);
    auto *linked = new QCheckBox(QStringLiteral("Same theme on every tab"));
    page->wide(linked);
    connect(linked, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->applyProject(on ? QStringLiteral("Link Tab Themes") : QStringLiteral("Unlink Tab Themes"),
                            [&](ChartProject &p) { p.setThemesLinked(on); });
    });

    page->group(QStringLiteral("Colour By"));
    auto *ruleCombo = combo();
    page->wide(ruleCombo);
    auto *ruleSummary = new QLabel;
    ruleSummary->setWordWrap(true);
    ruleSummary->setForegroundRole(QPalette::PlaceholderText);
    page->wide(ruleSummary);
    connect(ruleCombo, &QComboBox::activated, this, [this, ruleCombo](int) {
        const QString key = ruleCombo->currentData().toString();
        std::optional<ColorRule> rule;
        if (key.startsWith(QLatin1String("marker:")))
            rule = ColorRule{ColorRule::Kind::Marker, QUuid::fromString(key.mid(7))};
        else if (!key.isEmpty())
            rule = ColorRule::fromJson(QJsonObject{{QStringLiteral("kind"), key}});
        const ChartModel &m = m_doc->model();
        if (rule == m.colorRule)
            return;
        bool restyle = false;
        if (rule && m.hasCustomColors()) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Colour By"),
                            QStringLiteral("Keep the colours chosen for individual objects?"), QMessageBox::NoButton, this);
            box.setInformativeText(QStringLiteral("Some objects have colours of their own, which a colour rule leaves "
                                                  "alone unless you colour everything by it."));
            QPushButton *keep = box.addButton(QStringLiteral("Keep Custom Colours"), QMessageBox::AcceptRole);
            QPushButton *all = box.addButton(QStringLiteral("Colour Everything by Rule"), QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            box.setDefaultButton(keep);
            box.exec();
            if (box.clickedButton() != keep && box.clickedButton() != all) {
                refresh();
                return;
            }
            restyle = box.clickedButton() == all;
        }
        m_doc->applyProject(rule ? QStringLiteral("Colour by %1").arg(rule->displayName()) : QStringLiteral("Stop Colouring by Rule"),
                            [&](ChartProject &p) { p.setColorRule(rule, restyle, p.activeSheetID); });
    });

    // A colour well per theme colour; `fallback` shows what an unset page colour draws as.
    struct Well {
        ColorWell *well;
        std::function<QColor(const ChartTheme &)> read;
    };
    auto wells = std::make_shared<QVector<Well>>();
    auto addWell = [&](const QString &label, std::function<QColor(const ChartTheme &)> read,
                       std::function<void(ChartTheme &, const QColor &)> write, bool asRow = true) {
        auto *w = new ColorWell;
        if (asRow)
            page->row(label, w);
        connect(w, &ColorWell::colorPicked, this, [this, write](const QColor &c) {
            editTheme(QStringLiteral("Change Theme Colour"), [&](ChartTheme &t) { write(t, c); });
        });
        wells->push_back({w, std::move(read)});
        return w;
    };

    page->group(QStringLiteral("Palette"));
    auto *paletteGrid = new QWidget;
    auto *pgl = new QGridLayout(paletteGrid);
    pgl->setContentsMargins(0, 0, 0, 0);
    pgl->setSpacing(4);
    for (int slot = 0; slot < ChartTheme::kPaletteSize; ++slot) {
        ColorWell *w = addWell(QString(), [slot](const ChartTheme &t) { return t.palette.value(slot); },
                               [slot](ChartTheme &t, const QColor &c) { t.palette[slot] = c; }, false);
        w->setToolTip(QStringLiteral("Palette colour %1").arg(slot + 1));
        pgl->addWidget(w, slot / 4, slot % 4);
    }
    page->wide(paletteGrid);

    page->group(QStringLiteral("Object Colours"));
    for (ItemKind kind : {ItemKind::Task, ItemKind::Milestone, ItemKind::Summary, ItemKind::Text, ItemKind::Separator,
                          ItemKind::TimeBar, ItemKind::Callout, ItemKind::TextBox, ItemKind::Box, ItemKind::Arrow})
        addWell(Kinds::displayName(kind), [kind](const ChartTheme &t) { return t.kindColor(kind); },
                [kind](ChartTheme &t, const QColor &c) { t.kindColors[kind] = c; });

    page->group(QStringLiteral("Text"));
    auto *font = combo();
    font->addItem(QStringLiteral("System Font"), QString());
    for (const QString &family : QFontDatabase::families())
        font->addItem(family, family);
    page->wide(font);
    connect(font, &QComboBox::currentIndexChanged, this, [this, font](int) {
        const QString family = font->currentData().toString();
        editTheme(QStringLiteral("Change Theme Font"), [&](ChartTheme &t) {
            t.fontFamily = family.isEmpty() ? std::nullopt : std::optional(family);
        });
    });
    auto *textScale = new SliderField(70, 160, 0, QStringLiteral("%"));
    page->row(QStringLiteral("Size"), textScale);
    connect(textScale, &SliderField::edited, this, [this](double v) {
        editTheme(QStringLiteral("Change Theme Text Size"), [&](ChartTheme &t) { t.textScale = v / 100; }, QStringLiteral("textScale"));
    });
    addWell(QStringLiteral("Beside shapes"), [](const ChartTheme &t) { return t.secondaryText.value_or(QColor(0x22, 0x22, 0x22)); },
            [](ChartTheme &t, const QColor &c) { t.secondaryText = c; });

    page->group(QStringLiteral("Bars"));
    auto *corners = choiceCombo({BarCorners::Square, BarCorners::Rounded, BarCorners::Pill});
    page->row(QStringLiteral("Corners"), corners);
    connect(corners, &QComboBox::activated, this, [this, corners](int) {
        editTheme(QStringLiteral("Change Corners"), [&](ChartTheme &t) { t.barCorners = BarCorners(corners->currentData().toInt()); });
    });
    auto *barHeight = new SliderField(40, 100, 0, QStringLiteral("%"));
    page->row(QStringLiteral("Height"), barHeight);
    connect(barHeight, &SliderField::edited, this, [this](double v) {
        editTheme(QStringLiteral("Change Bar Height"), [&](ChartTheme &t) { t.barHeight = v / 100; }, QStringLiteral("barHeight"));
    });
    auto *progress = choiceCombo({ProgressStyle::DarkenDone, ProgressStyle::LightenRemaining});
    page->row(QStringLiteral("Progress"), progress);
    connect(progress, &QComboBox::activated, this, [this, progress](int) {
        editTheme(QStringLiteral("Change Progress"), [&](ChartTheme &t) { t.progressStyle = ProgressStyle(progress->currentData().toInt()); });
    });
    auto *milestones = choiceCombo({MilestoneStyle::Triangle, MilestoneStyle::Diamond});
    page->row(QStringLiteral("Milestones"), milestones);
    connect(milestones, &QComboBox::activated, this, [this, milestones](int) {
        editTheme(QStringLiteral("Change Milestones"), [&](ChartTheme &t) { t.milestoneShape = MilestoneStyle(milestones->currentData().toInt()); });
    });
    auto *summaries = choiceCombo({SummaryStyle::Bracket, SummaryStyle::ThinBar});
    page->row(QStringLiteral("Summaries"), summaries);
    connect(summaries, &QComboBox::activated, this, [this, summaries](int) {
        editTheme(QStringLiteral("Change Summaries"), [&](ChartTheme &t) { t.summaryStyle = SummaryStyle(summaries->currentData().toInt()); });
    });

    page->group(QStringLiteral("Links"));
    addWell(QStringLiteral("Colour"), [](const ChartTheme &t) { return t.linkColor.value_or(QColor(0x5B, 0x62, 0x70)); },
            [](ChartTheme &t, const QColor &c) { t.linkColor = c; });
    auto *linkWidth = new SliderField(0.5, 4, 2, QStringLiteral("pt"));
    page->row(QStringLiteral("Width"), linkWidth);
    connect(linkWidth, &SliderField::edited, this, [this](double v) {
        editTheme(QStringLiteral("Change Link Width"), [&](ChartTheme &t) { t.linkWidth = v; }, QStringLiteral("linkWidth"));
    });
    auto *linkCorners = choiceCombo({LinkCorners::Square, LinkCorners::Rounded});
    page->row(QStringLiteral("Corners"), linkCorners);
    connect(linkCorners, &QComboBox::activated, this, [this, linkCorners](int) {
        editTheme(QStringLiteral("Change Link Corners"), [&](ChartTheme &t) { t.linkCorners = LinkCorners(linkCorners->currentData().toInt()); });
    });

    page->group(QStringLiteral("Page"));
    addWell(QStringLiteral("Background"), [](const ChartTheme &t) { return t.pageBackground.value_or(Qt::white); },
            [](ChartTheme &t, const QColor &c) { t.pageBackground = c; });
    addWell(QStringLiteral("Header"), [](const ChartTheme &t) { return t.headerBackground.value_or(QColor(0xF7, 0xF8, 0xFA)); },
            [](ChartTheme &t, const QColor &c) { t.headerBackground = c; });
    addWell(QStringLiteral("Header text"), [](const ChartTheme &t) { return t.headerText.value_or(QColor(0x3C, 0x41, 0x4A)); },
            [](ChartTheme &t, const QColor &c) { t.headerText = c; });
    addWell(QStringLiteral("Grid"), [](const ChartTheme &t) { return t.gridColor.value_or(QColor(0xC9, 0xCC, 0xD1)); },
            [](ChartTheme &t, const QColor &c) { t.gridColor = c; });
    auto *gridStrength = new SliderField(0, 200, 0, QStringLiteral("%"));
    page->row(QStringLiteral("Grid strength"), gridStrength);
    connect(gridStrength, &SliderField::edited, this, [this](double v) {
        editTheme(QStringLiteral("Change Grid Strength"), [&](ChartTheme &t) { t.gridStrength = v / 100; }, QStringLiteral("gridStrength"));
    });
    addWell(QStringLiteral("Weekends"), [](const ChartTheme &t) { return t.weekendColor.value_or(QColor(0xF4, 0xF5, 0xF7)); },
            [](ChartTheme &t, const QColor &c) { t.weekendColor = c; });
    addWell(QStringLiteral("Today"), [](const ChartTheme &t) { return t.todayLine.value_or(QColor(0xD8, 0x2C, 0x2C)); },
            [](ChartTheme &t, const QColor &c) { t.todayLine = c; });

    auto selectData = [](QComboBox *c, int value) { setQuietly(c, &QComboBox::setCurrentIndex, std::max(0, c->findData(value))); };
    page->onRefresh([=, this] {
        const ChartTheme &t = m_doc->model().theme;
        {
            // The rules, then one entry per marker, rebuilt since the markers can change.
            const ChartModel &m = m_doc->model();
            const QSignalBlocker block(ruleCombo);
            ruleCombo->clear();
            ruleCombo->addItem(QStringLiteral("None"), QString());
            ruleCombo->insertSeparator(1);
            for (ColorRule::Kind k : {ColorRule::Kind::Phase, ColorRule::Kind::Resource, ColorRule::Kind::Status,
                                      ColorRule::Kind::CriticalPath}) {
                const ColorRule r{k, {}};
                ruleCombo->addItem(r.displayName(), r.key());
            }
            if (!m.markers.isEmpty())
                ruleCombo->insertSeparator(ruleCombo->count());
            for (const MarkerDefinition &d : m.markers)
                ruleCombo->addItem(d.name, QStringLiteral("marker:") + d.id.toString(QUuid::WithoutBraces));
            const QString current = !m.colorRule ? QString()
                                  : m.colorRule->kind == ColorRule::Kind::Marker
                                      ? QStringLiteral("marker:") + m.colorRule->marker.toString(QUuid::WithoutBraces)
                                      : m.colorRule->key();
            ruleCombo->setCurrentIndex(std::max(0, ruleCombo->findData(current)));
            QString summary = QStringLiteral("Objects take their theme's colours.");
            if (m.colorRule) {
                switch (m.colorRule->kind) {
                case ColorRule::Kind::Phase: summary = QStringLiteral("Each phase, and everything in it, in its own colour. Pick a phase's swatch to change it."); break;
                case ColorRule::Kind::Resource: summary = QStringLiteral("Tasks in the colour of the first resource on them."); break;
                case ColorRule::Kind::Status: summary = QStringLiteral("Complete, on track, behind, or not started, as of today."); break;
                case ColorRule::Kind::CriticalPath: summary = QStringLiteral("The critical path in red, everything else muted."); break;
                case ColorRule::Kind::Marker: summary = QStringLiteral("Stronger colour at higher levels."); break;
                }
            }
            ruleSummary->setText(summary);
        }
        populate();
        // A saved theme by its identity; a built-in by its base, when the chart's isn't saved.
        for (const auto &[button, candidate] : state->buttons)
            setQuietly(button, &QToolButton::setChecked,
                       candidate.savedID ? candidate.savedID == t.savedID : (!t.savedID && candidate.baseID == t.baseID));
        themeName->setText(t.displayName());
        setQuietly(linked, &QCheckBox::setChecked, m_doc->project().themesLinked);
        linked->setEnabled(m_doc->project().sheets.size() > 1 || m_doc->project().themesLinked);
        for (const Well &w : *wells)
            w.well->setColor(w.read(t));
        setQuietly(font, &QComboBox::setCurrentIndex, std::max(0, font->findData(t.fontFamily.value_or(QString()))));
        textScale->setValue(std::lround(t.textScale * 100));
        barHeight->setValue(std::lround(t.barHeight * 100));
        linkWidth->setValue(t.linkWidth);
        gridStrength->setValue(std::lround(t.gridStrength * 100));
        selectData(corners, int(t.barCorners));
        selectData(progress, int(t.progressStyle));
        selectData(milestones, int(t.milestoneShape));
        selectData(summaries, int(t.summaryStyle));
        selectData(linkCorners, int(t.linkCorners));
    });
    return page;
}

FormPage *Inspector::buildBackground()
{
    auto *page = new FormPage;
    // The plan at a glance (PlanSummary), worked out afresh from the chart on every refresh.
    page->group(QStringLiteral("Summary"));
    auto readout = [page](const QString &label, const char *name) {
        auto *value = new QLabel;
        value->setObjectName(QString::fromUtf8(name));
        value->setForegroundRole(QPalette::PlaceholderText);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        page->row(label, value);
        return value;
    };
    QLabel *summaryTasks = readout(QStringLiteral("Tasks"), "summaryTasks");
    QLabel *summaryMilestones = readout(QStringLiteral("Milestones"), "summaryMilestones");
    QLabel *summarySummaries = readout(QStringLiteral("Summaries"), "summarySummaries");
    QLabel *summaryStaff = readout(QStringLiteral("Staff"), "summaryStaff");
    QLabel *summaryWork = readout(QStringLiteral("Work"), "summaryWork");
    QLabel *summaryFte = readout(QStringLiteral("FTE"), "summaryFte");
    QLabel *summaryDuration = readout(QStringLiteral("Duration"), "summaryDuration");
    auto *summarySpan = new QLabel;
    summarySpan->setObjectName(QStringLiteral("summarySpan"));
    summarySpan->setForegroundRole(QPalette::PlaceholderText);
    page->wide(summarySpan);
    // How many deadlines there are, and how many are missed: a click selects those.
    QLabel *summaryDeadlines = nullptr;
    if (PlanSummary::compute(m_doc->model()).deadlines > 0) {
        summaryDeadlines = readout(QStringLiteral("Deadlines"), "summaryDeadlines");
        summaryDeadlines->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        connect(summaryDeadlines, &QLabel::linkActivated, this,
                [this] { m_doc->setSelection(Selection::ofItems(Deadlines::missed(m_doc->model()))); });
    }
    auto *summaryCaption = new QLabel;
    summaryCaption->setObjectName(QStringLiteral("summaryCaption"));
    summaryCaption->setWordWrap(true);
    summaryCaption->setForegroundRole(QPalette::PlaceholderText);
    page->wide(summaryCaption);
    page->onRefresh([this, summaryTasks, summaryMilestones, summarySummaries, summaryStaff, summaryWork, summaryFte,
                     summaryDuration, summarySpan, summaryDeadlines, summaryCaption] {
        const ChartModel &m = m_doc->model();
        const PlanSummary sum = PlanSummary::compute(m);
        const QLocale locale;
        summaryTasks->setText(locale.toString(sum.tasks));
        summaryMilestones->setText(locale.toString(sum.milestones));
        summarySummaries->setText(locale.toString(sum.summaries));
        summaryStaff->setText(sum.resources == 0 ? QStringLiteral("None")
                                                 : QStringLiteral("%1 (%2 %3)")
                                                       .arg(locale.toString(sum.resources), PlanSummary::format(sum.people),
                                                            sum.people == 1 ? QStringLiteral("person") : QStringLiteral("people")));
        summaryWork->setText(PlanSummary::format(sum.hours) + QStringLiteral(" h"));
        summaryFte->setText(PlanSummary::format(sum.fullTimeEquivalents));
        summaryDuration->setText(!sum.firstDay ? QStringLiteral("Nothing scheduled")
                                               : QStringLiteral("%1 days (%2 working)")
                                                     .arg(locale.toString(sum.calendarDays), locale.toString(sum.workingDays)));
        const QString span = sum.spanText(m);
        summarySpan->setText(span);
        summarySpan->setVisible(!span.isEmpty());
        if (summaryDeadlines) {
            const QString count = locale.toString(sum.deadlines);
            summaryDeadlines->setText(sum.missedDeadlines > 0
                                          ? QStringLiteral("<a href=\"missed\">%1, %2 missed</a>").arg(count, locale.toString(sum.missedDeadlines))
                                          : QStringLiteral("%1, all met").arg(count));
            summaryDeadlines->setToolTip(sum.missedDeadlines > 0 ? QStringLiteral("Select what misses its deadline") : QString());
        }
        QString caption = QStringLiteral("Work counts each allocated resource's hours on the days it's booked, as the resource graph "
                                         "does; FTE is that work as full-time people, on average, over the working days.");
        if (sum.unstaffedHours > 0)
            caption += QStringLiteral(" %1 h more is in tasks nobody is allocated to yet.").arg(PlanSummary::format(sum.unstaffedHours));
        summaryCaption->setText(caption);
    });

    // The design review without the assistant (v0.64): worked out when asked, since a large
    // chart's review takes a moment, and marked out of date once the chart changes.
    page->group(QStringLiteral("Design"));
    {
        auto *check = new QPushButton(QStringLiteral("Check Design"));
        check->setObjectName(QStringLiteral("checkDesign"));
        page->wide(check);
        auto *stale = new QLabel(QStringLiteral("The chart has changed since it was checked."));
        stale->setObjectName(QStringLiteral("designStale"));
        stale->setWordWrap(true);
        stale->setForegroundRole(QPalette::PlaceholderText);
        page->wide(stale);
        auto *findings = new QListWidget;
        findings->setObjectName(QStringLiteral("designFindings"));
        findings->setWordWrap(true);
        findings->setSelectionMode(QAbstractItemView::NoSelection);
        findings->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
        page->wide(findings);
        // As tall as what it says, up to about ten lines, then it scrolls (v0.68), rather
        // than a fixed box around "Nothing to tidy.".
        auto fit = [findings] {
            findings->doItemsLayout();
            int rows = 0;
            for (int i = 0; i < findings->count(); ++i)
                rows += std::max(findings->sizeHintForRow(i), findings->fontMetrics().lineSpacing());
            const int most = findings->fontMetrics().lineSpacing() * 10 + 8;
            findings->setFixedHeight(std::min(rows, most) + 2 * findings->frameWidth() + 2);
        };
        auto show = [this, check, stale, findings, fit] {
            const bool checked = m_designChecked.has_value();
            const bool outOfDate = checked && !(*m_designChecked == m_doc->model());
            check->setText(outOfDate ? QStringLiteral("Check Again") : QStringLiteral("Check Design"));
            stale->setVisible(outOfDate);
            findings->setVisible(checked);
            findings->clear();
            if (!checked)
                return;
            if (m_designReview.findings.isEmpty()) {
                findings->addItem(QStringLiteral("Nothing to tidy."));
                fit();
                return;
            }
            for (const DesignReview::Finding &f : m_designReview.findings) {
                auto *row = new QListWidgetItem(f.detail, findings);
                QVariantList ids;
                for (const QUuid &id : f.itemIDs)
                    ids << id;
                row->setData(Qt::UserRole, ids);
            }
            if (m_designReview.omitted > 0)
                findings->addItem(QStringLiteral("…and %1 more.").arg(m_designReview.omitted));
            fit();
        };
        connect(check, &QPushButton::clicked, this, [this, show] {
            m_designChecked = m_doc->model();
            m_designReview = DesignReview::review(*m_designChecked);
            show();
        });
        connect(findings, &QListWidget::itemClicked, this, [this](QListWidgetItem *row) {
            QList<QUuid> ids;
            for (const QVariant &v : row->data(Qt::UserRole).toList())
                if (m_doc->model().find(v.toUuid()))
                    ids << v.toUuid();
            if (!ids.isEmpty())
                m_doc->setSelection(Selection::ofItems(ids));
        });
        page->onRefresh(show);
    }

    page->group(QStringLiteral("Project"));
    auto *start = dateEdit();
    auto *end = dateEdit();
    page->row(QStringLiteral("Start"), start);
    page->row(QStringLiteral("End"), end);
    connect(start, &QDateEdit::dateChanged, this, [this](const QDate &d) {
        m_doc->apply(QStringLiteral("Change Project Start"), [&](ChartModel &m) {
            m.projectStart = d;
            if (m.projectEnd < d)
                m.projectEnd = d;
        });
    });
    connect(end, &QDateEdit::dateChanged, this, [this](const QDate &d) {
        m_doc->apply(QStringLiteral("Change Project End"), [&](ChartModel &m) { m.projectEnd = std::max(d, m.projectStart); });
    });

    // Days nobody on the chart works, which every span, the utilisation graph, and levelling
    // skip.
    page->group(QStringLiteral("Holidays"));
    for (const Holiday &h : m_doc->model().holidays) {
        auto *row = new QWidget;
        auto *hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        auto *text = new QLabel(QStringLiteral("%1 — %2").arg(QLocale().toString(h.date, QStringLiteral("d MMM yyyy")),
                                                             h.name.isEmpty() ? QStringLiteral("Holiday") : h.name));
        auto *remove = new QToolButton;
        remove->setText(QStringLiteral("−"));
        remove->setToolTip(QStringLiteral("Remove this holiday"));
        remove->setAutoRaise(true);
        const QDate date = h.date;
        connect(remove, &QToolButton::clicked, this, [this, date] {
            m_doc->apply(QStringLiteral("Remove Holiday"), [&](ChartModel &m) {
                m.holidays.removeIf([&](const Holiday &x) { return x.date == date; });
            });
        });
        hl->addWidget(text, 1);
        hl->addWidget(remove);
        page->wide(row);
    }
    {
        // The date on a row of its own, then the name and Add beneath it, so the name field
        // has room in the inspector's width (v0.68).
        auto *date = dateEdit();
        date->setObjectName(QStringLiteral("holidayDate"));
        date->setDate(QDate::currentDate());
        page->row(QStringLiteral("Date"), date);
        auto *row = new QWidget;
        auto *hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        auto *name = new QLineEdit;
        name->setObjectName(QStringLiteral("holidayName"));
        name->setPlaceholderText(QStringLiteral("Name"));
        auto *add = new QPushButton(QStringLiteral("Add"));
        add->setObjectName(QStringLiteral("addHoliday"));
        connect(add, &QPushButton::clicked, this, [this, date, name] {
            // What's shown is what's added, even when the date's text hasn't been committed
            // yet (a click on Add doesn't always take focus from it).
            const Holiday h{committedDate(date), name->text().trimmed()};
            m_doc->apply(QStringLiteral("Add Holiday"), [&](ChartModel &m) {
                QVector<Holiday> list = m.holidays;
                list.push_back(h);
                m.setHolidays(list);
            });
        });
        hl->addWidget(name, 1);
        hl->addWidget(add);
        page->wide(row);
    }

    // The title block and slide frame (PageSettings), as the Mac's Chart tab has them.
    page->group(QStringLiteral("Page"));
    auto *showTitle = new QCheckBox(QStringLiteral("Show the title block"));
    page->wide(showTitle);
    connect(showTitle, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Title Block") : QStringLiteral("Hide Title Block"),
                     [&](ChartModel &m) { m.page.showsTitleBlock = on; });
    });
    auto *title = new QLineEdit;
    title->setObjectName(QStringLiteral("pageTitle"));
    page->row(QStringLiteral("Title"), title);
    connect(title, &QLineEdit::editingFinished, this, [this, title] {
        // Empty follows the tab's name again.
        const QString typed = title->text();
        m_doc->apply(QStringLiteral("Change Title"), [&](ChartModel &m) {
            m.page.title = typed.trimmed().isEmpty() ? std::nullopt : std::optional<QString>(typed);
        });
    });
    auto *subtitle = new QLineEdit;
    subtitle->setObjectName(QStringLiteral("pageSubtitle"));
    page->row(QStringLiteral("Subtitle"), subtitle);
    connect(subtitle, &QLineEdit::editingFinished, this, [this, subtitle] {
        const QString typed = subtitle->text();
        m_doc->apply(QStringLiteral("Change Subtitle"), [&](ChartModel &m) { m.page.subtitle = typed; });
    });
    auto *dateKind = combo();
    dateKind->setObjectName(QStringLiteral("pageDate"));
    for (TitleDate d : TitleDates::kAll)
        dateKind->addItem(TitleDates::displayName(d), int(d));
    page->row(QStringLiteral("Date"), dateKind);
    auto *fixedDate = dateEdit();
    fixedDate->setObjectName(QStringLiteral("pageFixedDate"));
    page->row(QString(), fixedDate);
    connect(dateKind, &QComboBox::activated, this, [this, dateKind](int index) {
        const auto d = TitleDate(dateKind->itemData(index).toInt());
        m_doc->apply(QStringLiteral("Change Title Date"), [&](ChartModel &m) {
            m.page.date = d;
            // A fixed date starts out as today, so the picker shows what the block does.
            if (d == TitleDate::Fixed && !m.page.fixedDate)
                m.page.fixedDate = QDate::currentDate();
        });
    });
    connect(fixedDate, &QDateEdit::dateChanged, this, [this](const QDate &d) {
        m_doc->apply(QStringLiteral("Change Title Date"), [&](ChartModel &m) { m.page.fixedDate = d; });
    });
    auto *frame = combo();
    frame->setObjectName(QStringLiteral("pageSlideFrame"));
    for (SlideFrame f : SlideFrames::kAll)
        frame->addItem(SlideFrames::displayName(f), int(f));
    page->row(QStringLiteral("Slide Frame"), frame);
    connect(frame, &QComboBox::activated, this, [this, frame](int index) {
        const auto f = SlideFrame(frame->itemData(index).toInt());
        m_doc->apply(QStringLiteral("Change Slide Frame"), [&](ChartModel &m) { m.page.slideFrame = f; });
    });
    // A table of names down the left of the page, instead of labels on the bars.
    auto *labelColumn = new QCheckBox(QStringLiteral("Show the label column"));
    labelColumn->setObjectName(QStringLiteral("pageLabelColumn"));
    page->wide(labelColumn);
    connect(labelColumn, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Label Column") : QStringLiteral("Hide Label Column"),
                     [&](ChartModel &m) { m.page.showsLabelColumn = on; });
    });
    auto *labels = combo();
    labels->setObjectName(QStringLiteral("pageLabelPosition"));
    for (LabelPosition p : LabelPositions::kAll)
        labels->addItem(LabelPositions::displayName(p), int(p));
    page->row(QStringLiteral("Labels"), labels);
    connect(labels, &QComboBox::activated, this, [this, labels](int index) {
        const auto p = LabelPosition(labels->itemData(index).toInt());
        m_doc->apply(QStringLiteral("Change Label Position"), [&](ChartModel &m) { m.page.labelPosition = p; });
    });
    // The details after each label, each its own switch.
    struct Detail {
        const char *label, *name;
        bool PageSettings::*field;
    };
    const Detail detailFields[] = {{"Show dates", "Dates", &PageSettings::labelShowsDates},
                                   {"Show duration", "Duration", &PageSettings::labelShowsDuration},
                                   {"Show % complete", "% Complete", &PageSettings::labelShowsProgress}};
    QList<std::pair<QCheckBox *, bool PageSettings::*>> details;
    for (const Detail &d : detailFields) {
        auto *box = new QCheckBox(QString::fromUtf8(d.label));
        page->wide(box);
        const QString name = QString::fromUtf8(d.name);
        const auto field = d.field;
        connect(box, &QCheckBox::toggled, this, [this, name, field](bool on) {
            m_doc->apply((on ? QStringLiteral("Show %1 on Labels") : QStringLiteral("Hide %1 on Labels")).arg(name),
                         [&](ChartModel &m) { m.page.*field = on; });
        });
        details.append({box, field});
    }
    {
        auto *note = new QLabel(QStringLiteral("The title block and slide frame shape what Copy Chart, printing, and File ▸ "
                                               "Export produce. An empty title follows the tab's name. Labels on Automatic sit "
                                               "inside a bar when they fit, and beside it when they don't; with the label "
                                               "column showing, the column carries them instead."));
        note->setWordWrap(true);
        note->setForegroundRole(QPalette::PlaceholderText);
        page->wide(note);
    }
    page->onRefresh([this, labels, details, labelColumn] {
        const PageSettings &pg = m_doc->model().page;
        setQuietly(labelColumn, &QCheckBox::setChecked, pg.showsLabelColumn);
        setQuietly(labels, &QComboBox::setCurrentIndex, labels->findData(int(pg.labelPosition)));
        for (const auto &[box, field] : details)
            setQuietly(box, &QCheckBox::setChecked, pg.*field);
    });
    page->onRefresh([this, showTitle, title, subtitle, dateKind, fixedDate, frame] {
        const ChartModel &m = m_doc->model();
        setQuietly(showTitle, &QCheckBox::setChecked, m.page.showsTitleBlock);
        title->setPlaceholderText(m.tabName);
        if (!title->hasFocus())
            setQuietly(title, &QLineEdit::setText, m.page.title.value_or(QString()));
        if (!subtitle->hasFocus())
            setQuietly(subtitle, &QLineEdit::setText, m.page.subtitle);
        setQuietly(dateKind, &QComboBox::setCurrentIndex, dateKind->findData(int(m.page.date)));
        setQuietly(fixedDate, &QDateEdit::setDate, m.page.fixedDate.value_or(QDate::currentDate()));
        fixedDate->setEnabled(m.page.date == TitleDate::Fixed);
        setQuietly(frame, &QComboBox::setCurrentIndex, frame->findData(int(m.page.slideFrame)));
    });

    // The time scale (see docs/spec/time-scale.md): weekends folded out of the
    // axis, how the header names weeks, and the month the fiscal year starts in.
    page->group(QStringLiteral("Time Scale"));
    auto *hideWeekends = new QCheckBox(QStringLiteral("Hide weekends"));
    hideWeekends->setObjectName(QStringLiteral("pageHideWeekends"));
    page->wide(hideWeekends);
    connect(hideWeekends, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Hide Weekends") : QStringLiteral("Show Weekends"),
                     [&](ChartModel &m) { m.page.hidesWeekends = on; });
    });
    auto *weekLabels = combo();
    weekLabels->setObjectName(QStringLiteral("pageWeekLabels"));
    for (WeekLabels w : WeekLabelsKeys::kAll)
        weekLabels->addItem(WeekLabelsKeys::displayName(w), int(w));
    page->row(QStringLiteral("Week Labels"), weekLabels);
    connect(weekLabels, &QComboBox::activated, this, [this, weekLabels](int index) {
        const auto w = WeekLabels(weekLabels->itemData(index).toInt());
        m_doc->apply(QStringLiteral("Change Week Labels"), [&](ChartModel &m) { m.page.weekLabels = w; });
    });
    auto *fiscal = combo();
    fiscal->setObjectName(QStringLiteral("pageFiscalYear"));
    for (int month = 1; month <= 12; ++month)
        fiscal->addItem(QLocale().standaloneMonthName(month), month);
    page->row(QStringLiteral("Fiscal Year Starts"), fiscal);
    connect(fiscal, &QComboBox::activated, this, [this, fiscal](int index) {
        const int month = fiscal->itemData(index).toInt();
        m_doc->apply(QStringLiteral("Change Fiscal Year"), [&](ChartModel &m) { m.page.fiscalYearStartMonth = month; });
    });
    {
        auto *note = new QLabel(QStringLiteral("Hidden weekends take no width, so each week is five columns; dates and "
                                               "durations are unchanged. The header's quarters and years count from the "
                                               "fiscal year's first month, named by the year they end in (\u201cQ1 FY27\u201d)."));
        note->setWordWrap(true);
        note->setForegroundRole(QPalette::PlaceholderText);
        page->wide(note);
    }
    page->onRefresh([this, hideWeekends, weekLabels, fiscal] {
        const PageSettings &pg = m_doc->model().page;
        setQuietly(hideWeekends, &QCheckBox::setChecked, pg.hidesWeekends);
        setQuietly(weekLabels, &QComboBox::setCurrentIndex, weekLabels->findData(int(pg.weekLabels)));
        setQuietly(fiscal, &QComboBox::setCurrentIndex, fiscal->findData(pg.fiscalYearStartMonth));
    });

    page->group(QStringLiteral("View"));
    auto *zoom = doubleSpin(ChartMetrics::kMinZoom * 100, ChartMetrics::kMaxZoom * 100, 10, 0, QStringLiteral("%"));
    auto *rows = doubleSpin(ChartMetrics::kMinRowScale * 100, ChartMetrics::kMaxRowScale * 100, 10, 0, QStringLiteral("%"));
    page->row(QStringLiteral("Zoom"), zoom);
    page->row(QStringLiteral("Row height"), rows);
    connect(zoom, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        m_doc->apply(QStringLiteral("Zoom"), [&](ChartModel &m) { m.zoom = v / 100.0; }, QStringLiteral("zoom"));
    });
    connect(rows, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        m_doc->apply(QStringLiteral("Zoom"), [&](ChartModel &m) { m.rowScale = v / 100.0; }, QStringLiteral("zoom"));
    });

    page->group(QStringLiteral("Baseline"));
    auto *showBaseline = new QCheckBox(QStringLiteral("Show planned spans"));
    page->wide(showBaseline);
    connect(showBaseline, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Baseline") : QStringLiteral("Hide Baseline"), [&](ChartModel &m) { m.showsBaseline = on; });
    });
    const auto runBaseline = [this](const ChartCommand &command) {
        if (auto result = command.run(m_doc->model()))
            m_doc->apply(result->actionName, [&](ChartModel &m) { m = result->chart; });
    };
    if (m_doc->model().baselines.size() > 1) {
        auto *compareWith = combo();
        compareWith->setObjectName(QStringLiteral("comparedBaseline"));
        page->row(QStringLiteral("Compare With"), compareWith);
        connect(compareWith, &QComboBox::activated, this, [compareWith, runBaseline](int index) {
            runBaseline(ChartCommand::compareBaseline(compareWith->itemData(index).toUuid()));
        });
        page->onRefresh([this, compareWith] {
            const QSignalBlocker block(compareWith);
            compareWith->clear();
            for (const ChartBaseline &b : Baseline::all(m_doc->model())) {
                compareWith->addItem(b.name, b.id);
                if (b.isCompared())
                    compareWith->setCurrentIndex(compareWith->count() - 1);
            }
        });
    }
    if (m_doc->model().hasBaseline()) {
        auto *name = new QLineEdit;
        name->setObjectName(QStringLiteral("baselineName"));
        name->setMaxLength(ChartBaseline::kMaxNameLength);
        page->row(QStringLiteral("Name"), name);
        // The baseline the field is showing, so that typing is never given to another.
        auto shown = std::make_shared<std::pair<QUuid, QString>>();
        const auto show = [this, name, shown](bool always) {
            const auto compared = Baseline::compared(m_doc->model());
            if (!compared || (!always && *shown == std::pair(compared->id, compared->name)))
                return;
            *shown = {compared->id, compared->name};
            setQuietly(name, &QLineEdit::setText, compared->name);
        };
        connect(name, &QLineEdit::editingFinished, this, [name, shown, show, runBaseline] {
            runBaseline(ChartCommand::renameBaseline(shown->first, name->text()));
            show(true); // a blank name is refused, and a taken one has a number added
        });
        page->onRefresh([show] { show(false); });
    }
    auto *baselineSummary = new QLabel;
    baselineSummary->setWordWrap(true);
    baselineSummary->setForegroundRole(QPalette::PlaceholderText);
    page->wide(baselineSummary);
    auto *baselineButtons = new QWidget;
    auto *bl = new QHBoxLayout(baselineButtons);
    bl->setContentsMargins(0, 0, 0, 0);
    QList<QPushButton *> recordButtons; // those that need something to record
    const auto baselineButton = [&](const QString &title, const char *objectName, const QString &tip, const ChartCommand &command) {
        auto *button = new QPushButton(title);
        button->setObjectName(QLatin1String(objectName));
        button->setToolTip(tip);
        bl->addWidget(button);
        connect(button, &QPushButton::clicked, this, [runBaseline, command] { runBaseline(command); });
        return button;
    };
    if (m_doc->model().hasBaseline()) {
        recordButtons << baselineButton(QStringLiteral("Update"), "updateBaseline",
                                        QStringLiteral("Records the plan as it now stands, in place of what this baseline held."),
                                        ChartCommand::setBaseline());
        recordButtons << baselineButton(QStringLiteral("Add"), "addBaseline",
                                        QStringLiteral("Records the plan as it now stands as a further baseline, keeping this one."),
                                        ChartCommand::addBaseline());
        baselineButton(QStringLiteral("Clear"), "clearBaseline", QStringLiteral("Forgets this baseline."), ChartCommand::clearBaseline());
    } else {
        recordButtons << baselineButton(QStringLiteral("Set Baseline"), "updateBaseline",
                                        QStringLiteral("Records the plan as it now stands."), ChartCommand::setBaseline());
    }
    page->wide(baselineButtons);
    page->onRefresh([this, showBaseline, baselineSummary, recordButtons] {
        const ChartModel &m = m_doc->model();
        setQuietly(showBaseline, &QCheckBox::setChecked, m.showsBaseline);
        baselineSummary->setText(Baseline::summaryText(m));
        const bool canRecord = std::any_of(m.items.begin(), m.items.end(), [](const GanttItem &it) { return Baseline::canBaseline(it.kind); });
        for (QPushButton *button : recordButtons)
            button->setEnabled(canRecord);
    });

    page->group(QStringLiteral("Timeline"));
    auto *showTimeline = new QCheckBox(QStringLiteral("Show the timeline band"));
    page->wide(showTimeline);
    connect(showTimeline, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Timeline") : QStringLiteral("Hide Timeline"), [&](ChartModel &m) { m.showsTimeline = on; });
    });
    page->onRefresh([this, showTimeline] { setQuietly(showTimeline, &QCheckBox::setChecked, m_doc->model().showsTimeline); });

    page->group(QStringLiteral("Critical Path"));
    auto *showPath = new QCheckBox(QStringLiteral("Outline critical path"));
    page->wide(showPath);
    connect(showPath, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Critical Path") : QStringLiteral("Hide Critical Path"),
                     [&](ChartModel &m) { m.showsCriticalPath = on; });
    });
    auto *pathSummary = new QLabel;
    pathSummary->setWordWrap(true);
    pathSummary->setForegroundRole(QPalette::PlaceholderText);
    page->wide(pathSummary);
    page->onRefresh([this, showPath, pathSummary] {
        const ChartModel &m = m_doc->model();
        setQuietly(showPath, &QCheckBox::setChecked, m.showsCriticalPath);
        const CriticalPathAnalysis a = CriticalPathAnalysis::compute(m);
        if (!a.finish) {
            pathSummary->setText(QStringLiteral("Add tasks or milestones to find the path that sets the project's finish."));
            return;
        }
        const int n = a.criticalItems.size();
        // The finish is exclusive; the plan finishes on the day before it.
        pathSummary->setText(QStringLiteral("%1 critical item%2, finishing %3.")
                                 .arg(n)
                                 .arg(n == 1 ? "" : "s")
                                 .arg(QLocale().toString(a.finish->addDays(-1), QStringLiteral("d MMM yyyy"))));
    });

    page->group(QStringLiteral("Resource Graph"));
    auto *showGraph = new QCheckBox(QStringLiteral("Show resource graph"));
    page->wide(showGraph);
    connect(showGraph, &QCheckBox::toggled, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Resource Graph") : QStringLiteral("Hide Resource Graph"),
                     [&](ChartModel &m) { m.showsResourceGraph = on; });
    });
    auto *unit = combo();
    unit->addItem(ResourceUtilization::title(ResourceGraphUnit::HoursPerDay));
    unit->addItem(ResourceUtilization::title(ResourceGraphUnit::FullTimeEquivalents));
    page->row(QStringLiteral("Unit"), unit);
    connect(unit, &QComboBox::activated, this, [this](int i) {
        m_doc->apply(QStringLiteral("Change Resource Graph Unit"), [&](ChartModel &m) {
            m.resourceGraphUnit = i == 1 ? ResourceGraphUnit::FullTimeEquivalents : ResourceGraphUnit::HoursPerDay;
        });
    });

    addConnectionGroups(page);

    auto *summary = new QLabel;
    summary->setForegroundRole(QPalette::PlaceholderText);
    page->group(QString());
    page->wide(summary);
    page->onRefresh([this, showGraph, unit] {
        const ChartModel &m = m_doc->model();
        setQuietly(showGraph, &QCheckBox::setChecked, m.showsResourceGraph);
        setQuietly(unit, &QComboBox::setCurrentIndex, m.resourceGraphUnit == ResourceGraphUnit::FullTimeEquivalents ? 1 : 0);
    });

    page->onRefresh([this, start, end, zoom, rows, summary] {
        const ChartModel &m = m_doc->model();
        setQuietly(start, &QDateEdit::setDate, m.projectStart);
        setQuietly(end, &QDateEdit::setDate, m.projectEnd);
        setQuietly(zoom, &QDoubleSpinBox::setValue, std::round(m.zoom * 100));
        setQuietly(rows, &QDoubleSpinBox::setValue, std::round(m.rowScale * 100));
        summary->setText(QStringLiteral("%1 objects, %2 relationships").arg(m.items.size()).arg(m.dependencies.size()));
    });
    return page;
}

// ---------------------------------------------------------------------------------------
// Resources: a task's allocation and effort, and a resource's own editor

namespace {
QLabel *caption(const QString &text)
{
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setForegroundRole(QPalette::PlaceholderText);
    QFont f = l->font();
    f.setPointSizeF(f.pointSizeF() * 0.9);
    l->setFont(f);
    return l;
}

QString hoursText(double h) { return QLocale().toString(h, 'f', std::abs(h - std::round(h)) < 0.05 ? 0 : 1); }
} // namespace

// ---------------------------------------------------------------------------------------
// The file the chart was imported from (docs/spec/external-ids.md, Merging an import): what an
// update leaves out, and forgetting it

void Inspector::addImportedFileGroup(FormPage *page, const QUuid &id)
{
    page->group(QStringLiteral("Imported File"));
    auto *name = new QLabel;
    name->setObjectName(QStringLiteral("importedName"));
    name->setTextFormat(Qt::PlainText);
    name->setWordWrap(true);
    page->wide(name);
    auto *note = caption(QString());
    note->setObjectName(QStringLiteral("importedNote"));
    page->wide(note);
    auto *bringBack = new QPushButton(QStringLiteral("Bring Them Back"));
    bringBack->setObjectName(QStringLiteral("importedBringBack"));
    bringBack->setToolTip(QStringLiteral("The next update adds them again"));
    page->wide(bringBack);
    connect(bringBack, &QPushButton::clicked, this, [this, id] {
        m_doc->applyProject(QStringLiteral("Bring Back Imported Tasks"), [&](ChartProject &p) {
            for (Connection &c : p.connections)
                if (c.id == id)
                    External::forgetDismissed(c);
        });
    });
    auto *remove = new QPushButton(QStringLiteral("Disconnect"));
    remove->setObjectName(QStringLiteral("importedRemove"));
    remove->setToolTip(QStringLiteral("Keep the tasks, but stop updating them from the file"));
    page->wide(remove);
    connect(remove, &QPushButton::clicked, this, [this, id] {
        m_doc->applyProject(QStringLiteral("Disconnect from File"), [&](ChartProject &p) { External::removeConnection(p, id); });
    });
    page->onRefresh([=, this] {
        const Connection *c = External::findConnection(m_doc->project(), id);
        if (!c)
            return;
        const QString sheet = FileImport::sheetName(*c);
        name->setText(sheet.isEmpty() ? c->name : c->name + QStringLiteral(" (") + sheet + QLatin1Char(')'));
        const int gone = External::dismissedCount(*c);
        note->setVisible(gone > 0);
        bringBack->setVisible(gone > 0);
        note->setText(gone == 1 ? QStringLiteral("1 task removed from the chart is left out when updating.")
                                : QStringLiteral("%1 tasks removed from the chart are left out when updating.").arg(gone));
    });
}

// ---------------------------------------------------------------------------------------
// GitLab (docs/spec/gitlab.md, In the inspector)

void Inspector::addGitLabGroup(FormPage *page)
{
    const GanttItem *it = primary();
    const Connection *connection = it && it->external ? External::findConnection(m_doc->project(), it->external->connection) : nullptr;
    if (!connection || connection->kind != GitLab::kKind)
        return;
    page->group(QStringLiteral("GitLab"));
    const bool isIssue = it->external->kind == QLatin1String("issue");
    auto *link = new QLabel;
    link->setObjectName(QStringLiteral("gitlabLink"));
    link->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    page->row(isIssue ? QStringLiteral("Issue") : QStringLiteral("Milestone"), link);
    connect(link, &QLabel::linkActivated, this, [this] {
        const GanttItem *p = primary();
        if (const QUrl url = p && p->external ? External::page(m_doc->project(), *p->external) : QUrl(); url.isValid())
            QDesktopServices::openUrl(url);
    });
    auto *status = caption(QString());
    status->setObjectName(QStringLiteral("gitlabStatus"));
    status->setTextFormat(Qt::PlainText);
    page->wide(status);
    auto *disconnectButton = new QPushButton(QStringLiteral("Disconnect"));
    disconnectButton->setObjectName(QStringLiteral("gitlabDisconnect"));
    disconnectButton->setToolTip(QStringLiteral("Keep this on the chart as an ordinary object. Refreshing won't change it or bring in "
                                                "another for the same %1.")
                                     .arg(isIssue ? QStringLiteral("issue") : QStringLiteral("milestone")));
    page->wide(disconnectButton);
    connect(disconnectButton, &QPushButton::clicked, this,
            [this] { edit(QStringLiteral("Disconnect from GitLab"), [](GanttItem &g) { g.external.reset(); }); });
    page->onRefresh([this, link, status] {
        const GanttItem *p = primary();
        if (!p || !p->external)
            return;
        const ChartProject &project = m_doc->project();
        const QString text = (p->external->key.isEmpty() ? QStringLiteral("Open") : p->external->key).toHtmlEscaped();
        const bool opens = External::page(project, *p->external).isValid();
        link->setText(opens ? QStringLiteral("<a href=\"page\">%1</a>").arg(text) : p->external->key.isEmpty() ? QStringLiteral("—") : text);
        QStringList lines;
        if (p->external->notFound)
            lines << QStringLiteral("Not found when last refreshed. It was deleted, or your token can't see it.");
        const auto changes = GitLab::pending(project, project.activeSheetID, p->id);
        if (!changes.isEmpty())
            lines << QStringLiteral("Changed here, not in GitLab:");
        for (const GitLab::Change &c : changes)
            lines << QStringLiteral("%1: %2 → %3")
                         .arg(GitLab::fieldName(c.field), GitLab::valueText(project, project.activeSheetID, c.field, c.agreed),
                              GitLab::valueText(project, project.activeSheetID, c.field, c.chart));
        if (lines.isEmpty())
            lines << QStringLiteral("The same here as when last refreshed.");
        status->setText(lines.join(QLatin1Char('\n')));
    });
}

void Inspector::addConnectionGroups(FormPage *page)
{
    if (const Connection *file = FileImport::connectionOn(m_doc->project(), m_doc->project().activeSheetID))
        addImportedFileGroup(page, file->id);
    for (const Connection &each : GitLab::connectionsOn(m_doc->project(), m_doc->project().activeSheetID)) {
        const QUuid id = each.id;
        page->group(QStringLiteral("GitLab"));
        auto *name = new QLabel;
        name->setTextFormat(Qt::PlainText);
        name->setWordWrap(true);
        page->wide(name);
        auto change = [this, id](const QString &undoName, const std::function<void(Connection &)> &fn) {
            m_doc->applyProject(undoName, [&](ChartProject &p) {
                for (Connection &c : p.connections)
                    if (c.id == id)
                        fn(c);
            });
        };
        auto choose = [change](const std::function<void(GitLabClient::Choice &)> &fn) {
            change(QStringLiteral("Change GitLab Issues"), [&](Connection &c) {
                auto choice = GitLabClient::Choice::fromOptions(c.options);
                fn(choice);
                c.options = choice.toOptions(c.options);
            });
        };
        auto *issues = combo();
        issues->setObjectName(QStringLiteral("gitlabIssues"));
        issues->addItem(QStringLiteral("Open and recent"));
        issues->addItem(QStringLiteral("All"));
        issues->setToolTip(QStringLiteral("Open and recent brings in open issues, and those closed within %1 days").arg(GitLabClient::kRecentDays));
        page->row(QStringLiteral("Issues"), issues);
        connect(issues, &QComboBox::activated, this, [choose](int i) { choose([i](auto &c) { c.isEverything = i == 1; }); });
        auto *label = new QLineEdit, *milestone = new QLineEdit;
        label->setObjectName(QStringLiteral("gitlabLabel"));
        for (QLineEdit *field : {label, milestone})
            field->setPlaceholderText(QStringLiteral("Any"));
        page->row(QStringLiteral("With label"), label);
        page->row(QStringLiteral("In milestone"), milestone);
        connect(label, &QLineEdit::editingFinished, this, [=] { choose([&](auto &c) { c.label = label->text().trimmed(); }); });
        connect(milestone, &QLineEdit::editingFinished, this, [=] { choose([&](auto &c) { c.milestone = milestone->text().trimmed(); }); });
        auto *note = caption(QString());
        note->setObjectName(QStringLiteral("gitlabNote"));
        page->wide(note);
        auto *bringBack = new QPushButton(QStringLiteral("Bring Them Back"));
        bringBack->setObjectName(QStringLiteral("gitlabBringBack"));
        bringBack->setToolTip(QStringLiteral("The next refresh adds them again"));
        page->wide(bringBack);
        connect(bringBack, &QPushButton::clicked, this,
                [change] { change(QStringLiteral("Bring Back GitLab Issues"), [](Connection &c) { External::forgetDismissed(c); }); });
        auto *remove = new QPushButton(QStringLiteral("Disconnect Everything"));
        remove->setObjectName(QStringLiteral("gitlabRemove"));
        remove->setToolTip(QStringLiteral("Keep the tasks, on every tab, but stop them standing for GitLab's issues"));
        page->wide(remove);
        connect(remove, &QPushButton::clicked, this, [this, id] {
            m_doc->applyProject(QStringLiteral("Disconnect from GitLab"), [&](ChartProject &p) { External::removeConnection(p, id); });
        });
        page->onRefresh([=, this] {
            const Connection *c = External::findConnection(m_doc->project(), id);
            if (!c)
                return;
            const auto choice = GitLabClient::Choice::fromOptions(c->options);
            name->setText(c->name);
            setQuietly(issues, &QComboBox::setCurrentIndex, choice.isEverything ? 1 : 0);
            if (!label->hasFocus())
                label->setText(choice.label);
            if (!milestone->hasFocus())
                milestone->setText(choice.milestone);
            const int gone = External::dismissedCount(*c);
            note->setVisible(gone > 0);
            bringBack->setVisible(gone > 0);
            note->setText(gone == 1 ? QStringLiteral("1 thing removed from the chart is left out when refreshing.")
                                    : QStringLiteral("%1 things removed from the chart are left out when refreshing.").arg(gone));
        });
    }
}

void Inspector::addResourceGroups(FormPage *page)
{
    const ChartModel &m = m_doc->model();
    const GanttItem *it = primary();
    const QUuid id = it->id;

    page->group(QStringLiteral("Resources"));
    const auto allocated = m.assignedResources(*it);
    if (allocated.isEmpty()) {
        page->wide(caption(m.resources.isEmpty()
                               ? QStringLiteral("No resources exist yet. Add one in the Resources palette on the left.")
                               : QStringLiteral("Nobody allocated. Drag a resource onto the bar, or add one below.")));
    }
    for (const Resource *r : allocated) {
        auto *row = new QWidget;
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *badge = new QLabel;
        badge->setPixmap(Icons::resourceBadge(*r, 20).pixmap(20, 20));
        auto *text = new QLabel(QStringLiteral("%1<br><small>%2% · %3</small>")
                                    .arg(r->name.toHtmlEscaped())
                                    .arg(std::lround(r->availability * 100))
                                    .arg(r->workCalendar.shortDescription()));
        auto *remove = new QToolButton;
        remove->setText(QStringLiteral("−"));
        remove->setAutoRaise(true);
        remove->setToolTip(QStringLiteral("Remove %1 from this task").arg(r->name));
        const QUuid rid = r->id;
        const QString name = r->name;
        connect(remove, &QToolButton::clicked, this, [this, id, rid, name] {
            m_doc->apply(QStringLiteral("Remove %1").arg(name), [&](ChartModel &mm) { mm.deallocate(rid, id); });
        });
        h->addWidget(badge);
        h->addWidget(text, 1);
        h->addWidget(remove);
        page->wide(row);
    }
    if (allocated.size() < m.resources.size()) {
        auto *add = new QPushButton(QStringLiteral("Add Resource"));
        auto *menu = new QMenu(add);
        add->setMenu(menu);
        connect(menu, &QMenu::aboutToShow, this, [this, menu, id] {
            menu->clear();
            const ChartModel &mm = m_doc->model();
            const GanttItem *task = mm.find(id);
            if (!task)
                return;
            for (const Resource &r : mm.resources) {
                if (task->resourceIDs.contains(r.id))
                    continue;
                const QUuid rid = r.id;
                const QString name = r.name;
                menu->addAction(Icons::resourceBadge(r, 16), r.name, this, [this, id, rid, name] {
                    m_doc->apply(QStringLiteral("Allocate %1").arg(name), [&](ChartModel &x) { x.allocate(rid, id); });
                });
            }
        });
        page->wide(add);
    }

    page->group(QStringLiteral("Effort"));
    auto *effort = new QCheckBox(QStringLiteral("Duration from hours of work"));
    page->wide(effort);
    connect(effort, &QCheckBox::toggled, this, [this, id](bool on) {
        // Turning it on seeds the hours from the work the current span already implies, so
        // the number starts out describing this task; off hands the duration back.
        m_doc->apply(on ? QStringLiteral("Use Hours of Work") : QStringLiteral("Set Duration Directly"), [&](ChartModel &mm) {
            if (GanttItem *t = mm.find(id)) {
                t->allocatedHours = on ? std::optional<double>(mm.equivalentAllocatedHours(*t)) : std::nullopt;
                // Back to a set duration with resources on it: the working days its span covers.
                if (!on && mm.isWorkingDayTask(*t))
                    t->workDays = std::max(1, mm.workingDayCount(*t));
            }
        });
    });
    if (it->isEffortDriven()) {
        auto *hours = doubleSpin(1, 100000, 4, 1, QStringLiteral(" h"));
        page->row(QStringLiteral("Hours of Work"), hours);
        connect(hours, &QDoubleSpinBox::valueChanged, this, [this, id](double v) {
            m_doc->apply(QStringLiteral("Edit Hours of Work"), [&](ChartModel &mm) {
                if (GanttItem *t = mm.find(id))
                    t->allocatedHours = std::max(1.0, v);
            }, QStringLiteral("hours") + id.toString());
        });
        // The arithmetic actually used, so a span longer than hours ÷ capacity reads as
        // the weekend it is rather than a miscalculation.
        auto *explain = caption(QString());
        page->wide(explain);
        page->onRefresh([this, hours, explain, effort] {
            const GanttItem *p = primary();
            if (!p)
                return;
            const ChartModel &mm = m_doc->model();
            setQuietly(effort, &QCheckBox::setChecked, p->isEffortDriven());
            setQuietly(hours, &QDoubleSpinBox::setValue, p->allocatedHours.value_or(0));
            const int n = mm.assignedResources(*p).size();
            const int working = mm.workingDayCount(*p);
            explain->setText(QStringLiteral("%1 h/day from %2 · %3 working day%4 across %5 calendar days.")
                                 .arg(hoursText(mm.dailyEffortHours(*p)),
                                      n == 0 ? QStringLiteral("one assumed full-time resource")
                                             : QStringLiteral("%1 resource%2").arg(n).arg(n == 1 ? "" : "s"))
                                 .arg(working)
                                 .arg(working == 1 ? "" : "s")
                                 .arg(p->duration));
        });
    } else {
        page->wide(caption(QStringLiteral("Turn this on to size the task from the work in it: the hours divided by what "
                                          "the allocated resources deliver in a day, spread over their working days.")));
        page->onRefresh([this, effort] {
            if (const GanttItem *p = primary())
                setQuietly(effort, &QCheckBox::setChecked, p->isEffortDriven());
        });
    }
}

void Inspector::editResource(const QString &name, const std::function<void(Resource &)> &fn, const QString &mergeKey)
{
    const QUuid id = m_doc->selection().resource;
    m_doc->apply(name, [&](ChartModel &m) {
        if (Resource *r = m.findResource(id))
            fn(*r);
    }, mergeKey.isEmpty() ? QString() : mergeKey + id.toString());
}

FormPage *Inspector::buildResource()
{
    auto *page = new FormPage;
    const QUuid id = m_doc->selection().resource;
    auto current = [this, id]() { return m_doc->model().findResource(id); };

    page->group(QString());
    auto *head = new QWidget;
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    auto *badge = new QLabel;
    auto *summary = caption(QString());
    hl->addWidget(badge);
    hl->addWidget(summary, 1);
    page->wide(head);

    page->group(QStringLiteral("Name"));
    auto *name = new QLineEdit;
    name->setObjectName(QStringLiteral("resourceName"));
    page->wide(name);
    connect(name, &QLineEdit::editingFinished, this, [this, name] {
        editResource(QStringLiteral("Rename Resource"), [&](Resource &r) { r.name = name->text(); });
    });

    page->group(QString());
    auto *availability = doubleSpin(0, 5000, 25, 0, QStringLiteral("%"));
    page->row(QStringLiteral("Availability"), availability);
    connect(availability, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        editResource(QStringLiteral("Edit Availability"), [&](Resource &r) { r.availability = v / 100; }, QStringLiteral("availability"));
    });
    page->wide(caption(QStringLiteral("100% is one full-time person. A team of three is 300%.")));

    page->group(QStringLiteral("Work Calendar"));
    auto *hoursPerDay = doubleSpin(0.5, 24, 0.5, 1);
    page->row(QStringLiteral("Hours / Day"), hoursPerDay);
    connect(hoursPerDay, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        editResource(QStringLiteral("Edit Work Calendar"), [&](Resource &r) { r.workCalendar.hoursPerDay = v; },
                     QStringLiteral("hoursPerDay"));
    });
    page->wide(caption(QStringLiteral("Working Days")));
    // Sunday first, matching the weekday numbering the calendar stores.
    auto *days = new QWidget;
    auto *dl = new QHBoxLayout(days);
    dl->setContentsMargins(0, 0, 0, 0);
    dl->setSpacing(3);
    static const char *const letters[] = {"S", "M", "T", "W", "T", "F", "S"};
    static const char *const names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    QList<QToolButton *> dayButtons;
    for (int weekday = 1; weekday <= 7; ++weekday) {
        auto *b = new QToolButton;
        b->setText(QLatin1String(letters[weekday - 1]));
        b->setToolTip(QLatin1String(names[weekday - 1]));
        b->setCheckable(true);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(b, &QToolButton::toggled, this, [this, weekday](bool on) {
            editResource(QStringLiteral("Edit Work Calendar"), [&](Resource &r) {
                if (on)
                    r.workCalendar.workingWeekdays.insert(weekday);
                else
                    r.workCalendar.workingWeekdays.remove(weekday);
            });
        });
        dl->addWidget(b);
        dayButtons << b;
    }
    page->wide(days);
    page->wide(caption(QStringLiteral("Work only happens on the selected days, so a task's span stretches across the days off inside it.")));
    auto *capacity = caption(QString());
    page->wide(capacity);

    // Its leave: periods it doesn't work, however its calendar reads (v0.67).
    page->group(QStringLiteral("Leave"));
    if (const Resource *r = current()) {
        for (const LeavePeriod &p : r->leave) {
            auto *row = new QWidget;
            auto *rl = new QHBoxLayout(row);
            rl->setContentsMargins(0, 0, 0, 0);
            const QLocale loc;
            QString when = p.from == p.to ? loc.toString(p.from, QStringLiteral("d MMM yyyy"))
                                          : QStringLiteral("%1 – %2").arg(loc.toString(p.from, QStringLiteral("d MMM")),
                                                                           loc.toString(p.to, QStringLiteral("d MMM yyyy")));
            if (!p.note.isEmpty())
                when += QStringLiteral(" · ") + p.note;
            auto *text = new QLabel(when);
            auto *remove = new QToolButton;
            remove->setText(QStringLiteral("−"));
            remove->setToolTip(QStringLiteral("Remove this leave"));
            remove->setAutoRaise(true);
            const LeavePeriod period = p;
            connect(remove, &QToolButton::clicked, this, [this, period] {
                editResource(QStringLiteral("Remove Leave"), [&](Resource &res) {
                    res.leave.removeIf([&](const LeavePeriod &x) { return x == period; });
                });
            });
            rl->addWidget(text, 1);
            rl->addWidget(remove);
            page->wide(row);
        }
    }
    {
        // From and To on rows of their own, then the note and Add, so the row fits the
        // inspector's width rather than widening it (v0.68).
        auto *from = dateEdit();
        from->setObjectName(QStringLiteral("leaveFrom"));
        from->setDate(QDate::currentDate());
        auto *to = dateEdit();
        to->setObjectName(QStringLiteral("leaveTo"));
        to->setDate(QDate::currentDate());
        page->row(QStringLiteral("From"), from);
        page->row(QStringLiteral("To"), to);
        auto *row = new QWidget;
        auto *rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        auto *note = new QLineEdit;
        note->setObjectName(QStringLiteral("leaveNote"));
        note->setPlaceholderText(QStringLiteral("Note"));
        auto *add = new QPushButton(QStringLiteral("Add"));
        add->setObjectName(QStringLiteral("addLeave"));
        connect(add, &QPushButton::clicked, this, [this, from, to, note] {
            const LeavePeriod period{committedDate(from), committedDate(to), note->text().trimmed()};
            editResource(QStringLiteral("Add Leave"), [&](Resource &res) {
                QVector<LeavePeriod> leave = res.leave;
                leave.push_back(period);
                res.setLeave(leave);
            });
        });
        rl->addWidget(note, 1);
        rl->addWidget(add);
        page->wide(row);
    }
    page->wide(caption(QStringLiteral("On leave it does no work: a task stretches over it unless someone else on the task is working.")));

    page->group(QStringLiteral("Badge Color"));
    auto *well = new ColorWell;
    page->row(QStringLiteral("Color"), well);
    connect(well, &ColorWell::colorPicked, this, [this](const QColor &c) {
        editResource(QStringLiteral("Recolor Resource"), [&](Resource &r) {
            r.color = c;
            r.opacity = 1;
        });
    });

    page->group(QStringLiteral("Notes"));
    auto *notes = new CommitTextEdit;
    notes->setMinimumHeight(60);
    page->wide(notes);
    connect(notes, &CommitTextEdit::committed, this, [this](const QString &text) {
        editResource(QStringLiteral("Edit Notes"), [&](Resource &r) { r.notes = text; });
    });

    page->group(QString());
    auto *del = new QPushButton(QStringLiteral("Delete Resource"));
    connect(del, &QPushButton::clicked, this, [this, id] {
        m_doc->apply(QStringLiteral("Delete Resource"), [&](ChartModel &m) { m.removeResource(id); });
    });
    page->wide(del);
    page->wide(caption(QStringLiteral("Deleting a resource also withdraws it from every task it was allocated to.")));

    page->onRefresh([this, current, badge, summary, name, availability, hoursPerDay, dayButtons, capacity, well, notes] {
        const Resource *r = current();
        if (!r)
            return;
        badge->setPixmap(Icons::resourceBadge(*r, 30).pixmap(30, 30));
        int count = 0;
        for (const GanttItem &it : m_doc->model().items)
            count += it.resourceIDs.contains(r->id);
        summary->setText(count == 0 ? QStringLiteral("Not allocated to any task")
                                    : QStringLiteral("Allocated to %1 task%2").arg(count).arg(count == 1 ? "" : "s"));
        if (!name->hasFocus())
            name->setText(r->name);
        setQuietly(availability, &QDoubleSpinBox::setValue, r->availability * 100);
        setQuietly(hoursPerDay, &QDoubleSpinBox::setValue, r->workCalendar.hoursPerDay);
        for (int i = 0; i < dayButtons.size(); ++i)
            setQuietly(dayButtons[i], &QToolButton::setChecked, r->workCalendar.workingWeekdays.contains(i + 1));
        capacity->setText(QStringLiteral("Effective capacity: %1 h per working day").arg(hoursText(r->hoursPerWorkingDay())));
        well->setColor(r->color);
        notes->setTextIfIdle(r->notes);
    });
    return page;
}

// ---------------------------------------------------------------------------------------
// Markers

void Inspector::addMarkerGroups(FormPage *page)
{
    page->group(QStringLiteral("Markers"));
    const ChartModel &m = m_doc->model();
    if (m.markers.isEmpty()) {
        page->wide(caption(QStringLiteral("No markers yet. Add one in the Markers palette, then drag it onto a bar.")));
        return;
    }
    for (const MarkerDefinition &d : m.markers) {
        const QUuid markerID = d.id;
        const QString markerName = d.name;
        // Any edit here makes the value the person's.
        auto set = [this, markerID, markerName](std::optional<int> level, bool on) {
            const QUuid itemID = ids().first();
            m_doc->apply(on ? QStringLiteral("Mark %1").arg(markerName) : QStringLiteral("Clear %1").arg(markerName), [&](ChartModel &c) {
                if (on)
                    c.setMarker(markerID, {itemID}, level, std::nullopt, MarkerSetter::Person);
                else
                    c.clearMarker(markerID, {itemID});
            });
        };
        auto current = [this, markerID]() -> std::optional<MarkerValue> {
            if (const GanttItem *p = primary())
                for (const MarkerValue &v : p->markers)
                    if (v.markerID == markerID)
                        return v;
            return std::nullopt;
        };
        QCheckBox *flag = nullptr;
        QComboBox *levels = nullptr;
        if (d.kind == MarkerKind::Flag) {
            flag = new QCheckBox;
            page->row(d.name, flag);
            connect(flag, &QCheckBox::toggled, this, [set](bool on) { set(std::nullopt, on); });
        } else {
            levels = combo();
            levels->addItem(QStringLiteral("None"));
            levels->addItems(d.levels);
            page->row(d.name, levels);
            connect(levels, &QComboBox::activated, this, [set](int index) { set(index - 1, index > 0); });
        }
        auto *note = new QLineEdit;
        note->setPlaceholderText(QStringLiteral("Why?"));
        page->wide(note);
        connect(note, &QLineEdit::editingFinished, this, [this, markerID, markerName, note, current] {
            const std::optional<MarkerValue> v = current();
            if (!v || v->note == note->text())
                return;
            const QUuid itemID = ids().first();
            m_doc->apply(QStringLiteral("Edit %1 Note").arg(markerName), [&](ChartModel &c) {
                c.setMarker(markerID, {itemID}, v->level, note->text(), MarkerSetter::Person);
            });
        });
        auto *byAssistant = caption(QStringLiteral("✦ Set by the assistant"));
        page->wide(byAssistant);
        page->onRefresh([current, flag, levels, note, byAssistant] {
            const std::optional<MarkerValue> v = current();
            if (flag)
                setQuietly(flag, &QCheckBox::setChecked, v.has_value());
            if (levels)
                setQuietly(levels, &QComboBox::setCurrentIndex, v ? v->level.value_or(0) + 1 : 0);
            note->setVisible(v.has_value());
            if (v && !note->hasFocus())
                note->setText(v->note);
            byAssistant->setVisible(v && v->setBy == MarkerSetter::Assistant);
        });
    }
}

void Inspector::editMarker(const QString &name, const std::function<void(MarkerDefinition &)> &fn)
{
    const QUuid id = m_doc->selection().marker;
    const MarkerDefinition *d = m_doc->model().findMarker(id);
    if (!d)
        return;
    MarkerDefinition updated = *d;
    fn(updated);
    if (updated == *d)
        return;
    m_doc->apply(name, [&](ChartModel &m) { m.updateMarker(updated); });
}

FormPage *Inspector::buildSwimlane()
{
    auto *page = new FormPage;
    const QUuid id = m_doc->selection().swimlane;
    auto run = [this](const ChartCommand &command) {
        if (auto result = command.run(m_doc->model()))
            m_doc->apply(result->actionName, [&](ChartModel &m) { m = result->chart; });
        refresh(); // a height it can't have goes back to the one it has
    };
    auto placeOf = [this, id] {
        const QVector<Swimlane> &lanes = m_doc->model().swimlanes;
        return int(std::find_if(lanes.cbegin(), lanes.cend(), [&](const Swimlane &l) { return l.id == id; }) - lanes.cbegin());
    };
    auto recolor = [this, id](const ThemeColor &ref, const QColor &custom) {
        m_doc->apply(QStringLiteral("Recolor Swimlane"), [&](ChartModel &m) { m.setSwimlaneColor(id, ref, custom); });
    };

    page->group(QStringLiteral("Name"));
    auto *name = new QLineEdit;
    name->setObjectName(QStringLiteral("swimlaneName"));
    page->wide(name);
    connect(name, &QLineEdit::editingFinished, this, [this, id, name] {
        m_doc->apply(QStringLiteral("Rename Swimlane"), [&](ChartModel &m) { m.renameSwimlane(id, name->text()); });
    });

    page->group(QStringLiteral("Shape Styles"));
    auto *swatches = new SwatchGrid;
    page->wide(swatches);
    connect(swatches, &SwatchGrid::picked, this, [recolor](const ThemeColor &ref) { recolor(ref, {}); });

    page->group(QStringLiteral("Colour"));
    auto *well = new ColorWell;
    page->row(QStringLiteral("Fill"), well);
    connect(well, &ColorWell::colorPicked, this, [recolor](const QColor &c) { recolor(ThemeColor::custom(), c); });

    page->group(QStringLiteral("Height"));
    auto *rows = intSpin(1, Swimlane::kMaxRows);
    rows->setObjectName(QStringLiteral("swimlaneRows"));
    page->row(QStringLiteral("Rows"), rows);
    connect(rows, &QSpinBox::valueChanged, this, [run, id](int v) { run(ChartCommand::resizeSwimlane(id, v)); });

    page->group(QStringLiteral("Order"));
    auto *up = new QPushButton(QStringLiteral("Move Up"));
    auto *down = new QPushButton(QStringLiteral("Move Down"));
    auto *order = new QWidget;
    auto *ol = new QHBoxLayout(order);
    ol->setContentsMargins(0, 0, 0, 0);
    ol->addWidget(up);
    ol->addWidget(down);
    page->wide(order);
    connect(up, &QPushButton::clicked, this, [run, id, placeOf] { run(ChartCommand::moveSwimlane(id, placeOf() - 1)); });
    connect(down, &QPushButton::clicked, this, [run, id, placeOf] { run(ChartCommand::moveSwimlane(id, placeOf() + 1)); });

    addDelete(page, QStringLiteral("Delete Swimlane"));
    page->wide(caption(QStringLiteral("What’s in it stays where it is.")));

    page->onRefresh([this, id, placeOf, name, swatches, well, rows, up, down] {
        const ChartModel &m = m_doc->model();
        const Swimlane *lane = m.findSwimlane(id);
        if (!lane)
            return;
        if (!name->hasFocus())
            name->setText(lane->name);
        const QColor color = m.swimlaneColor(*lane);
        swatches->setTheme(m.theme, std::make_pair(lane->themeColor, color));
        well->setColor(color);
        setQuietly(rows, &QSpinBox::setValue, lane->rows);
        up->setEnabled(placeOf() > 0);
        down->setEnabled(placeOf() + 1 < m.swimlanes.size());
    });
    return page;
}

FormPage *Inspector::buildMarker()
{
    auto *page = new FormPage;
    const QUuid id = m_doc->selection().marker;
    auto current = [this, id]() { return m_doc->model().findMarker(id); };

    page->group(QString());
    auto *head = new QWidget;
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    auto *chip = new QLabel;
    auto *summary = caption(QString());
    hl->addWidget(chip);
    hl->addWidget(summary, 1);
    page->wide(head);

    page->group(QStringLiteral("Name"));
    auto *name = new QLineEdit;
    page->wide(name);
    connect(name, &QLineEdit::editingFinished, this, [this, name] {
        editMarker(QStringLiteral("Rename Marker"), [&](MarkerDefinition &d) { d.name = name->text().trimmed(); });
    });

    page->group(QStringLiteral("Kind"));
    auto *kind = combo();
    kind->addItems({Markers::kindName(MarkerKind::Flag), Markers::kindName(MarkerKind::Level)});
    page->wide(kind);
    connect(kind, &QComboBox::activated, this, [this](int index) {
        editMarker(QStringLiteral("Change Marker Kind"), [&](MarkerDefinition &d) {
            d.kind = index == 0 ? MarkerKind::Flag : MarkerKind::Level;
            if (d.kind == MarkerKind::Level && d.levels.isEmpty()) {
                d.levels = Markers::kDefaultLevels;
                d.dropLevel = 1;
            }
        });
    });
    auto *kindNote = caption(QString());
    page->wide(kindNote);

    // Levels as one line, "Low / Medium / High": two to five names, lowest first.
    auto *levels = new QLineEdit;
    auto *dropLevel = combo();
    page->row(QStringLiteral("Levels"), levels);
    page->row(QStringLiteral("Drop Level"), dropLevel);
    connect(levels, &QLineEdit::editingFinished, this, [this, levels] {
        QStringList names;
        for (const QString &part : levels->text().split(QLatin1Char('/')))
            if (const QString t = part.trimmed(); !t.isEmpty())
                names << t;
        if (names.size() < Markers::kMinLevels || names.size() > Markers::kMaxLevels)
            return; // refreshed back to the marker's own
        editMarker(QStringLiteral("Change Levels"), [&](MarkerDefinition &d) { d.levels = names; });
    });
    connect(dropLevel, &QComboBox::activated, this, [this](int index) {
        editMarker(QStringLiteral("Change Drop Level"), [&](MarkerDefinition &d) { d.dropLevel = index; });
    });

    page->group(QStringLiteral("Glyph"));
    auto *glyph = combo();
    for (MarkerGlyph g : Markers::allGlyphs())
        glyph->addItem(Markers::glyphName(g), int(g));
    page->row(QStringLiteral("Glyph"), glyph);
    connect(glyph, &QComboBox::activated, this, [this, glyph](int index) {
        editMarker(QStringLiteral("Change Glyph"), [&](MarkerDefinition &d) { d.glyph = MarkerGlyph(glyph->itemData(index).toInt()); });
    });
    auto *well = new ColorWell;
    page->row(QStringLiteral("Color"), well);
    connect(well, &ColorWell::colorPicked, this, [this](const QColor &c) {
        editMarker(QStringLiteral("Change Marker Color"), [&](MarkerDefinition &d) { d.color = c; });
    });

    page->group(QStringLiteral("Meaning"));
    auto *meaning = new CommitTextEdit;
    meaning->setMinimumHeight(50);
    page->wide(meaning);
    connect(meaning, &CommitTextEdit::committed, this, [this](const QString &text) {
        editMarker(QStringLiteral("Edit Marker Meaning"), [&](MarkerDefinition &d) { d.description = text; });
    });
    page->wide(caption(QStringLiteral("Shown in the legend at the foot of the page, so everyone reads the marker the same way.")));

    page->group(QString());
    auto *del = new QPushButton(QStringLiteral("Delete Marker"));
    connect(del, &QPushButton::clicked, this, [this, id] {
        m_doc->apply(QStringLiteral("Delete Marker"), [&](ChartModel &m) { m.removeMarker(id); });
    });
    page->wide(del);
    page->wide(caption(QStringLiteral("Deleting a marker also takes it off every item carrying it.")));

    page->onRefresh([this, current, chip, summary, name, kind, kindNote, levels, dropLevel, glyph, well, meaning] {
        const MarkerDefinition *d = current();
        if (!d)
            return;
        chip->setPixmap(MarkerPalette::chipIcon(*d, 28).pixmap(28, 28));
        int count = 0;
        for (const GanttItem &it : m_doc->model().items)
            for (const MarkerValue &v : it.markers)
                count += v.markerID == d->id;
        summary->setText(QStringLiteral("%1 Marker · %2").arg(Markers::kindName(d->kind),
                                                               count == 0 ? QStringLiteral("not on any item")
                                                                          : QStringLiteral("on %1 item%2").arg(count).arg(count == 1 ? "" : "s")));
        if (!name->hasFocus())
            name->setText(d->name);
        setQuietly(kind, &QComboBox::setCurrentIndex, d->kind == MarkerKind::Flag ? 0 : 1);
        kindNote->setText(d->kind == MarkerKind::Flag ? QStringLiteral("On or off, like “Extra test required”.")
                                                      : QStringLiteral("One of a few named levels, lowest first."));
        const bool isLevel = d->kind == MarkerKind::Level;
        levels->setEnabled(isLevel);
        dropLevel->setEnabled(isLevel);
        if (!levels->hasFocus())
            levels->setText(d->levels.join(QStringLiteral(" / ")));
        {
            const QSignalBlocker b(dropLevel);
            dropLevel->clear();
            dropLevel->addItems(d->levels);
            dropLevel->setCurrentIndex(d->dropLevel);
        }
        setQuietly(glyph, &QComboBox::setCurrentIndex, int(Markers::allGlyphs().indexOf(d->glyph)));
        well->setColor(d->color);
        meaning->setTextIfIdle(d->description);
    });
    return page;
}


void Inspector::focusResourceName()
{
    // The current page's field, not one on a page still waiting to be deleted.
    QWidget *page = m_stack->currentWidget();
    auto *name = page ? page->findChild<QLineEdit *>(QStringLiteral("resourceName")) : nullptr;
    if (!name || !name->isVisibleTo(this))
        return;
    name->setFocus(Qt::OtherFocusReason);
    name->selectAll();
}
