#include "MainWindow.h"
#include "HelpWindow.h"
#include "model/Baseline.h"
#include "model/ChartCommand.h"
#include "model/ColorRules.h"
#include "model/Operations.h"

#include <functional>

#include "CanvasView.h"
#include "ChartTabBar.h"
#include "FindAndFilter.h"
#include "Icons.h"
#include "Inspector.h"
#include "MarkerPalette.h"
#include "Navigator.h"
#include "ChatPane.h"
#include "GitLabSync.h"
#include "Importer.h"
#include "Palette.h"
#include "PreferencesDialog.h"
#include "ResourcePalette.h"
#include "TemplateChooser.h"
#include "doc/FileWatcher.h"
#include "model/FileFormat.h"
#include "model/Interchange.h"
#include "model/Platform.h"
#include "model/TemplateLibrary.h"
#include "render/ChartRenderer.h"
#include "render/ChartPicture.h"
#include "render/ClipboardExport.h"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <cmath>

namespace {

constexpr int kMaxRecent = 10;

QString defaultDirectory()
{
    const QStringList recent = QSettings().value(QStringLiteral("recentFiles")).toStringList();
    if (!recent.isEmpty())
        return QFileInfo(recent.first()).absolutePath();
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

} // namespace

MainWindow::MainWindow(ChartProject project, const QString &path)
    : m_doc(new Document(std::move(project), this))
{
    setAttribute(Qt::WA_DeleteOnClose);
    m_doc->setFilePath(path);

    m_canvas = new CanvasView(m_doc);
    m_tabBar = new ChartTabBar(m_doc);
    m_palette = new Palette;
    m_inspector = new Inspector(m_doc);

    // Slender side columns, favouring canvas space over chrome. The object palette and the
    // resources palette share one scrolling column, each under a collapsible heading.
    auto *resources = new ResourcePalette(m_doc);
    auto *addResource = new QToolButton;
    addResource->setIcon(Icons::tool(Icons::Tool::Add));
    addResource->setAutoRaise(true);
    addResource->setToolTip(QStringLiteral("Add Resource"));
    connect(addResource, &QToolButton::clicked, resources, &ResourcePalette::addResource);
    // The inspector rebuilds for the new selection first; then its Name field takes the keys.
    connect(resources, &ResourcePalette::resourceAdded, this,
            [this] { QTimer::singleShot(0, m_inspector, &Inspector::focusResourceName); });
    auto *markers = new MarkerPalette(m_doc);
    auto *addMarker = new QToolButton;
    addMarker->setIcon(Icons::tool(Icons::Tool::Add));
    addMarker->setAutoRaise(true);
    addMarker->setToolTip(QStringLiteral("Add Marker"));
    addMarker->setPopupMode(QToolButton::InstantPopup);
    auto *addMarkerMenu = new QMenu(addMarker);
    addMarkerMenu->addAction(QStringLiteral("Flag"), markers, [markers] { markers->addMarker(MarkerKind::Flag); });
    addMarkerMenu->addAction(QStringLiteral("Level"), markers, [markers] { markers->addMarker(MarkerKind::Level); });
    addMarker->setMenu(addMarkerMenu);
    addMarker->setStyleSheet(QStringLiteral("QToolButton::menu-indicator { image: none; }"));

    auto *columnContent = new QWidget;
    auto *pl = new QVBoxLayout(columnContent);
    pl->setContentsMargins(4, 6, 4, 4);
    pl->setSpacing(8);
    pl->addWidget(new PaletteSection(QStringLiteral("Objects"), QStringLiteral("objects"), m_palette));
    pl->addWidget(new PaletteSection(QStringLiteral("Resources"), QStringLiteral("resources"), resources, addResource));
    pl->addWidget(new PaletteSection(QStringLiteral("Markers"), QStringLiteral("markers"), markers, addMarker));
    pl->addStretch(1);
    auto *columnScroll = new QScrollArea;
    columnScroll->setWidgetResizable(true);
    columnScroll->setFrameShape(QFrame::NoFrame);
    columnScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    columnScroll->setWidget(columnContent);
    // The assistant sits under the palettes, the split between them adjustable.
    auto *leftColumn = new QSplitter(Qt::Vertical);
    leftColumn->addWidget(columnScroll);
    leftColumn->addWidget(new ChatPane(m_doc));
    leftColumn->setStretchFactor(0, 3);
    leftColumn->setStretchFactor(1, 2);
    leftColumn->setCollapsible(0, false);
    leftColumn->setCollapsible(1, false);
    leftColumn->setSizes({520, 260});
    m_leftColumn = leftColumn;
    m_paletteColumn = leftColumn;
    m_paletteColumn->setMinimumWidth(180);
    m_paletteColumn->setMaximumWidth(320);
    m_inspector->setMaximumWidth(380); // its least width is its own, whatever its pages need

    // The tabs sit over the canvas only: the palette and inspector belong to the window,
    // not to one chart.
    auto *canvasColumn = new QWidget;
    auto *cl = new QVBoxLayout(canvasColumn);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    auto *navigator = new Navigator(m_doc, m_canvas);
    m_gitlab = new GitLabSync(m_doc);
    cl->addWidget(m_tabBar);
    m_find = new FindStrip(m_doc, m_canvas);
    m_filter = new FilterStrip(m_doc, m_canvas);
    m_importer = new Importer(m_doc);
    m_importer->chooseFile = [this](const QString &title) {
        return QFileDialog::getOpenFileName(this, title, defaultDirectory(), Interchange::importFilter());
    };
    cl->addWidget(m_gitlab);
    cl->addWidget(m_importer);
    cl->addWidget(m_find);
    cl->addWidget(m_filter);
    cl->addWidget(navigator);
    cl->addWidget(m_canvas, 1);
    // Window furniture, not page: a preference, not saved in the file.
    m_navigator = new QAction(Icons::tool(Icons::Tool::Navigator), QStringLiteral("Show &Navigator"), this);
    m_navigator->setCheckable(true);
    m_navigator->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+N")));
    m_navigator->setToolTip(QStringLiteral("Show the whole chart in a strip above the canvas"));
    m_navigator->setChecked(QSettings().value(QStringLiteral("view/navigatorShown"), false).toBool());
    navigator->setVisible(m_navigator->isChecked());
    connect(m_navigator, &QAction::toggled, this, [navigator](bool on) {
        navigator->setVisible(on);
        QSettings().setValue(QStringLiteral("view/navigatorShown"), on);
    });

    auto *split = new QSplitter(Qt::Horizontal);
    split->addWidget(m_paletteColumn);
    split->addWidget(canvasColumn);
    split->addWidget(m_inspector);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setCollapsible(1, false);
    split->setSizes({220, 856, 284});
    m_split = split;
    setCentralWidget(split);

    buildActions();
    buildMenus();
    buildToolbar();

    connect(m_find, &FindStrip::changed, this, &MainWindow::updateActions);
    connect(m_filter, &FilterStrip::shownChanged, this, &MainWindow::updateActions);
    connect(m_importer, &Importer::showSelection, m_canvas, &CanvasView::showSelection);
    connect(m_gitlab, &GitLabSync::stateChanged, this, &MainWindow::updateActions);
    connect(m_gitlab, &GitLabSync::showSelection, m_canvas, &CanvasView::showSelection);
    connect(m_gitlab, &GitLabSync::outlinesChanged, m_canvas, &CanvasView::setOutlines);
    m_tabBar->setRefresher([this](const QUuid &id) { return !m_gitlab->isRefreshing() && !m_gitlab->refreshable(id).isEmpty(); },
                           [this](const QUuid &id) { m_gitlab->refresh(id); });
    connect(m_palette, &Palette::kindActivated, m_canvas, &CanvasView::insertKind);
    connect(m_palette, &Palette::swimlaneActivated, m_canvas, &CanvasView::insertSwimlane);
    connect(m_inspector, &Inspector::deleteRequested, m_canvas, &CanvasView::deleteSelection);
    connect(m_inspector, &Inspector::groupRequested, m_canvas, &CanvasView::groupSelection);
    connect(m_inspector, &Inspector::ungroupRequested, m_canvas, &CanvasView::ungroupSelection);
    connect(m_canvas, &CanvasView::zoomChanged, this, &MainWindow::updateZoomLabel);
    connect(m_canvas, &CanvasView::styleCopied, this, &MainWindow::updateActions);
    connect(m_doc, &Document::filePathChanged, this, &MainWindow::updateTitle);
    connect(m_doc, &Document::selectionChanged, this, &MainWindow::updateActions);
    connect(m_doc, &Document::modelChanged, this, &MainWindow::updateActions);
    connect(m_doc, &Document::modelChanged, this, [this] { m_palette->setTheme(m_doc->model().theme); });
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this, &MainWindow::updateActions);

