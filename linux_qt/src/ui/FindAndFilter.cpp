#include "FindAndFilter.h"

#include "CanvasView.h"
#include "Icons.h"
#include "doc/Document.h"
#include "model/Folding.h"
#include "model/Platform.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>

namespace {

constexpr int kGlyph = 16;
const QColor kAccent(0x2F, 0x7C, 0xF6); // the canvas's

QHBoxLayout *stripLayout(QWidget *strip)
{
    auto *l = new QHBoxLayout(strip);
    l->setContentsMargins(10, 3, 6, 3);
    return l;
}

QLineEdit *stripField(const QString &placeholder, const QString &name, int widest)
{
    auto *field = new QLineEdit;
    field->setObjectName(name);
    field->setPlaceholderText(placeholder);
    field->setAccessibleName(placeholder);
    field->setMinimumWidth(80);
    field->setMaximumWidth(widest);
    return field;
}

QToolButton *menuButton(const QString &name)
{
    auto *b = new QToolButton;
    b->setObjectName(name);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    b->setMenu(new QMenu(b));
    return b;
}

bool isEscape(QEvent *e) { return e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape; }

} // namespace

// ---------------------------------------------------------------------------------------
// Find

FindStrip::FindStrip(Document *doc, CanvasView *canvas, QWidget *parent) : QWidget(parent), m_doc(doc), m_canvas(canvas)
{
    setObjectName(QStringLiteral("findStrip"));
    QHBoxLayout *l = stripLayout(this);
    auto *glyph = new QLabel;
    glyph->setPixmap(Icons::tool(Icons::Tool::Find).pixmap(kGlyph));
    l->addWidget(glyph);
    m_field = stripField(QStringLiteral("Find by name"), QStringLiteral("findField"), 260);
    m_field->installEventFilter(this);
    l->addWidget(m_field, 3);
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("findStatus"));
    l->addWidget(m_status);
    l->addStretch(1);
    auto arrow = [&](Qt::ArrowType type, const QString &tip, bool backwards) {
        auto *b = new QToolButton;
        b->setArrowType(type);
        b->setAutoRaise(true);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus); // so stepping leaves the keyboard where it was
        connect(b, &QToolButton::clicked, this, [this, backwards] { step(backwards); });
        l->addWidget(b);
        return b;
    };
    m_previous = arrow(Qt::LeftArrow, QStringLiteral("Find Previous (%1)").arg(Platform::keys("Ctrl+Shift+G")), true);
    m_next = arrow(Qt::RightArrow, QStringLiteral("Find Next (%1)").arg(Platform::keys("Ctrl+G")), false);
    auto *done = new QPushButton(QStringLiteral("Done"));
    l->addWidget(done);
    connect(done, &QPushButton::clicked, this, &FindStrip::close);
    // Not textEdited, which text put there by a screen reader or dictation doesn't send.
    connect(m_field, &QLineEdit::textChanged, this, &FindStrip::typed);
    connect(m_field, &QLineEdit::returnPressed, this, [this] { step(false); });
    connect(m_doc, &Document::activeSheetChanged, this, [this] { m_current = QUuid(); });
    connect(m_doc, &Document::selectionChanged, this, &FindStrip::refresh);
    connect(m_doc, &Document::modelChanged, this, &FindStrip::refresh);
    refresh();
    hide();
}

