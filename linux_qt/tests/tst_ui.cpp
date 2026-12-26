// Builds the real inspector against the sample chart and renders it for each kind of
// selection, so its pages are exercised (and can be looked at) without a display.
// Pictures land in $GANTLETT_SHOTS when that's set.
#include "ai/ChartSnapshot.h"
#include "ai/ClaudeBackends.h"
#include "ai/Conversation.h"
#include "ai/PromptBuilder.h"
#include "ai/Settings.h"
#include "doc/Document.h"
#include "model/FileFormat.h"
#include "model/Baseline.h"
#include "model/CriticalPath.h"
#include "model/Deadlines.h"
#include "model/PlanSummary.h"
#include "model/Scheduler.h"
#include "render/ChartPicture.h"
#include "render/ChartRenderer.h"
#include "render/ClipboardExport.h"
#include "render/DeadlineMark.h"
#include "render/DesignReview.h"
#include "render/Geometry.h"
#include "render/MarkerRender.h"
#include "render/TextRender.h"
#include "model/ObjectStyle.h"
#include "render/LabelColumn.h"
#include "render/SwimlaneLayout.h"
#include "render/LabelPlacement.h"
#include "render/Timeline.h"
#include "render/TitleBlock.h"
#include "ui/CanvasView.h"
#include "ui/HelpWindow.h"
#include "ui/Inspector.h"
#include "model/TemplateLibrary.h"
#include "model/ThemeLibrary.h"
#include "ui/TemplateChooser.h"
#include "ui/FindAndFilter.h"
#include "ui/MainWindow.h"
#include "model/ChartCommand.h"
#include "model/Folding.h"
#include "model/Operations.h"
#include "ui/ChatPane.h"
#include "ui/Navigator.h"
#include "ui/PreferencesDialog.h"
#include "doc/FileWatcher.h"
#include "model/Platform.h"
#include "ui/FileOpener.h"
#include <QFileOpenEvent>
#include <QSignalSpy>
#include "ui/MarkerPalette.h"
#include "ui/Palette.h"
#include "ui/ResourcePalette.h"

#include <QApplication>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTreeWidget>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QUndoStack>
#include <QWheelEvent>
#include <QTreeWidgetItemIterator>
#include <QCheckBox>
#include <QDateEdit>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QClipboard>
#include <QDomDocument>
#include <QFontMetricsF>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QRegularExpression>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QDrag>
#include <QMimeData>
#include <QPointer>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPainter>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#undef near // windows.h's, and names used below
#undef far
#endif

namespace {

// For the picture* tests: two tasks a fortnight into the project, the second a milestone
// (the Mac's PictureTests chart).
ChartModel pictureChart()
{
    const QDate monday(2026, 9, 21);
    ChartModel m = ChartModel::makeNew(monday);
    m.items.clear();
    GanttItem build = GanttItem::make(ItemKind::Task, monday.addDays(14), 2);
    build.name = QStringLiteral("Build");
    build.duration = 10;
    GanttItem launch = GanttItem::make(ItemKind::Milestone, monday.addDays(24), 3);
    launch.name = QStringLiteral("Launch");
    launch.duration = 0;
    m.items = {build, launch};
    Scheduler::normalize(m);
    return m;
}

const GanttItem &named(const ChartModel &m, const QString &name)
{
    return *std::find_if(m.items.cbegin(), m.items.cend(), [&](const GanttItem &it) { return it.name == name; });
}

} // namespace

namespace {

// Decorating holds Paint hall (Ana's); Building holds Paint kitchen (Ben's) and Fit units
// (Ana's); and Handover stands alone.
ChartModel findChart()
{
    const QDate monday(2026, 9, 21);
    ChartModel m = ChartModel::makeNew(monday);
    m.items.clear();
    const QUuid ana = m.addResource(QStringLiteral("Ana")), ben = m.addResource(QStringLiteral("Ben"));
    auto add = [&](const char *name, ItemKind kind, int day, int row, const QUuid &parent = {}, const QUuid &by = {}) {
        GanttItem it = GanttItem::make(kind, monday.addDays(day), row);
        it.name = QLatin1String(name);
        if (kind == ItemKind::Task)
            it.duration = 5;
        it.parent = parent;
        if (!by.isNull())
            it.resourceIDs = {by};
        m.items.push_back(it);
        return it.id;
    };
    const QUuid decorating = add("Decorating", ItemKind::Summary, 0, 0);
    add("Paint hall", ItemKind::Task, 0, 1, decorating, ana);
    const QUuid building = add("Building", ItemKind::Summary, 5, 2);
    add("Paint kitchen", ItemKind::Task, 5, 3, building, ben);
    add("Fit units", ItemKind::Task, 10, 4, building, ana);
    add("Handover", ItemKind::Milestone, 15, 6);
    Scheduler::normalize(m);
    return m;
}

QUuid idOf(const ChartModel &m, const char *name)
{
    for (const GanttItem &it : m.items)
        if (it.name == QLatin1String(name))
            return it.id;
    return {};
}

} // namespace

class TestUi : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settings;

    void shoot(QWidget &w, const QString &name)
    {
        w.resize(300, 900);
        w.show();
        QCoreApplication::processEvents();
        const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
        if (!dir.isEmpty())
            QVERIFY(w.grab().save(dir + QLatin1Char('/') + name + QStringLiteral(".png")));
    }