    // Status colours depend on the date, so an open chart is re-evaluated at midnight.
    m_midnight = new QTimer(this);
    m_midnight->setSingleShot(true);
    m_midnight->setTimerType(Qt::VeryCoarseTimer);
    connect(m_midnight, &QTimer::timeout, this, [this] {
        m_doc->refreshForToday(QDate::currentDate());
        updateActions(); // today may have come onto the page, or left it
        armMidnight();
    });
    armMidnight();

    // An open chart follows its file.
    m_watcher = new FileWatcher(this);
    m_watcher->setPath(m_doc->filePath());
    connect(m_doc, &Document::filePathChanged, m_watcher, [this] { m_watcher->setPath(m_doc->filePath()); });
    connect(m_watcher, &FileWatcher::changed, this, &MainWindow::noticeFileChange);
    m_fileRetry.setSingleShot(true);
    m_fileRetry.setInterval(500);
    connect(&m_fileRetry, &QTimer::timeout, this, &MainWindow::noticeFileChange);

    resize(1360, 820);
    restoreLayout();
    updateTitle();
    updateActions();
    updateZoomLabel();
    m_canvas->setFocus();
}

void MainWindow::armMidnight()
{
    // One hop at a time, capped at an hour, so a clock changed or a machine asleep across
    // midnight still lands on the new day soon after.
    m_midnight->start(int(std::min<qint64>(ColorRules::msUntilNextMidnight(QDateTime::currentDateTime()), 3600 * 1000)));
}

void MainWindow::restoreLayout()
{
    const QSettings s;
    restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray());
    m_split->restoreState(s.value(QStringLiteral("window/columns")).toByteArray());
    m_leftColumn->restoreState(s.value(QStringLiteral("window/leftColumn")).toByteArray());
    m_toggleInspector->setChecked(s.value(QStringLiteral("window/inspectorShown"), true).toBool());
    m_togglePalette->setChecked(s.value(QStringLiteral("window/paletteShown"), true).toBool());
}

void MainWindow::saveLayout() const
{
    QSettings s;
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    s.setValue(QStringLiteral("window/columns"), m_split->saveState());
    s.setValue(QStringLiteral("window/leftColumn"), m_leftColumn->saveState());
    s.setValue(QStringLiteral("window/inspectorShown"), m_toggleInspector->isChecked());
    s.setValue(QStringLiteral("window/paletteShown"), m_togglePalette->isChecked());
}

MainWindow::~MainWindow()
{
    // Every widget in the window keeps a raw pointer to the document, but QObject deletes
    // children in creation order, and the document came first. Take the widgets down while
    // it still exists, with nothing it announces reaching them on the way.
    m_doc->disconnect();
    delete takeCentralWidget();
}

MainWindow *MainWindow::open(const QString &path, MainWindow *reuse)
{
    // Two windows on one file would each save over the other.
    const QString canonical = QFileInfo(path).canonicalFilePath();
    for (QWidget *w : QApplication::topLevelWidgets())
        if (auto *m = qobject_cast<MainWindow *>(w); m && m->isVisible() && !canonical.isEmpty()
            && QFileInfo(m->document()->filePath()).canonicalFilePath() == canonical) {
            if (m->isMinimized())
                m->showNormal();
            m->raise();
            m->activateWindow();
            return m;
        }
    const FileFormat::LoadResult result = FileFormat::load(path);
    if (!result.project) {
        QMessageBox::warning(reuse, QStringLiteral("Couldn't Open Chart"), result.error);
        return nullptr;
    }
    auto *w = new MainWindow(*result.project, QFileInfo(path).absoluteFilePath());
    if (reuse) {
        w->move(reuse->pos());
        w->resize(reuse->size());
    }
    // Shown before the blank one closes, or closing the last window would quit.
    w->show();
    if (reuse && reuse->document()->isPristine())
        reuse->close();
    addRecentFile(QFileInfo(path).absoluteFilePath());
    return w;
}

// ---------------------------------------------------------------------------------------
// Actions, menus, toolbar

