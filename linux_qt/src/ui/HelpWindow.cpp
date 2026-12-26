#include "HelpWindow.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QPointer>
#include <QSplitter>
#include <QTextBrowser>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

// Qt's rich text reads a subset of CSS and no stylesheet links, so the pages'
// own help.css is for the Mac's help viewer, and the port styles them here, in
// the window palette's colours so a dark desktop gets dark help.
QString helpStyleSheet(const QPalette &palette)
{
    const QString text = palette.color(QPalette::Text).name();
    const QString secondary = palette.color(QPalette::PlaceholderText).name();
    const QString accent = palette.color(QPalette::Link).name();
    const QString panel = palette.color(QPalette::AlternateBase).name();
    return QStringLiteral(
               "body { color: %1; font-size: 11pt; }"
               "h1 { font-size: 18pt; } h2 { font-size: 13pt; } h3 { font-size: 11pt; }"
               "a { color: %3; text-decoration: none; }"
               "kbd { background-color: %4; font-weight: 600; }"
               ".menu { font-weight: 600; }"
               ".tip, .note { background-color: %4; }"
               "th { color: %2; font-size: 9pt; text-align: left; }"
               "td, th { padding: 4px; }"
               ".pager { color: %2; font-size: 9pt; }")
        .arg(text, secondary, accent, panel);
}

QString slugOf(const QUrl &url)
{
    return QFileInfo(url.path()).completeBaseName();
}

} // namespace

HelpWindow *HelpWindow::show(const QString &page)
{
    static QPointer<HelpWindow> window;
    if (!window)
        window = new HelpWindow;
    window->open(page.isEmpty() ? QStringLiteral("index") : page);
    window->QWidget::show();
    window->raise();
    window->activateWindow();
    return window;
}

HelpWindow::HelpWindow(QWidget *parent)
    : QWidget(parent, Qt::Window)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("Gantlett Help"));
    setObjectName(QStringLiteral("helpWindow"));
    resize(900, 640);

    m_contents = new QTreeWidget;
    m_contents->setObjectName(QStringLiteral("helpContents"));
    m_contents->setHeaderHidden(true);
    m_contents->setRootIsDecorated(false);
    auto *home = new QTreeWidgetItem(m_contents, {QStringLiteral("Contents")});
    home->setData(0, Qt::UserRole, QStringLiteral("index"));
    QFile file(QStringLiteral(":/help/contents.json"));
    if (file.open(QIODevice::ReadOnly)) {
        for (const QJsonValue &section : QJsonDocument::fromJson(file.readAll()).array()) {
            auto *heading = new QTreeWidgetItem(m_contents, {section[QStringLiteral("section")].toString()});
            heading->setFlags(Qt::ItemIsEnabled);
            QFont bold = heading->font(0);
            bold.setBold(true);
            heading->setFont(0, bold);
            for (const QJsonValue &page : section[QStringLiteral("pages")].toArray()) {
                auto *item = new QTreeWidgetItem(heading, {page[QStringLiteral("title")].toString()});
                item->setData(0, Qt::UserRole, page[QStringLiteral("slug")].toString());
            }
        }
    }
    m_contents->expandAll();

    m_browser = new QTextBrowser;
    m_browser->setObjectName(QStringLiteral("helpBrowser"));
    m_browser->setOpenExternalLinks(true);
    m_browser->document()->setDefaultStyleSheet(helpStyleSheet(palette()));
    m_browser->document()->setDocumentMargin(16);

    auto *toolbar = new QToolBar;
    QAction *back = toolbar->addAction(QIcon::fromTheme(QStringLiteral("go-previous")), QStringLiteral("Back"),
                                       m_browser, &QTextBrowser::backward);
    QAction *forward = toolbar->addAction(QIcon::fromTheme(QStringLiteral("go-next")), QStringLiteral("Forward"),
                                          m_browser, &QTextBrowser::forward);
    toolbar->addAction(QIcon::fromTheme(QStringLiteral("go-home")), QStringLiteral("Contents"), this,
                       [this] { open(QStringLiteral("index")); });
    back->setShortcut(QKeySequence::Back);
    forward->setShortcut(QKeySequence::Forward);
    back->setEnabled(false);
    forward->setEnabled(false);
    connect(m_browser, &QTextBrowser::backwardAvailable, back, &QAction::setEnabled);
    connect(m_browser, &QTextBrowser::forwardAvailable, forward, &QAction::setEnabled);

    auto *splitter = new QSplitter;
    splitter->addWidget(m_contents);
    splitter->addWidget(m_browser);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({240, 660});

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(toolbar);
    layout->addWidget(splitter);

    connect(m_contents, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        const QString slug = item->data(0, Qt::UserRole).toString();
        if (!slug.isEmpty() && slug != currentPage())
            m_browser->setSource(QUrl(QStringLiteral("qrc:/help/%1.html").arg(slug)));
    });
    connect(m_browser, &QTextBrowser::sourceChanged, this, [this](const QUrl &url) { selectInContents(slugOf(url)); });
}

QString HelpWindow::currentPage() const
{
    return slugOf(m_browser->source());
}

void HelpWindow::open(const QString &slug)
{
    if (slug != currentPage())
        m_browser->setSource(QUrl(QStringLiteral("qrc:/help/%1.html").arg(slug)));
}

void HelpWindow::selectInContents(const QString &slug)
{
    for (QTreeWidgetItemIterator it(m_contents); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == slug) {
            m_contents->setCurrentItem(*it);
            return;
        }
    }
}