private slots:
    void initTestCase()
    {
        // Nothing here touches the person's own preferences, and Windows' registry keeps
        // nothing for a program that names no organisation.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
        QCoreApplication::setOrganizationName(QStringLiteral("GantlettTests"));
        QVERIFY(QSettings().fileName().startsWith(m_settings.path()));
    }

    // The About box says the licence, the AI credit, and the disclaimer, in the Mac's words
    // (AboutBoxTests there).
    void aboutBoxSaysTheLicence()
    {
        const QString html = MainWindow::aboutText();
        QTextDocument text;
        text.setHtml(html);
        const QStringList said = text.toPlainText().split(QLatin1Char('\n'));
        for (const QString &line :
             {QStringLiteral("Licensed under the Apache License, Version 2.0."),
              QStringLiteral("A very large part of Gantlett was generated by AI: Anthropic’s Claude models, working "
                             "under the direction of Brendon Humphrey."),
              QStringLiteral("Provided “as is, where is”, with all faults, and without warranties or conditions of any kind."),
              QStringLiteral("Copyright © 2026 Brendon Humphrey")})
            QVERIFY2(said.contains(line), qPrintable(line));
        QVERIFY(html.contains(QStringLiteral("href=\"https://www.apache.org/licenses/LICENSE-2.0\"")));
    }

    // v0.70: Help ▸ Gantlett Help opens the pages compiled into the app, the contents
    // listing every one, and each page loads with its title as its first heading.
    void helpWindowShowsEveryPage()
    {
        MainWindow window;
        QAction *helpAction = nullptr;
        for (QAction *menu : window.menuBar()->actions())
            if (menu->text() == QStringLiteral("&Help"))
                for (QAction *item : menu->menu()->actions())
                    if (item->text() == QStringLiteral("Gantlett &Help"))
                        helpAction = item;
        QVERIFY(helpAction);
        QCOMPARE(helpAction->shortcut(), QKeySequence(QKeySequence::HelpContents));
        helpAction->trigger();
        HelpWindow *help = HelpWindow::show(QStringLiteral("linking"));
        QCOMPARE(help->currentPage(), QStringLiteral("linking"));
        auto *browser = help->findChild<QTextBrowser *>(QStringLiteral("helpBrowser"));
        auto *contents = help->findChild<QTreeWidget *>(QStringLiteral("helpContents"));
        QVERIFY(browser && contents);
        QStringList slugs;
        for (QTreeWidgetItemIterator it(contents); *it; ++it)
            if (const QString slug = (*it)->data(0, Qt::UserRole).toString(); !slug.isEmpty())
                slugs << slug;
        QCOMPARE(slugs.size(), 25); // the contents page and 24 topics
        QVERIFY(slugs.contains(QStringLiteral("first-plan")) && slugs.contains(QStringLiteral("shortcuts")));
        for (const QString &slug : slugs) {
            HelpWindow::show(slug);
            QCOMPARE(help->currentPage(), slug);
            QVERIFY2(browser->toPlainText().size() > 200, qPrintable(slug));
            QVERIFY2(!browser->toPlainText().contains(QStringLiteral("{{")), qPrintable(slug));
        }
        // The port's pages name its own keys.
        HelpWindow::show(QStringLiteral("shortcuts"));
        QCOMPARE(browser->toPlainText().contains(QStringLiteral("⌥⌘G")), Platform::kIsMac);
        QCOMPARE(browser->toPlainText().contains(QStringLiteral("Ctrl+Alt+G")), !Platform::kIsMac);
        QCOMPARE(browser->toPlainText().contains(QStringLiteral("⌘")), Platform::kIsMac);
        help->close();
    }


    // v0.68: Insert adds the palette's kinds without a drag, down the chart, and the canvas
    // takes the keyboard so typing names the new object.
    void insertMenuAddsAndTypingNamesIt()
    {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        QVERIFY(canvas);
        Document *doc = w.document();
        doc->apply(QStringLiteral("Clear"), [](ChartModel &m) { m.items.clear(); });

        QMenu *insert = nullptr;
        for (QMenu *menu : w.menuBar()->findChildren<QMenu *>())
            if (menu->title().remove(QLatin1Char('&')) == QStringLiteral("Insert"))
                insert = menu;
        QVERIFY(insert);
        QStringList titles;
        for (QAction *a : insert->actions())
            titles << a->text();
        QCOMPARE(titles.first(), QStringLiteral("Task"));
        // Then, after a separator, the two that add swimlanes.
        QCOMPARE(titles.size(), int(std::size(Kinds::all)) + 3);
        QCOMPARE(titles.last(2), (QStringList{QStringLiteral("Swimlane"), QStringLiteral("Swimlanes from Phases")}));
        // The menus run File, Edit, Insert, Arrange.
        QStringList bar;
        for (QAction *a : w.menuBar()->actions())
            bar << a->text().remove(QLatin1Char('&'));
        QCOMPARE(bar.indexOf(QStringLiteral("Insert")), bar.indexOf(QStringLiteral("Edit")) + 1);

        insert->actions().first()->trigger();
        QCoreApplication::processEvents();
        QCOMPARE(doc->model().items.size(), 1);
        const GanttItem first = doc->model().items.first();
        QCOMPARE(first.row, 0);
        QVERIFY(first.start.dayOfWeek() <= 5);
        QCOMPARE(doc->selection().items, QList<QUuid>{first.id});
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Add Task"));
        QVERIFY(canvas->hasFocus());
        // The first key starts the edit; the rest go wherever the keyboard then is, as typing does.
        QTest::keyClick(canvas, 'R');
        QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("esearch"));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(doc->model().find(first.id)->name, QStringLiteral("Research"));

        // The next one goes in the next row, from where the selected task
        // finishes, a weekend moving on to the Monday.
        doc->setSelection(Selection::ofItems({first.id}));
        insert->actions().first()->trigger();
        QCoreApplication::processEvents();
        const GanttItem second = doc->model().items.last();
        QCOMPARE(second.row, 1);
        QDate expected = doc->model().find(first.id)->finish();
        while (expected.dayOfWeek() >= 6)
            expected = expected.addDays(1);
        QCOMPARE(second.start, expected);
    }

    // v0.72: scrolling the inspector with the pointer over a field scrolls it. Only a field that
    // has the keyboard takes the wheel, or scrolling past one would quietly edit the chart.
    void wheelOverAFieldDoesNotEdit()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 3);
        task.duration = 5;
        chart.items = {task};
        MainWindow w(ChartProject::make(chart));
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.document()->setSelection(Selection::ofItems({task.id}));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        w.findChild<CanvasView *>()->setFocus();
        auto wheel = [](QWidget *on) {
            const QPointF at(5, 5);
            QWheelEvent e(at, on->mapToGlobal(at), {}, {0, -120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(on, &e);
        };
        auto *inspector = w.findChild<Inspector *>();
        int fields = 0;
        for (QWidget *field : inspector->findChildren<QWidget *>()) {
            if (!field->isVisible() || !(qobject_cast<QAbstractSpinBox *>(field) || qobject_cast<QComboBox *>(field) || qobject_cast<QSlider *>(field)))
                continue;
            ++fields;
            wheel(field);
            QVERIFY(!field->hasFocus());
        }
        QVERIFY(fields >= 5);
        QCOMPARE(w.document()->undoStack()->count(), 0);
        // With the keyboard in it, a field still takes the wheel.
        QSpinBox *row = nullptr;
        for (QSpinBox *b : inspector->findChildren<QSpinBox *>())
            if (b->isVisible() && b->value() == 3)
                row = b;
        QVERIFY(row);
        w.activateWindow();
        row->setFocus();
        QTRY_VERIFY(row->hasFocus());
        wheel(row);
        QCOMPARE(w.document()->undoStack()->count(), 1);
        w.document()->undoStack()->setClean();
    }

    // v0.72: no page is wider than the panel, which doesn't scroll sideways and so would cut
    // its controls off at the right, for any kind of selection and any width it can be dragged to.
    void inspectorPagesAreNeverCutOff()
    {
        const FileFormat::LoadResult loaded =
            FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(loaded.project);
        Document doc(*loaded.project);
        Inspector inspector(&doc);
        QList<Selection> selections{Selection::ofBackground(), Selection::ofResource(doc.model().resources.first().id),
                                    Selection::ofDependency(doc.model().dependencies.first().id),
                                    Selection::ofItems({doc.model().items[0].id, doc.model().items[1].id})};
        QSet<int> kinds;
        for (const GanttItem &it : doc.model().items)
            if (!kinds.contains(int(it.kind))) {
                kinds.insert(int(it.kind));
                selections << Selection::ofItems({it.id});
            }
        inspector.show();
        for (const Selection &s : selections) {
            doc.setSelection(s);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            auto *tabs = inspector.findChild<QTabBar *>();
            for (int i = 0; i < tabs->count(); ++i) {
                tabs->setCurrentIndex(i);
                inspector.resize(inspector.minimumWidth(), 500); // short enough that it scrolls
                QCoreApplication::processEvents();
                for (QScrollArea *area : inspector.findChildren<QScrollArea *>())
                    if (area->isVisible())
                        QVERIFY2(area->widget()->width() <= area->viewport()->width(),
                                 qPrintable(QStringLiteral("%1: %2 in %3").arg(tabs->tabText(i)).arg(area->widget()->width()).arg(area->viewport()->width())));
            }
        }
    }

    // v0.74: a task dragged onto a summary's children joins them and one dragged clear leaves,
    // each one undo step; Tab and Shift+Tab do the same from the keyboard.
    void groupsByDraggingAndTab()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        auto add = [&](ItemKind kind, const char *name, int day, int row, const QUuid &parent = {}) {
            GanttItem it = GanttItem::make(kind, QDate(2026, 9, 21).addDays(day), row);
            it.name = QString::fromUtf8(name);
            if (kind == ItemKind::Task)
                it.duration = 4;
            it.parent = parent;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid phase = add(ItemKind::Summary, "Phase", 1, 1);
        const QUuid a = add(ItemKind::Task, "A", 1, 2, phase), b = add(ItemKind::Task, "B", 5, 3, phase);
        const QUuid loose = add(ItemKind::Task, "Loose", 2, 7);
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        auto drag = [&](const QUuid &id, int rows, bool release = true) {
            const ChartMetrics cm = canvas->metrics();
            const QPointF from = Geometry::frame(*doc->model().find(id), cm).center() - canvas->visiblePageRect().topLeft();
            const QPoint start = from.toPoint(), end = start + QPoint(0, qRound(rows * cm.rowHeight));
            QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, start);
            for (int i = 1; i <= 4; ++i) {
                const QPointF at = QPointF(start) + QPointF(end - start) * i / 4.0;
                QMouseEvent move(QEvent::MouseMove, at, canvas->viewport()->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(canvas->viewport(), &move);
            }
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                canvas->grab().save(dir + QStringLiteral("/group%1.png").arg(rows));
            if (release)
                QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, end);
        };
        drag(loose, -4);
        QCOMPARE(doc->model().find(loose)->parent, phase);
        QCOMPARE(doc->model().find(loose)->row, 3);
        QCOMPARE(doc->model().find(b)->row, 4);
        QCOMPARE(doc->undoStack()->count(), 1);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Add to Summary Task"));
        drag(a, 5);
        QVERIFY(doc->model().find(a)->parent.isNull());
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Remove from Summary Task"));
        doc->undoStack()->undo();
        QCOMPARE(doc->model().find(a)->parent, phase);

        // Tab acts on the selection, and with nothing selected moves the focus as it should.
        canvas->setFocus();
        doc->setSelection(Selection::ofItems({a}));
        QTest::keyClick(canvas, Qt::Key_Backtab, Qt::ShiftModifier);
        QVERIFY(doc->model().find(a)->parent.isNull());
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Outdent"));
        QTest::keyClick(canvas, Qt::Key_Tab);
        QCOMPARE(doc->model().find(a)->parent, phase);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Indent"));
        const int edits = doc->undoStack()->count();
        QTest::keyClick(canvas, Qt::Key_Tab); // nothing further in to go
        QCOMPARE(doc->undoStack()->count(), edits);
        doc->setSelection(Selection::ofBackground());
        QTest::keyClick(canvas, Qt::Key_Tab);
        QCOMPARE(doc->undoStack()->count(), edits);
        doc->undoStack()->setClean();
    }

    // Objects, resources, and markers all drop from their palettes, each offered as a copy:
    // Wayland has no link action, so a drag offering only that never arrives there.
    void palettesDropOntoTheCanvas()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        GanttItem task = GanttItem::make(ItemKind::Task, QDate(2026, 9, 24), 4);
        task.duration = 6;
        m.items = {task};
        const QUuid resource = m.addResource();
        const QUuid marker = m.addMarker(MarkerKind::Flag, QStringLiteral("Risky"));
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 1100);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();

        // The offscreen platform starts a drag but never delivers it, so the drag each palette
        // makes is caught as it's made, and handed to the canvas.
        struct Catch : QObject {
            QList<QPointer<QObject>> added; // told of while still being constructed, so not yet a QDrag
            QDrag *drag() const
            {
                for (const auto &o : added)
                    if (auto *d = qobject_cast<QDrag *>(o.data()))
                        return d;
                return nullptr;
            }
            bool eventFilter(QObject *, QEvent *e) override
            {
                if (e->type() == QEvent::ChildAdded)
                    added << static_cast<QChildEvent *>(e)->child();
                return false;
            }
        };
        QList<Qt::DropActions> offers;
        auto drag = [&](QWidget *from, const QPoint &press) {
            Catch caught;
            from->installEventFilter(&caught);
            if (auto *list = qobject_cast<QAbstractItemView *>(from->parentWidget())) // whose viewport was pressed
                list->installEventFilter(&caught);
            auto mouse = [&](QEvent::Type type, const QPoint &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent e(type, at, from->mapToGlobal(at), button, buttons, {});
                QApplication::sendEvent(from, &e);
            };
            QTimer::singleShot(50, &caught, [] { QDrag::cancel(); }); // should the platform wait for a release
            mouse(QEvent::MouseButtonPress, press, Qt::LeftButton, Qt::LeftButton);
#ifdef Q_OS_WIN
            // Windows' starts by waiting for the real mouse, with no timers running, so it would
            // sit there until someone moved it. Told no button is down, it gives the drag up.
            const HWND focused = GetFocus();
            PostMessageW(focused ? focused : reinterpret_cast<HWND>(w.winId()), WM_MOUSEMOVE, 0, 0);
#endif
            for (int i = 1; i <= 3 && !caught.drag(); ++i)
                mouse(QEvent::MouseMove, press + QPoint(QApplication::startDragDistance() * i, 0), Qt::NoButton, Qt::LeftButton);
            const QDrag *made = caught.drag();
            QVERIFY(made);
            offers << made->supportedActions();
            const QPointF to = Geometry::frame(doc->model().items.first(), canvas->metrics()).center() - canvas->visiblePageRect().topLeft();
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            const QPointF at = to;
#else
            const QPoint at = to.toPoint(); // all an older Qt's drag events take
#endif
            QDragEnterEvent enter(at, offers.last(), made->mimeData(), Qt::LeftButton, {});
            QApplication::sendEvent(canvas->viewport(), &enter);
            QVERIFY(enter.isAccepted());
            QDragMoveEvent move(at, offers.last(), made->mimeData(), Qt::LeftButton, {});
            QApplication::sendEvent(canvas->viewport(), &move);
            QDropEvent drop(to, offers.last(), made->mimeData(), Qt::LeftButton, {});
            QApplication::sendEvent(canvas->viewport(), &drop);
            mouse(QEvent::MouseButtonRelease, press, Qt::LeftButton, Qt::NoButton);
        };
        auto firstRow = [](QWidget *palette) {
            auto *list = palette->findChild<QListWidget *>();
            return std::pair{list->viewport(), list->visualItemRect(list->item(0)).center()};
        };
        const auto [resourceRow, onResource] = firstRow(w.findChild<ResourcePalette *>());
        drag(resourceRow, onResource);
        QCOMPARE(doc->model().assignedResources(doc->model().items.first()).size(), 1);
        QCOMPARE(doc->model().assignedResources(doc->model().items.first()).first()->id, resource);
        const auto [markerRow, onMarker] = firstRow(w.findChild<MarkerPalette *>());
        drag(markerRow, onMarker);
        QCOMPARE(doc->model().appliedMarkers(doc->model().items.first()).size(), 1);
        auto *object = w.findChild<Palette *>()->findChild<QToolButton *>();
        drag(object, object->rect().center());
        QCOMPARE(doc->model().items.size(), 2);
        QCOMPARE(offers, (QList<Qt::DropActions>{Qt::CopyAction, Qt::CopyAction, Qt::CopyAction}));
        Q_UNUSED(marker)
        doc->undoStack()->setClean();
    }

    // v0.78: one line standing for several links says so when it's selected.
    void mergedLinkSaysWhatItStandsFor()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        GanttItem phase = GanttItem::make(ItemKind::Summary, QDate(2026, 9, 21), 0);
        GanttItem a = GanttItem::make(ItemKind::Task, QDate(2026, 9, 21), 1), b = GanttItem::make(ItemKind::Task, QDate(2026, 9, 24), 2);
        GanttItem after = GanttItem::make(ItemKind::Task, QDate(2026, 10, 12), 4);
        a.parent = b.parent = phase.id;
        phase.isCollapsed = true;
        m.items = {phase, a, b, after};
        Dependency one, two;
        one.id = QUuid::createUuid();
        one.from = a.id;
        two.id = QUuid::createUuid();
        two.from = b.id;
        one.to = two.to = after.id;
        m.dependencies = {one, two};
        MainWindow w(ChartProject::make(m));
        auto says = [&](const QUuid &link) {
            w.document()->setSelection(Selection::ofDependency(link));
            QCoreApplication::processEvents();
            const auto labels = w.findChildren<QLabel *>();
            return std::any_of(labels.cbegin(), labels.cend(), [](QLabel *l) { return l->text().contains(QStringLiteral("stands for 2 relationships")); });
        };
        QVERIFY(says(two.id));
        w.document()->apply(QStringLiteral("Expand"), [&](ChartModel &c) { Ops::setCollapsed(c, {phase.id}, false); });
        QVERIFY(!says(two.id));
        w.document()->undoStack()->setClean();
    }

    // v0.77: a note's line to its item shows only while either is pointed at or selected, or
    // the note is being dragged.
    void anchorLinesShowWhenTheyMatter()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        GanttItem task = GanttItem::make(ItemKind::Task, QDate(2026, 9, 24), 2), other = GanttItem::make(ItemKind::Task, QDate(2026, 9, 24), 8);
        task.duration = other.duration = 4;
        GanttItem note = GanttItem::make(ItemKind::TextBox, QDate(2026, 9, 30), 3);
        note.anchorItem = task.id;
        note.anchorOffset = QPointF(170, 40);
        m.items = {task, other, note};
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        const QList<std::pair<QUuid, QUuid>> line{{note.id, task.id}};
        auto at = [&](const QUuid &id) {
            return (Geometry::frame(*doc->model().find(id), canvas->metrics()).center() - canvas->visiblePageRect().topLeft()).toPoint();
        };
        auto moveTo = [&](const QPoint &p, Qt::MouseButtons buttons = Qt::NoButton) {
            QMouseEvent e(QEvent::MouseMove, p, canvas->viewport()->mapToGlobal(p), Qt::NoButton, buttons, {});
            QApplication::sendEvent(canvas->viewport(), &e);
        };
        const QPoint nowhere = at(other.id) + QPoint(400, 0);
        doc->setSelection(Selection::ofBackground());
        moveTo(nowhere);
        QVERIFY(canvas->anchorLines().isEmpty());
        for (const QUuid &id : {note.id, task.id}) {
            moveTo(at(id));
            QCOMPARE(canvas->anchorLines(), line);
            moveTo(nowhere);
            QVERIFY(canvas->anchorLines().isEmpty());
            doc->setSelection(Selection::ofItems({id}));
            QCOMPARE(canvas->anchorLines(), line);
            doc->setSelection(Selection::ofItems({other.id}));
            QVERIFY(canvas->anchorLines().isEmpty());
        }
        canvas->selectAll();
        QVERIFY(canvas->anchorLines().isEmpty());

        // Dragged, it shows what it would glue to, or nothing when it would come free.
        doc->setSelection(Selection::ofBackground());
        const QPoint from = at(note.id), by = at(other.id) - at(task.id);
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, from);
        moveTo(from + by / 2, Qt::LeftButton);
        moveTo(from + by, Qt::LeftButton);
        QCOMPARE(canvas->anchorLines(), (QList<std::pair<QUuid, QUuid>>{{note.id, other.id}}));
        moveTo(from + QPoint(110, 0), Qt::LeftButton); // off, but not far enough to come free
        QCOMPARE(canvas->anchorLines(), line);
        moveTo(from + QPoint(500, 0), Qt::LeftButton);
        QVERIFY(canvas->anchorLines().isEmpty());
        QTest::keyClick(canvas, Qt::Key_Escape);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, from);

        doc->setSelection(Selection::ofBackground());
        moveTo(nowhere);
        QVERIFY(canvas->anchorLines().isEmpty());
        canvas->setShowAnchorLines(true);
        QCOMPARE(canvas->anchorLines(), line);
        doc->undoStack()->setClean();
    }

    // v0.76: a summary's arrow collapses and opens it, one undo step each way; what's hidden
    // can't be picked, and what was selected in it becomes the summary.
    void collapsesFromTheArrow()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        auto add = [&](ItemKind kind, int day, int row, const QUuid &parent = {}) {
            GanttItem it = GanttItem::make(kind, QDate(2026, 9, 21).addDays(day), row);
            if (kind == ItemKind::Task)
                it.duration = 4;
            it.parent = parent;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid phase = add(ItemKind::Summary, 3, 1);
        const QUuid a = add(ItemKind::Task, 3, 2, phase), b = add(ItemKind::Task, 7, 3, phase), after = add(ItemKind::Task, 3, 4);
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        auto frame = [&](const QUuid &id) {
            return Geometry::frame(*doc->model().find(id), canvas->metrics()).translated(-canvas->visiblePageRect().topLeft());
        };
        const double afterOpen = frame(after).top(), row = canvas->metrics().rowHeight;
        const QPoint arrow = QPointF(frame(phase).left() - 12, canvas->metrics().yForRow(1.5) - canvas->visiblePageRect().top()).toPoint();
        doc->setSelection(Selection::ofItems({phase})); // which shows it
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, arrow);
        QVERIFY(doc->model().find(phase)->isCollapsed);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Collapse"));
        QCOMPARE(frame(after).top(), afterOpen - 2 * row);
        QCOMPARE(doc->model().find(after)->row, 4);
        const QRectF picture = ChartPicture::contentRect(doc->model(), canvas->metrics());
        QVERIFY(picture.height() > 0);

        // Where a and b were is after's now, and Select All takes only what's seen.
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, frame(after).center().toPoint());
        QCOMPARE(doc->selection().items, QList<QUuid>{after});
        canvas->selectAll();
        QCOMPARE(doc->selection().items, (QList<QUuid>{phase, after}));
        doc->setSelection(Selection::ofItems({a}));
        QCOMPARE(doc->selection().items, QList<QUuid>{phase});

        auto *toggle = w.findChild<QAction *>(QStringLiteral("collapse"));
        QCOMPARE(toggle->text(), QStringLiteral("&Expand"));
        toggle->trigger();
        QVERIFY(!doc->model().find(phase)->isCollapsed);
        QCOMPARE(frame(after).top(), afterOpen);
        doc->setSelection(Selection::ofItems({b})); // from inside, it's the summary round it
        toggle->trigger();
        QVERIFY(doc->model().find(phase)->isCollapsed);
        QCOMPARE(doc->selection().items, QList<QUuid>{phase});
        auto *all = w.findChild<QAction *>(QStringLiteral("collapseAll")), *none = w.findChild<QAction *>(QStringLiteral("expandAll"));
        QVERIFY(!all->isEnabled() && none->isEnabled());
        none->trigger();
        QVERIFY(all->isEnabled() && !none->isEnabled());
        const int edits = doc->undoStack()->count();
        all->trigger();
        QCOMPARE(doc->undoStack()->count(), edits + 1);

        // v0.79: Arrange ▸ Outline Level offers the levels the chart has, ticking the current.
        auto level = [&](int n) { return w.findChild<QAction *>(QStringLiteral("outlineLevel%1").arg(n)); };
        QVERIFY(level(1)->isChecked() && !level(2)->isChecked());
        QVERIFY(level(2)->isVisible() && !level(3)->isVisible() && !level(3)->isEnabled());
        level(1)->trigger(); // already there: no edit, still ticked
        QCOMPARE(doc->undoStack()->count(), edits + 1);
        QVERIFY(level(1)->isChecked());
        level(2)->trigger();
        QVERIFY(!doc->model().find(phase)->isCollapsed && level(2)->isChecked());
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Show Level 2"));
        doc->undoStack()->undo();
        QVERIFY(doc->model().find(phase)->isCollapsed && level(1)->isChecked());
        doc->undoStack()->setClean();
    }

    // v0.75: the floating Group button shows by two or more objects that could be grouped, out
    // of the way of drags and edits, and does what Arrange's Group does.
    void floatingGroupButton()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        auto add = [&](ItemKind kind, int day, int row) {
            GanttItem it = GanttItem::make(kind, QDate(2026, 9, 21).addDays(day), row);
            it.duration = 4;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid a = add(ItemKind::Task, 1, 3), b = add(ItemKind::Task, 5, 4), note = add(ItemKind::Text, 1, 9);
        const QUuid top = add(ItemKind::Task, 12, 0), far = add(ItemKind::Task, 300, 1);
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        auto *button = canvas->findChild<QToolButton *>(QStringLiteral("floatingGroup"));
        Document *doc = w.document();
        QVERIFY(button);
        auto pick = [&](const QList<QUuid> &ids) { doc->setSelection(Selection::ofItems(ids)); };
        auto inView = [&](const QUuid &id) {
            return Geometry::frame(*doc->model().find(id), canvas->metrics()).translated(-canvas->visiblePageRect().topLeft());
        };
        pick({a});
        QVERIFY(!button->isVisible());
        pick({a, note});
        QVERIFY(!button->isVisible());
        pick({a, b});
        QVERIFY(button->isVisible());
        QVERIFY(button->geometry().bottom() < inView(a).top());
        pick({a, top}); // no room above without covering the dates
        QVERIFY(button->geometry().top() > inView(a).bottom());
        pick({far, note});
        QVERIFY(!button->isVisible());

        // Gone while something's being dragged, and back after.
        pick({a, b});
        const QPoint at = inView(a).center().toPoint();
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, at);
        QVERIFY(!button->isVisible());
        QMouseEvent move(QEvent::MouseMove, at + QPoint(36, 0), canvas->viewport()->mapToGlobal(at + QPoint(36, 0)), Qt::NoButton,
                         Qt::LeftButton, {});
        QApplication::sendEvent(canvas->viewport(), &move);
        QVERIFY(!button->isVisible());
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, at + QPoint(36, 0));
        QVERIFY(button->isVisible());
        const QPoint before = button->pos();
        canvas->scrollToPage(canvas->visiblePageRect().topLeft() + QPointF(60, 0));
        QVERIFY(button->x() < before.x());

        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
            canvas->grab().save(dir + QStringLiteral("/groupButton.png"));
        const int edits = doc->undoStack()->count();
        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(doc->undoStack()->count(), edits + 1);
        const GanttItem *summary = doc->model().find(doc->model().find(a)->parent);
        QVERIFY(summary && summary->kind == ItemKind::Summary);
        QCOMPARE(doc->model().find(b)->parent, summary->id);
        QCOMPARE(doc->selection().items, QList<QUuid>{summary->id}); // so typing names it
        QVERIFY(!button->isVisible());
        pick({summary->id, a, b}); // already one group
        QVERIFY(!button->isVisible());
        doc->undoStack()->setClean();
    }

    // v0.73: Zoom to Fit brings everything across the canvas, as one zoom, whatever the labels
    // add to the days; Go to Today centres today without editing the chart.
    void zoomToFitAndGoToToday()
    {
        const FileFormat::LoadResult loaded =
            FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(loaded.project);
        MainWindow w(*loaded.project);
        w.resize(1400, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        auto *fit = w.findChild<QAction *>(QStringLiteral("zoomToFit"));
        auto *today = w.findChild<QAction *>(QStringLiteral("goToToday"));
        QVERIFY(fit && today && fit->isEnabled());
        const double rows = w.document()->model().rowScale;
        fit->trigger();
        const ChartModel &m = w.document()->model();
        // Its notes are too wide for this window, so it's the schedule and its labels that fit.
        QList<QUuid> schedule;
        for (const GanttItem &it : m.items)
            if (Kinds::isSchedule(it.kind))
                schedule << it.id;
        const QRectF content = ChartPicture::contentRect(m, canvas->metrics(), schedule);
        const QRectF seen = canvas->visiblePageRect();
        QVERIFY2(seen.left() <= content.left() && seen.right() >= content.right(),
                 qPrintable(QStringLiteral("%1–%2 in %3–%4").arg(content.left()).arg(content.right()).arg(seen.left()).arg(seen.right())));
        QVERIFY(content.width() > seen.width() * 0.8); // fitted, not merely small enough
        QCOMPARE(m.rowScale, rows);
        QCOMPARE(w.document()->undoStack()->count(), 1);

        canvas->zoomBy(6);
        const int edits = w.document()->undoStack()->count();
        const QDate day(2026, 12, 25);
        QVERIFY(canvas->canGoToToday(day));
        const double top = canvas->visiblePageRect().top();
        canvas->goToToday(day);
        const QRectF at = canvas->visiblePageRect();
        QVERIFY(std::abs(at.center().x() - canvas->metrics().xForDate(day)) <= 1);
        QCOMPARE(at.top(), top);
        QCOMPARE(w.document()->undoStack()->count(), edits);
        QVERIFY(!canvas->canGoToToday(QDate(2020, 1, 1)));
        w.document()->undoStack()->setClean();

        // A short plan is enlarged, but not without limit; a note that can fit is taken in, and
        // one wider than the canvas doesn't shrink the days; an empty chart has nothing to fit.
        ChartModel tiny = ChartModel::makeNew(QDate(2026, 9, 21));
        GanttItem task = GanttItem::make(ItemKind::Task, QDate(2026, 9, 22), 0);
        task.duration = 2;
        tiny.items = {task};
        MainWindow small(ChartProject::make(tiny));
        small.show();
        auto *smallCanvas = small.findChild<CanvasView *>();
        smallCanvas->zoomToFit();
        QCOMPARE(small.document()->model().zoom, 2.0);
        GanttItem note = GanttItem::make(ItemKind::TextBox, QDate(2026, 9, 22), 2);
        note.widthPoints = smallCanvas->viewport()->width() - 100;
        small.document()->apply(QStringLiteral("Add"), [&](ChartModel &c) { c.items.push_back(note); });
        smallCanvas->zoomToFit();
        const QRectF all = ChartPicture::contentRect(small.document()->model(), smallCanvas->metrics());
        QVERIFY(all.right() <= smallCanvas->visiblePageRect().right());
        QVERIFY(all.left() >= smallCanvas->visiblePageRect().left());
        QCOMPARE(small.document()->model().zoom, 2.0); // it costs the days nothing
        small.document()->apply(QStringLiteral("Widen"), [&](ChartModel &c) { c.find(note.id)->widthPoints = 5000; });
        smallCanvas->zoomToFit();
        QCOMPARE(small.document()->model().zoom, 2.0);
        small.document()->undoStack()->setClean();
        MainWindow empty;
        QVERIFY(!empty.findChild<QAction *>(QStringLiteral("zoomToFit"))->isEnabled());
    }

    // v0.72: moving from one task to another keeps the inspector where it was scrolled to.
    void inspectorKeepsItsScrollBetweenTasks()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        const GanttItem a = GanttItem::make(ItemKind::Task, monday, 0), b = GanttItem::make(ItemKind::Task, monday, 1);
        chart.items = {a, b};
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        inspector.resize(300, 300);
        inspector.show();
        QVERIFY(QTest::qWaitForWindowExposed(&inspector));
        auto bar = [&]() -> QScrollBar * {
            for (QScrollArea *area : inspector.findChildren<QScrollArea *>())
                if (area->isVisible())
                    return area->verticalScrollBar();
            return nullptr;
        };
        doc.setSelection(Selection::ofItems({a.id}));
        QTRY_VERIFY(bar() && bar()->maximum() > 120);
        QTest::qWait(20);
        bar()->setValue(120);
        doc.setSelection(Selection::ofItems({b.id}));
        QTRY_COMPARE(bar() ? bar()->value() : -1, 120);
    }

    // v0.72: a window opens at the size, and with the side columns, the last one closed had.
    void windowRemembersItsLayout()
    {
        QSettings().remove(QStringLiteral("window"));
        auto inspectorToggle = [](MainWindow &w) {
            for (QAction *a : w.findChildren<QAction *>())
                if (a->text() == QStringLiteral("Show &Inspector"))
                    return a;
            return static_cast<QAction *>(nullptr);
        };
        {
            MainWindow w;
            w.setAttribute(Qt::WA_DeleteOnClose, false);
            QVERIFY(inspectorToggle(w)->isChecked());
            w.resize(1111, 700);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            inspectorToggle(w)->trigger();
            w.close();
        }
        {
            MainWindow w;
            w.setAttribute(Qt::WA_DeleteOnClose, false);
            QVERIFY(!inspectorToggle(w)->isChecked());
            // The offscreen test display is smaller than some windows, so only the height is exact.
            w.show();
            QCOMPARE(w.height(), std::min(700, w.screen()->availableGeometry().height()));
            QVERIFY(w.findChild<Inspector *>()->isHidden());
        }
        QSettings().remove(QStringLiteral("window"));
    }

    // v0.68: "+" in the resources palette puts the keyboard in the new resource's Name field.
    void newResourceIsNamedByTyping()
    {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *palette = w.findChild<ResourcePalette *>();
        QVERIFY(palette);
        palette->addResource();
        QTRY_VERIFY(QApplication::focusWidget() && QApplication::focusWidget()->objectName() == QStringLiteral("resourceName"));
        auto *name = qobject_cast<QLineEdit *>(QApplication::focusWidget());
        QVERIFY(name);
        QCOMPARE(name->selectedText(), name->text());
        QTest::keyClicks(name, QStringLiteral("Ana"));
        QTest::keyClick(name, Qt::Key_Return);
        QCOMPARE(w.document()->model().resources.last().name, QStringLiteral("Ana"));
    }

    // v0.68: what a date field shows is what's added, typed or not yet committed; and the
    // leave and holiday rows fit the inspector rather than widening it.
    void datesAddAsShownAndRowsFit()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        chart.addResource(QStringLiteral("Ana"));
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        inspector.resize(270, 900);
        inspector.show();
        QVERIFY(QTest::qWaitForWindowExposed(&inspector));

        doc.setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto *date = inspector.findChild<QDateEdit *>(QStringLiteral("holidayDate"));
        auto *name = inspector.findChild<QLineEdit *>(QStringLiteral("holidayName"));
        QVERIFY(date && name);
        QVERIFY2(name->width() >= 100, qPrintable(QString::number(name->width())));
        date->setFocus();
        date->setSelectedSection(QDateTimeEdit::DaySection);
        QTest::keyClicks(date, QStringLiteral("5"));
        date->setSelectedSection(QDateTimeEdit::MonthSection);
        QTest::keyClicks(date, QStringLiteral("Oct"));
        date->setSelectedSection(QDateTimeEdit::YearSection);
        QTest::keyClicks(date, QStringLiteral("2026"));
        // Add is clicked without the date field losing focus first.
        inspector.findChild<QPushButton *>(QStringLiteral("addHoliday"))->click();
        QCOMPARE(doc.model().holidays.size(), 1);
        QCOMPARE(doc.model().holidays.first().date, QDate(2026, 10, 5));

        doc.setSelection(Selection::ofResource(doc.model().resources.first().id));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto *from = inspector.findChild<QDateEdit *>(QStringLiteral("leaveFrom"));
        auto *to = inspector.findChild<QDateEdit *>(QStringLiteral("leaveTo"));
        auto *add = inspector.findChild<QPushButton *>(QStringLiteral("addLeave"));
        QVERIFY(from && to && add);
        from->setFocus();
        from->setSelectedSection(QDateTimeEdit::DaySection);
        QTest::keyClicks(from, QStringLiteral("12"));
        from->setSelectedSection(QDateTimeEdit::MonthSection);
        QTest::keyClicks(from, QStringLiteral("Oct"));
        from->setSelectedSection(QDateTimeEdit::YearSection);
        QTest::keyClicks(from, QStringLiteral("2026"));
        to->setFocus();
        to->setSelectedSection(QDateTimeEdit::DaySection);
        QTest::keyClicks(to, QStringLiteral("16"));
        to->setSelectedSection(QDateTimeEdit::MonthSection);
        QTest::keyClicks(to, QStringLiteral("Oct"));
        to->setSelectedSection(QDateTimeEdit::YearSection);
        QTest::keyClicks(to, QStringLiteral("2026"));
        add->click();
        const Resource &ana = doc.model().resources.first();
        QCOMPARE(ana.leave.size(), 1);
        QCOMPARE(ana.leave.first().from, QDate(2026, 10, 12));
        QCOMPARE(ana.leave.first().to, QDate(2026, 10, 16));
        // Everything on the resource's page lies within the inspector's width.
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        add = inspector.findChild<QPushButton *>(QStringLiteral("addLeave"));
        const QRect addRect(add->mapTo(&inspector, QPoint(0, 0)), add->size());
        QVERIFY2(addRect.right() <= inspector.width(), qPrintable(QStringLiteral("%1 > %2").arg(addRect.right()).arg(inspector.width())));
        shoot(inspector, QStringLiteral("inspector-resource-leave"));
    }

    // v0.68: a working-day task's Duration row says plain "Duration", the Lock group comes
    // last above Delete, each allocated resource shows its remove control, and Check Design's
    // list is as tall as what it says.
    void inspectorLayoutFits()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        const QUuid ana = chart.addResource(QStringLiteral("Ana"));
        GanttItem task = GanttItem::make(ItemKind::Task, monday.addDays(3), 0); // Thursday
        task.duration = 5;
        task.resourceIDs = {ana};
        chart.items = {task};
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        inspector.resize(270, 1400);
        inspector.show();
        QVERIFY(QTest::qWaitForWindowExposed(&inspector));
        doc.setSelection(Selection::ofItems({task.id}));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QStringList labels;
        for (QLabel *l : inspector.findChildren<QLabel *>())
            labels << l->text();
        QVERIFY(labels.contains(QStringLiteral("Duration")));
        QVERIFY(!labels.contains(QStringLiteral("Duration (working days)")));
        auto *span = inspector.findChild<QLabel *>(QStringLiteral("workingDaySpan"));
        QVERIFY(span);
        QCOMPARE(span->text(), QStringLiteral("working days · 7 calendar days"));
        QToolButton *remove = nullptr;
        for (QToolButton *b : inspector.findChildren<QToolButton *>())
            if (b->toolTip() == QStringLiteral("Remove Ana from this task"))
                remove = b;
        QVERIFY(remove && remove->isVisible());
        const QRect removeRect(remove->mapTo(&inspector, QPoint(0, 0)), remove->size());
        QVERIFY(removeRect.right() <= inspector.width());
        // Lock sits below the Resources group, just above Delete.
        QCheckBox *locked = nullptr;
        for (QCheckBox *c : inspector.findChildren<QCheckBox *>())
            if (c->text() == QStringLiteral("Locked"))
                locked = c;
        QPushButton *del = nullptr;
        for (QPushButton *b : inspector.findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("Delete"))
                del = b;
        QVERIFY(locked && del);
        const int lockY = locked->mapTo(&inspector, QPoint(0, 0)).y();
        QVERIFY(lockY > remove->mapTo(&inspector, QPoint(0, 0)).y());
        QVERIFY(lockY < del->mapTo(&inspector, QPoint(0, 0)).y());
        shoot(inspector, QStringLiteral("inspector-working-day-task"));

        doc.setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        inspector.findChild<QPushButton *>(QStringLiteral("checkDesign"))->click();
        auto *findings = inspector.findChild<QListWidget *>(QStringLiteral("designFindings"));
        QVERIFY(findings);
        QCOMPARE(findings->count(), 1);
        QCOMPARE(findings->item(0)->text(), QStringLiteral("Nothing to tidy."));
        QVERIFY2(findings->height() <= 3 * findings->fontMetrics().lineSpacing(), qPrintable(QString::number(findings->height())));
    }
    // A window closed with its changes discarded used to crash: its document's undo stack
    // announced the lost changes to a window already halfway through its own destructor.
    void closingWithUnsavedChangesIsSafe()
    {
        auto *w = new MainWindow;
        QVERIFY(w->document()->apply(QStringLiteral("Add Task"), [](ChartModel &m) {
            m.items.push_back(GanttItem::make(ItemKind::Task, m.projectStart, int(m.items.size())));
        }));
        QVERIFY(w->document()->isModified());
        delete w;
    }

    // The Mac preview's timeline.
    void timelinePacksLikeTheMac()
    {
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
        auto add = [&](ItemKind kind, const QString &name, int start, int duration, bool flagged) {
            GanttItem it = GanttItem::make(kind, m.projectStart.addDays(start), m.items.size());
            it.name = name;
            it.duration = duration;
            it.showsOnTimeline = flagged;
            m.items.push_back(it);
            return it.id;
        };
        const QUuid kickoff = add(ItemKind::Milestone, QStringLiteral("Kickoff"), 0, 0, true);
        const QUuid discovery = add(ItemKind::Task, QStringLiteral("Discovery"), 0, 7, true);
        const QUuid design = add(ItemKind::Task, QStringLiteral("Design"), 7, 2, true);
        const QUuid review = add(ItemKind::Task, QStringLiteral("Review"), 9, 5, true);
        const QUuid build = add(ItemKind::Task, QStringLiteral("Build"), 14, 10, true);
        const QUuid docs = add(ItemKind::Task, QStringLiteral("Docs"), 9, 6, false);
        add(ItemKind::Milestone, QStringLiteral("Launch"), 24, 0, true);
        m.showsTimeline = true;

        const ChartMetrics cm = ChartMetrics::forModel(m);
        const Timeline::Layout layout(m, cm.origin, cm.dayWidth);
        QCOMPARE(layout.bars.size(), 4);
        QCOMPARE(layout.milestones.size(), 2);
        auto bar = [&](const QUuid &id) {
            return *std::find_if(layout.bars.begin(), layout.bars.end(), [&](const auto &b) { return b.id == id; });
        };
        // First fit, as on the Mac: Discovery's label fits inside, so the top lane is free
        // from day 7; Design's doesn't, so its label sits beside it in the second lane;
        // Review, clear of Discovery, takes the top lane, and Build lands after Design.
        // (The Mac preview's comment says Discovery and Build share the top lane, but its
        // own packing, which this is, doesn't put them there.)
        QVERIFY(bar(discovery).labelInside);
        QVERIFY(!bar(design).labelInside);
        QCOMPARE(bar(review).rect.top(), bar(discovery).rect.top());
        QVERIFY(bar(design).rect.top() > bar(discovery).rect.top());
        QCOMPARE(bar(build).rect.top(), bar(design).rect.top());
        QCOMPARE(layout.milestones[0].center.y(), layout.milestones[1].center.y());
        QVERIFY(std::none_of(layout.bars.begin(), layout.bars.end(), [&](const auto &b) { return b.id == docs; }));
        QCOMPARE(layout.itemAt(layout.milestones[0].center), kickoff);
        QCOMPARE(bar(discovery).dates, QLocale().toString(m.projectStart, QStringLiteral("d MMM")) + QStringLiteral(" – ")
                                           + QLocale().toString(m.projectStart.addDays(6), QStringLiteral("d MMM")));
        // The band pushes the header and rows down the page by exactly its height.
        QCOMPARE(cm.timelineHeight, layout.height());
        QCOMPARE(cm.yForRow(0), layout.height() + ChartMetrics::kHeaderHeight);
    }


    // The navigator maps the whole page, boxes the part on screen, and moves the canvas.
    // A drag on the canvas lands where the smart guides pull it: zoomed out to 3 points a
    // day, a task dragged 19 days' worth lands on day 20, lined up with the task below, both
    // in the live preview and once dropped.
    void dragSnapsToSmartGuides()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        chart.zoom = 3.0 / ChartMetrics::kBaseDayWidth;
        GanttItem a = GanttItem::make(ItemKind::Task, monday, 1), b = GanttItem::make(ItemKind::Task, monday.addDays(20), 5);
        a.duration = b.duration = 10;
        chart.items = {a, b};
        Document doc(ChartProject::make(chart));
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();
        QCOMPARE(canvas.metrics().dayWidth, 3.0);

        const QPointF origin = canvas.visiblePageRect().topLeft();
        const QPointF press = Geometry::frame(*doc.model().find(a.id), canvas.metrics()).center() - origin;
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        send(QEvent::MouseButtonPress, press, Qt::LeftButton);
        send(QEvent::MouseMove, press + QPointF(30, 0), Qt::LeftButton);
        send(QEvent::MouseMove, press + QPointF(57, 0), Qt::LeftButton);
        QCOMPARE(monday.daysTo(canvas.displayedModel().find(a.id)->start), 20);
        send(QEvent::MouseButtonRelease, press + QPointF(57, 0), Qt::NoButton);
        QCOMPARE(monday.daysTo(doc.model().find(a.id)->start), 20);
        QCOMPARE(doc.model().find(a.id)->row, 1);
    }

    // A box: added behind everything with its defaults, never edited in place, resized in
    // whole days and rows (the top edge moving its row and height together), its inspector's
    // gradient switch seeding a second colour, and drawn with the outline at full strength
    // whatever its opacity.
    void boxesOnTheCanvasAndInspector()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 1);
        chart.items = {task};
        Document doc(ChartProject::make(chart));
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();

        canvas.insertKind(ItemKind::Box);
        const GanttItem added = doc.model().items.first();
        QCOMPARE(added.kind, ItemKind::Box);
        QCOMPARE(added.name, QStringLiteral("Box"));
        QCOMPARE(added.duration, 5);
        QCOMPARE(added.heightRows, 2.0);
        QCOMPARE(added.lineWeight, 1.0);
        QCOMPARE(doc.model().items.last().id, task.id);
        canvas.editSelectedLabel();
        QVERIFY(!canvas.findChild<QPlainTextEdit *>());

        // Drag the top edge up a row and a bit: one row higher, one row taller, bottom kept.
        const ChartMetrics cm = canvas.metrics();
        const QPointF origin = canvas.visiblePageRect().topLeft();
        const QRectF f = Geometry::frame(added, cm);
        const QPointF press = QPointF(f.center().x(), f.top()) - origin;
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        send(QEvent::MouseMove, press, Qt::NoButton);
        send(QEvent::MouseButtonPress, press, Qt::LeftButton);
        send(QEvent::MouseMove, press + QPointF(0, -cm.rowHeight * 1.2), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, press + QPointF(0, -cm.rowHeight * 1.2), Qt::NoButton);
        const GanttItem &resized = *doc.model().find(added.id);
        QCOMPARE(resized.row, added.row - 1);
        QCOMPARE(resized.heightRows, 3.0);
        QCOMPARE(resized.start, added.start);
        QCOMPARE(resized.duration, 5);

        Inspector inspector(&doc);
        doc.setSelection(Selection::ofItems({added.id}));
        QCoreApplication::processEvents();
        QCheckBox *gradient = nullptr;
        for (QCheckBox *c : inspector.findChildren<QCheckBox *>())
            if (c->text().contains(QStringLiteral("second colour")))
                gradient = c;
        QVERIFY(gradient);
        gradient->setChecked(true);
        QCoreApplication::processEvents();
        const GanttItem &shaded = *doc.model().find(added.id);
        QVERIFY(shaded.gradient);
        QCOMPARE(shaded.gradient->angle, 90.0);
        // Classic's box colour is pale, so the second colour is a quarter darker.
        QVERIFY(Themes::matchesRgb(shaded.gradient->color, GanttItem::seededGradientColor(shaded.color), 0.001));
        QVERIFY(shaded.gradient->color.redF() < shaded.color.redF());
        shoot(inspector, QStringLiteral("inspector-box"));
        if (auto *tabs = inspector.findChild<QTabBar *>())
            for (int i = 0; i < tabs->count(); ++i) {
                tabs->setCurrentIndex(i);
                shoot(inspector, QStringLiteral("inspector-box-%1").arg(tabs->tabText(i).toLower()));
            }

        // Drawn: white at the top blending to black at the bottom, and at no opacity only the
        // outline remains.
        ChartModel m = doc.model();
        GanttItem *box = m.find(added.id);
        box->themeColor = ThemeColor::custom();
        box->color = Qt::white;
        box->gradient = BoxGradient{QColor(Qt::black), 90};
        box->lineWeight = 4;
        const ChartMetrics mm = ChartMetrics::forModel(m);
        const QRectF bf = Geometry::frame(*box, mm);
        QImage img(mm.size().toSize(), QImage::Format_ARGB32_Premultiplied);
        auto render = [&] {
            img.fill(Qt::white);
            QPainter p(&img);
            ChartRenderer::paintItem(p, m, *box, mm);
        };
        render();
        const QPoint top(int(bf.center().x()), int(bf.top() + 6)), bottom(int(bf.center().x()), int(bf.bottom() - 6));
        QVERIFY(qGray(img.pixel(top)) > 200);
        QVERIFY(qGray(img.pixel(bottom)) < 60);
        box->opacity = 0;
        render();
        QCOMPARE(img.pixel(bf.center().toPoint()), QColor(Qt::white).rgb());
        QVERIFY(qGray(img.pixel(QPoint(int(bf.center().x()), int(bf.top())))) < 200);
    }

    void navigatorFollowsAndDrivesTheCanvas()
    {
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        QWidget window;
        auto *canvas = new CanvasView(&doc, &window);
        auto *nav = new Navigator(&doc, canvas, &window);
        nav->setGeometry(0, 0, 1000, Navigator::kHeight);
        canvas->setGeometry(0, Navigator::kHeight, 1000, 600);
        window.resize(1000, 700);
        window.show();
        QCoreApplication::processEvents();

        const QRectF before = canvas->visiblePageRect();
        canvas->scrollToPage(QPointF(2000, 500));
        QCoreApplication::processEvents();
        QCOMPARE(canvas->visiblePageRect().topLeft(), QPointF(2000, 500));
        QVERIFY(canvas->visiblePageRect() != before);

        const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
        if (!dir.isEmpty())
            QVERIFY(nav->grab().save(dir + QStringLiteral("/navigator.png")));
    }

    // Dragging the navigator box's right edge zooms horizontally, the day at the canvas's left
    // edge staying put (v0.64). The Mac's navigatorZoom pins the same arithmetic.
    void navigatorEdgeZooms()
    {
        QCOMPARE(Navigator::zoomFor(1.0, 100, 50, 0.01, 8), 2.0);
        QCOMPARE(Navigator::zoomFor(1.0, 100, 1000, 0.5, 8), 0.5);
        QCOMPARE(Navigator::zoomFor(4.0, 100, 10, 0.01, 8), 8.0);

        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        QWidget window;
        auto *canvas = new CanvasView(&doc, &window);
        auto *nav = new Navigator(&doc, canvas, &window);
        nav->setGeometry(0, 0, 1000, Navigator::kHeight);
        canvas->setGeometry(0, Navigator::kHeight, 1000, 600);
        window.resize(1000, 700);
        window.show();
        QCoreApplication::processEvents();
        canvas->scrollToPage(QPointF(2000, 300));
        QCoreApplication::processEvents();

        const double zoom = doc.model().zoom;
        const double leftDay = canvas->metrics().columnAt(canvas->visiblePageRect().left());
        // The box's right edge, on the strip.
        const ChartMetrics cm = canvas->metrics();
        const double area = 1000 - 2 * 8; // the strip's inset area (kInset is 8)
        const QRectF visible = canvas->visiblePageRect();
        const double scale = area / cm.width();
        const double yScale = (Navigator::kHeight - 16 - 6) / cm.height(); // the strip's scale band is 16 high
        const QPointF right(8 + visible.right() * scale, 16 + visible.center().y() * yScale);
        const double boxWidth = visible.width() * scale;
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, nav->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(nav, &e);
        };
        send(QEvent::MouseButtonPress, right, Qt::LeftButton);
        send(QEvent::MouseMove, right - QPointF(boxWidth / 2, 0), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, right - QPointF(boxWidth / 2, 0), Qt::NoButton);
        QCOMPARE(doc.model().zoom, Navigator::zoomFor(zoom, boxWidth, boxWidth / 2, ChartMetrics::kMinZoom, ChartMetrics::kMaxZoom));
        QVERIFY(std::abs(canvas->metrics().columnAt(canvas->visiblePageRect().left()) - leftDay) < 0.5);
    }

    // What a copy offers other applications: LibreOffice's own drawing format wrapping the
    // SVG (the one Impress will paste from outside), the SVG itself, and a bitmap of bounded
    // size, but no PDF, which Impress would take first and then insert at zero size. On a Mac
    // it's the PDF that everything pastes, LibreOffice included, so that comes first there.
    void clipboardOffersWhatLibreOfficeCanPaste()
    {
#ifdef Q_OS_MACOS
        auto sample = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(sample.project);
        std::unique_ptr<QMimeData> copied(ClipboardExport::chartMimeData(sample.project->activeChart()));
        QCOMPARE(copied->formats().first(), QStringLiteral("application/pdf"));
        QVERIFY(copied->data(QStringLiteral("application/pdf")).startsWith("%PDF-"));
        QVERIFY(copied->data(QStringLiteral("image/svg+xml")).startsWith("<?xml"));
        QVERIFY(copied->hasImage());
        QVERIFY(!copied->hasFormat(QString::fromLatin1(ClipboardExport::kLibreOfficeDrawingMime)));
        return;
#endif
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        std::unique_ptr<QMimeData> mime(ClipboardExport::chartMimeData(r.project->activeChart()));
        QVERIFY(!mime->hasFormat(QStringLiteral("application/pdf")));
        const QByteArray svg = mime->data(QStringLiteral("image/svg+xml"));
        QVERIFY(svg.startsWith("<?xml"));
        const QImage image = qvariant_cast<QImage>(mime->imageData());
        QVERIFY(std::max(image.width(), image.height()) <= ClipboardExport::kMaxBitmapSide);

        const QByteArray drawing = mime->data(QString::fromLatin1(ClipboardExport::kLibreOfficeDrawingMime));
        QDomDocument doc;
        QVERIFY(doc.setContent(drawing, QDomDocument::ParseOption::UseNamespaceProcessing));
        const QDomElement frame = doc.elementsByTagNameNS(QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:drawing:1.0"),
                                                          QStringLiteral("frame")).at(0).toElement();
        const QString svgNS = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0");
        const double width = frame.attributeNS(svgNS, QStringLiteral("width")).chopped(2).toDouble();
        const double height = frame.attributeNS(svgNS, QStringLiteral("height")).chopped(2).toDouble();
        // The sample is taller than it is wide, so it's the height that meets the slide.
        QVERIFY(width > 0 && width < ClipboardExport::kPasteMaxWidthCm);
        QCOMPARE(height, ClipboardExport::kPasteMaxHeightCm);
        const QByteArray embedded = QByteArray::fromBase64(frame.firstChildElement().text().toLatin1());
        QCOMPARE(embedded, svg);

        // A small chart keeps its own size.
        const QByteArray tiny = ClipboardExport::libreOfficeDrawing("<svg/>", QSizeF(96, 48));
        QVERIFY(tiny.contains("svg:width=\"2.540cm\" svg:height=\"1.270cm\""));
    }

    // Puts a chart on the system clipboard and keeps it there, for checking by hand (or by
    // script) what another application gets when it pastes. GANTLETT_CLIPBOARD_HOLD=seconds,
    // and GANTLETT_CLIPBOARD_FILE to copy a chart other than the sample.
    void clipboardHold()
    {
        const int seconds = qEnvironmentVariableIntValue("GANTLETT_CLIPBOARD_HOLD");
        if (seconds <= 0)
            QSKIP("Set GANTLETT_CLIPBOARD_HOLD=seconds to hold a chart on the clipboard.");
        const QString file = qEnvironmentVariable("GANTLETT_CLIPBOARD_FILE",
                                                  QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        auto r = FileFormat::load(file);
        QVERIFY(r.project);
        QMimeData *mime = ClipboardExport::chartMimeData(r.project->activeChart());
        // GANTLETT_CLIPBOARD_ONLY=format,format offers just those (image/png meaning the image).
        if (const QString only = qEnvironmentVariable("GANTLETT_CLIPBOARD_ONLY"); !only.isEmpty()) {
            auto *kept = new QMimeData;
            for (const QString &format : only.split(QLatin1Char(',')))
                if (format == QLatin1String("image/png"))
                    kept->setImageData(mime->imageData());
                else // a format with parameters takes the data of the plain one
                    kept->setData(format, mime->data(format.section(QLatin1Char(';'), 0, 0)));
            delete mime;
            mime = kept;
        }
        for (const QString &format : mime->formats())
            qInfo().noquote() << "offering" << format << mime->data(format).size() << "bytes";
        const QImage image = qvariant_cast<QImage>(mime->imageData());
        qInfo().noquote() << "image" << image.width() << "x" << image.height();
        // GANTLETT_CLIPBOARD_DUMP=dir also writes each format to a file there.
        if (const QString dir = qEnvironmentVariable("GANTLETT_CLIPBOARD_DUMP"); !dir.isEmpty()) {
            for (const QString &format : mime->formats()) {
                QFile f(dir + QLatin1Char('/') + QString(format).replace(QLatin1Char('/'), QLatin1Char('_')));
                if (f.open(QIODevice::WriteOnly))
                    f.write(mime->data(format));
            }
            image.save(dir + QStringLiteral("/image_png"));
        }
        // GANTLETT_CLIPBOARD_RAW=format|path offers a file's bytes instead, for comparing producers.
        if (const QString raw = qEnvironmentVariable("GANTLETT_CLIPBOARD_RAW"); !raw.isEmpty()) {
            QFile f(raw.section(QLatin1Char('|'), 1));
            QVERIFY(f.open(QIODevice::ReadOnly));
            delete mime;
            mime = new QMimeData;
            mime->setData(raw.section(QLatin1Char('|'), 0, 0), f.readAll());
        }
        QGuiApplication::clipboard()->setMimeData(mime);
        qInfo().noquote() << "holding";
        QTest::qWait(seconds * 1000);
    }

    // Nothing goes to Anthropic until the person allows it: declined, the message stays in the
    // composer and the CLI (a stand-in that only records being run) never starts; allowed, it's
    // remembered; and Preferences withdraws it.
    void assistantAsksBeforeSendingToAnthropic()
    {
        QTemporaryDir dir;
        const QString ran = dir.filePath(QStringLiteral("ran"));
#ifdef Q_OS_WIN
        const QString cli = dir.filePath(QStringLiteral("claude.exe"));
        QVERIFY(QFile::copy(QStringLiteral(GANTLETT_STAND_IN_CLI), cli));
#else
        const QString cli = dir.filePath(QStringLiteral("claude"));
        QFile script(cli);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho run >> '" + ran.toUtf8() + "'\nexit 1\n");
        script.close();
        QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
#endif

        QSettings settings;
        const QStringList keys{QStringLiteral("ai/anthropicConsent"), QStringLiteral("ai/backendKind"), QStringLiteral("ai/cliPathOverride")};
        QVariantList saved;
        for (const QString &key : keys)
            saved << settings.value(key);
        const auto restore = qScopeGuard([&] {
            for (int i = 0; i < keys.size(); ++i)
                saved[i].isValid() ? settings.setValue(keys[i], saved[i]) : settings.remove(keys[i]);
        });
        settings.remove(keys[0]);
        AI::Settings::setBackendKind(AI::Settings::BackendKind::ClaudeCli);
        AI::Settings::setCliPathOverride(cli);
        // Or the turn below would go to the person's real CLI.
        QCOMPARE(AI::Settings::locateCli(AI::Settings::cliPathOverride()), cli);
        QVERIFY(!AI::Settings::consentGiven());

        Document doc(ChartProject::make(ChartModel::makeNew()));
        ChatPane pane(&doc);
        auto *composer = pane.findChild<QPlainTextEdit *>();
        AI::Conversation *conversation = pane.conversation();
        int asked = 0;
        const auto sendAnswering = [&](const QString &button) {
            QTimer::singleShot(0, &pane, [&asked, button] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!box)
                    return;
                ++asked;
                QCOMPARE(box->text(), QStringLiteral("Send this chart to Anthropic?"));
                QCOMPARE(box->defaultButton()->text(), QStringLiteral("Don't Allow"));
                for (QAbstractButton *b : box->buttons())
                    if (b->text() == button)
                        return b->click();
                box->reject();
            });
            QTest::keyClick(composer, Qt::Key_Return);
            QCoreApplication::processEvents(); // the timer, when nothing was asked
        };

        composer->setPlainText(QStringLiteral("Add a task"));
        sendAnswering(QStringLiteral("Don't Allow"));
        QCOMPARE(asked, 1);
        QCOMPARE(composer->toPlainText(), QStringLiteral("Add a task"));
        QVERIFY(conversation->turns().isEmpty() && !conversation->isSending() && !AI::Settings::consentGiven());
        QVERIFY(!QFile::exists(ran));

        sendAnswering(QStringLiteral("Allow"));
        QCOMPARE(asked, 2);
        QVERIFY(composer->toPlainText().isEmpty() && AI::Settings::consentGiven());
        QTRY_VERIFY(!conversation->isSending());
        QVERIFY(QFile::exists(ran));

        // Remembered, so the next message just goes.
        const int turns = conversation->turns().size();
        composer->setPlainText(QStringLiteral("Add another"));
        sendAnswering(QStringLiteral("Don't Allow"));
        QCOMPARE(asked, 2);
        QTRY_VERIFY(!conversation->isSending());
        QVERIFY(conversation->turns().size() > turns);

        PreferencesDialog preferences;
        QCheckBox *consent = nullptr;
        for (QCheckBox *box : preferences.findChildren<QCheckBox *>())
            if (box->text() == QStringLiteral("Allow sending charts to Anthropic"))
                consent = box;
        QVERIFY(consent && consent->isChecked());
        consent->click();
        QVERIFY(!AI::Settings::consentGiven());
        composer->setPlainText(QStringLiteral("And another"));
        sendAnswering(QStringLiteral("Don't Allow"));
        QCOMPARE(asked, 3);
        QCOMPARE(composer->toPlainText(), QStringLiteral("And another"));
    }

    // A real turn through the Claude Code CLI, when asked for with GANTLETT_LIVE_AI=1: the
    // reply has to arrive, parse, apply, and land as one undo step.
    void liveAssistantTurn()
    {
        if (qEnvironmentVariable("GANTLETT_LIVE_AI") != QLatin1String("1"))
            QSKIP("Set GANTLETT_LIVE_AI=1 to run a live assistant turn.");
        AI::Settings::setBackendKind(AI::Settings::BackendKind::ClaudeCli);
        Document doc(ChartProject::make(ChartModel::makeNew()));
        AI::Conversation conversation(&doc, doc.project().activeSheetID);
        QSignalSpy spy(&conversation, &AI::Conversation::changed);
        conversation.send(QStringLiteral("Add a two week Design task starting next Monday, then a one week Review task "
                                         "after it, linked finish to start, and a Launch milestone at the end."));
        QVERIFY(conversation.isSending());
        QTRY_VERIFY_WITH_TIMEOUT(!conversation.isSending(), 150000);
        for (const AI::Turn &t : conversation.turns())
            qInfo().noquote() << int(t.role) << t.text << t.problems;
        const ChartModel &m = doc.model();
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("AI Edit"));
        QCOMPARE(m.items.size(), 3);
        QCOMPARE(m.dependencies.size(), 2);
        for (const GanttItem &it : m.items)
            qInfo().noquote() << Kinds::key(it.kind) << it.name << it.start.toString(Qt::ISODate) << it.duration;
    }

    // A live turn that writes to a tab other than its own: the retrofit plan summarised onto a
    // new tab, in one undo step, with the conversation's own tab still in front.
    void liveAssistantSummarisesIntoNewTab()
    {
        if (qEnvironmentVariable("GANTLETT_LIVE_AI") != QLatin1String("1"))
            QSKIP("Set GANTLETT_LIVE_AI=1 to run a live assistant turn.");
        AI::Settings::setBackendKind(AI::Settings::BackendKind::ClaudeCli);
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        const QUuid front = doc.project().activeSheetID;
        const int tabsBefore = doc.project().sheets.size();
        const ChartModel original = doc.model();
        AI::Conversation conversation(&doc, front);
        conversation.send(QStringLiteral("Summarise this plan onto a new tab called Overview: one bar per phase, "
                                         "linked in order, plus the key milestones. Don't change this tab."));
        QTRY_VERIFY_WITH_TIMEOUT(!conversation.isSending(), 330000);
        for (const AI::Turn &t : conversation.turns())
            qInfo().noquote() << int(t.role) << t.text << t.problems;
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.project().sheets.size(), tabsBefore + 1);
        QCOMPARE(doc.project().activeSheetID, front);
        QCOMPARE(doc.model().items.size(), original.items.size());
        const ChartSheet *overview = nullptr;
        for (const ChartSheet &s : doc.project().sheets)
            if (s.name == QStringLiteral("Overview"))
                overview = &s;
        QVERIFY(overview);
        QVERIFY(overview->chart.items.size() >= 3);
        for (const GanttItem &it : overview->chart.items)
            qInfo().noquote() << Kinds::key(it.kind) << it.name << it.start.toString(Qt::ISODate) << it.duration;
        doc.undoStack()->undo();
        QCOMPARE(doc.project().sheets.size(), tabsBefore);
    }

    // Asked to plan something it has no files for, the CLI answers as the chart assistant: a
    // drafted plan with its assumptions, not a coding agent's request for the source, and the
    // chat shows its words without the JSON they came with.
    void liveAssistantDraftsWithoutFiles()
    {
        if (qEnvironmentVariable("GANTLETT_LIVE_AI") != QLatin1String("1"))
            QSKIP("Set GANTLETT_LIVE_AI=1 to run a live assistant turn.");
        AI::Settings::setBackendKind(AI::Settings::BackendKind::ClaudeCli);
        Document doc(ChartProject::make(ChartModel::makeNew()));
        AI::Conversation conversation(&doc, doc.project().activeSheetID);
        conversation.send(QStringLiteral("plan a windows port of gantlett"));
        QTRY_VERIFY_WITH_TIMEOUT(!conversation.isSending(), 330000);
        for (const AI::Turn &t : conversation.turns())
            qInfo().noquote() << int(t.role) << t.text << t.problems;
        const AI::Turn &reply = conversation.turns().last();
        QCOMPARE(int(reply.role), int(AI::Turn::Role::Assistant));
        QVERIFY(!reply.text.contains(QStringLiteral("```")));
        QVERIFY(!reply.text.contains(QStringLiteral("\"operations\"")));
        QVERIFY(doc.model().items.size() >= 3);
        for (const GanttItem &it : doc.model().items)
            qInfo().noquote() << Kinds::key(it.kind) << it.name << it.start.toString(Qt::ISODate) << it.duration;
    }

    // A live turn against an attached codebase (this port's own source): the CLI reads it,
    // reports what it's reading, and plans in terms of the real files. What it's asked for
    // has to be something the port doesn't do, or it rightly answers that there's nothing to
    // plan; a DXF export is unlikely ever to be built.
    void liveAssistantPlansAgainstCodebase()
    {
        if (qEnvironmentVariable("GANTLETT_LIVE_AI") != QLatin1String("1"))
            QSKIP("Set GANTLETT_LIVE_AI=1 to run a live assistant turn.");
        AI::Settings::setBackendKind(AI::Settings::BackendKind::ClaudeCli);
        Document doc(ChartProject::make(ChartModel::makeNew()));
        AI::Conversation conversation(&doc, doc.project().activeSheetID);
        conversation.setCodebase(QStringLiteral(GANTLETT_SAMPLES_DIR "/../linux_qt"));
        QStringList steps;
        connect(&conversation, &AI::Conversation::changed, this, [&] {
            if (!conversation.progress().isEmpty() && !steps.contains(conversation.progress()))
                steps << conversation.progress();
        });
        conversation.send(QStringLiteral("Plan adding AutoCAD DXF to the formats File > Export can save the chart as."));
        QTRY_VERIFY_WITH_TIMEOUT(!conversation.isSending(), 1900000);
        for (const AI::Turn &t : conversation.turns())
            qInfo().noquote() << int(t.role) << t.text << t.problems;
        qInfo().noquote() << "steps:" << steps.join(QStringLiteral(" | "));
        QVERIFY(!steps.isEmpty());
        const ChartModel &m = doc.model();
        QVERIFY(m.items.size() >= 3);
        QString notes;
        for (const GanttItem &it : m.items) {
            qInfo().noquote() << Kinds::key(it.kind) << it.name << it.start.toString(Qt::ISODate) << it.duration << "|" << it.notes.left(160);
            notes += it.notes;
        }
        QVERIFY2(notes.contains(QStringLiteral("ChartPicture")) || notes.contains(QStringLiteral("ChartRenderer"))
                     || notes.contains(QStringLiteral("MainWindow")), "notes name the real code");
    }

    // The API backend's request, sent for real with a fake key: Anthropic's own "invalid
    // key" answer proves the request is well formed and its error reaches the person.
    void liveApiRejectsAFakeKey()
    {
        if (qEnvironmentVariable("GANTLETT_LIVE_AI") != QLatin1String("1"))
            QSKIP("Set GANTLETT_LIVE_AI=1 to call the Anthropic API.");
        AI::AnthropicBackend backend(QStringLiteral("sk-ant-api03-not-a-real-key"), AI::Settings::modelID());
        QSignalSpy failed(&backend, &AI::Backend::failed);
        QSignalSpy finished(&backend, &AI::Backend::finished);
        const ChartModel m = ChartModel::makeNew();
        backend.send(AI::TurnRequest{PromptBuilder::systemPrompt(), {}, QStringLiteral("Add a task"),
                                     AI::ChartSnapshot::encode(m).json, {}, AI::Settings::modelID()});
        QTRY_VERIFY_WITH_TIMEOUT(failed.count() + finished.count() > 0, 60000);
        QCOMPARE(finished.count(), 0);
        const QString message = failed.first().first().toString();
        qInfo().noquote() << message;
        QVERIFY(message.contains(QStringLiteral("key"), Qt::CaseInsensitive)); // e.g. "API key is invalid."
    }

    // Every control the inspector builds belongs to its page. One that never joins a page
    // has no parent, so nothing frees it (a milestone's planned Finish label once leaked).
    void inspectorWidgetsAllHaveParents()
    {
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        Inspector inspector(&doc);
        const QWidgetList existing = QApplication::topLevelWidgets();
        const QSet<QWidget *> before(existing.cbegin(), existing.cend());
        QSet<ItemKind> seen;
        for (const GanttItem &it : doc.model().items)
            if (!seen.contains(it.kind)) {
                seen.insert(it.kind);
                doc.setSelection(Selection::ofItems({it.id}));
            }
        QVERIFY(seen.contains(ItemKind::Milestone));
        doc.setSelection(Selection::ofDependency(doc.model().dependencies.first().id));
        doc.setSelection(Selection::ofResource(doc.model().resources.first().id));
        doc.setSelection(Selection::ofBackground());
        for (QWidget *w : QApplication::topLevelWidgets())
            QVERIFY2(before.contains(w) || w->parentWidget(), qPrintable(QStringLiteral("stray %1").arg(QString::fromLatin1(w->metaObject()->className()))));
    }

    // The chart inspector leads with the plan's Summary, kept live as the chart changes.
    // Check Design in the chart inspector (v0.64): two bars overlapping in a row are one
    // finding, clicking it selects both, and a change marks the check out of date.
    void designCheckInTheChartInspector()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        GanttItem a = GanttItem::make(ItemKind::Task, monday, 0), b = GanttItem::make(ItemKind::Task, monday.addDays(2), 0);
        a.name = QStringLiteral("A");
        b.name = QStringLiteral("B");
        a.duration = b.duration = 5;
        chart.items = {a, b};
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        doc.setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto *check = inspector.findChild<QPushButton *>(QStringLiteral("checkDesign"));
        QVERIFY(check);
        check->click();
        auto *findings = inspector.findChild<QListWidget *>(QStringLiteral("designFindings"));
        QVERIFY(findings);
        const auto review = DesignReview::review(doc.model());
        QCOMPARE(findings->count(), int(review.findings.size()));
        int overlap = -1;
        for (int i = 0; i < review.findings.size(); ++i)
            if (review.findings[i].kind == DesignReview::Kind::OverlappingBars)
                overlap = i;
        QVERIFY(overlap >= 0);
        QCOMPARE(findings->item(overlap)->text(), review.findings[overlap].detail);
        emit findings->itemClicked(findings->item(overlap));
        QCOMPARE(QSet<QUuid>(doc.selection().items.cbegin(), doc.selection().items.cend()), (QSet<QUuid>{a.id, b.id}));

        doc.setSelection(Selection::ofBackground());
        doc.apply(QStringLiteral("Move"), [&](ChartModel &m) { m.find(b.id)->row = 2; });
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto *stale = inspector.findChild<QLabel *>(QStringLiteral("designStale"));
        QVERIFY(stale && !stale->isHidden());
        check = inspector.findChild<QPushButton *>(QStringLiteral("checkDesign"));
        QCOMPARE(check->text(), QStringLiteral("Check Again"));
    }

    // The Schedule tab's Deadline group, the chart's Summary line, and a drag past a deadline
    // (docs/spec/deadlines.md).
    void deadlineInTheInspectorAndADrag()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 1), launch = GanttItem::make(ItemKind::Milestone, monday.addDays(9), 2);
        task.name = QStringLiteral("Build");
        task.duration = 5;
        task.isLocked = true;
        launch.name = QStringLiteral("Launch");
        chart.items = {task, launch};
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        auto settle = [] {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        };
        auto text = [&](const char *name) {
            auto *label = inspector.findChild<QLabel *>(QString::fromUtf8(name));
            return label ? label->text() : QStringLiteral("<missing>");
        };
        doc.setSelection(Selection::ofBackground());
        settle();
        QCOMPARE(text("summaryDeadlines"), QStringLiteral("<missing>"));

        // On, it starts at the item's last day, so met; one undo step, and a lock doesn't stop it.
        doc.setSelection(Selection::ofItems({task.id}));
        settle();
        auto *has = inspector.findChild<QCheckBox *>(QStringLiteral("hasDeadline"));
        QVERIFY(has && has->isEnabled() && !has->isChecked());
        has->click();
        settle();
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Set Deadline"));
        QCOMPARE(doc.model().find(task.id)->deadline, std::optional(monday.addDays(4)));
        QCOMPARE(text("deadlineStatus"), QStringLiteral("On the day"));
        inspector.findChild<QDateEdit *>(QStringLiteral("deadlineDate"))->setDate(monday.addDays(1));
        settle();
        QCOMPARE(text("deadlineStatus"), QStringLiteral("Missed by 3 days"));
        shoot(inspector, QStringLiteral("inspector-deadline"));

        doc.apply(QStringLiteral("Set Deadline"), [&](ChartModel &m) { Deadlines::set(m, launch.id, monday.addDays(20)); });
        doc.setSelection(Selection::ofBackground());
        settle();
        QVERIFY(text("summaryDeadlines").contains(QStringLiteral("2, 1 missed")));
        shoot(inspector, QStringLiteral("inspector-deadlines-summary"));
        emit inspector.findChild<QLabel *>(QStringLiteral("summaryDeadlines"))->linkActivated(QStringLiteral("missed"));
        settle();
        QCOMPARE(doc.selection().items, QList<QUuid>{task.id});

        has = inspector.findChild<QCheckBox *>(QStringLiteral("hasDeadline"));
        QVERIFY(has && has->isChecked());
        has->click();
        settle();
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Remove Deadline"));
        QVERIFY(!doc.model().find(task.id)->deadline);
        doc.setSelection(Selection::ofBackground());
        settle();
        QCOMPARE(text("summaryDeadlines"), QStringLiteral("1, all met"));

        // Dragged and stretched past it, the marker stays put and turns, before the release.
        doc.apply(QStringLiteral("Set Deadline"), [&](ChartModel &m) {
            m.find(task.id)->isLocked = false;
            Deadlines::set(m, task.id, monday.addDays(6));
        });
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();
        doc.setSelection(Selection::ofItems({task.id}));
        auto mark = [&](const ChartModel &m) { return DeadlineMark::marks(m, ChartMetrics::forModel(m)).value(0); };
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        const DeadlineMark before = mark(doc.model());
        QVERIFY(!before.isMissed);
        for (const bool resizing : {false, true}) {
            const QRectF bar = Geometry::frame(*doc.model().find(task.id), canvas.metrics()).translated(-canvas.visiblePageRect().topLeft());
            const QPointF press = resizing ? QPointF(bar.right() - 1, bar.center().y()) : bar.center();
            send(QEvent::MouseButtonPress, press, Qt::LeftButton);
            send(QEvent::MouseMove, press + QPointF(36, 0), Qt::LeftButton);
            QVERIFY(!mark(canvas.displayedModel()).isMissed);
            send(QEvent::MouseMove, press + QPointF(4 * 36, 0), Qt::LeftButton);
            const DeadlineMark live = mark(canvas.displayedModel());
            QVERIFY(live.isMissed);
            QCOMPARE(live.x, before.x);
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                canvas.grab().save(dir + (resizing ? QStringLiteral("/deadline-resize.png") : QStringLiteral("/deadline-drag.png")));
            send(QEvent::MouseButtonRelease, press + QPointF(4 * 36, 0), Qt::NoButton);
            QCOMPARE(doc.model().find(task.id)->duration, resizing ? 9 : 5);
            QVERIFY(mark(doc.model()).isMissed);
            QCOMPARE(mark(doc.model()).endX, live.endX);
            doc.undoStack()->undo();
        }
    }

    // The Schedule tab's Repeat group, and picking up any occurrence on the canvas
    // (docs/spec/recurring.md).
    void repeatInTheInspectorAndOnTheCanvas()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        GanttItem task = GanttItem::make(ItemKind::Task, monday.addDays(1), 1), work = GanttItem::make(ItemKind::Task, monday, 3);
        GanttItem report = GanttItem::make(ItemKind::Milestone, monday.addDays(4), 2);
        task.name = QStringLiteral("Steering meeting");
        task.duration = 1;
        work.name = QStringLiteral("Build");
        work.duration = 19; // to Friday 9 October
        report.name = QStringLiteral("Report");
        report.recurrence = Recurrence::make(Recurrence::Unit::Weeks, Recurrence::End::after(3));
        chart.items = {task, report, work};
        Document doc(ChartProject::make(chart));
        Inspector inspector(&doc);
        inspector.resize(320, 900);
        auto settle = [] {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        };
        auto choose = [&](const char *name, int index) {
            auto *box = inspector.findChild<QComboBox *>(QString::fromUtf8(name));
            QVERIFY2(box, name);
            box->setCurrentIndex(index);
            emit box->activated(index);
            settle();
        };
        auto rule = [&] { return doc.model().find(task.id)->recurrence.value_or(Recurrence()).text(); };
        auto result = [&] { return inspector.findChild<QLabel *>(QStringLiteral("repeatResult"))->text(); };

        doc.setSelection(Selection::ofItems({task.id}));
        settle();
        QVERIFY(!inspector.findChild<QSpinBox *>(QStringLiteral("repeatEvery")));
        choose("repeats", 2); // to the plan's last day
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Set Repeat"));
        QCOMPARE(rule(), QStringLiteral("every week until 2026-10-09"));
        QCOMPARE(result(), QStringLiteral("3 times, the last on ") + QLocale().toString(QDate(2026, 10, 6), QStringLiteral("d MMM yyyy")));
        // How it ends changes, and the occurrences don't.
        choose("repeatEnds", 1);
        QCOMPARE(rule(), QStringLiteral("every week for 3 times"));
        inspector.findChild<QSpinBox *>(QStringLiteral("repeatTimes"))->setValue(4);
        settle();
        choose("repeatEnds", 0);
        QCOMPARE(rule(), QStringLiteral("every week until 2026-10-13"));
        // Changing the unit keeps the rest, and a month asks which day of it.
        choose("repeatEnds", 1);
        choose("repeats", 3);
        auto *on = inspector.findChild<QComboBox *>(QStringLiteral("repeatOn"));
        QVERIFY(on);
        QCOMPARE(on->itemText(0), QStringLiteral("Day 22"));
        QCOMPARE(on->itemText(1), QStringLiteral("Fourth ") + QLocale().dayName(2));
        choose("repeatOn", 1);
        QCOMPARE(rule(), QStringLiteral("every month by weekday for 4 times"));
        shoot(inspector, QStringLiteral("inspector-repeat"));
        choose("repeats", 2);
        inspector.findChild<QSpinBox *>(QStringLiteral("repeatEvery"))->setValue(2);
        settle();
        QCOMPARE(rule(), QStringLiteral("every 2 weeks for 4 times"));
        inspector.findChild<QSpinBox *>(QStringLiteral("repeatEvery"))->setValue(1);
        settle();

        // A lock dims it all.
        doc.apply(QStringLiteral("Lock"), [&](ChartModel &m) { m.find(task.id)->isLocked = true; });
        settle();
        for (const char *name : {"repeats", "repeatEvery", "repeatEnds", "repeatTimes", "separateOccurrences"})
            QVERIFY2(!inspector.findChild<QWidget *>(QString::fromUtf8(name))->isEnabled(), name);
        doc.undoStack()->undo();
        settle();

        // On the canvas, any of them picks up the series, and a drag shows and moves them all.
        CanvasView canvas(&doc);
        canvas.resize(1300, 500);
        canvas.show();
        QCoreApplication::processEvents();
        doc.setSelection(Selection::ofBackground());
        auto later = [&](const ChartModel &m) { return Geometry::laterOccurrences(m, *m.find(task.id), canvas.metrics()); };
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        auto shot = [&](const char *name) {
            if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
                canvas.grab().save(dir + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
        };
        QCOMPARE(later(doc.model()).size(), 3);
        QRectF second = later(doc.model())[1].rect.translated(-canvas.visiblePageRect().topLeft());
        send(QEvent::MouseButtonPress, second.center(), Qt::LeftButton);
        QCOMPARE(doc.selection().items, QList<QUuid>{task.id});
        send(QEvent::MouseMove, second.center() + QPointF(20, 0), Qt::LeftButton);
        send(QEvent::MouseMove, second.center() + QPointF(36, 0), Qt::LeftButton);
        const auto live = later(canvas.displayedModel());
        QCOMPARE(live[1].item.start, monday.addDays(16));
        shot("repeat-drag");
        send(QEvent::MouseButtonRelease, second.center() + QPointF(36, 0), Qt::NoButton);
        QCOMPARE(doc.model().find(task.id)->start, monday.addDays(2));
        QCOMPARE(later(doc.model())[1].rect, live[1].rect);

        // Stretching the first stretches them all.
        const QRectF bar = Geometry::frame(*doc.model().find(task.id), canvas.metrics()).translated(-canvas.visiblePageRect().topLeft());
        const QPointF edge(bar.right() - 1, bar.center().y());
        send(QEvent::MouseButtonPress, edge, Qt::LeftButton);
        send(QEvent::MouseMove, edge + QPointF(20, 0), Qt::LeftButton);
        send(QEvent::MouseMove, edge + QPointF(36, 0), Qt::LeftButton);
        for (const auto &o : later(canvas.displayedModel()))
            QCOMPARE(o.item.duration, 2);
        send(QEvent::MouseButtonRelease, edge + QPointF(36, 0), Qt::NoButton);
        QCOMPARE(doc.model().find(task.id)->duration, 2);
        shot("repeat-selected");

        settle();
        inspector.findChild<QPushButton *>(QStringLiteral("separateOccurrences"))->click();
        settle();
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Separate Occurrences"));
        QCOMPARE(doc.model().items.size(), 6);
        shot("repeat-separated");
        doc.undoStack()->undo();
        settle();
        choose("repeats", 0);
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Stop Repeating"));
        QVERIFY(!doc.model().find(task.id)->isRepeating());
    }

    void summaryInTheChartInspector()
    {
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        Inspector inspector(&doc);
        doc.setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();
        auto text = [&](const char *name) {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // pages a rebuild replaced
            auto *label = inspector.findChild<QLabel *>(QString::fromUtf8(name));
            return label ? label->text() : QStringLiteral("<missing>");
        };
        const PlanSummary sum = PlanSummary::compute(doc.model());
        QVERIFY(sum.tasks > 0);
        QCOMPARE(text("summaryTasks"), QLocale().toString(sum.tasks));
        QCOMPARE(text("summaryWork"), PlanSummary::format(sum.hours) + QStringLiteral(" h"));
        QVERIFY(text("summaryDuration").endsWith(QStringLiteral(" working)")));
        QCOMPARE(text("summarySpan"), sum.spanText(doc.model()));
        shoot(inspector, QStringLiteral("inspector-chart-summary"));

        doc.apply(QStringLiteral("Add Task"), [](ChartModel &m) {
            m.items.push_back(GanttItem::make(ItemKind::Task, m.projectStart, 0));
        });
        QCoreApplication::processEvents();
        QCOMPARE(PlanSummary::compute(doc.model()).tasks, sum.tasks + 1);
        QCOMPARE(text("summaryTasks"), QLocale().toString(sum.tasks + 1));
    }

    void inspectorPages()
    {
        auto r = FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt"));
        QVERIFY(r.project);
        Document doc(*r.project);
        Inspector inspector(&doc);

        doc.setSelection(Selection::ofResource(doc.model().resources.first().id));
        shoot(inspector, QStringLiteral("inspector-resource"));

        QUuid effortTask, plainTask;
        for (const GanttItem &it : doc.model().items) {
            if (it.isEffortDriven() && effortTask.isNull())
                effortTask = it.id;
            if (it.kind == ItemKind::Task && !it.isEffortDriven() && !it.resourceIDs.isEmpty() && plainTask.isNull())
                plainTask = it.id;
        }
        doc.setSelection(Selection::ofItems({effortTask}));
        shoot(inspector, QStringLiteral("inspector-effort-task"));
        doc.setSelection(Selection::ofItems({plainTask}));
        shoot(inspector, QStringLiteral("inspector-task"));

        // The utilisation band, drawn by the same renderer as the canvas, the clipboard, and
        // print: the sample's first eight weeks, with the last rows above it for context.
        {
            ChartModel m = doc.model();
            m.zoom = 1;
            const ChartMetrics cm = ChartMetrics::forModel(m);
            QVERIFY(cm.resourceGraphHeight > 0);
            const QRectF region(0, cm.chartBottom() - 3 * cm.rowHeight, 56 * cm.dayWidth, 3 * cm.rowHeight + cm.resourceGraphHeight);
            QImage img(region.size().toSize() * 2, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(2);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                p.translate(-region.topLeft());
                ChartRenderer::paint(p, m, cm);
            }
            const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
            if (!dir.isEmpty())
                QVERIFY(img.save(dir + QStringLiteral("/resource-graph.png")));
        }

        // The critical path's halos and red links, around the items on it.
        {
            ChartModel m = doc.model();
            m.zoom = 0.6;
            m.showsResourceGraph = false;
            const ChartMetrics cm = ChartMetrics::forModel(m);
            const CriticalPathAnalysis a = CriticalPathAnalysis::compute(m);
            QVERIFY(!a.criticalItems.isEmpty());
            QRectF region;
            for (const QUuid &id : a.criticalItems)
                region = region.united(Geometry::bounds(*m.find(id), cm));
            region = region.adjusted(-150, -60, 250, 60);
            QImage img(region.size().toSize() * 2, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(2);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                p.translate(-region.topLeft());
                ChartRenderer::paint(p, m, cm);
            }
            const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
            if (!dir.isEmpty())
                QVERIFY(img.save(dir + QStringLiteral("/critical-path.png")));
        }

        // The sample's timeline band, with the header and first rows beneath it.
        {
            ChartModel m = doc.model();
            m.showsTimeline = true;
            const ChartMetrics cm = ChartMetrics::forModel(m);
            QVERIFY(cm.timelineHeight > 0);
            const QRectF region(0, 0, std::min(cm.width(), 1800.0), cm.gridTop() + 4 * cm.rowHeight);
            QImage img(region.size().toSize() * 2, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(2);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                ChartRenderer::paint(p, m, cm);
            }
            const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
            if (!dir.isEmpty())
                QVERIFY(img.save(dir + QStringLiteral("/timeline.png")));
        }

        // Baseline marks: set one, slip the first ten tasks three days, and draw the start.
        {
            ChartModel m = doc.model();
            m.zoom = 1;
            m.showsResourceGraph = false;
            m.showsTimeline = false;
            Baseline::set(m);
            m.showsBaseline = true;
            int moved = 0;
            for (GanttItem &it : m.items)
                if (it.kind == ItemKind::Task && moved++ < 10)
                    it.start = it.start.addDays(3);
            Scheduler::normalize(m);
            const ChartMetrics cm = ChartMetrics::forModel(m);
            const QRectF region(0, cm.gridTop(), 900, 14 * cm.rowHeight);
            QImage img(region.size().toSize() * 2, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(2);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                p.translate(-region.topLeft());
                ChartRenderer::paint(p, m, cm);
            }
            const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
            if (!dir.isEmpty())
                QVERIFY(img.save(dir + QStringLiteral("/baseline.png")));
        }

        // Deleting the selected resource from under the inspector must leave it standing.
        doc.setSelection(Selection::ofResource(doc.model().resources.first().id));
        const QUuid gone = doc.model().resources.first().id;
        doc.apply(QStringLiteral("Delete Resource"), [&](ChartModel &m) { m.removeResource(gone); });
        QVERIFY(doc.selection().resource.isNull());
        QCoreApplication::processEvents();
    }

    // The picture Copy Chart, Print, and File ▸ Export share (ChartPicture). The Mac's
    // PictureTests pin the same cases.

    // Cropped to the items and a margin, left and right, not the padded canvas; the header
    // comes along above them, from the top of the page.
    void pictureIsThePageCroppedToItsItems()
    {
        const ChartModel m = pictureChart();
        const ChartMetrics cm = ChartMetrics::forModel(m);
        const QRectF rect = ChartPicture::rect(m, cm);
        const QRectF build = Geometry::frame(named(m, QStringLiteral("Build")), cm);
        QCOMPARE(rect.top(), 0.0);
        QCOMPARE(rect.left(), build.left() - ChartPicture::kMargin);
        QVERIFY(rect.width() < cm.width() / 2);
        QVERIFY(rect.height() < cm.height());
        QVERIFY(rect.contains(build));
        // The milestone's label, beside it, is inside too.
        const GanttItem &launch = named(m, QStringLiteral("Launch"));
        const QRectF label = Geometry::labelRect(launch, cm);
        const double width = QFontMetricsF(TextRender::labelStyle(launch, m.theme, nullptr).font).horizontalAdvance(launch.name);
        QVERIFY(rect.contains(QRectF(label.topLeft(), QSizeF(width, label.height()))));
    }

    // Every band showing is carried at full height, the legend included.
    void pictureCarriesEveryBand()
    {
        ChartModel m = pictureChart();
        m.showsResourceGraph = true;
        const QUuid risk = m.addMarker(MarkerKind::Flag, QStringLiteral("Risky"));
        m.setMarker(risk, {named(m, QStringLiteral("Build")).id});
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QVERIFY(cm.markerLegendHeight > 0);
        const QRectF rect = ChartPicture::rect(m, cm);
        QCOMPARE(rect.bottom(), cm.markerLegendTop() + cm.markerLegendHeight);
        QVERIFY(rect.top() <= cm.chartBottom());
    }

    // A selection's picture holds just the selection.
    void pictureOfASelectionHoldsOnlyTheSelection()
    {
        const ChartModel m = pictureChart();
        const QUuid build = named(m, QStringLiteral("Build")).id;
        const ChartPicture::Picture whole = ChartPicture::make(m);
        const ChartPicture::Picture part = ChartPicture::make(m, {build});
        QVERIFY(part.rect.width() < whole.rect.width());
        const QByteArray svg = ChartPicture::data(m, ChartPicture::Format::Svg, {build});
        QVERIFY(svg.contains(">Build<"));
        QVERIFY(!svg.contains(">Launch<"));
        QVERIFY(ChartPicture::data(m, ChartPicture::Format::Svg).contains(">Launch<"));
    }

    // Copy Chart copies the picture, not the whole padded canvas.
    void pictureIsWhatCopyChartCopies()
    {
        const ChartModel m = pictureChart();
        std::unique_ptr<QMimeData> mime(ClipboardExport::chartMimeData(m));
        QCOMPARE(mime->data(QStringLiteral("image/svg+xml")), ChartPicture::data(m, ChartPicture::Format::Svg));
    }

    // SVG and PDF at one point per point, PNG at twice that.
    void pictureFilesAreAtTheirScale()
    {
        const ChartModel m = pictureChart();
        const QSizeF size = ChartPicture::make(m).rect.size();

        QDomDocument svg;
        QVERIFY(svg.setContent(ChartPicture::data(m, ChartPicture::Format::Svg)));
        const QStringList viewBox = svg.documentElement().attribute(QStringLiteral("viewBox")).split(QLatin1Char(' '));
        QCOMPARE(viewBox.size(), 4);
        QCOMPARE(viewBox[2].toDouble(), size.width());
        QCOMPARE(viewBox[3].toDouble(), size.height());

        const QByteArray pdf = ChartPicture::data(m, ChartPicture::Format::Pdf);
        QVERIFY(pdf.startsWith("%PDF"));
        const QRegularExpressionMatch box =
            QRegularExpression(QStringLiteral("/MediaBox\\s*\\[\\s*0\\s+0\\s+([0-9.]+)\\s+([0-9.]+)\\s*\\]"))
                .match(QString::fromLatin1(pdf));
        QVERIFY(box.hasMatch());
        QVERIFY(std::abs(box.captured(1).toDouble() - size.width()) < 1);
        QVERIFY(std::abs(box.captured(2).toDouble() - size.height()) < 1);

        QImage png;
        QVERIFY(png.loadFromData(ChartPicture::data(m, ChartPicture::Format::Png), "PNG"));
        QCOMPARE(png.width(), qRound(size.width() * 2));
        QCOMPARE(png.height(), qRound(size.height() * 2));
    }

    void pictureFormatsInTheExportMenu()
    {
        QStringList titles;
        for (ChartPicture::Format f : ChartPicture::kFormats)
            titles << ChartPicture::menuTitle(f);
        QCOMPARE(titles, (QStringList{QStringLiteral("PowerPoint Slide (.pptx)…"), QStringLiteral("SVG Image (.svg)…"), QStringLiteral("PDF Document (.pdf)…"),
                                      QStringLiteral("PNG Image (.png)…")}));
        // Beneath the schedule formats, after a separator.
        MainWindow w;
        QMenu *exportMenu = nullptr;
        for (QMenu *menu : w.findChildren<QMenu *>())
            if (menu->title() == QStringLiteral("&Export"))
                exportMenu = menu;
        QVERIFY(exportMenu);
        const QList<QAction *> actions = exportMenu->actions();
        QCOMPARE(actions.size(), 7);
        QVERIFY(actions[2]->isSeparator());
        for (int i = 0; i < 4; ++i)
            QCOMPARE(actions[3 + i]->text(), titles[i]);
    }

    // The title block and slide frame. The Mac's PictureTests pin the same cases.

    // The picture carries the title block: its title, subtitle, and date are in the SVG, and
    // the picture starts at the top of the page, above the block.
    void titleBlockIsInThePicture()
    {
        ChartModel m = pictureChart();
        m.tabName = QStringLiteral("Roadmap");
        m.page.showsTitleBlock = true;
        m.page.subtitle = QStringLiteral("Status for Tuesday");
        m.page.date = TitleDate::Fixed;
        m.page.fixedDate = QDate(2026, 9, 25);
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QVERIFY(cm.titleBlockHeight > 0);
        QCOMPARE(ChartPicture::rect(m, cm).top(), 0.0);
        const QByteArray svg = ChartPicture::data(m, ChartPicture::Format::Svg);
        QVERIFY(svg.contains(">Roadmap<"));
        QVERIFY(svg.contains(">Status for Tuesday<"));
        QVERIFY(svg.contains(QLocale().toString(QDate(2026, 9, 25), QStringLiteral("d MMM yyyy")).toUtf8()));
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty()) {
            ChartModel framed = m;
            framed.showsTimeline = true;
            framed.items.first().showsOnTimeline = true;
            framed.page.slideFrame = SlideFrame::Widescreen;
            QFile file(dir + QStringLiteral("/title-block.png"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(ChartPicture::data(framed, ChartPicture::Format::Png));
        }
        // Hidden, none of it is.
        m.page.showsTitleBlock = false;
        QVERIFY(!ChartPicture::data(m, ChartPicture::Format::Svg).contains(">Roadmap<"));
    }

    // A chart narrower than its title widens its picture to hold it.
    void titleWidensANarrowPicture()
    {
        ChartModel m = pictureChart();
        const double narrow = ChartPicture::rect(m, ChartMetrics::forModel(m)).width();
        m.page.showsTitleBlock = true;
        m.page.title = QStringLiteral("A deliberately long title for a very short plan, far wider than its two items");
        m.page.date = TitleDate::Today;
        const auto layout = TitleBlock::layout(m);
        QVERIFY(layout);
        QVERIFY(layout->minimumWidth() > narrow);
        const QRectF rect = ChartPicture::rect(m, ChartMetrics::forModel(m));
        QVERIFY(rect.width() >= layout->minimumWidth());
        QVERIFY(rect.width() < layout->minimumWidth() + 1);
    }

    // A frame grows the picture to the slide's shape, the content centred in it.
    void frameGivesThePictureASlidesShape()
    {
        ChartModel m = pictureChart();
        for (const auto &[frame, ratio] : {std::pair{SlideFrame::Widescreen, 16.0 / 9.0}, std::pair{SlideFrame::Standard, 4.0 / 3.0}}) {
            m.page.slideFrame = frame;
            const ChartMetrics cm = ChartMetrics::forModel(m);
            const QRectF content = ChartPicture::contentRect(m, cm);
            const QRectF framed = ChartPicture::rect(m, cm);
            QVERIFY(std::abs(framed.width() / framed.height() - ratio) < 0.01);
            QVERIFY(framed.adjusted(-0.001, -0.001, 0.001, 0.001).contains(content));
            QVERIFY(std::abs(framed.center().x() - content.center().x()) < 0.01);
            QVERIFY(std::abs(framed.center().y() - content.center().y()) < 0.01);
            // SVG and PNG keep that shape at the picture's natural scale.
            QImage png;
            QVERIFY(png.loadFromData(ChartPicture::data(m, ChartPicture::Format::Png), "PNG"));
            QVERIFY(std::abs(double(png.width()) / png.height() - ratio) < 0.01);
        }
        m.page.slideFrame = SlideFrame::None;
        const ChartMetrics cm = ChartMetrics::forModel(m);
        QCOMPARE(ChartPicture::rect(m, cm), ChartPicture::contentRect(m, cm));
    }

    // A frame's added page can run far past the chart, so the title keeps to the content: its
    // text starts at contentRect.left + 16, not at the framed rect's edge.
    void titleKeepsToTheContentInsideAFrame()
    {
        ChartModel m = pictureChart();
        // Tall and narrow, so a 16:9 frame adds a great deal of page either side.
        for (int row = 4; row < 40; ++row) {
            GanttItem t = GanttItem::make(ItemKind::Task, m.items.first().start, row);
            t.name = QString();
            t.duration = 3;
            m.items.push_back(t);
        }
        m.page.showsTitleBlock = true;
        m.page.title = QStringLiteral("Roadmap");
        m.page.slideFrame = SlideFrame::Widescreen;
        Scheduler::normalize(m);
        const ChartPicture::Picture pic = ChartPicture::make(m);
        QCOMPARE(pic.content, ChartPicture::contentRect(m, pic.metrics));
        QVERIFY(pic.rect.left() < pic.content.left() - 200);
        QCOMPARE(pic.options().anchor, pic.content);
        QCOMPARE(TitleBlock::textLeft(pic.options().anchor), pic.content.left() + 16);

        // And that's where it's drawn: the leftmost ink in the title's band.
        QImage png;
        QVERIFY(png.loadFromData(ChartPicture::data(m, pic, ChartPicture::Format::Png), "PNG"));
        const double scale = png.width() / pic.rect.width();
        const auto layout = TitleBlock::layout(m);
        int leftmost = png.width();
        for (int y = int(TitleBlock::Layout::kTopPadding * scale); y < int((TitleBlock::Layout::kTopPadding + layout->titleLineHeight()) * scale); ++y)
            for (int x = 0; x < leftmost; ++x)
                if (qGray(png.pixel(x, y)) < 128)
                    leftmost = x;
        const double inkX = pic.rect.left() + leftmost / scale;
        QVERIFY2(inkX >= pic.content.left() + 16 - 1 && inkX <= pic.content.left() + 16 + 6,
                 qPrintable(QStringLiteral("title ink at %1, content starts %2").arg(inkX).arg(pic.content.left())));
    }

    // Label placement (v0.56): where a schedule item's label goes, and what it says. The Mac's
    // LabelPlacementTests pin the same cases.

    // A long task named briefly, a short one named at length, and a milestone.
    static ChartModel labelChart()
    {
        const QDate monday(2026, 9, 21);
        ChartModel m = ChartModel::makeNew(monday);
        m.items.clear();
        GanttItem build = GanttItem::make(ItemKind::Task, monday.addDays(14), 0);
        build.name = QStringLiteral("Build");
        build.duration = 10;
        build.percentComplete = 0.6;
        GanttItem rig = GanttItem::make(ItemKind::Task, monday.addDays(14), 1);
        rig.name = QStringLiteral("Commission the second test rig");
        rig.duration = 1;
        GanttItem launch = GanttItem::make(ItemKind::Milestone, monday.addDays(24), 2);
        launch.name = QStringLiteral("Launch");
        launch.duration = 0;
        m.items = {build, rig, launch};
        Scheduler::normalize(m);
        return m;
    }

    static QRectF labelFrame(const ChartModel &m, const QString &name)
    {
        return Geometry::frame(named(m, name), ChartMetrics::forModel(m));
    }

    static LabelPlacement::Placement labelPlaced(const ChartModel &m, const QString &name)
    {
        return *LabelPlacement::place(m, named(m, name), labelFrame(m, name));
    }

    static GanttItem &labelItem(ChartModel &m, const QString &name)
    {
        return *std::find_if(m.items.begin(), m.items.end(), [&](const GanttItem &it) { return it.name == name; });
    }

    // Automatic keeps a label in its bar when it fits at full size, and puts it beside the bar
    // when it doesn't; a milestone's goes above.
    void labelAutomaticPutsALabelThatDoesntFitBesideItsBar()
    {
        const ChartModel m = labelChart();
        const QString rig = QStringLiteral("Commission the second test rig");
        QVERIFY(labelPlaced(m, QStringLiteral("Build")).spot == LabelPlacement::Spot::Inside);
        QVERIFY(labelPlaced(m, QStringLiteral("Build")).rect.isNull());
        const auto shortBar = labelPlaced(m, rig);
        QVERIFY(shortBar.spot == LabelPlacement::Spot::Beside);
        const QRectF bar = labelFrame(m, rig);
        QCOMPARE(shortBar.rect.left(), bar.right() + LabelPlacement::kGap);
        QVERIFY(std::abs(shortBar.rect.center().y() - bar.center().y()) < 0.5);
        // Beside the bar it takes the beside colour, not the bar's contrast.
        QCOMPARE(shortBar.style.color, LabelPlacement::besideColor(m.theme));
        QVERIFY(labelPlaced(m, QStringLiteral("Launch")).spot == LabelPlacement::Spot::Above);
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty()) {
            ChartModel detailed = m;
            detailed.page.labelShowsDuration = true;
            detailed.page.labelShowsProgress = true;
            QFile file(dir + QStringLiteral("/labels.png"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(ChartPicture::data(detailed, ChartPicture::Format::Png));
        }
    }

    // The chart's default applies to every item left on Automatic; an item's own choice wins.
    void labelTheChartsDefaultAppliesUnlessAnItemChooses()
    {
        ChartModel m = labelChart();
        m.page.labelPosition = LabelPosition::Before;
        QVERIFY(labelPlaced(m, QStringLiteral("Build")).spot == LabelPlacement::Spot::Before);
        QCOMPARE(labelPlaced(m, QStringLiteral("Build")).rect.right(), labelFrame(m, QStringLiteral("Build")).left() - LabelPlacement::kGap);
        QVERIFY(labelPlaced(m, QStringLiteral("Launch")).spot == LabelPlacement::Spot::Before);

        labelItem(m, QStringLiteral("Build")).labelPosition = LabelPosition::Inside;
        QVERIFY(labelPlaced(m, QStringLiteral("Build")).spot == LabelPlacement::Spot::Inside);
        labelItem(m, QStringLiteral("Build")).labelPosition = LabelPosition::Hidden;
        QVERIFY(labelPlaced(m, QStringLiteral("Build")).spot == LabelPlacement::Spot::Hidden);
        QVERIFY(!ChartPicture::data(m, ChartPicture::Format::Svg).contains(">Build<"));
    }

    void labelAMilestonesLabelCanSitBesideIt()
    {
        ChartModel m = labelChart();
        labelItem(m, QStringLiteral("Launch")).labelPosition = LabelPosition::Beside;
        QCOMPARE(labelPlaced(m, QStringLiteral("Launch")).rect.left(), labelFrame(m, QStringLiteral("Launch")).right() + LabelPlacement::kGap);
    }

    // Details follow the name, joined with a middle dot; a bar's dates name the last day worked.
    void labelDetailsFollowTheLabel()
    {
        ChartModel m = labelChart();
        m.page.labelShowsDates = true;
        m.page.labelShowsDuration = true;
        m.page.labelShowsProgress = true;
        const QLocale loc;
        auto day = [&](int month, int d) { return loc.toString(QDate(2026, month, d), QStringLiteral("d MMM")); };
        QCOMPARE(LabelPlacement::labelText(m, named(m, QStringLiteral("Build"))),
                 QStringLiteral("Build · %1 – %2 · 10d · 60%").arg(day(10, 5), day(10, 14)));
        // A milestone has a date but no duration or progress.
        QCOMPARE(LabelPlacement::labelText(m, named(m, QStringLiteral("Launch"))), QStringLiteral("Launch · %1").arg(day(10, 15)));
        QVERIFY(QString::fromUtf8(ChartPicture::data(m, ChartPicture::Format::Svg)).contains(QStringLiteral("Build · %1").arg(day(10, 5))));
    }

    // An Inside label that won't fit even at 40% ends in "…" in the SVG.
    void labelAnInsideLabelThatWontFitIsTruncated()
    {
        ChartModel m = labelChart();
        labelItem(m, QStringLiteral("Commission the second test rig")).labelPosition = LabelPosition::Inside;
        const QString markup = QString::fromUtf8(ChartPicture::data(m, ChartPicture::Format::Svg));
        QVERIFY(!markup.contains(QStringLiteral(">Commission the second test rig<")));
        QVERIFY(markup.contains(QStringLiteral("…<")));
    }

    // A label beside its bar is part of the picture.
    void labelThePictureHoldsALabelBesideItsBar()
    {
        const ChartModel m = labelChart();
        const QRectF label = labelPlaced(m, QStringLiteral("Commission the second test rig")).rect;
        QVERIFY(ChartPicture::rect(m, ChartMetrics::forModel(m)).contains(label));
    }

    // Saved with the item, but only when it isn't Automatic, and carried by Copy Style.
    void labelPositionsAreSavedAndCopiedAsStyle()
    {
        ChartModel m = labelChart();
        m.page.labelPosition = LabelPosition::Beside;
        m.page.labelShowsProgress = true;
        labelItem(m, QStringLiteral("Build")).labelPosition = LabelPosition::Before;
        const QByteArray json = QJsonDocument(FileFormat::projectToJson(ChartProject::make(m))).toJson(QJsonDocument::Compact);
        QCOMPARE(json.count("\"labelPosition\""), 2); // the page's, and Build's
        const auto reopened = FileFormat::projectFromJson(QJsonDocument::fromJson(json).object());
        QVERIFY(reopened.project);
        const ChartModel &r = reopened.project->activeChart();
        QVERIFY(named(r, QStringLiteral("Build")).labelPosition == LabelPosition::Before);
        QVERIFY(!named(r, QStringLiteral("Launch")).labelPosition);
        QVERIFY(r.page.labelPosition == LabelPosition::Beside && r.page.labelShowsProgress);

        const ObjectStyle style = ObjectStyle::of(named(m, QStringLiteral("Build")));
        Styles::paste(m, style, {named(m, QStringLiteral("Launch")).id});
        QVERIFY(named(m, QStringLiteral("Launch")).labelPosition == LabelPosition::Before);
    }

    // A framed chart's PDF is on a slide's page; an unframed one stays the picture's size.
    void framePdfIsASlidesPage()
    {
        auto mediaBox = [](const QByteArray &pdf) {
            const QRegularExpressionMatch box =
                QRegularExpression(QStringLiteral("/MediaBox\\s*\\[\\s*0\\s+0\\s+([0-9.]+)\\s+([0-9.]+)\\s*\\]"))
                    .match(QString::fromLatin1(pdf));
            return box.hasMatch() ? QSizeF(box.captured(1).toDouble(), box.captured(2).toDouble()) : QSizeF();
        };
        auto near = [](const QSizeF &a, const QSizeF &b) {
            return std::abs(a.width() - b.width()) <= 1 && std::abs(a.height() - b.height()) <= 1;
        };
        ChartModel m = pictureChart();
        QVERIFY(near(mediaBox(ChartPicture::data(m, ChartPicture::Format::Pdf)), ChartPicture::make(m).rect.size()));
        m.page.slideFrame = SlideFrame::Widescreen;
        QVERIFY(near(mediaBox(ChartPicture::data(m, ChartPicture::Format::Pdf)), QSizeF(960, 540)));
        m.page.slideFrame = SlideFrame::Standard;
        QVERIFY(near(mediaBox(ChartPicture::data(m, ChartPicture::Format::Pdf)), QSizeF(720, 540)));
    }

    // View ▸ Show Title Block and View ▸ Slide Frame each make one undo step.
    void titleAndFrameInTheViewMenu()
    {
        MainWindow w;
        QAction *title = nullptr;
        QMenu *frames = nullptr;
        for (QMenu *menu : w.findChildren<QMenu *>()) {
            if (menu->title() == QStringLiteral("Slide &Frame"))
                frames = menu;
            for (QAction *a : menu->actions())
                if (a->text() == QStringLiteral("Show Title Bloc&k"))
                    title = a;
        }
        QVERIFY(title && frames);
        QCOMPARE(frames->actions().size(), 3);
        Document *doc = w.document();
        title->trigger();
        QVERIFY(doc->model().page.showsTitleBlock);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Show Title Block"));
        frames->actions()[1]->trigger();
        QCOMPARE(doc->model().page.slideFrame, SlideFrame::Widescreen);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Change Slide Frame"));
        doc->undoStack()->undo();
        QCOMPARE(doc->model().page.slideFrame, SlideFrame::None);
    }

    // The header at every level, with weekends hidden and a July fiscal year: each draws, and
    // the page is five columns a week. Pictures of each in $GANTLETT_SHOTS.
    void timeScaleHeaderAtEveryLevel()
    {
        const QDate monday(2026, 9, 14);
        ChartModel m = ChartModel::makeNew(monday);
        m.items.clear();
        m.projectEnd = monday.addYears(2);
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 0);
        task.name = QStringLiteral("Fortnight");
        task.duration = 14;
        m.items.push_back(task);
        GanttItem weekend = GanttItem::make(ItemKind::Milestone, QDate(2026, 9, 26), 1);
        weekend.name = QStringLiteral("Saturday");
        m.items.push_back(weekend);
        m.page.hidesWeekends = true;
        m.page.fiscalYearStartMonth = 7;
        m.page.weekLabels = WeekLabels::Number;
        m.showsResourceGraph = true;
        Scheduler::normalize(m);
        const std::pair<double, const char *> zooms[] = {{1, "day"}, {0.2, "week"}, {0.05, "month"}, {0.015, "quarter"}};
        for (const auto &[zoom, name] : zooms) {
            m.zoom = zoom;
            const ChartMetrics cm = ChartMetrics::forModel(m);
            QCOMPARE(cm.xForDate(monday.addDays(7)) - cm.xForDate(monday), 5 * cm.dayWidth);
            const QRectF region(0, 0, std::min(cm.width(), 1400.0), cm.gridTop() + 3 * cm.rowHeight);
            QImage img(region.size().toSize() * 2, QImage::Format_ARGB32_Premultiplied);
            img.setDevicePixelRatio(2);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                ChartRenderer::paint(p, m, cm);
            }
            const QString dir = qEnvironmentVariable("GANTLETT_SHOTS");
            if (!dir.isEmpty())
                QVERIFY(img.save(dir + QStringLiteral("/time-scale-%1.png").arg(QString::fromLatin1(name))));
        }
    }

    // View ▸ Hide Weekends is one undo step, and with weekends hidden an arrow key moves a
    // Friday task to the Monday, a column along; Shift moves it five columns, a week.
    // Save Theme from the chart inspector: the saved theme joins the gallery, chosen, and the
    // chart's theme becomes it as one undo step.
    void saveThemeFromTheInspector()
    {
        QTemporaryDir dir;
        qputenv("GANTLETT_THEMES_DIR", dir.path().toLocal8Bit());
        ChartModel m = ChartModel::makeNew(QDate(2026, 9, 14));
        ChartTheme adjusted = *ChartTheme::builtIn(QStringLiteral("presentation"));
        adjusted.textScale = 1.3;
        adjusted.isModified = true;
        m.theme = adjusted;
        Document doc(ChartProject::make(m));
        Inspector inspector(&doc);
        doc.setSelection(Selection::ofBackground());
        QCoreApplication::processEvents();

        QVERIFY(!inspector.saveThemeAs(QStringLiteral("Classic")).isEmpty());
        QCOMPARE(inspector.saveThemeAs(QStringLiteral("Acme house style")), QString());
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Save Theme"));
        QVERIFY(doc.model().theme.savedID);
        QCOMPARE(doc.model().theme.displayName(), QStringLiteral("Acme house style"));
        QCOMPARE(ThemeLibrary().themes().size(), 1);

        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QToolButton *saved = nullptr;
        for (QToolButton *b : inspector.findChildren<QToolButton *>())
            if (b->text() == QStringLiteral("Acme house style"))
                saved = b;
        QVERIFY(saved);
        QVERIFY(saved->isChecked());
        if (auto *tabs = inspector.findChild<QTabBar *>())
            tabs->setCurrentIndex(1); // Style, for the picture
        shoot(inspector, QStringLiteral("inspector-saved-theme"));

        // Undo gives the chart its old theme back; the saved theme stays on the machine.
        doc.undoStack()->undo();
        QVERIFY(!doc.model().theme.savedID);
        QCOMPARE(ThemeLibrary().themes().size(), 1);
        qunsetenv("GANTLETT_THEMES_DIR");
    }

    // Lock (v0.64): a locked task can be selected but a drag from it draws a marquee rather
    // than moving it, Delete leaves it, and Arrange ▸ Lock (Ctrl+L) toggles it as one undo
    // step, reading Unlock while the selection is locked.
    void lockedObjectsStayPut()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 1), other = GanttItem::make(ItemKind::Task, monday.addDays(4), 2);
        task.duration = 5;
        task.isLocked = true;
        other.duration = 2;
        chart.items = {task, other};
        Document doc(ChartProject::make(chart));
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();

        const QPointF origin = canvas.visiblePageRect().topLeft();
        const QPointF press = Geometry::frame(*doc.model().find(task.id), canvas.metrics()).center() - origin;
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        // A click selects it.
        send(QEvent::MouseButtonPress, press, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, press, Qt::NoButton);
        QCOMPARE(doc.selection().items, QList<QUuid>{task.id});
        // A drag from it moves nothing and sweeps a marquee, which takes the unlocked task.
        send(QEvent::MouseButtonPress, press, Qt::LeftButton);
        send(QEvent::MouseMove, press + QPointF(60, 60), Qt::LeftButton);
        send(QEvent::MouseMove, press + QPointF(200, 60), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, press + QPointF(200, 60), Qt::NoButton);
        QCOMPARE(doc.model().find(task.id)->start, monday);
        QCOMPARE(doc.model().find(task.id)->row, 1);
        QCOMPARE(doc.selection().items, QList<QUuid>{other.id});
        // Delete leaves it.
        doc.setSelection(Selection::ofItems({task.id}));
        canvas.deleteSelection();
        QVERIFY(doc.model().find(task.id));

        MainWindow w;
        QAction *lock = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->objectName() == QStringLiteral("lock"))
                lock = a;
        QVERIFY(lock);
        QCOMPARE(lock->shortcut(), QKeySequence(QStringLiteral("Ctrl+L")));
        Document *wd = w.document();
        const GanttItem added = GanttItem::make(ItemKind::Task, wd->model().projectStart, 0);
        wd->apply(QStringLiteral("Add"), [&](ChartModel &m) { m.items.push_back(added); });
        const QUuid first = added.id;
        wd->setSelection(Selection::ofItems({first}));
        lock->trigger();
        QVERIFY(wd->model().find(first)->isLocked);
        QCOMPARE(wd->undoStack()->undoText(), QStringLiteral("Lock"));
        QCOMPARE(lock->text().remove(QLatin1Char('&')), QStringLiteral("Unlock"));
        wd->undoStack()->undo();
        QVERIFY(!wd->model().find(first)->isLocked);
    }

    // The label column's hairline drags to set its width, as one undo step, and a
    // double-click returns it to fitting its names (v0.64).
    void labelColumnHairlineSetsItsWidth()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 0);
        task.name = QStringLiteral("Build");
        task.duration = 5;
        chart.items = {task};
        chart.page.showsLabelColumn = true;
        Document doc(ChartProject::make(chart));
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();
        const QRectF column = canvas.labelColumnRect();
        const double before = column.width();
        const QPointF edgePage(column.right(), column.center().y());
        QVERIFY(canvas.onLabelColumnEdge(edgePage));
        const QPointF edge = edgePage - canvas.visiblePageRect().topLeft();
        auto send = [&](QEvent::Type type, const QPointF &at, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, canvas.viewport()->mapToGlobal(at), Qt::LeftButton, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(canvas.viewport(), &e);
        };
        send(QEvent::MouseButtonPress, edge, Qt::LeftButton);
        send(QEvent::MouseMove, edge + QPointF(60, 0), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, edge + QPointF(60, 0), Qt::NoButton);
        QVERIFY(doc.model().page.labelColumnWidth);
        QCOMPARE(*doc.model().page.labelColumnWidth, PageSettings::clampLabelColumnWidth(before + 60));
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Resize Label Column"));

        const QRectF wider = canvas.labelColumnRect();
        const QPointF widerEdge = QPointF(wider.right(), wider.center().y()) - canvas.visiblePageRect().topLeft();
        QMouseEvent twice(QEvent::MouseButtonDblClick, widerEdge, canvas.viewport()->mapToGlobal(widerEdge), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(canvas.viewport(), &twice);
        QVERIFY(!doc.model().page.labelColumnWidth);
    }

    // Resting the pointer on a marker chip shows its reading, note, and who set it; a "+N"
    // counter lists the markers it stands for (v0.64).
    void markerChipsHaveTooltips()
    {
        const QDate monday(2026, 9, 21);
        ChartModel chart = ChartModel::makeNew(monday);
        chart.items.clear();
        chart.zoom = 3.0; // a long bar, room for its chips
        auto define = [&](const QString &name, MarkerKind kind) {
            MarkerDefinition d;
            d.id = QUuid::createUuid();
            d.name = name;
            d.kind = kind;
            if (kind == MarkerKind::Level)
                d.levels = {QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High")};
            chart.markers.push_back(d);
            return d.id;
        };
        const QUuid risk = define(QStringLiteral("Risk"), MarkerKind::Level);
        const QUuid test = define(QStringLiteral("Extra test"), MarkerKind::Flag);
        const QUuid vendor = define(QStringLiteral("Vendor"), MarkerKind::Flag);
        const QUuid legal = define(QStringLiteral("Legal"), MarkerKind::Flag);
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 1);
        task.duration = 10;
        MarkerValue high{risk, 2, QStringLiteral("Rewrites the ledger"), MarkerSetter::Assistant};
        task.markers = {high, MarkerValue{test, std::nullopt, {}, MarkerSetter::Person},
                        MarkerValue{vendor, std::nullopt, {}, MarkerSetter::Person},
                        MarkerValue{legal, std::nullopt, {}, MarkerSetter::Person}};
        chart.items = {task};
        chart.showsMarkers = true;
        Document doc(ChartProject::make(chart));
        CanvasView canvas(&doc);
        canvas.resize(900, 500);
        canvas.show();
        QCoreApplication::processEvents();

        const ChartMetrics cm = canvas.metrics();
        const QRectF frame = Geometry::frame(*doc.model().find(task.id), cm);
        const auto chips = MarkerRender::chipLayout(doc.model().appliedMarkers(*doc.model().find(task.id)), ItemKind::Task, frame.size());
        const QVector<QRectF> squares = chips.slotRects(frame);
        QCOMPARE(squares.size(), 3); // two chips and a "+2" counter
        QCOMPARE(canvas.chipTooltipAt(squares[0].center()),
                 QStringLiteral("Risk: High\nRewrites the ledger\nSet by the assistant"));
        QCOMPARE(canvas.chipTooltipAt(squares[1].center()), QStringLiteral("Extra test"));
        QCOMPARE(canvas.chipTooltipAt(squares[2].center()), QStringLiteral("Vendor\nLegal"));
        QVERIFY(canvas.chipTooltipAt(frame.center() + QPointF(frame.width() / 3, 0)).isEmpty());
    }

    void hiddenWeekendsFromTheMenuAndKeyboard()
    {
        MainWindow w;
        QAction *hide = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->objectName() == QStringLiteral("hideWeekends"))
                hide = a;
        QVERIFY(hide && hide->isCheckable());
        Document *doc = w.document();
        hide->trigger();
        QVERIFY(doc->model().page.hidesWeekends);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Hide Weekends"));
        doc->undoStack()->undo();
        QVERIFY(!doc->model().page.hidesWeekends);

        const QDate friday(2026, 9, 18);
        ChartModel m = ChartModel::makeNew(friday);
        m.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, friday, 0);
        task.duration = 3;
        m.items.push_back(task);
        m.page.hidesWeekends = true;
        Document chart(ChartProject::make(m));
        CanvasView canvas(&chart);
        canvas.resize(900, 420);
        canvas.show();
        chart.setSelection(Selection::ofItems({task.id}));
        canvas.setFocus();
        QTest::keyClick(&canvas, Qt::Key_Right);
        QCOMPARE(chart.model().find(task.id)->start, QDate(2026, 9, 21));
        QCOMPARE(chart.model().find(task.id)->duration, 3);
        QTest::keyClick(&canvas, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(chart.model().find(task.id)->start, QDate(2026, 9, 28));
        QTest::keyClick(&canvas, Qt::Key_Left);
        QCOMPARE(chart.model().find(task.id)->start, QDate(2026, 9, 25));
    }
    // The label column on the canvas is a band of the page at its left edge (v0.65), scrolling
    // with the page like the timeline and utilisation bands, the chart's days beginning after
    // it. A click on a name selects that row's item; a double-click renames it. View ▸ Show
    // Label Column is one undo step.
    void labelColumnIsABandOfTheCanvasPage()
    {
        const QDate monday(2026, 9, 21);
        ChartModel m = ChartModel::makeNew(monday);
        m.items.clear();
        auto add = [&](ItemKind kind, const QString &name, int row, int startDay, int duration) -> GanttItem & {
            GanttItem it = GanttItem::make(kind, monday.addDays(startDay), row);
            it.name = name;
            it.duration = duration;
            m.items.push_back(it);
            return m.items.last();
        };
        const QUuid discovery = add(ItemKind::Summary, QStringLiteral("Discovery"), 0, 0, 19).id;
        add(ItemKind::Task, QStringLiteral("Stakeholder interviews"), 1, 0, 7).parent = discovery;
        add(ItemKind::Task, QStringLiteral("Requirements baseline"), 2, 5, 10).parent = discovery;
        add(ItemKind::Milestone, QStringLiteral("Signed off"), 3, 15, 0).parent = discovery;
        add(ItemKind::Text, QStringLiteral("A note"), 4, 2, 3);
        add(ItemKind::Task, QStringLiteral("Build B"), 5, 20, 3);
        add(ItemKind::Task, QStringLiteral("Build A"), 5, 16, 3);
        m.page.showsLabelColumn = true;
        m.page.labelShowsDates = true;
        Scheduler::normalize(m);
        Document doc(ChartProject::make(m));
        CanvasView canvas(&doc);
        canvas.resize(900, 420);
        canvas.show();
        QCoreApplication::processEvents();

        const ChartMetrics cm = ChartMetrics::forModel(doc.model());
        const auto layout = LabelColumn::layout(doc.model(), cm);
        QVERIFY(layout);
        // At the page's left edge, the chart's first day just after it.
        QRectF column = canvas.labelColumnRect();
        QCOMPARE(column.width(), layout->width());
        QCOMPARE(column.left(), 0.0);
        QCOMPARE(cm.xForDate(cm.origin), column.right() + LabelColumn::kGap);
        QCOMPARE(column.top(), cm.headerTop());
        QCOMPARE(column.bottom(), cm.chartBottom());

        // Scrolled right, it scrolls with the page rather than staying in view.
        canvas.scrollToPage(QPointF(400, canvas.visiblePageRect().top() + 30));
        QCoreApplication::processEvents();
        column = canvas.labelColumnRect();
        QCOMPARE(column.left(), 0.0);
        QVERIFY(canvas.visiblePageRect().left() > column.right());
        canvas.scrollToPage(QPointF(0, cm.headerTop()));
        QCoreApplication::processEvents();

        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty()) {
            QVERIFY(canvas.grab().save(dir + QStringLiteral("/labelColumnCanvas.png")));
            QFile file(dir + QStringLiteral("/labelColumnPicture.png"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(ChartPicture::data(doc.model(), ChartPicture::Format::Png));
        }

        // A click on "Stakeholder interviews", where nothing lies beneath it on the chart.
        const QPointF visible = canvas.visiblePageRect().topLeft();
        const QPoint onRow1 = (QPointF(column.left() + 20, cm.yForRow(1) + cm.rowHeight / 2) - visible).toPoint();
        QTest::mouseClick(canvas.viewport(), Qt::LeftButton, {}, onRow1);
        QCOMPARE(doc.selection().items, (QList<QUuid>{named(doc.model(), QStringLiteral("Stakeholder interviews")).id}));
        // A shared row selects both its items.
        const QPoint onRow5 = (QPointF(column.left() + 20, cm.yForRow(5) + cm.rowHeight / 2) - visible).toPoint();
        QTest::mouseClick(canvas.viewport(), Qt::LeftButton, {}, onRow5);
        QCOMPARE(doc.selection().items.size(), 2);
        // A double-click renames the row's item.
        const QPoint onRow3 = (QPointF(column.left() + 20, cm.yForRow(3) + cm.rowHeight / 2) - visible).toPoint();
        QTest::mouseDClick(canvas.viewport(), Qt::LeftButton, {}, onRow3);
        auto *editor = canvas.findChild<QPlainTextEdit *>();
        QVERIFY(editor && editor->isVisible());
        QCOMPARE(editor->toPlainText(), QStringLiteral("Signed off"));
        QTest::keyClick(editor, Qt::Key_Escape);
        QCoreApplication::processEvents();

        // View ▸ Show Label Column.
        MainWindow w;
        QAction *toggle = nullptr;
        for (QMenu *menu : w.findChildren<QMenu *>())
            for (QAction *a : menu->actions())
                if (a->text() == QStringLiteral("Show &Label Column"))
                    toggle = a;
        QVERIFY(toggle);
        toggle->trigger();
        QVERIFY(w.document()->model().page.showsLabelColumn);
        QCOMPARE(w.document()->undoStack()->undoText(), QStringLiteral("Show Label Column"));
    }

    // Closing a canvas while a rename is open doesn't crash: the editor losing focus as the
    // canvas's widgets are torn down mustn't call back into it, so a canvas deleted on its
    // own drops the rename.
    void closingMidRenameIsSafe()
    {
        const QDate monday(2026, 9, 21);
        ChartModel m = ChartModel::makeNew(monday);
        m.items.clear();
        GanttItem task = GanttItem::make(ItemKind::Task, monday, 0);
        task.name = QStringLiteral("Design");
        task.duration = 5;
        m.items.push_back(task);
        Document doc(ChartProject::make(m));
        {
            // The canvas as its own window, as in a test: ~QWidget hides it only after
            // ~CanvasView has run, and the hide takes the editor's focus.
            CanvasView canvas(&doc);
            canvas.resize(600, 300);
            canvas.show();
            QVERIFY(QTest::qWaitForWindowExposed(&canvas));
            canvas.activateWindow();
            doc.setSelection(Selection::ofItems({task.id}));
            canvas.setFocus();
            QTest::keyClick(&canvas, Qt::Key_X);
            auto *editor = canvas.findChild<QPlainTextEdit *>();
            QVERIFY(editor && editor->isVisible());
            QVERIFY(editor->hasFocus());
        }
        QCOMPARE(doc.model().find(task.id)->name, QStringLiteral("Design"));
        {
            auto *window = new QWidget;
            auto *canvas = new CanvasView(&doc, window);
            canvas->resize(600, 300);
            window->show();
            QVERIFY(QTest::qWaitForWindowExposed(window));
            window->activateWindow();
            doc.setSelection(Selection::ofItems({task.id}));
            canvas->setFocus();
            QTest::keyClick(canvas, Qt::Key_Y);
            QVERIFY(canvas->findChild<QPlainTextEdit *>());
            // Deleting the window around it, still showing. Qt hides a window before
            // tearing down its children, so the editor's focus-out commits while the canvas
            // is still whole.
            delete window;
        }
        QCoreApplication::processEvents();
        QCOMPARE(doc.model().find(task.id)->name, QStringLiteral("y"));

        // A window, though, commits the rename before it closes, so its save question
        // counts it (answered Discard here).
        auto *w = new MainWindow;
        w->show();
        QVERIFY(QTest::qWaitForWindowExposed(w));
        w->activateWindow();
        auto *canvas = w->findChild<CanvasView *>();
        QVERIFY(canvas);
        w->document()->apply(QStringLiteral("Add"), [&](ChartModel &cm) { cm.items.push_back(task); });
        const QUuid first = task.id;
        w->document()->setSelection(Selection::ofItems({first}));
        canvas->setFocus();
        QTest::keyClick(canvas, Qt::Key_Z);
        QVERIFY(canvas->findChild<QPlainTextEdit *>());
        bool asked = false;
        QTimer::singleShot(0, [&] {
            for (QWidget *top : QApplication::topLevelWidgets())
                if (auto *box = qobject_cast<QMessageBox *>(top)) {
                    asked = true;
                    box->button(QMessageBox::Discard)->click();
                }
        });
        QVERIFY(w->close());
        QVERIFY(asked);
        QCOMPARE(w->document()->model().find(first)->name, QStringLiteral("z"));
        delete w;
        QCoreApplication::processEvents();
    }

    // Templates (docs/spec/templates.md): File ▸ New from Template… opens the chooser on this
    // week with the first chosen, and Return, a double-click, or Choose starts an untitled
    // chart from it, in place of an untouched new one.
    void templateChooserStartsAChart()
    {
        QTemporaryDir dir;
        qputenv("GANTLETT_TEMPLATES_DIR", dir.path().toLocal8Bit());
        ChartProject plan = ChartProject::make(pictureChart());
        plan.activeChart().items[0].percentComplete = 0.5;
        QCOMPARE(FileFormat::save(dir.filePath("Ours.gantt"), plan), QString());
        QFile file(dir.filePath("Ours.gantt"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        file.close();

        const auto windows = [] {
            QList<MainWindow *> out;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *m = qobject_cast<MainWindow *>(w); m && m->isVisible())
                    out << m;
            return out;
        };
        QVERIFY(windows().isEmpty());
        QPointer<MainWindow> blank = new MainWindow;
        blank->show();
        QAction *open = nullptr;
        for (QAction *a : blank->findChildren<QAction *>())
            if (a->shortcut() == QKeySequence("Ctrl+Shift+N"))
                open = a;
        QVERIFY(open);
        QCOMPARE(open->text().remove('&'), QStringLiteral("New from Template…"));
        open->trigger();
        const auto findChooser = [] {
            TemplateChooser *found = nullptr;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *c = qobject_cast<TemplateChooser *>(w); c && c->isVisible())
                    found = c;
            return found;
        };
        QPointer<TemplateChooser> chooser = findChooser();
        QVERIFY(chooser);
        QVERIFY(QTest::qWaitForWindowExposed(chooser));
        QVERIFY(chooser->selected());
        QCOMPARE(chooser->selected()->name, QStringLiteral("Simple Project"));
        QCOMPARE(chooser->findChild<QDateEdit *>()->date(), QDate::currentDate());
        const auto tile = [&](const QString &name) {
            QAbstractButton *found = nullptr;
            for (QAbstractButton *b : chooser->findChildren<QAbstractButton *>())
                if (b->isCheckable() && b->isVisible() && b->text() == name)
                    found = b;
            return found;
        };
        for (const char *name : {"Simple Project", "Product Launch", "Software Release", "Event", "Roadmap", "Ours"})
            QVERIFY2(tile(name), name);
        QTest::qWait(300); // the pictures
        const QString shots = qEnvironmentVariable("GANTLETT_SHOTS");
        if (!shots.isEmpty())
            QVERIFY(chooser->grab().save(shots + QStringLiteral("/template-chooser.png")));

        // Return takes the first, in the week picked, and the blank window gives way to it.
        chooser->findChild<QDateEdit *>()->setDate(QDate(2027, 3, 3));
        QTest::keyClick(tile("Simple Project"), Qt::Key_Return);
        QVERIFY(!chooser || !chooser->isVisible());
        QCOMPARE(windows().size(), 1);
        MainWindow *started = windows().first();
        QVERIFY(started != blank);
        QCOMPARE(started->document()->model().projectStart, QDate(2027, 3, 1));
        QCOMPARE(started->document()->filePath(), QString());
        QVERIFY(started->windowTitle().startsWith("Untitled"));
        QCOMPARE(started->suggestedTemplateName(), QString()); // a built-in's name can't be used
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!blank);

        // One of the person's own, by a double-click, beside the chart that's now open. Its
        // file is untouched by what's done to the chart.
        chooser = TemplateChooser::show(started);
        QCOMPARE(chooser->findChild<QDateEdit *>()->date(), QDate::currentDate());
        QTest::mouseClick(tile("Ours"), Qt::LeftButton);
        QCOMPARE(chooser->selected()->name, QStringLiteral("Ours"));
        QTest::mouseDClick(tile("Ours"), Qt::LeftButton);
        QCOMPARE(windows().size(), 2);
        MainWindow *ours = windows().first() == started ? windows().last() : windows().first();
        QCOMPARE(ours->suggestedTemplateName(), QStringLiteral("Ours"));
        QCOMPARE(ours->document()->model().items.first().percentComplete, 0.0);
        ours->document()->apply(QStringLiteral("Delete"), [](ChartModel &m) { m.items.clear(); });
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        ours->document()->markSaved();

        // Files come and go in the folder while the chooser is up; Escape closes it.
        chooser = TemplateChooser::show(started);
        QVERIFY(tile("Ours"));
        QTest::mouseClick(tile("Ours"), Qt::LeftButton);
        QVERIFY(QFile::rename(dir.filePath("Ours.gantt"), dir.filePath("Theirs.gantt")));
        chooser->reload();
        QVERIFY(!tile("Ours"));
        QVERIFY(tile("Theirs"));
        QCOMPARE(chooser->selected()->name, QStringLiteral("Simple Project"));
        QTest::keyClick(chooser, Qt::Key_Escape);
        QVERIFY(!chooser || !chooser->isVisible());
        QCOMPARE(windows().size(), 2);
        ours->close();
        started->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QSettings().remove(QStringLiteral("window")); // closing them kept their layout
        qunsetenv("GANTLETT_TEMPLATES_DIR");
    }

    // One of the person's own has Rename… and Delete… in its context menu, Delete asking first;
    // a built-in has no menu.
    void templateChooserRenamesAndDeletes()
    {
        QTemporaryDir dir;
        qputenv("GANTLETT_TEMPLATES_DIR", dir.path().toLocal8Bit());
        QCOMPARE(FileFormat::save(dir.filePath("Ours.gantt"), ChartProject::make(pictureChart())), QString());
        QPointer<TemplateChooser> chooser = TemplateChooser::show(nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(chooser));
        // Right-clicks `name`, picks `command`, and answers what it asks; returns what was seen.
        const auto pick = [&](const QString &name, const QString &command, const QString &answer) {
            QStringList seen;
            QTimer answers;
            connect(&answers, &QTimer::timeout, this, [&] {
                if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                    for (QAction *a : menu->actions())
                        if (a->text() == command) {
                            seen << command;
                            menu->setActiveAction(a);
                            QTest::keyClick(menu, Qt::Key_Return);
                            return;
                        }
                } else if (auto *input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    seen << input->textValue();
                    input->setTextValue(answer);
                    input->accept();
                } else if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    seen << box->text();
                    for (QAbstractButton *b : box->buttons())
                        if (b->text().remove('&') == answer)
                            b->click();
                }
            });
            answers.start(10);
            for (QAbstractButton *b : chooser->findChildren<QAbstractButton *>())
                if (b->isCheckable() && b->isVisible() && b->text() == name) {
                    QContextMenuEvent e(QContextMenuEvent::Mouse, b->rect().center(), b->mapToGlobal(b->rect().center()));
                    QApplication::sendEvent(b, &e);
                    break;
                }
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return seen;
        };
        const auto names = [] {
            QStringList out;
            for (const ChartTemplate &t : TemplateLibrary().templates())
                out << t.name;
            return out;
        };
        QCOMPARE(pick("Event", "Rename…", {}), QStringList());
        QCOMPARE(pick("Ours", "Rename…", "Theirs"), QStringList({"Rename…", "Ours"}));
        QCOMPARE(names(), QStringList{"Theirs"});
        QCOMPARE(pick("Theirs", "Delete…", "Cancel"), QStringList({"Delete…", "Delete “Theirs”?"}));
        QCOMPARE(names(), QStringList{"Theirs"});
        QCOMPARE(pick("Theirs", "Delete…", "Delete"), QStringList({"Delete…", "Delete “Theirs”?"}));
        QCOMPARE(names(), QStringList());
        chooser->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        qunsetenv("GANTLETT_TEMPLATES_DIR");
    }

    // File ▸ Save as Template… names one after its file, asks before replacing, refuses a
    // built-in's name, and leaves the document as it was.
    void saveAsTemplateFromTheMenu()
    {
        QTemporaryDir dir;
        qputenv("GANTLETT_TEMPLATES_DIR", dir.path().toLocal8Bit());
        ChartProject plan = ChartProject::make(pictureChart());
        plan.activeChart().items[0].percentComplete = 0.5;
        MainWindow window(plan, QStringLiteral("/nowhere/House plan.gantt"));
        window.setAttribute(Qt::WA_DeleteOnClose, false);
        QAction *save = nullptr;
        for (QAction *a : window.findChildren<QAction *>())
            if (a->text().remove('&') == QStringLiteral("Save as Template…"))
                save = a;
        QVERIFY(save);

        QStringList asked;
        // Answers the name with `name` (or the one offered), then each message box with `button`.
        const auto saveAs = [&](const QString &name, const QString &button) {
            asked.clear();
            QTimer answers;
            connect(&answers, &QTimer::timeout, this, [&] {
                QWidget *modal = QApplication::activeModalWidget();
                if (auto *input = qobject_cast<QInputDialog *>(modal)) {
                    asked << input->textValue();
                    if (!name.isNull())
                        input->setTextValue(name);
                    input->accept();
                } else if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                    asked << box->text();
                    for (QAbstractButton *b : box->buttons())
                        if (b->text().remove('&') == button)
                            b->click();
                }
            });
            answers.start(10);
            save->trigger();
        };
        const TemplateLibrary library;
        saveAs({}, {});
        QCOMPARE(asked, QStringList{"House plan"});
        QCOMPARE(library.templates().size(), 1);
        QCOMPARE(library.templates().first().project.activeChart().items[0].percentComplete, 0.0);
        QCOMPARE(window.document()->model().items[0].percentComplete, 0.5);
        QVERIFY(!window.document()->isModified());

        window.document()->apply(QStringLiteral("Delete"), [](ChartModel &m) { m.items.removeFirst(); });
        saveAs(QStringLiteral("house PLAN"), QStringLiteral("Cancel"));
        QCOMPARE(asked, QStringList({"House plan", "Replace “House plan”?"}));
        QCOMPARE(library.templates().first().project.activeChart().items.size(), 2);
        saveAs({}, QStringLiteral("Replace"));
        QCOMPARE(library.templates().size(), 1);
        QCOMPARE(library.templates().first().project.activeChart().items.size(), 1);

        saveAs(QStringLiteral("event"), QStringLiteral("OK"));
        QCOMPARE(asked.last(), TemplateLibrary::builtInNameMessage("Event"));
        saveAs(QStringLiteral("Second"), {});
        QCOMPARE(window.suggestedTemplateName(), QStringLiteral("Second"));
        QCOMPARE(library.templates().size(), 2);
        qunsetenv("GANTLETT_TEMPLATES_DIR");
    }

    // Swimlanes on the canvas (docs/spec/swimlanes.md): added from the menu and the palette,
    // named by typing, dragged by the heading and its bottom edge, and edited in the inspector,
    // each one undo step.
    void severalBaselinesFromTheMenuAndInspector()
    {
        const QDate monday(2026, 9, 21);
        ChartModel m = ChartModel::makeNew(monday);
        GanttItem build = GanttItem::make(ItemKind::Task, monday, 0);
        build.name = QStringLiteral("Build");
        build.duration = 5;
        m.items = {build};
        MainWindow w(ChartProject::make(m));
        w.resize(1300, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        Document *doc = w.document();
        auto *inspector = w.findChild<Inspector *>();
        const auto settle = [] {
            QCoreApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // pages a rebuild replaced
        };
        const auto undoText = [&] { return doc->undoStack()->undoText(); };
        const auto names = [&] {
            QStringList out;
            for (const ChartBaseline &b : Baseline::all(doc->model()))
                out << (b.isCompared() ? QStringLiteral("*") : QString()) + b.name;
            return out;
        };
        const auto press = [&](const char *name) {
            inspector->findChild<QPushButton *>(QLatin1String(name))->click();
            settle();
        };
        auto *add = w.findChild<QAction *>(QStringLiteral("addBaseline"));
        auto *compareWith = w.findChild<QMenu *>(QStringLiteral("compareBaseline"));
        doc->setSelection(Selection::ofBackground());
        settle();

        // With none there's only Set Baseline.
        QVERIFY(!compareWith->menuAction()->isEnabled());
        QVERIFY(!inspector->findChild<QPushButton *>(QStringLiteral("addBaseline")));
        QVERIFY(!inspector->findChild<QLineEdit *>(QStringLiteral("baselineName")));
        press("updateBaseline");
        QCOMPARE(names(), QStringList{"*Baseline"});
        QVERIFY(doc->model().showsBaseline);
        QVERIFY(!inspector->findChild<QComboBox *>(QStringLiteral("comparedBaseline")));

        doc->apply(QStringLiteral("Move"), [&](ChartModel &c) { c.items[0].start = monday.addDays(2); });
        add->trigger();
        settle();
        QCOMPARE(undoText(), QStringLiteral("Add Baseline"));
        QCOMPARE(names(), (QStringList{"Baseline 1", "*Baseline 2"}));

        // The menu lists them, the one compared ticked.
        QVERIFY(compareWith->menuAction()->isEnabled());
        emit compareWith->aboutToShow();
        QCOMPARE(compareWith->actions().size(), 2);
        QVERIFY(!compareWith->actions()[0]->isChecked() && compareWith->actions()[1]->isChecked());
        compareWith->actions()[0]->trigger();
        settle();
        QCOMPARE(undoText(), QStringLiteral("Compare Baseline"));
        QCOMPARE(names(), (QStringList{"*Baseline 1", "Baseline 2"}));
        auto *combo = inspector->findChild<QComboBox *>(QStringLiteral("comparedBaseline"));
        QCOMPARE(combo->currentText(), QStringLiteral("Baseline 1"));

        // Naming the one compared; a blank name is refused.
        auto *name = inspector->findChild<QLineEdit *>(QStringLiteral("baselineName"));
        QCOMPARE(name->text(), QStringLiteral("Baseline 1"));
        name->setText(QStringLiteral("Kickoff"));
        QTest::keyClick(name, Qt::Key_Return);
        settle();
        QCOMPARE(undoText(), QStringLiteral("Rename Baseline"));
        QCOMPARE(names(), (QStringList{"*Kickoff", "Baseline 2"}));
        const int steps = doc->undoStack()->count();
        name->setText(QStringLiteral("  "));
        QTest::keyClick(name, Qt::Key_Return);
        settle();
        QCOMPARE(name->text(), QStringLiteral("Kickoff"));
        QCOMPARE(doc->undoStack()->count(), steps);
        shoot(*name->parentWidget(), QStringLiteral("inspector-chart-baselines")); // the whole page, not what's scrolled to

        // An item says which it's measured against.
        doc->setSelection(Selection::ofItems({build.id}));
        settle();
        QCOMPARE(inspector->findChild<QLabel *>(QStringLiteral("comparedWith"))->text(), QStringLiteral("Kickoff"));
        shoot(*inspector, QStringLiteral("inspector-item-baselines"));
        doc->setSelection(Selection::ofBackground());
        settle();

        // Choosing another in the inspector, then clearing it leaves the other compared.
        combo = inspector->findChild<QComboBox *>(QStringLiteral("comparedBaseline"));
        combo->setCurrentIndex(1);
        emit combo->activated(1);
        settle();
        QCOMPARE(names(), (QStringList{"Kickoff", "*Baseline 2"}));
        QCOMPARE(inspector->findChild<QLineEdit *>(QStringLiteral("baselineName"))->text(), QStringLiteral("Baseline 2"));
        press("clearBaseline");
        QCOMPARE(names(), QStringList{"*Kickoff"});
        QVERIFY(!compareWith->menuAction()->isEnabled());
        doc->undoStack()->undo();
        settle();
        QCOMPARE(names(), (QStringList{"Kickoff", "*Baseline 2"}));
    }

    void swimlanesOnTheCanvasAndInspector()
    {
        const QDate monday(2026, 9, 21);
        ChartModel m = ChartModel::makeNew(monday);
        m.items.clear();
        QList<QUuid> ids;
        for (int i = 0; i < 5; ++i) {
            GanttItem it = GanttItem::make(ItemKind::Task, monday.addDays(i), i);
            it.name = QStringLiteral("Task %1").arg(i + 1);
            it.duration = 6;
            ids << it.id;
            m.items.push_back(it);
        }
        MainWindow w(ChartProject::make(m));
        w.resize(1300, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        auto lanes = [&] { return doc->model().swimlanes; };
        auto undoText = [&] { return doc->undoStack()->undoText(); };
        auto action = [&](const QString &text) {
            for (QMenu *menu : w.menuBar()->findChildren<QMenu *>())
                for (QAction *a : menu->actions())
                    if (a->text() == text)
                        return a;
            return static_cast<QAction *>(nullptr);
        };
        QVERIFY(!action(QStringLiteral("Swimlanes from Phases"))->isEnabled());

        // Round what's selected, then named by typing.
        doc->setSelection(Selection::ofItems({ids[0], ids[1]}));
        action(QStringLiteral("Swimlane"))->trigger();
        QCoreApplication::processEvents();
        QCOMPARE(lanes().size(), 1);
        QCOMPARE(undoText(), QStringLiteral("Add Swimlane"));
        QCOMPARE(doc->selection(), Selection::ofSwimlane(lanes()[0].id));
        QTest::keyClick(canvas, 'D');
        QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("esign"));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QCoreApplication::processEvents();
        QCOMPARE(lanes()[0].name, QStringLiteral("Design"));
        QCOMPARE(undoText(), QStringLiteral("Rename Swimlane"));

        // The palette's last tile adds one round the rest.
        doc->setSelection(Selection::ofItems({ids[2], ids[3], ids[4]}));
        QToolButton *tile = nullptr;
        for (QToolButton *b : w.findChild<Palette *>()->findChildren<QToolButton *>())
            if (b->text() == QStringLiteral("Swimlane"))
                tile = b;
        QVERIFY(tile);
        QTest::mouseDClick(tile, Qt::LeftButton);
        QCoreApplication::processEvents();
        QCOMPARE(lanes().size(), 2);
        QCOMPARE(lanes()[1].row, 2);
        QCOMPARE(lanes()[1].rows, 3);

        auto at = [&](int lane, bool edge) {
            const auto layout = SwimlaneLayout::layout(doc->model(), canvas->metrics());
            const QRectF r = layout->blocks[lane].rect;
            const QPointF page = edge ? QPointF(r.center().x(), r.bottom()) : r.center();
            return (page - canvas->visiblePageRect().topLeft()).toPoint();
        };
        const int row = int(canvas->metrics().rowHeight);
        auto drag = [&](const QPoint &from, int distance) {
            QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(canvas->viewport(), from + QPoint(0, distance / 2));
            QTest::mouseMove(canvas->viewport(), from + QPoint(0, distance));
            const ChartModel shown = canvas->displayedModel();
            QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, from + QPoint(0, distance));
            QCoreApplication::processEvents();
            return shown;
        };
        // A click only selects, even on a row something is on.
        const int edits = doc->undoStack()->count();
        QTest::mouseClick(canvas->viewport(), Qt::LeftButton, {}, at(0, false));
        QCOMPARE(doc->selection(), Selection::ofSwimlane(lanes()[0].id));
        QCOMPARE(doc->undoStack()->count(), edits);
        // Its heading past the next: what the drag showed is what it leaves.
        ChartModel shown = drag(at(0, false), row * 2);
        QCOMPARE(undoText(), QStringLiteral("Move Swimlane"));
        QCOMPARE(lanes()[1].name, QStringLiteral("Design"));
        QCOMPARE(doc->model().find(ids[0])->row, 3);
        QCOMPARE(shown.swimlanes, lanes());
        QVERIFY(shown.items == doc->model().items);
        QCOMPARE(doc->undoStack()->count(), edits + 1);
        // Its edge.
        shown = drag(at(0, true), row);
        QCOMPARE(undoText(), QStringLiteral("Resize Swimlane"));
        QCOMPARE(lanes()[0].rows, 4);
        QCOMPARE(doc->model().find(ids[0])->row, 4);
        QCOMPARE(shown.swimlanes, lanes());
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
            QVERIFY(w.grab().save(dir + QStringLiteral("/swimlanes.png")));
        // Escape partway leaves it as it was.
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, at(0, false));
        QTest::mouseMove(canvas->viewport(), at(0, false) + QPoint(0, row * 4));
        QTest::keyClick(canvas, Qt::Key_Escape);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, at(0, false) + QPoint(0, row * 4));
        QCOMPARE(doc->undoStack()->count(), edits + 2);

        // A double-click on the heading renames, and Escape gives that up.
        QTest::mouseDClick(canvas->viewport(), Qt::LeftButton, {}, at(1, false));
        QPlainTextEdit *editor = nullptr; // the first rename's may still be waiting to be deleted
        for (QPlainTextEdit *e : canvas->findChildren<QPlainTextEdit *>())
            if (e->isVisible())
                editor = e;
        QVERIFY(editor);
        QCOMPARE(editor->toPlainText(), QStringLiteral("Design"));
        QTest::keyClick(editor, Qt::Key_Escape);
        QCoreApplication::processEvents();

        // Something new goes in the selected lane, on its free row.
        doc->setSelection(Selection::ofSwimlane(lanes()[0].id));
        canvas->insertKind(ItemKind::Task);
        QCOMPARE(doc->model().items.last().row, 3);
        QCOMPARE(undoText(), QStringLiteral("Add Task"));

        // The inspector: its height, colour, and place.
        const QUuid design = lanes()[1].id;
        doc->setSelection(Selection::ofSwimlane(design));
        QCoreApplication::processEvents();
        auto *inspector = w.findChild<Inspector *>();
        auto field = [&](const char *name) { return inspector->findChild<QWidget *>(QString::fromLatin1(name)); };
        auto *rows = qobject_cast<QSpinBox *>(field("swimlaneRows"));
        QVERIFY(rows);
        QCOMPARE(rows->value(), 2);
        rows->setValue(3);
        QCOMPARE(doc->model().findSwimlane(design)->rows, 3);
        auto *name = qobject_cast<QLineEdit *>(field("swimlaneName"));
        QVERIFY(name);
        QCOMPARE(name->text(), QStringLiteral("Design"));
        auto button = [&](const QString &text) {
            for (QPushButton *b : inspector->findChildren<QPushButton *>())
                if (b->text() == text && b->isVisibleTo(inspector))
                    return b;
            return static_cast<QPushButton *>(nullptr);
        };
        QVERIFY(!button(QStringLiteral("Move Down"))->isEnabled());
        button(QStringLiteral("Move Up"))->click();
        QCOMPARE(lanes()[0].id, design);
        QVERIFY(!button(QStringLiteral("Move Up"))->isEnabled());
        if (const QString dir = qEnvironmentVariable("GANTLETT_SHOTS"); !dir.isEmpty())
            QVERIFY(inspector->grab().save(dir + QStringLiteral("/swimlaneInspector.png")));

        // The Delete key takes only the lane.
        const int items = int(doc->model().items.size());
        canvas->setFocus();
        QTest::keyClick(canvas, Qt::Key_Delete);
        QVERIFY(!doc->model().findSwimlane(design));
        QCOMPARE(undoText(), QStringLiteral("Delete Swimlane"));
        QCOMPARE(int(doc->model().items.size()), items);
        doc->undoStack()->setClean();
    }

    // Even when a wide note leaves only the schedule to be fitted (the Mac's
    // zoomToFitKeepsTheHeadingsInView).
    void swimlaneZoomToFitKeepsTheHeadingsInView()
    {
        for (const bool wide : {false, true}) {
            ChartModel m = ChartModel::makeNew(QDate(2026, 9, 21));
            m.items.clear();
            for (int i = 0; i < 6; ++i) {
                GanttItem it = GanttItem::make(ItemKind::Task, QDate(2026, 9, 21).addDays(i), i);
                it.duration = 5;
                m.items.push_back(it);
            }
            m.swimlanes = {Swimlane::make(QStringLiteral("Design"), 0, 2), Swimlane::make(QStringLiteral("Build"), 2, 3)};
            if (wide) {
                GanttItem note = GanttItem::make(ItemKind::Text, QDate(2026, 10, 21), 1);
                note.name = QStringLiteral("a very long note ").repeated(30);
                m.items.push_back(note);
            }
            Document doc(ChartProject::make(m));
            CanvasView canvas(&doc);
            canvas.resize(700, 420);
            canvas.show();
            QCoreApplication::processEvents();
            canvas.zoomToFit();
            QCoreApplication::processEvents();
            QVERIFY(canvas.visiblePageRect().left() <= 0);
        }
    }

    // Find goes to an item by name from Edit ▸ Find's strip, changing nothing in the chart
    // until it goes to one that's hidden.
    void findStrip()
    {
        ChartModel m = findChart();
        MainWindow w(ChartProject::make(m));
        w.resize(1400, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.activateWindow();
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        auto *strip = w.findChild<FindStrip *>();
        auto *field = w.findChild<QLineEdit *>(QStringLiteral("findField"));
        auto action = [&](const char *name) { return w.findChild<QAction *>(QLatin1String(name)); };
        QCOMPARE(action("find")->shortcut(), QKeySequence(QStringLiteral("Ctrl+F")));
        QCOMPARE(action("findNext")->shortcut(), QKeySequence(QStringLiteral("Ctrl+G")));
        QCOMPARE(action("findPrevious")->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+G")));
        QVERIFY(!strip->isVisible() && !action("findNext")->isEnabled());

        action("find")->trigger();
        QVERIFY(strip->isVisible());
        QCOMPARE(w.focusWidget(), field);
        QTest::keyClicks(field, QStringLiteral("paint"));
        QCOMPARE(strip->status(), QStringLiteral("1 of 2"));
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Paint hall")});
        QVERIFY(action("findNext")->isEnabled());
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Paint kitchen")});
        QCOMPARE(strip->status(), QStringLiteral("2 of 2"));
        QCOMPARE(w.focusWidget(), field);
        QTest::keyClick(field, Qt::Key_Return); // round again
        QCOMPARE(strip->status(), QStringLiteral("1 of 2"));
        action("findPrevious")->trigger();
        QCOMPARE(strip->status(), QStringLiteral("2 of 2"));
        QCOMPARE(doc->undoStack()->count(), 0);

        // Selecting something else makes that the place to go on from.
        doc->setSelection(Selection::ofItems({idOf(m, "Handover")}));
        QCOMPARE(strip->status(), QStringLiteral("2 found"));
        action("findPrevious")->trigger();
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Paint kitchen")});

        // Escape keeps what was looked for, and stepping goes on without the strip.
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(!strip->isVisible());
        QCOMPARE(w.focusWidget(), canvas);
        action("findNext")->trigger();
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Paint hall")});
        action("find")->trigger();
        QCOMPARE(field->selectedText(), QStringLiteral("paint"));

        // Typing finds one in a collapsed summary without opening it; a step does, as one edit.
        doc->apply(QStringLiteral("Collapse"), [&](ChartModel &c) { Ops::setCollapsed(c, {idOf(m, "Building")}, true); });
        doc->setSelection({});
        const int edits = doc->undoStack()->count();
        QTest::keyClicks(field, QStringLiteral("paint kit"));
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Building")});
        QCOMPARE(strip->status(), QStringLiteral("1 of 1"));
        QCOMPARE(doc->undoStack()->count(), edits);
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Paint kitchen")});
        QCOMPARE(doc->undoStack()->count(), edits + 1);
        QCOMPARE(doc->undoStack()->undoText(), QStringLiteral("Show Item"));

        field->selectAll();
        QTest::keyClicks(field, QStringLiteral("zebra"));
        QCOMPARE(strip->status(), QStringLiteral("Not found"));
        doc->undoStack()->setClean();
    }

    // View ▸ Show Filter: its choices are the chart's, each one edit, and the strip is there
    // whenever the chart is filtered.
    void filterStrip()
    {
        ChartModel m = findChart();
        MainWindow w(ChartProject::make(m));
        w.resize(1500, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.activateWindow();
        auto *canvas = w.findChild<CanvasView *>();
        Document *doc = w.document();
        auto *strip = w.findChild<FilterStrip *>();
        auto *field = w.findChild<QLineEdit *>(QStringLiteral("filterField"));
        auto *count = w.findChild<QLabel *>(QStringLiteral("filterCount"));
        auto *toggle = w.findChild<QAction *>(QStringLiteral("showFilter"));
        auto button = [&](const char *name) { return w.findChild<QToolButton *>(QLatin1String(name)); };
        QUndoStack *undo = doc->undoStack();
        QCOMPARE(toggle->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+F")));
        QVERIFY(!strip->isVisible() && !toggle->isChecked());

        toggle->trigger();
        QVERIFY(strip->isVisible() && toggle->isChecked());
        QCOMPARE(w.focusWidget(), field);
        QVERIFY(!button("filterMarker")->isEnabled()); // the chart has none
        QVERIFY(button("filterResource")->isVisible() && !button("filterShowOnly")->isVisible());
        QCOMPARE(undo->count(), 0);

        // A word typed is one edit, once it's finished.
        QTest::keyClicks(field, QStringLiteral("paint"));
        QCOMPARE(undo->count(), 0);
        QTRY_COMPARE(undo->count(), 1);
        QCOMPARE(undo->undoText(), QStringLiteral("Filter"));
        QCOMPARE(count->text(), QStringLiteral("2 match"));
        QTest::keyClicks(field, QStringLiteral(" kit"));
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(undo->count(), 2);
        QCOMPARE(count->text(), QStringLiteral("1 matches"));
        undo->undo();
        QCOMPARE(field->text(), QStringLiteral("paint"));

        // The resources, ticked in their menu, which is then named for them.
        auto pick = [&](const char *name, const QString &entry) {
            QMenu *menu = button(name)->menu();
            emit menu->aboutToShow();
            for (QAction *a : menu->actions())
                if (a->text() == entry) {
                    a->trigger();
                    return true;
                }
            return false;
        };
        QVERIFY(pick("filterResource", QStringLiteral("Ana")));
        QCOMPARE(button("filterResource")->text(), QStringLiteral("Ana"));
        QCOMPARE(count->text(), QStringLiteral("1 matches"));
        QVERIFY(pick("filterResource", QStringLiteral("Ben")));
        QCOMPARE(button("filterResource")->text(), QStringLiteral("2 resources"));
        QVERIFY(pick("filterResource", QStringLiteral("Any Resource")));
        QCOMPARE(button("filterResource")->text(), QStringLiteral("Resource"));

        // What's hidden isn't in Select All, nothing collapses, and rows are locked.
        canvas->selectAll();
        QCOMPARE(doc->selection().items.size(), 4); // two matches and their summaries
        QCOMPARE(undo->undoText(), QStringLiteral("Filter"));
        QVERIFY(!w.findChild<QAction *>(QStringLiteral("collapseAll"))->isEnabled());
        const QUuid hall = idOf(m, "Paint hall");
        const QRectF from = Geometry::frame(*doc->model().find(hall), canvas->metrics()).translated(-canvas->visiblePageRect().topLeft());
        const double day = canvas->metrics().dayWidth, row = canvas->metrics().rowHeight;
        const QPoint at = QPointF(from.left() + 1.5 * day, from.center().y()).toPoint(), to = at + QPointF(2 * day, 3 * row).toPoint();
        doc->setSelection({});
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseMove(canvas->viewport(), (at + to) / 2);
        QTest::mouseMove(canvas->viewport(), to);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, {}, to);
        QCOMPARE(doc->model().find(hall)->row, 1);
        QVERIFY(doc->model().find(hall)->start > m.find(hall)->start);

        // Going to one that's hidden, as a palette or a report does, brings it into view.
        const QUuid handover = idOf(m, "Handover");
        doc->setSelection(Selection::ofItems({handover}));
        QCOMPARE(doc->selection().items, QList<QUuid>{handover});
        QCOMPARE(undo->undoText(), QStringLiteral("Show Item"));
        QVERIFY(!Folding::compute(doc->model()).isHidden(handover));

        // Another tab has its own choices, and what was being typed doesn't follow to it.
        QTest::keyClicks(field, QStringLiteral("xyz"));
        const QUuid first = doc->project().activeSheetID;
        doc->applyProject(QStringLiteral("Add Chart"), [](ChartProject &p) { p.addSheet(); });
        QVERIFY(doc->project().activeSheetID != first);
        QTest::qWait(500);
        QVERIFY(!doc->model().isFiltered() && field->text().isEmpty() && strip->isVisible());
        doc->setActiveSheet(first);
        QCOMPARE(field->text(), QStringLiteral("paint"));

        // Done turns the filter off, even with typing pending; undo brings it and its strip back.
        QTest::keyClicks(field, QStringLiteral("s"));
        strip->close();
        QCOMPARE(undo->undoText(), QStringLiteral("Turn Off Filter"));
        QVERIFY(!strip->isVisible() && !doc->model().isFiltered());
        QCOMPARE(w.focusWidget(), canvas);
        QTest::qWait(500);
        QVERIFY(!doc->model().isFiltered());
        undo->undo();
        QVERIFY(strip->isVisible() && toggle->isChecked() && doc->model().isFiltered());
        QCOMPARE(field->text(), QStringLiteral("paint"));
        // Typing in Find goes to Find's field, though the filter's strip has just opened.
        w.findChild<QAction *>(QStringLiteral("find"))->trigger();
        auto *findField = w.findChild<QLineEdit *>(QStringLiteral("findField"));
        QCOMPARE(w.focusWidget(), findField);
        QTest::keyClicks(w.focusWidget(), QStringLiteral("units"));
        QCOMPARE(findField->text(), QStringLiteral("units"));
        auto *find = w.findChild<FindStrip *>();
        QCOMPARE(find->status(), QStringLiteral("1 of 1, hidden by the filter"));
        QTest::keyClick(findField, Qt::Key_Return);
        QCOMPARE(doc->selection().items, QList<QUuid>{idOf(m, "Fit units")});
        QCOMPARE(undo->undoText(), QStringLiteral("Show Item"));

        // In a narrow strip the three menus are one.
        strip->setMinimumWidth(0);
        strip->setMaximumWidth(strip->minimumSizeHint().width());
        QTRY_VERIFY(button("filterShowOnly")->isVisible() && !button("filterResource")->isVisible());
        undo->setClean();
    }

    // An open chart follows its file: the Mac's DocumentFileTests, case for case.
    static ChartProject filePlan(const QStringList &names)
    {
        ChartProject p = ChartProject::make();
        for (int i = 0; i < names.size(); ++i)
            addTask(p, names[i], i);
        return p;
    }
    static void addTask(ChartProject &p, const QString &name, int row)
    {
        GanttItem it;
        it.id = QUuid::createUuid();
        it.kind = ItemKind::Task;
        it.name = name;
        it.row = row;
        it.start = p.activeChart().projectStart;
        it.duration = 5;
        p.activeChart().items.append(it);
    }
    // As another program reads, edits, and writes it.
    static ChartProject edited(const ChartProject &p, const QString &name)
    {
        ChartProject copy = *FileFormat::decode(FileFormat::encode(p), {}).project;
        addTask(copy, name, 9);
        return *FileFormat::decode(FileFormat::encode(copy), {}).project;
    }
    static QStringList names(const Document &doc)
    {
        QStringList out;
        for (const GanttItem &it : doc.model().items)
            out << it.name;
        return out;
    }

    void aWindowsOwnSaveIsIgnored()
    {
        using Change = Document::ExternalChange;
        for (const ChartProject &opened :
             {filePlan({"Design"}), *FileFormat::load(QStringLiteral(GANTLETT_SAMPLES_DIR "/Autonomous Vehicle Retrofit.gantt")).project}) {
            Document doc(opened);
            QCOMPARE(doc.externalChange(opened), Change::None);
            doc.apply("Add", [](ChartModel &m) { m.items.first().name = "Renamed"; });
            const auto saved = *FileFormat::decode(FileFormat::encode(doc.project()), {}).project;
            doc.markSaved();
            QCOMPARE(doc.externalChange(saved), Change::None);
            // Nor does an edit made since turn that save into someone else's.
            doc.apply("Rename", [](ChartModel &m) { m.items.first().name = "Again"; });
            QCOMPARE(doc.externalChange(saved), Change::None);
        }
    }

    void aWindowWithNothingUnsavedReloads()
    {
        const ChartProject opened = filePlan({"Design"});
        Document doc(opened);
        const ChartProject fromServer = edited(opened, "Build");
        QCOMPARE(doc.externalChange(fromServer), Document::ExternalChange::Reload);
        doc.reload(fromServer);
        QCOMPARE(names(doc), QStringList({"Design", "Build"}));
        QVERIFY(!doc.isModified());
        QCOMPARE(doc.externalChange(fromServer), Document::ExternalChange::None);
        // One undoable step, after which what's here isn't what's in the file.
        QCOMPARE(doc.undoStack()->undoText(), QStringLiteral("Reload from Disk"));
        doc.undoStack()->undo();
        QCOMPARE(names(doc), QStringList({"Design"}));
        QVERIFY(doc.isModified());
    }

    void unsavedEditsAndAChangedFileConflict()
    {
        const ChartProject opened = filePlan({"Design"});
        Document doc(opened);
        doc.applyProject("Add", [](ChartProject &p) { addTask(p, "Mine", 3); });
        const ChartProject fromServer = edited(opened, "Theirs");
        QCOMPARE(doc.externalChange(fromServer), Document::ExternalChange::Conflict);
        doc.keepOver(fromServer);
        QCOMPARE(doc.externalChange(fromServer), Document::ExternalChange::None);
        // Undone to where it was opened, it still differs from the file, so it's still unsaved.
        doc.undoStack()->undo();
        QVERIFY(doc.isModified());
    }

    void switchingTabsIsntAnUnsavedEdit()
    {
        ChartProject opened = filePlan({"Design"});
        const QUuid first = opened.activeSheetID, second = opened.addSheet();
        opened.activeSheetID = first;
        Document doc(opened);
        doc.setActiveSheet(second);
        QCOMPARE(doc.externalChange(opened), Document::ExternalChange::None);
        const ChartProject fromServer = edited(opened, "Build");
        QCOMPARE(doc.externalChange(fromServer), Document::ExternalChange::Reload);
        doc.reload(fromServer);
        QCOMPARE(doc.project().activeSheetID, second);
    }

    void theWatcherFollowsAFileThroughSafeSaves()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Plan.gantt");
        QCOMPARE(FileFormat::write(path, "one"), QString());
        FileWatcher watcher;
        watcher.setPath(path);
        QSignalSpy changed(&watcher, &FileWatcher::changed);
        // Each replaces the file, so a watch on the old one alone would miss the second.
        for (const char *text : {"two, longer", "three, longer still"}) {
            changed.clear();
            QCOMPARE(FileFormat::write(path, text), QString());
            QTRY_COMPARE(changed.size(), 1);
        }
        // Written in place.
        changed.clear();
        QFile file(path);
        QVERIFY(file.open(QIODevice::Append));
        file.write(" and more");
        file.close();
        QTRY_COMPARE(changed.size(), 1);
        // Another file in the folder isn't this one.
        changed.clear();
        QCOMPARE(FileFormat::write(dir.filePath("Other.gantt"), "x"), QString());
        QTest::qWait(FileWatcher::kSettleMs * 3);
        QCOMPARE(changed.size(), 0);
    }

    // The same in a window: it reloads by itself, asks when there are edits, and never saves
    // over a change without asking.
    void anOpenChartFollowsItsFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Plan.gantt");
        ChartProject plan = filePlan({"Design"});
        QCOMPARE(FileFormat::save(path, plan), QString());
        QPointer<MainWindow> w = MainWindow::open(path);
        QVERIFY(w);
        Document *doc = w->document();
        plan = edited(plan, "Build");
        QCOMPARE(FileFormat::save(path, plan), QString());
        QTRY_COMPARE(names(*doc), QStringList({"Design", "Build"}));
        QVERIFY(!w->isWindowModified());

        int asked = 0;
        const auto answer = [&](const QString &button) {
            auto *timer = new QTimer(w);
            connect(timer, &QTimer::timeout, w, [&asked, timer, button] {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!box)
                    return;
                timer->stop();
                timer->deleteLater();
                ++asked;
                if (button.isEmpty())
                    box->button(QMessageBox::Cancel)->click();
                else
                    box->findChild<QPushButton *>(button)->click();
            });
            timer->start(20);
        };
        QAction *save = nullptr;
        for (QAction *a : w->findChildren<QAction *>())
            if (a->text() == QStringLiteral("&Save"))
                save = a;
        QVERIFY(save);
        const auto onDisk = [&] {
            Document d(*FileFormat::load(path).project);
            return names(d);
        };

        // Edits here and there: keeping mine replaces theirs at the next save, unasked.
        doc->applyProject("Add", [](ChartProject &p) { addTask(p, "Mine", 5); });
        answer("keepMine");
        QCOMPARE(FileFormat::save(path, edited(plan, "Theirs")), QString());
        QTRY_COMPARE(asked, 1);
        QCOMPARE(names(*doc), QStringList({"Design", "Build", "Mine"}));
        QCOMPARE(onDisk(), QStringList({"Design", "Build", "Theirs"}));
        save->trigger();
        QCOMPARE(asked, 1);
        QCOMPARE(onDisk(), QStringList({"Design", "Build", "Mine"}));
        QTest::qWait(FileWatcher::kSettleMs * 3); // its own save asks nothing
        QCOMPARE(asked, 1);

        // Saved before the change was noticed: asked first. Cancel leaves both alone.
        plan = doc->project();
        doc->applyProject("Add", [](ChartProject &p) { addTask(p, "Unsaved", 6); });
        QCOMPARE(FileFormat::save(path, edited(plan, "Server")), QString());
        answer({});
        save->trigger();
        QCOMPARE(asked, 2);
        QCOMPARE(onDisk(), QStringList({"Design", "Build", "Mine", "Server"}));
        QVERIFY(names(*doc).contains("Unsaved") && doc->isModified());
        // The file's version, which an undo takes back.
        answer("useFile");
        save->trigger();
        QCOMPARE(asked, 3);
        QCOMPARE(names(*doc), QStringList({"Design", "Build", "Mine", "Server"}));
        QVERIFY(!doc->isModified());
        doc->undoStack()->undo();
        QVERIFY(names(*doc).contains("Unsaved"));
        doc->markSaved();
        w->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QSettings().remove(QStringLiteral("window"));
    }

    // A chart opened from a Mac's Finder arrives as an event. It takes the blank window's
    // place, and opened again it's brought forward rather than opened twice.
    void aChartOpenedFromFinder()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("Plan.gantt");
        QCOMPARE(FileFormat::save(path, filePlan({"Design"})), QString());
        const auto windows = [] {
            QList<MainWindow *> out;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *m = qobject_cast<MainWindow *>(w); m && m->isVisible())
                    out << m;
            return out;
        };
        QVERIFY(windows().isEmpty());
        FileOpener opener;
        qApp->installEventFilter(&opener);
        (new MainWindow)->show();
        QFileOpenEvent event(path);
        QCoreApplication::sendEvent(qApp, &event);
        QCOMPARE(windows().size(), 1);
        MainWindow *opened = windows().first();
        QCOMPARE(names(*opened->document()), QStringList({"Design"}));
        QFileOpenEvent again(path);
        QCoreApplication::sendEvent(qApp, &again);
        QCOMPARE(windows(), QList<MainWindow *>{opened});
        opened->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QSettings().remove(QStringLiteral("window"));
    }
};

QTEST_MAIN(TestUi)
#include "tst_ui.moc"