void MainWindow::buildActions()
{
    QUndoStack *stack = m_doc->undoStack();
    m_undo = stack->createUndoAction(this, QStringLiteral("Undo"));
    m_undo->setShortcut(QKeySequence::Undo);
    m_undo->setIcon(Icons::tool(Icons::Tool::Undo));
    m_redo = stack->createRedoAction(this, QStringLiteral("Redo"));
    m_redo->setShortcuts({QKeySequence::Redo, QKeySequence(QStringLiteral("Ctrl+Shift+Z"))});
    m_redo->setIcon(Icons::tool(Icons::Tool::Redo));

    auto make = [this](const QString &text, const QKeySequence &key, auto slot) {
        auto *a = new QAction(text, this);
        if (!key.isEmpty())
            a->setShortcut(key);
        connect(a, &QAction::triggered, m_canvas, slot);
        return a;
    };
    m_cut = make(QStringLiteral("Cu&t"), QKeySequence::Cut, &CanvasView::cutSelection);
    m_copy = make(QStringLiteral("&Copy"), QKeySequence::Copy, &CanvasView::copySelection);
    m_copyChart = make(QStringLiteral("Copy C&hart"), QKeySequence(QStringLiteral("Ctrl+Shift+C")), &CanvasView::copyChart);
    m_paste = make(QStringLiteral("&Paste"), QKeySequence::Paste, &CanvasView::paste);
    m_delete = make(QStringLiteral("&Delete"), QKeySequence::Delete, &CanvasView::deleteSelection);
    m_selectAll = make(QStringLiteral("Select &All"), QKeySequence::SelectAll, &CanvasView::selectAll);
    m_group = make(QStringLiteral("&Group as Summary Task"), QKeySequence(QStringLiteral("Ctrl+Alt+G")), &CanvasView::groupSelection);
    m_ungroup = make(QStringLiteral("&Ungroup"), QKeySequence(QStringLiteral("Ctrl+Shift+Alt+G")), &CanvasView::ungroupSelection);
    // Tab belongs to the canvas, not the window, or it couldn't move between the inspector's
    // fields: the menu only names it.
    m_indent = make(QStringLiteral("&Indent\tTab"), {}, &CanvasView::indentSelection);
    m_indent->setObjectName(QStringLiteral("indent"));
    m_outdent = make(QStringLiteral("&Outdent\tShift+Tab"), {}, &CanvasView::outdentSelection);
    m_outdent->setObjectName(QStringLiteral("outdent"));
    m_collapse = make(QStringLiteral("&Collapse"), QKeySequence(QStringLiteral("Ctrl+E")), &CanvasView::toggleCollapse);
    m_collapse->setObjectName(QStringLiteral("collapse"));
    m_collapseAll = make(QStringLiteral("Collapse All"), {}, &CanvasView::collapseAll);
    m_collapseAll->setObjectName(QStringLiteral("collapseAll"));
    m_expandAll = make(QStringLiteral("Expand All"), {}, &CanvasView::expandAll);
    m_expandAll->setObjectName(QStringLiteral("expandAll"));
    m_removeFromSummary = make(QStringLiteral("&Remove from Summary Task"), {}, &CanvasView::removeSelectionFromSummary);
    m_front = make(QStringLiteral("Bring to &Front"), QKeySequence(QStringLiteral("Ctrl+Shift+]")), &CanvasView::bringToFront);
    m_back = make(QStringLiteral("Send to &Back"), QKeySequence(QStringLiteral("Ctrl+Shift+[")), &CanvasView::sendToBack);
    m_lock = make(QStringLiteral("&Lock"), QKeySequence(QStringLiteral("Ctrl+L")), &CanvasView::toggleLock);
    m_lock->setObjectName(QStringLiteral("lock"));
    m_copyStyle = make(QStringLiteral("Copy St&yle"), QKeySequence(QStringLiteral("Ctrl+Alt+C")), &CanvasView::copyStyle);
    m_pasteStyle = make(QStringLiteral("Paste Sty&le"), QKeySequence(QStringLiteral("Ctrl+Alt+V")), &CanvasView::pasteStyle);
    // Layout tidying: Distribute acts on the selection, the row commands on the whole chart.
    auto tidy = [this](const QString &text, std::function<ChartCommand(const QSet<QUuid> &)> command) {
        auto *a = new QAction(text, this);
        connect(a, &QAction::triggered, this, [this, command] { m_canvas->run(command(m_canvas->selectedIDs())); });
        return a;
    };
    m_distributeH = tidy(QStringLiteral("Distribute &Horizontally"), [](const QSet<QUuid> &ids) { return ChartCommand::distributeHorizontally(ids); });
    m_distributeV = tidy(QStringLiteral("Distribute &Vertically"), [](const QSet<QUuid> &ids) { return ChartCommand::distributeVertically(ids); });
    m_sortRows = tidy(QStringLiteral("&Sort Rows by Start Date"), [](const QSet<QUuid> &) { return ChartCommand::sortRowsByStart(); });
    m_removeEmptyRows = tidy(QStringLiteral("Remove &Empty Rows"), [](const QSet<QUuid> &) { return ChartCommand::removeEmptyRows(); });
    m_copyChart->setToolTip(QStringLiteral("Copy the chart as a picture, cropped to what is on it"));

    m_zoomIn = new QAction(Icons::tool(Icons::Tool::ZoomIn), QStringLiteral("Zoom &In"), this);
    m_zoomIn->setShortcuts({QKeySequence::ZoomIn, QKeySequence(QStringLiteral("Ctrl+="))});
    connect(m_zoomIn, &QAction::triggered, this, [this] { m_canvas->zoomBy(1.25); });
    m_zoomOut = new QAction(Icons::tool(Icons::Tool::ZoomOut), QStringLiteral("Zoom &Out"), this);
    m_zoomOut->setShortcut(QKeySequence::ZoomOut);
    connect(m_zoomOut, &QAction::triggered, this, [this] { m_canvas->zoomBy(0.8); });
    m_zoomReset = new QAction(QStringLiteral("&Actual Size"), this);
    m_zoomReset->setShortcut(QKeySequence(QStringLiteral("Ctrl+0")));
    connect(m_zoomReset, &QAction::triggered, m_canvas, &CanvasView::resetZoom);
    m_zoomToFit = new QAction(Icons::tool(Icons::Tool::ZoomToFit), QStringLiteral("Zoom to &Fit"), this);
    m_zoomToFit->setObjectName(QStringLiteral("zoomToFit"));
    m_zoomToFit->setShortcut(QKeySequence(QStringLiteral("Ctrl+9")));
    connect(m_zoomToFit, &QAction::triggered, m_canvas, &CanvasView::zoomToFit);
    m_goToToday = new QAction(Icons::tool(Icons::Tool::GoToToday), QStringLiteral("Go to To&day"), this);
    m_goToToday->setObjectName(QStringLiteral("goToToday"));
    m_goToToday->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    connect(m_goToToday, &QAction::triggered, this, [this] { m_canvas->goToToday(); });
    m_rowTaller = new QAction(Icons::tool(Icons::Tool::RowTaller), QStringLiteral("&Taller Rows"), this);
    m_rowTaller->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+=")));
    connect(m_rowTaller, &QAction::triggered, this, [this] { m_canvas->rowScaleBy(1.2); });
    m_rowShorter = new QAction(Icons::tool(Icons::Tool::RowShorter), QStringLiteral("&Shorter Rows"), this);
    m_rowShorter->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+-")));
    connect(m_rowShorter, &QAction::triggered, this, [this] { m_canvas->rowScaleBy(1 / 1.2); });

    m_toggleInspector = new QAction(Icons::tool(Icons::Tool::Inspector), QStringLiteral("Show &Inspector"), this);
    m_toggleInspector->setCheckable(true);
    m_toggleInspector->setChecked(true);
    m_toggleInspector->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+I")));
    connect(m_toggleInspector, &QAction::toggled, m_inspector, &QWidget::setVisible);
    // Part of the page, not the window, so it's saved with the chart and undoable.
    m_resourceGraph = new QAction(Icons::tool(Icons::Tool::ResourceGraph), QStringLiteral("Show Resource &Graph"), this);
    m_resourceGraph->setCheckable(true);
    m_resourceGraph->setToolTip(QStringLiteral("Show the resource utilisation graph below the chart"));
    connect(m_resourceGraph, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Resource Graph") : QStringLiteral("Hide Resource Graph"),
                     [&](ChartModel &m) { m.showsResourceGraph = on; });
    });
    // The menu names each scope before acting; the toolbar button adapts, levelling the
    // selection when it holds allocated tasks and the whole chart otherwise.
    m_criticalPath = new QAction(Icons::tool(Icons::Tool::CriticalPath), QStringLiteral("Show &Critical Path"), this);
    m_criticalPath->setCheckable(true);
    m_criticalPath->setToolTip(QStringLiteral("Outline the tasks and links that decide when the plan finishes"));
    connect(m_criticalPath, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Critical Path") : QStringLiteral("Hide Critical Path"),
                     [&](ChartModel &m) { m.showsCriticalPath = on; });
    });
    m_timeline = new QAction(Icons::tool(Icons::Tool::Timeline), QStringLiteral("Show &Timeline"), this);
    m_timeline->setCheckable(true);
    m_timeline->setToolTip(QStringLiteral("Show the timeline band across the top of the chart"));
    connect(m_timeline, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Timeline") : QStringLiteral("Hide Timeline"), [&](ChartModel &m) { m.showsTimeline = on; });
    });
    m_titleBlock = new QAction(QStringLiteral("Show Title Bloc&k"), this);
    m_titleBlock->setCheckable(true);
    m_titleBlock->setToolTip(QStringLiteral("Show the chart's title, subtitle, and date across the top of the page"));
    connect(m_titleBlock, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Title Block") : QStringLiteral("Hide Title Block"),
                     [&](ChartModel &m) { m.page.showsTitleBlock = on; });
    });
    m_labelColumn = new QAction(QStringLiteral("Show &Label Column"), this);
    m_labelColumn->setCheckable(true);
    m_labelColumn->setToolTip(QStringLiteral("Show the items' names in a table down the left of the page, instead of on the bars"));
    connect(m_labelColumn, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Label Column") : QStringLiteral("Hide Label Column"),
                     [&](ChartModel &m) { m.page.showsLabelColumn = on; });
    });
    m_hideWeekends = new QAction(QStringLiteral("Hide &Weekends"), this);
    m_hideWeekends->setObjectName(QStringLiteral("hideWeekends"));
    m_hideWeekends->setCheckable(true);
    m_hideWeekends->setToolTip(QStringLiteral("Fold Saturdays and Sundays out of the time axis, so each week is five columns"));
    connect(m_hideWeekends, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Hide Weekends") : QStringLiteral("Show Weekends"),
                     [&](ChartModel &m) { m.page.hidesWeekends = on; });
    });
    m_slideFrames = new QActionGroup(this);
    m_slideFrames->setExclusive(true);
    for (SlideFrame f : SlideFrames::kAll) {
        auto *a = new QAction(SlideFrames::displayName(f), m_slideFrames);
        a->setCheckable(true);
        a->setData(int(f));
        connect(a, &QAction::triggered, this, [this, f] {
            m_doc->apply(QStringLiteral("Change Slide Frame"), [&](ChartModel &m) { m.page.slideFrame = f; });
        });
    }
    m_showBaseline = new QAction(Icons::tool(Icons::Tool::Baseline), QStringLiteral("Show &Baseline"), this);
    m_showBaseline->setCheckable(true);
    m_showBaseline->setToolTip(QStringLiteral("Draw each baselined item's planned span beneath it"));
    connect(m_showBaseline, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Baseline") : QStringLiteral("Hide Baseline"), [&](ChartModel &m) { m.showsBaseline = on; });
    });
    m_showMarkers = new QAction(QStringLiteral("Show &Markers"), this);
    m_showMarkers->setCheckable(true);
    m_showMarkers->setToolTip(QStringLiteral("Draw each item's markers, and the legend at the foot of the page"));
    connect(m_showMarkers, &QAction::triggered, this, [this](bool on) {
        m_doc->apply(on ? QStringLiteral("Show Markers") : QStringLiteral("Hide Markers"), [&](ChartModel &m) { m.showsMarkers = on; });
    });
    // The strip is there whenever a filter is on, so hiding it turns the filter off.
    m_showFilter = new QAction(Icons::tool(Icons::Tool::Filter), QStringLiteral("Show &Filter"), this);
    m_showFilter->setObjectName(QStringLiteral("showFilter"));
    m_showFilter->setCheckable(true);
    m_showFilter->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    m_showFilter->setToolTip(QStringLiteral("Show only the items that match"));
    connect(m_showFilter, &QAction::triggered, m_filter, &FilterStrip::toggle);
    m_setBaseline = new QAction(QStringLiteral("Set &Baseline"), this);
    m_setBaseline->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+B")));
    connect(m_setBaseline, &QAction::triggered, this, [this] { m_canvas->setBaseline(false); });
    m_setBaselineSelection = new QAction(QStringLiteral("Set Baseline for Selection"), this);
    m_setBaselineSelection->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Alt+B")));
    connect(m_setBaselineSelection, &QAction::triggered, this, [this] { m_canvas->setBaseline(true); });
    m_addBaseline = new QAction(QStringLiteral("Add Baseline"), this);
    m_addBaseline->setObjectName(QStringLiteral("addBaseline"));
    connect(m_addBaseline, &QAction::triggered, this, [this] { m_canvas->run(ChartCommand::addBaseline()); });
    m_clearBaseline = new QAction(QStringLiteral("Clear Baseline"), this);
    connect(m_clearBaseline, &QAction::triggered, m_canvas, &CanvasView::clearBaseline);
    m_levelChart = new QAction(QStringLiteral("&Level Resources"), this);
    m_levelChart->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+L")));
    connect(m_levelChart, &QAction::triggered, this, [this] { m_canvas->levelResources(false); });
    m_levelSelection = new QAction(QStringLiteral("Level Selected &Tasks"), this);
    m_levelSelection->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Alt+L")));
    connect(m_levelSelection, &QAction::triggered, this, [this] { m_canvas->levelResources(true); });
    m_levelAdaptive = new QAction(Icons::tool(Icons::Tool::LevelResources), QStringLiteral("Level Resources"), this);
    connect(m_levelAdaptive, &QAction::triggered, this, [this] { m_canvas->levelResources(m_canvas->canLevel(true)); });
    m_togglePalette = new QAction(QStringLiteral("Show &Palette"), this);
    m_togglePalette->setCheckable(true);
    m_togglePalette->setChecked(true);
    connect(m_togglePalette, &QAction::toggled, m_paletteColumn, &QWidget::setVisible);
}

