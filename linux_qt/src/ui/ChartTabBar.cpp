#include "ChartTabBar.h"

#include "Icons.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QTabBar>
#include <QToolButton>

ChartTabBar::ChartTabBar(Document *doc, QWidget *parent) : QWidget(parent), m_doc(doc)
{
    m_add = new QToolButton;
    m_add->setIcon(Icons::tool(Icons::Tool::Add));
    m_add->setAutoRaise(true);
    m_add->setToolTip(QStringLiteral("Add Chart"));
    connect(m_add, &QToolButton::clicked, this, &ChartTabBar::addChart);

    m_tabs = new QTabBar;
    m_tabs->setDocumentMode(true);
    m_tabs->setExpanding(false);
    m_tabs->setMovable(true);
    m_tabs->setDrawBase(false);
    m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 0);
    layout->setSpacing(2);
    layout->addWidget(m_add);
    layout->addWidget(m_tabs, 1);

    connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (!m_rebuilding && index >= 0)
            m_doc->setActiveSheet(idAt(index));
    });
    connect(m_tabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (m_rebuilding)
            return;
        // The bar has already moved the tab; record it as the document's order.
        const QUuid id = m_doc->project().sheets.value(from).id;
        if (!m_doc->applyProject(QStringLiteral("Move Chart"), [&](ChartProject &p) { p.moveSheet(id, to); }))
            rebuild();
    });
    connect(m_tabs, &QTabBar::tabBarDoubleClicked, this, [this](int index) {
        if (index >= 0)
            beginRename(idAt(index));
    });
    connect(m_tabs, &QTabBar::customContextMenuRequested, this, &ChartTabBar::showMenu);
    connect(m_doc, &Document::sheetsChanged, this, &ChartTabBar::rebuild);
    rebuild();
}

QUuid ChartTabBar::idAt(int index) const { return m_tabs->tabData(index).toUuid(); }

void ChartTabBar::rebuild()
{
    finishRename(false);
    m_rebuilding = true;
    const ChartProject &p = m_doc->project();
    while (m_tabs->count() > p.sheets.size())
        m_tabs->removeTab(m_tabs->count() - 1);
    for (int i = 0; i < p.sheets.size(); ++i) {
        if (i >= m_tabs->count())
            m_tabs->addTab(QString());
        m_tabs->setTabText(i, p.sheets[i].name);
        m_tabs->setTabData(i, p.sheets[i].id);
    }
    m_tabs->setCurrentIndex(p.activeIndex());
    m_rebuilding = false;
}

void ChartTabBar::addChart()
{
    m_doc->applyProject(QStringLiteral("Add Chart"), [](ChartProject &p) { p.addSheet(); });
}

void ChartTabBar::duplicateChart(const QUuid &id)
{
    m_doc->applyProject(QStringLiteral("Duplicate Chart"), [&](ChartProject &p) { p.duplicateSheet(id); });
}

void ChartTabBar::deleteChart(const QUuid &id)
{
    m_doc->applyProject(QStringLiteral("Delete Chart"), [&](ChartProject &p) { p.removeSheet(id); });
}

void ChartTabBar::showMenu(const QPoint &pos)
{
    const int index = m_tabs->tabAt(pos);
    if (index < 0)
        return;
    const QUuid id = idAt(index);
    QMenu menu(this);
    menu.addAction(QStringLiteral("Rename"), this, [this, id] { beginRename(id); });
    menu.addAction(QStringLiteral("Duplicate"), this, [this, id] { duplicateChart(id); });
    if (m_canRefresh && m_canRefresh(id))
        menu.addAction(QStringLiteral("Refresh from GitLab"), this, [this, id] { m_refresh(id); });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Delete"), this, [this, id] { deleteChart(id); })
        ->setEnabled(m_doc->project().sheets.size() > 1);
    menu.exec(m_tabs->mapToGlobal(pos));
}

void ChartTabBar::beginRename(const QUuid &id)
{
    const int index = m_doc->project().indexOf(id);
    if (index < 0)
        return;
    finishRename(false);
    m_renaming = id;
    m_editor = new QLineEdit(m_tabs);
    m_editor->setText(m_doc->project().sheets[index].name);
    m_editor->selectAll();
    m_editor->setGeometry(m_tabs->tabRect(index).adjusted(2, 2, -2, -2));
    m_editor->installEventFilter(this);
    connect(m_editor, &QLineEdit::editingFinished, this, [this] { finishRename(true); });
    m_editor->show();
    m_editor->setFocus();
}

void ChartTabBar::finishRename(bool commit)
{
    if (!m_editor)
        return;
    QLineEdit *editor = m_editor;
    m_editor = nullptr;
    const QString name = editor->text();
    const QUuid id = m_renaming;
    m_renaming = QUuid();
    editor->deleteLater();
    // Blank names are refused rather than stored: a tab with no label has nothing to click.
    if (commit)
        m_doc->applyProject(QStringLiteral("Rename Chart"), [&](ChartProject &p) { p.renameSheet(id, name); });
}

bool ChartTabBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_editor && event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        finishRename(false);
        return true;
    }
    return QWidget::eventFilter(watched, event);
}