bool FindStrip::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_field && isEscape(e)) {
        close();
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

void FindStrip::begin()
{
    show();
    m_field->setFocus(Qt::ShortcutFocusReason);
    m_field->selectAll();
}

void FindStrip::close()
{
    hide();
    m_canvas->setFocus(Qt::OtherFocusReason);
}

bool FindStrip::canStep() const { return !m_field->text().trimmed().isEmpty(); }

QString FindStrip::status() const { return m_status->text(); }

QUuid FindStrip::origin() const
{
    const QList<QUuid> &selected = m_doc->selection().items;
    if (selected.size() != 1)
        return m_current;
    const Folding folding = Folding::compute(m_doc->model());
    if (!m_current.isNull() && (folding.shown(m_current) == selected.first() || folding.filteredOut.contains(m_current)))
        return m_current;
    return selected.first();
}

// Goes to the first match as it's typed, changing nothing in the chart: one that's hidden
// waits for a step to show it.
void FindStrip::typed()
{
    m_canvas->finishEditing();
    const ChartModel &m = m_doc->model();
    m_current = ChartFind::next(m_field->text(), m, origin(), false, true);
    const Folding folding = Folding::compute(m);
    if (!m_current.isNull() && !folding.filteredOut.contains(m_current)) {
        m_doc->setSelection(Selection::ofItems({folding.shown(m_current)}));
        m_canvas->showSelection();
    }
    refresh();
    emit changed();
}

// Goes to the next match, or to the one typing found but couldn't show.
void FindStrip::step(bool backwards)
{
    if (!canStep())
        return;
    m_canvas->finishEditing();
    const ChartModel &m = m_doc->model();
    const QUuid from = origin();
    const bool isWaiting = !from.isNull() && from == m_current && Folding::compute(m).isHidden(from)
                        && ChartFind::matches(m_field->text(), m).contains(from);
    const QUuid next = isWaiting ? from : ChartFind::next(m_field->text(), m, from, backwards);
    if (next.isNull())
        return;
    m_current = next;
    m_canvas->run(ChartCommand::reveal({next}));
    m_doc->setSelection(Selection::ofItems({next}));
    m_canvas->showSelection();
    refresh();
}

// How many match, and which of them has been gone to.
void FindStrip::refresh()
{
    const QList<QUuid> found = ChartFind::matches(m_field->text(), m_doc->model());
    const qsizetype place = found.indexOf(origin());
    QString text;
    if (canStep()) {
        text = found.isEmpty() ? QStringLiteral("Not found")
             : place < 0       ? QStringLiteral("%1 found").arg(found.size())
                               : QStringLiteral("%1 of %2").arg(place + 1).arg(found.size());
        if (place >= 0 && Folding::compute(m_doc->model()).filteredOut.contains(found[place]))
            text += QStringLiteral(", hidden by the filter");
    }
    m_status->setText(text);
    m_previous->setEnabled(!found.isEmpty());
    m_next->setEnabled(!found.isEmpty());
}

// ---------------------------------------------------------------------------------------
// Filter

FilterStrip::FilterStrip(Document *doc, CanvasView *canvas, QWidget *parent) : QWidget(parent), m_doc(doc), m_canvas(canvas)
{
    setObjectName(QStringLiteral("filterStrip"));
    m_layout = stripLayout(this);
    m_glyph = new QLabel;
    m_layout->addWidget(m_glyph);
    m_field = stripField(QStringLiteral("Name"), QStringLiteral("filterField"), 200);
    m_field->installEventFilter(this);
    m_layout->addWidget(m_field, 2);

    auto toggleIn = [](auto &set, const auto &value, bool on) {
        if (on)
            set.insert(value);
        else
            set.remove(value);
    };
    m_choices = {
        {QStringLiteral("Resource"), QStringLiteral("resources"),
         [this] {
             QList<std::pair<QString, bool>> out;
             for (const Resource &r : m_doc->model().resources)
                 out.push_back({r.name, filter().resources.contains(r.id)});
             return out;
         },
         [this, toggleIn](ChartFilter &f, int i, bool on) { toggleIn(f.resources, m_doc->model().resources.at(i).id, on); },
         [](ChartFilter &f) { f.resources.clear(); }},
        {QStringLiteral("Marker"), QStringLiteral("markers"),
         [this] {
             QList<std::pair<QString, bool>> out;
             for (const MarkerDefinition &d : m_doc->model().markers)
                 out.push_back({d.name, filter().markers.contains(d.id)});
             return out;
         },
         [this, toggleIn](ChartFilter &f, int i, bool on) { toggleIn(f.markers, m_doc->model().markers.at(i).id, on); },
         [](ChartFilter &f) { f.markers.clear(); }},
        {QStringLiteral("Status"), QStringLiteral("statuses"),
         [this] {
             QList<std::pair<QString, bool>> out;
             for (ItemStatus s : kItemStatuses)
                 out.push_back({ColorRules::statusName(s), filter().statuses.contains(s)});
             return out;
         },
         [toggleIn](ChartFilter &f, int i, bool on) { toggleIn(f.statuses, kItemStatuses[i], on); },
         [](ChartFilter &f) { f.statuses.clear(); }},
    };
    m_showOnly = menuButton(QStringLiteral("filterShowOnly"));
    for (int i = 0; i < m_choices.size(); ++i) {
        Choice &c = m_choices[i];
        c.button = menuButton(QStringLiteral("filter") + c.title);
        m_layout->addWidget(c.button);
        connect(c.button->menu(), &QMenu::aboutToShow, this, [this, i] { fill(m_choices[i].button->menu(), m_choices[i]); });
        QMenu *sub = m_showOnly->menu()->addMenu(c.title);
        connect(sub, &QMenu::aboutToShow, this, [this, i, sub] { fill(sub, m_choices[i]); });
    }
    m_layout->addWidget(m_showOnly);
    m_count = new QLabel;
    m_count->setObjectName(QStringLiteral("filterCount"));
    m_layout->addWidget(m_count);
    m_layout->addStretch(1);
    m_done = new QPushButton(QStringLiteral("Done"));
    m_layout->addWidget(m_done);

    m_pause.setSingleShot(true);
    m_pause.setInterval(400);
    connect(&m_pause, &QTimer::timeout, this, &FilterStrip::sendText);
    connect(m_field, &QLineEdit::textChanged, this, [this] { m_pause.start(); });
    connect(m_field, &QLineEdit::returnPressed, this, &FilterStrip::sendText);
    connect(m_done, &QPushButton::clicked, this, &FilterStrip::close);
    // Another tab's choices are its own, and what was being typed for the last one goes.
    connect(m_doc, &Document::activeSheetChanged, this, [this] { showText(filter().text); });
    connect(m_doc, &Document::modelChanged, this, &FilterStrip::refresh);
    refresh();
}

bool FilterStrip::eventFilter(QObject *watched, QEvent *e)
{
    if (watched == m_field && isEscape(e)) {
        close();
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

void FilterStrip::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    fitMenus();
}

ChartFilter FilterStrip::filter() const { return m_doc->model().filter.value_or(ChartFilter()); }

bool FilterStrip::isShown() const { return m_open || m_doc->model().isFiltered(); }

void FilterStrip::toggle()
{
    if (isShown()) {
        close();
        return;
    }
    m_open = true;
    refresh();
    m_field->setFocus(Qt::OtherFocusReason);
}

void FilterStrip::close()
{
    m_open = false;
    showText({});
    if (m_doc->model().isFiltered())
        m_canvas->run(ChartCommand::setFilter(std::nullopt));
    refresh();
    m_canvas->setFocus(Qt::OtherFocusReason);
}

void FilterStrip::showText(const QString &text)
{
    m_pause.stop();
    m_sent = text;
    const QSignalBlocker quiet(m_field);
    m_field->setText(text);
}

void FilterStrip::sendText()
{
    m_pause.stop();
    const QString wanted = m_field->text().trimmed();
    if (wanted == filter().text)
        return;
    m_sent = wanted;
    change([&](ChartFilter &f) { f.text = wanted; });
}

void FilterStrip::change(const std::function<void(ChartFilter &)> &edit)
{
    m_open = true; // so taking off the last choice leaves somewhere to make another
    m_canvas->finishEditing();
    ChartFilter f = filter();
    edit(f);
    m_canvas->run(ChartCommand::setFilter(f));
}

void FilterStrip::fill(QMenu *menu, const Choice &choice)
{
    menu->clear();
    const auto options = choice.options();
    bool any = false;
    for (int i = 0; i < options.size(); ++i) {
        // A name is the person's own, so an ampersand in it is one.
        QAction *a = menu->addAction(QString(options[i].first).replace(QLatin1Char('&'), QStringLiteral("&&")));
        a->setCheckable(true);
        a->setChecked(options[i].second);
        any |= options[i].second;
        connect(a, &QAction::triggered, this, [this, set = choice.set, i](bool on) { change([&](ChartFilter &f) { set(f, i, on); }); });
    }
    if (any) {
        menu->addSeparator();
        menu->addAction(QStringLiteral("Any %1").arg(choice.title), this, [this, clear = choice.clear] { change(clear); });
    }
}

void FilterStrip::refresh()
{
    const ChartFilter now = filter();
    if (now.text != m_sent) // undo, or a change from elsewhere
        showText(now.text);
    const bool on = m_doc->model().isFiltered();
    m_glyph->setPixmap(Icons::tool(Icons::Tool::Filter, on ? kAccent : QColor()).pixmap(kGlyph));
    int chosen = 0;
    const QList<QAction *> submenus = m_showOnly->menu()->actions();
    for (int i = 0; i < m_choices.size(); ++i) {
        const Choice &c = m_choices[i];
        const auto options = c.options();
        QStringList ticked;
        for (const auto &[name, isOn] : options)
            if (isOn)
                ticked << name;
        chosen += int(ticked.size());
        // Named for what's ticked in it.
        const QString title = ticked.isEmpty()   ? c.title
                            : ticked.size() == 1 ? ticked.first()
                                                 : QStringLiteral("%1 %2").arg(ticked.size()).arg(c.plural);
        c.button->setText(QString(fontMetrics().elidedText(title, Qt::ElideRight, 160)).replace(QLatin1Char('&'), QStringLiteral("&&")));
        c.button->setEnabled(!options.isEmpty());
        c.button->setToolTip(options.isEmpty() ? QStringLiteral("The chart has no %1").arg(c.plural)
                                               : QStringLiteral("Show only items with any of the %1 ticked").arg(c.plural));
        submenus[i]->setEnabled(!options.isEmpty());
    }
    m_showOnly->setText(chosen == 0 ? QStringLiteral("Show Only") : QStringLiteral("Show Only: %1").arg(chosen));
    const qsizetype count = on ? m_doc->model().matching(now).size() : 0;
    m_count->setText(!on          ? QString()
                     : count == 0 ? QStringLiteral("Nothing matches")
                     : count == 1 ? QStringLiteral("1 matches")
                                  : QStringLiteral("%1 match").arg(count));
    m_done->setToolTip(on ? QStringLiteral("Turn the filter off and show everything") : QStringLiteral("Close the filter"));
    fitMenus();
    setVisible(isShown());
    emit shownChanged();
}

QSize FilterStrip::minimumSizeHint() const
{
    const QMargins edges = m_layout->contentsMargins();
    const int width = edges.left() + edges.right() + kGlyph + m_field->minimumWidth() + m_showOnly->sizeHint().width()
                    + m_count->sizeHint().width() + m_done->sizeHint().width() + 5 * m_layout->spacing();
    return {width, QWidget::minimumSizeHint().height()};
}

void FilterStrip::fitMenus()
{
    int wide = minimumSizeHint().width() - m_showOnly->sizeHint().width() + 2 * m_layout->spacing();
    for (const Choice &c : std::as_const(m_choices))
        wide += c.button->sizeHint().width();
    const bool fits = wide <= width();
    for (const Choice &c : std::as_const(m_choices))
        c.button->setVisible(fits);
    m_showOnly->setVisible(!fits);
}