void MainWindow::buildMenus()
{
    QMenu *file = menuBar()->addMenu(QStringLiteral("&File"));
    file->addAction(QStringLiteral("&New"), QKeySequence::New, this, &MainWindow::newChart);
    file->addAction(QStringLiteral("New from &Template…"), QKeySequence(QStringLiteral("Ctrl+Shift+N")), this,
                    [this] { TemplateChooser::show(this); });
    file->addAction(QStringLiteral("&Open…"), QKeySequence::Open, this, &MainWindow::openChart);
    m_recentMenu = file->addMenu(QStringLiteral("Open &Recent"));
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::fillRecentMenu);
    file->addSeparator();
    file->addAction(QStringLiteral("&Save"), QKeySequence::Save, this, &MainWindow::save);
    file->addAction(QStringLiteral("Save &As…"), QKeySequence::SaveAs, this, &MainWindow::saveAs);
    file->addAction(QStringLiteral("Save as Te&mplate…"), this, &MainWindow::saveAsTemplate);
    file->addSeparator();
    // Moving the chart as a schedule, rather than as a drawing (Copy Chart, Print).
    file->addAction(QStringLiteral("&Import…"), QKeySequence(QStringLiteral("Ctrl+Shift+I")), m_importer,
                    [this] { m_importer->chooseImport(); });
    m_updateFromFile = file->addAction(QStringLiteral("&Update from File"), m_importer, &Importer::update);
    QMenu *exportMenu = file->addMenu(QStringLiteral("&Export"));
    for (Interchange::Format f : Interchange::kExported)
        exportMenu->addAction(Interchange::menuTitle(f), this, [this, f] { exportChart(int(f)); });
    // Moving it as a drawing: the same picture Copy Chart and Print make.
    exportMenu->addSeparator();
    for (ChartPicture::Format f : ChartPicture::kFormats)
        exportMenu->addAction(ChartPicture::menuTitle(f), this, [this, f] { exportPicture(int(f)); });
    file->addSeparator();
    m_connectGitLab = file->addAction(QStringLiteral("Connect to &GitLab…"), m_gitlab, &GitLabSync::connectToGitLab);
    m_refreshGitLab = file->addAction(QStringLiteral("&Refresh from GitLab"), m_gitlab, [this] { m_gitlab->refresh(); });
    m_reviewGitLab = file->addAction(QStringLiteral("Re&view Changes for GitLab…"), m_gitlab, &GitLabSync::review);
    file->addSeparator();
    file->addAction(QStringLiteral("&Print…"), QKeySequence::Print, this, &MainWindow::print);
    file->addSeparator();
    file->addAction(QStringLiteral("&Close"), QKeySequence::Close, this, &QWidget::close);
    // On a Mac these three move to the app's own menu.
    file->addAction(QStringLiteral("&Quit"), QKeySequence::Quit, qApp, &QApplication::closeAllWindows)->setMenuRole(QAction::QuitRole);

    QMenu *edit = menuBar()->addMenu(QStringLiteral("&Edit"));
    edit->addAction(m_undo);
    edit->addAction(m_redo);
    edit->addSeparator();
    edit->addAction(m_cut);
    edit->addAction(m_copy);
    edit->addAction(m_copyChart);
    edit->addAction(m_paste);
    edit->addAction(m_copyStyle);
    edit->addAction(m_pasteStyle);
    edit->addAction(m_delete);
    edit->addSeparator();
    edit->addAction(m_selectAll);
    {
        QMenu *find = edit->addMenu(QStringLiteral("F&ind"));
        find->addAction(QStringLiteral("&Find…"), QKeySequence(QStringLiteral("Ctrl+F")), m_find, &FindStrip::begin)
            ->setObjectName(QStringLiteral("find"));
        m_findNext = find->addAction(QStringLiteral("Find &Next"), QKeySequence(QStringLiteral("Ctrl+G")), m_find, [this] { m_find->step(false); });
        m_findNext->setObjectName(QStringLiteral("findNext"));
        m_findPrevious =
            find->addAction(QStringLiteral("Find &Previous"), QKeySequence(QStringLiteral("Ctrl+Shift+G")), m_find, [this] { m_find->step(true); });
        m_findPrevious->setObjectName(QStringLiteral("findPrevious"));
    }
    edit->addSeparator();
    edit->addAction(m_levelChart);
    edit->addAction(m_levelSelection);
    edit->addSeparator();
    edit->addAction(m_setBaseline);
    edit->addAction(m_setBaselineSelection);
    edit->addAction(m_addBaseline);
    m_compareBaseline = edit->addMenu(QStringLiteral("Compare With"));
    m_compareBaseline->setObjectName(QStringLiteral("compareBaseline"));
    connect(m_compareBaseline, &QMenu::aboutToShow, this, &MainWindow::fillCompareBaselineMenu);
    edit->addAction(m_clearBaseline);
    edit->addSeparator();
    edit->addAction(Platform::kIsMac ? QStringLiteral("Settings…") : QStringLiteral("Pre&ferences…"), QKeySequence(QStringLiteral("Ctrl+,")), this,
                    [this] { PreferencesDialog(this).exec(); })
        ->setMenuRole(QAction::PreferencesRole);

    // Insert: the palette's kinds in its order, a keyboard route to adding one (v0.68).
    QMenu *insert = menuBar()->addMenu(QStringLiteral("&Insert"));
    for (ItemKind kind : Kinds::all)
        insert->addAction(Kinds::displayName(kind), this, [this, kind] { m_canvas->insertKind(kind); });
    insert->addSeparator();
    insert->addAction(QStringLiteral("Swimlane"), m_canvas, &CanvasView::insertSwimlane);
    m_swimlanesFromPhases = insert->addAction(QStringLiteral("Swimlanes from Phases"), m_canvas, &CanvasView::insertSwimlanesFromPhases);

    QMenu *arrange = menuBar()->addMenu(QStringLiteral("&Arrange"));
    arrange->addAction(m_group);
    arrange->addAction(m_ungroup);
    arrange->addAction(m_indent);
    arrange->addAction(m_outdent);
    arrange->addAction(m_removeFromSummary);
    arrange->addSeparator();
    arrange->addAction(m_collapse);
    arrange->addAction(m_collapseAll);
    arrange->addAction(m_expandAll);
    m_outlineMenu = arrange->addMenu(QStringLiteral("Outline &Level"));
    for (int level = 1; level <= 8; ++level) {
        auto *a = m_outlineMenu->addAction(QStringLiteral("Level %1").arg(level));
        a->setObjectName(QStringLiteral("outlineLevel%1").arg(level));
        a->setShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_0 + level)));
        a->setCheckable(true);
        connect(a, &QAction::triggered, this, [this, level] {
            m_canvas->showOutlineLevel(level);
            updateActions(); // choosing the current level would otherwise untick it
        });
        m_outlineLevels << a;
    }
    arrange->addSeparator();
    arrange->addAction(m_front);
    arrange->addAction(m_back);
    arrange->addAction(m_lock);
    arrange->addSeparator();
    arrange->addAction(m_distributeH);
    arrange->addAction(m_distributeV);
    arrange->addSeparator();
    arrange->addAction(m_sortRows);
    arrange->addAction(m_removeEmptyRows);

    QMenu *view = menuBar()->addMenu(QStringLiteral("&View"));
    view->addAction(m_zoomIn);
    view->addAction(m_zoomOut);
    view->addAction(m_zoomReset);
    view->addAction(m_zoomToFit);
    view->addAction(m_goToToday);
    view->addSeparator();
    view->addAction(m_rowTaller);
    view->addAction(m_rowShorter);
    view->addSeparator();
    view->addAction(m_navigator);
    view->addAction(m_titleBlock);
    view->addAction(m_labelColumn);
    view->addAction(m_hideWeekends);
    view->addAction(m_timeline);
    view->addAction(m_criticalPath);
    view->addAction(m_showBaseline);
    view->addAction(m_resourceGraph);
    view->addAction(m_showMarkers);
    view->addAction(m_showFilter);
    {
        QMenu *frame = view->addMenu(QStringLiteral("Slide &Frame"));
        frame->addActions(m_slideFrames->actions());
    }
    {
        // Canvas furniture, per window, on unless turned off, as on the Mac.
        auto *anchorLines = new QAction(QStringLiteral("Show All &Anchor Lines"), this);
        anchorLines->setCheckable(true);
        anchorLines->setChecked(m_canvas->showsAnchorLines());
        anchorLines->setToolTip(QStringLiteral("Show every note's line to the item it's glued to, not only the one you're pointing at or have selected"));
        connect(anchorLines, &QAction::toggled, m_canvas, &CanvasView::setShowAnchorLines);
        view->addAction(anchorLines);
    }
    view->addSeparator();
    view->addAction(m_toggleInspector);
    view->addAction(m_togglePalette);

#ifdef Q_OS_MACOS
    // Filled as it opens, with the windows there are.
    QMenu *windows = menuBar()->addMenu(QStringLiteral("Window"));
    windows->addAction(QStringLiteral("Minimise"), QKeySequence(QStringLiteral("Ctrl+M")), this, &QWidget::showMinimized);
    windows->addAction(QStringLiteral("Zoom"), this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    windows->addSeparator();
    connect(windows, &QMenu::aboutToShow, this, [this, windows, fixed = windows->actions().size()] {
        while (windows->actions().size() > fixed)
            windows->removeAction(windows->actions().last());
        for (QWidget *w : QApplication::topLevelWidgets()) {
            auto *m = qobject_cast<MainWindow *>(w);
            if (!m || !m->isVisible())
                continue;
            QAction *a = windows->addAction(m->windowTitle().remove(QStringLiteral("[*]")).replace(QLatin1Char('&'), QLatin1String("&&")), m, [m] {
                if (m->isMinimized())
                    m->showNormal();
                m->raise();
                m->activateWindow();
            });
            a->setCheckable(true);
            a->setChecked(m == this);
        }
    });
#endif

    QMenu *help = menuBar()->addMenu(QStringLiteral("&Help"));
    QAction *helpContents = help->addAction(QStringLiteral("Gantlett &Help"), this, [] { HelpWindow::show(); });
    helpContents->setShortcut(QKeySequence::HelpContents);
    help->addSeparator();
    help->addAction(QStringLiteral("&About Gantlett"), this, &MainWindow::about)->setMenuRole(QAction::AboutRole);
}

void MainWindow::buildToolbar()
{
    QToolBar *tb = addToolBar(QStringLiteral("Toolbar"));
    tb->setObjectName(QStringLiteral("mainToolbar"));
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tb->setIconSize(QSize(20, 20));
    tb->addAction(m_undo);
    tb->addAction(m_redo);
    tb->addSeparator();
    tb->addAction(m_zoomOut);
    m_zoomLabel = new QLabel;
    m_zoomLabel->setMinimumWidth(48);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    m_zoomLabel->setToolTip(Platform::kIsMac ? QStringLiteral("Horizontal zoom (⌘-scroll)") : QStringLiteral("Horizontal zoom (Ctrl+scroll)"));
    tb->addWidget(m_zoomLabel);
    tb->addAction(m_zoomIn);
    tb->addAction(m_zoomToFit);
    tb->addAction(m_goToToday);
    tb->addSeparator();
    tb->addAction(m_rowShorter);
    tb->addAction(m_rowTaller);
    tb->addSeparator();
    tb->addAction(m_navigator);
    tb->addAction(m_timeline);
    tb->addAction(m_criticalPath);
    tb->addAction(m_showBaseline);
    tb->addAction(m_resourceGraph);
    tb->addAction(m_levelAdaptive);
    tb->addAction(m_showFilter);
    auto *spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    tb->addAction(m_toggleInspector);
    // The drawings belong to the toolbar: only a few commands have one, and a menu with icons
    // on some of its lines reads as unfinished. Each button's tip gives its shortcut.
    for (QAction *a : tb->actions())
        a->setIconVisibleInMenu(false);
    for (QAction *a : {m_zoomOut, m_zoomIn, m_zoomToFit, m_goToToday, m_rowShorter, m_rowTaller, m_navigator, m_showFilter, m_toggleInspector})
        a->setToolTip(QStringLiteral("%1 (%2)").arg(a->toolTip(), a->shortcut().toString(QKeySequence::NativeText)));
}

void MainWindow::updateTitle()
{
    const QString path = m_doc->filePath();
    setWindowFilePath(path);
    // A Mac's title bar names the document alone: the menu bar says whose it is.
    setWindowTitle((Platform::kIsMac ? QStringLiteral("%1[*]") : QStringLiteral("%1[*] — Gantlett"))
                       .arg(path.isEmpty() ? QStringLiteral("Untitled") : QFileInfo(path).completeBaseName()));
    setWindowModified(m_doc->isModified());
}

void MainWindow::updateActions()
{
    const bool items = m_canvas->hasSelection();
    const Selection &sel = m_doc->selection();
    m_cut->setEnabled(items);
    m_copy->setEnabled(items);
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    m_paste->setEnabled(mime && mime->hasFormat(QString::fromLatin1(ClipboardExport::kItemsMime)));
    m_delete->setEnabled(items || !sel.dependency.isNull() || !sel.swimlane.isNull());
    m_swimlanesFromPhases->setEnabled(m_doc->model().canMakeSwimlanesFromPhases());
    m_copyStyle->setEnabled(m_canvas->canCopyStyle());
    const Connection *imported = m_importer->connection();
    m_updateFromFile->setEnabled(imported);
    m_updateFromFile->setText(imported ? QStringLiteral("&Update from “%1”").arg(QString(imported->name).replace(QLatin1Char('&'), QLatin1String("&&")))
                                       : QStringLiteral("&Update from File"));
    m_connectGitLab->setEnabled(!m_gitlab->isRefreshing());
    m_refreshGitLab->setEnabled(!m_gitlab->isRefreshing() && !m_gitlab->refreshable().isEmpty());
    m_reviewGitLab->setEnabled(m_refreshGitLab->isEnabled());
    m_pasteStyle->setEnabled(m_canvas->canPasteStyle());
    m_group->setEnabled(m_canvas->canGroup());
    m_ungroup->setEnabled(m_canvas->canUngroup());
    m_indent->setEnabled(m_canvas->canIndent());
    m_outdent->setEnabled(m_canvas->canOutdent());
    m_collapse->setEnabled(m_canvas->canToggleCollapse());
    m_collapse->setText(m_canvas->selectionIsCollapsed() ? QStringLiteral("&Expand") : QStringLiteral("&Collapse"));
    m_collapseAll->setEnabled(m_canvas->canCollapseAll());
    m_expandAll->setEnabled(m_canvas->canExpandAll());
    m_findNext->setEnabled(m_find->canStep());
    m_findPrevious->setEnabled(m_find->canStep());
    m_showFilter->setChecked(m_filter->isShown());
    // With a filter on, nothing is collapsed (see Folding).
    const int levels = m_doc->model().isFiltered() ? 1 : Ops::outlineLevels(m_doc->model()), shown = Ops::outlineLevel(m_doc->model());
    m_outlineMenu->setEnabled(levels > 1);
    for (int i = 0; i < m_outlineLevels.size(); ++i) {
        QAction *a = m_outlineLevels[i];
        const int level = i + 1;
        a->setVisible(level <= levels);
        a->setEnabled(levels > 1 && level <= levels);
        a->setChecked(level == shown);
        a->setText(level == levels ? QStringLiteral("Level &%1 (Everything)").arg(level) : QStringLiteral("Level &%1").arg(level));
    }
    m_removeFromSummary->setEnabled(m_canvas->canRemoveFromSummary());
    m_lock->setEnabled(m_canvas->canToggleLock());
    m_lock->setText(m_canvas->selectionIsLocked() ? QStringLiteral("Un&lock") : QStringLiteral("&Lock"));
    m_distributeH->setEnabled(sel.items.size() >= 3);
    m_distributeV->setEnabled(sel.items.size() >= 3 && !m_doc->model().isFiltered());
    m_sortRows->setEnabled(!m_doc->model().items.isEmpty());
    m_removeEmptyRows->setEnabled(!m_doc->model().items.isEmpty());
    m_front->setEnabled(items);
    m_zoomToFit->setEnabled(m_canvas->canZoomToFit());
    m_goToToday->setEnabled(m_canvas->canGoToToday());
    m_back->setEnabled(items);
    m_resourceGraph->setChecked(m_doc->model().showsResourceGraph);
    m_criticalPath->setChecked(m_doc->model().showsCriticalPath);
    m_timeline->setChecked(m_doc->model().showsTimeline);
    m_titleBlock->setChecked(m_doc->model().page.showsTitleBlock);
    m_labelColumn->setChecked(m_doc->model().page.showsLabelColumn);
    m_hideWeekends->setChecked(m_doc->model().page.hidesWeekends);
    for (QAction *a : m_slideFrames->actions())
        a->setChecked(a->data().toInt() == int(m_doc->model().page.slideFrame));
    m_showBaseline->setChecked(m_doc->model().showsBaseline);
    m_showMarkers->setChecked(m_doc->model().showsMarkers);
    bool baselinable = false;
    for (const GanttItem &it : m_doc->model().items)
        baselinable = baselinable || Kinds::isSchedule(it.kind);
    m_setBaseline->setEnabled(baselinable);
    m_setBaselineSelection->setEnabled(m_canvas->canBaselineSelection());
    m_addBaseline->setEnabled(baselinable);
    m_compareBaseline->menuAction()->setEnabled(m_doc->model().baselines.size() > 1);
    m_clearBaseline->setEnabled(m_doc->model().hasBaseline());
    m_levelChart->setEnabled(m_canvas->canLevel(false));
    m_levelSelection->setEnabled(m_canvas->canLevel(true));
    m_levelAdaptive->setEnabled(m_levelChart->isEnabled());
    const QString level = m_canvas->canLevel(true) ? QStringLiteral("Level Selected Tasks") : QStringLiteral("Level Resources");
    m_levelAdaptive->setText(level);
    m_levelAdaptive->setToolTip(level);
    setWindowModified(m_doc->isModified());
}

void MainWindow::updateZoomLabel()
{
    if (m_zoomLabel)
        m_zoomLabel->setText(QStringLiteral("%1%").arg(std::lround(m_doc->model().zoom * 100)));
}

// ---------------------------------------------------------------------------------------
// Files

void MainWindow::newChart()
{
    auto *w = new MainWindow;
    w->move(pos() + QPoint(28, 28));
    w->show();
}

MainWindow *MainWindow::startFrom(const ChartProject &project, const QString &templateName, MainWindow *from)
{
    auto *w = new MainWindow(project);
    w->m_templateName = templateName;
    if (from && from->document()->isPristine()) {
        w->move(from->pos());
        w->resize(from->size());
        w->show();
        from->close();
        return w;
    }
    if (from)
        w->move(from->pos() + QPoint(28, 28));
    w->show();
    return w;
}

QString MainWindow::suggestedTemplateName() const
{
    return !m_templateName.isEmpty() ? m_templateName : QFileInfo(m_doc->filePath()).completeBaseName();
}

void MainWindow::saveAsTemplate()
{
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("Save as Template"),
        QStringLiteral("Keeps this document, with all its tabs, to start new charts from.\n"
                       "Progress, the baseline, leave, and links to GitLab are left out.\n\nName:"),
        QLineEdit::Normal, suggestedTemplateName(), &ok);
    if (!ok)
        return;
    const TemplateLibrary library;
    if (const QString existing = library.existingName(name); !existing.isEmpty()) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("Save as Template"), QStringLiteral("Replace “%1”?").arg(existing),
                        QMessageBox::NoButton, this);
        box.setInformativeText(
            QStringLiteral("A template with this name already exists. Charts already made from it aren't affected."));
        QPushButton *replace = box.addButton(QStringLiteral("Replace"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != replace)
            return;
    }
    QString error;
    if (const auto saved = library.save(m_doc->project(), name, &error))
        m_templateName = *saved;
    else
        QMessageBox::warning(this, QStringLiteral("Couldn't Save the Template"), error);
}

void MainWindow::openChart()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open Chart"), defaultDirectory(),
                                                      QString::fromLatin1(FileFormat::kFileFilter));
    if (!path.isEmpty())
        open(path, this);
}

bool MainWindow::save()
{
    if (m_doc->filePath().isEmpty())
        return saveAs();
    // A chart opened from the port's old format is saved as a .gantt beside it, leaving
    // the original for whatever still reads it.
    const QFileInfo info(m_doc->filePath());
    if (info.suffix() == QLatin1String(FileFormat::kLegacyExtension)) {
        const QString converted = info.absolutePath() + QLatin1Char('/') + info.completeBaseName() + QLatin1Char('.')
                                + QLatin1String(FileFormat::kExtension);
        // Never quietly replace a chart that's already there under the new name.
        return QFileInfo::exists(converted) ? saveAs() : writeTo(converted);
    }
    return writeTo(m_doc->filePath());
}

bool MainWindow::saveAs()
{
    QString suggested = m_doc->filePath();
    if (suggested.isEmpty())
        suggested = defaultDirectory() + QStringLiteral("/Untitled.") + QString::fromLatin1(FileFormat::kExtension);
    else if (QFileInfo(suggested).suffix() == QLatin1String(FileFormat::kLegacyExtension))
        suggested = QFileInfo(suggested).absolutePath() + QLatin1Char('/') + QFileInfo(suggested).completeBaseName()
                  + QLatin1Char('.') + QString::fromLatin1(FileFormat::kExtension);
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save Chart"), suggested,
                                                QString::fromLatin1(FileFormat::kSaveFilter));
    if (path.isEmpty())
        return false;
    if (QFileInfo(path).suffix() != QLatin1String(FileFormat::kExtension))
        path += QLatin1Char('.') + QString::fromLatin1(FileFormat::kExtension);
    return writeTo(path);
}

void MainWindow::noticeFileChange()
{
    if (m_doc->filePath().isEmpty())
        return;
    // Not under a drag, an open menu, or a question already being asked.
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget() || QGuiApplication::mouseButtons() != Qt::NoButton) {
        m_fileRetry.start();
        return;
    }
    settleWithFile(false);
}

bool MainWindow::settleWithFile(bool saving)
{
    // One that can't be read is half written, or gone: there's nothing to show yet.
    const FileFormat::LoadResult disk = FileFormat::load(m_doc->filePath());
    if (!disk.project || m_doc->externalChange(*disk.project) == Document::ExternalChange::None)
        return true;
    // A name being typed is an edit too.
    m_canvas->finishEditing();
    switch (m_doc->externalChange(*disk.project)) {
    case Document::ExternalChange::None:
        return true;
    case Document::ExternalChange::Reload:
        m_doc->reload(*disk.project);
        return true;
    case Document::ExternalChange::Conflict:
        break;
    }
    // The Mac's words (ContentView).
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Changed on Disk"),
                    QStringLiteral("“%1” was changed by another application").arg(QFileInfo(m_doc->filePath()).completeBaseName()),
                    QMessageBox::NoButton, this);
    box.setInformativeText(QStringLiteral("This window has changes that haven’t been saved. Keep them, and they replace the file’s changes "
                                          "when the chart is next saved, or use the file’s version, which %1 can undo.")
                               .arg(Platform::keys("Ctrl+Z")));
    QPushButton *mine = box.addButton(QStringLiteral("Keep My Version"), QMessageBox::AcceptRole);
    QPushButton *theirs = box.addButton(QStringLiteral("Use the File’s Version"), QMessageBox::ActionRole);
    mine->setObjectName(QStringLiteral("keepMine"));
    theirs->setObjectName(QStringLiteral("useFile"));
    box.setDefaultButton(mine);
    if (saving)
        box.setEscapeButton(box.addButton(QMessageBox::Cancel));
    else
        box.setEscapeButton(mine);
    box.exec();
    if (box.clickedButton() == theirs) {
        m_doc->reload(*disk.project);
        return false;
    }
    if (box.clickedButton() != mine)
        return false;
    m_doc->keepOver(*disk.project);
    return true;
}

bool MainWindow::writeTo(const QString &path)
{
    if (QFileInfo(path).absoluteFilePath() == m_doc->filePath() && !settleWithFile(true))
        return false;
    const QString error = FileFormat::save(path, m_doc->project());
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Couldn't Save Chart"),
                             QStringLiteral("“%1” could not be saved: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    m_doc->markSaved();
    m_doc->setFilePath(QFileInfo(path).absoluteFilePath());
    addRecentFile(m_doc->filePath());
    return true;
}

void MainWindow::exportChart(int formatIndex)
{
    const auto format = Interchange::Format(formatIndex);
    const QString base = m_doc->filePath().isEmpty() ? QStringLiteral("Untitled") : QFileInfo(m_doc->filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export"),
                                                defaultDirectory() + QLatin1Char('/') + base + QLatin1Char('.')
                                                    + Interchange::fileExtension(format),
                                                Interchange::fileFilter(format));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QLatin1Char('.') + Interchange::fileExtension(format);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(Interchange::encode(m_doc->model(), format)) < 0 || !file.commit())
        QMessageBox::warning(this, QStringLiteral("Couldn't Complete That"),
                             QStringLiteral("“%1” couldn't be written: %2").arg(QFileInfo(path).fileName(), file.errorString()));
}

std::optional<QList<QUuid>> MainWindow::pictureScope(const QString &verb)
{
    const QList<QUuid> selected = m_doc->selection().items;
    if (selected.isEmpty())
        return QList<QUuid>();
    QMessageBox box(QMessageBox::Question, verb, QStringLiteral("%1 the whole chart, or just the selection?").arg(verb),
                    QMessageBox::Cancel, this);
    QPushButton *all = box.addButton(QStringLiteral("All"), QMessageBox::AcceptRole);
    QPushButton *selection = box.addButton(QStringLiteral("Selection"), QMessageBox::AcceptRole);
    box.setDefaultButton(all);
    box.exec();
    if (box.clickedButton() == all)
        return QList<QUuid>();
    if (box.clickedButton() == selection)
        return selected;
    return std::nullopt;
}

void MainWindow::exportPicture(int formatIndex)
{
    const auto format = ChartPicture::Format(formatIndex);
    const std::optional<QList<QUuid>> scope = pictureScope(QStringLiteral("Export"));
    if (!scope)
        return;
    const QString base = m_doc->filePath().isEmpty() ? QStringLiteral("Untitled") : QFileInfo(m_doc->filePath()).completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export"),
                                                defaultDirectory() + QLatin1Char('/') + base + QLatin1Char('.')
                                                    + ChartPicture::fileExtension(format),
                                                ChartPicture::fileFilter(format));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QLatin1Char('.') + ChartPicture::fileExtension(format);
    const QByteArray bytes = ChartPicture::data(m_doc->model(), format, *scope);
    QSaveFile file(path);
    if (bytes.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Couldn't Complete That"),
                             QStringLiteral("The chart is too large to draw as a %1.").arg(ChartPicture::displayName(format)));
        return;
    }
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) < 0 || !file.commit())
        QMessageBox::warning(this, QStringLiteral("Couldn't Complete That"),
                             QStringLiteral("“%1” couldn't be written: %2").arg(QFileInfo(path).fileName(), file.errorString()));
}

void MainWindow::print()
{
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(QPageLayout::Landscape);
    QPrintDialog dialog(&printer, this);
    // All or Selection, the latter only with something selected.
    const QList<QUuid> selected = m_doc->selection().items;
    dialog.setOption(QAbstractPrintDialog::PrintSelection, !selected.isEmpty());
    if (dialog.exec() != QDialog::Accepted)
        return;
    const ChartModel &m = m_doc->model();
    const bool selection = printer.printRange() == QPrinter::Selection && !selected.isEmpty();
    const ChartPicture::Picture picture = ChartPicture::make(m, selection ? selected : QList<QUuid>());
    QPainter p(&printer);
    const QRectF page = printer.pageLayout().paintRectPixels(printer.resolution());
    // A canvas unit is a point: the picture prints at its natural size, shrunk to fit the
    // printable area when it's larger.
    ChartPicture::paintFitted(p, m, picture, QRectF(QPointF(0, 0), page.size()), printer.resolution() / 72.0);
}

void MainWindow::about()
{
    QMessageBox::about(this, QStringLiteral("About Gantlett"), aboutText());
}

// The licence, the AI credit, and the disclaimer are the Mac's words (AboutBox.swift).
QString MainWindow::aboutText()
{
    return QStringLiteral(
               "<b>Gantlett %1</b><p>A visually oriented, low-friction Gantt chart planner.</p>"
               "<p>Licensed under the <a href=\"https://www.apache.org/licenses/LICENSE-2.0\">Apache License, Version 2.0</a>.</p>"
               "<p>A very large part of Gantlett was generated by AI: Anthropic’s Claude models, working under the "
               "direction of Brendon Humphrey.</p>"
               "<p>Provided “as is, where is”, with all faults, and without warranties or conditions of any kind.</p>"
               "<p>Copyright © 2026 Brendon Humphrey</p>")
        .arg(QStringLiteral(GANTLETT_VERSION));
}

bool MainWindow::maybeSave()
{
    if (!m_doc->isModified())
        return true;
    const auto answer = QMessageBox::warning(
        this, QStringLiteral("Unsaved Changes"),
        QStringLiteral("Do you want to save the changes made to “%1”?")
            .arg(m_doc->filePath().isEmpty() ? QStringLiteral("Untitled") : QFileInfo(m_doc->filePath()).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    m_canvas->finishEditing();
    if (maybeSave()) {
        saveLayout();
        e->accept();
    } else
        e->ignore();
}

QStringList MainWindow::recentFiles() { return QSettings().value(QStringLiteral("recentFiles")).toStringList(); }

void MainWindow::addRecentFile(const QString &path)
{
    QStringList files = recentFiles();
    files.removeAll(path);
    files.prepend(path);
    while (files.size() > kMaxRecent)
        files.removeLast();
    QSettings().setValue(QStringLiteral("recentFiles"), files);
}

void MainWindow::fillCompareBaselineMenu()
{
    m_compareBaseline->clear();
    for (const ChartBaseline &b : Baseline::all(m_doc->model())) {
        QString name = b.name;
        QAction *a = m_compareBaseline->addAction(name.replace(QLatin1Char('&'), QStringLiteral("&&")), this,
                                                  [this, id = b.id] { m_canvas->run(ChartCommand::compareBaseline(id)); });
        a->setCheckable(true);
        a->setChecked(b.isCompared());
    }
}

void MainWindow::fillRecentMenu()
{
    m_recentMenu->clear();
    const QStringList files = recentFiles();
    for (const QString &f : files) {
        if (!QFileInfo::exists(f))
            continue;
        m_recentMenu->addAction(QFileInfo(f).fileName(), this, [this, f] { open(f, this); })->setToolTip(f);
    }
    if (m_recentMenu->isEmpty())
        m_recentMenu->addAction(QStringLiteral("No Recent Charts"))->setEnabled(false);
    else {
        m_recentMenu->addSeparator();
        m_recentMenu->addAction(QStringLiteral("Clear Menu"), this, [] { QSettings().remove(QStringLiteral("recentFiles")); });
    }
}
