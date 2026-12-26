#pragma once

#include "doc/Document.h"

#include <QMainWindow>
#include <QTimer>

#include <optional>

class CanvasView;
class ChartTabBar;
class FileWatcher;
class FilterStrip;
class FindStrip;
class GitLabSync;
class Importer;
class Inspector;
class Palette;
class QAction;
class QActionGroup;
class QLabel;
class QMenu;
class QSplitter;

// One document window: palette on the left, canvas in the middle, inspector on the right.
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(ChartProject project = ChartProject::make(), const QString &path = {});
    ~MainWindow() override;

    // Opens `path` in a new window (reusing this one if it is an untouched new chart), or
    // brings forward the window that already has it.
    static MainWindow *open(const QString &path, MainWindow *reuse = nullptr);

    // Shows `project` as a new, untitled chart, near `from` and in place of it when that's an
    // untouched new chart. `templateName` is the person's own template it began as, if any.
    static MainWindow *startFrom(const ChartProject &project, const QString &templateName, MainWindow *from = nullptr);

    Document *document() const { return m_doc; }

    // The name Save as Template… offers: the person's own template this chart began as or was
    // last saved as, and otherwise the file's.
    QString suggestedTemplateName() const;

    // What Help ▸ About Gantlett says, as rich text.
    static QString aboutText();

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void buildActions();
    void buildMenus();
    void buildToolbar();
    void updateTitle();
    void updateActions();
    void updateZoomLabel();
    // The window's size and columns, kept between launches.
    void restoreLayout();
    void saveLayout() const;

    void newChart();
    void saveAsTemplate();
    void openChart();
    bool save();
    bool saveAs();
    bool writeTo(const QString &path);
    void exportChart(int format);
    void exportPicture(int format);
    // Whether a picture is of the selection: asks All or Selection when something is
    // selected. Empty when the person cancelled.
    std::optional<QList<QUuid>> pictureScope(const QString &verb);
    void print();
    void about();
    bool maybeSave();
    // The file changed on disk: shows it, or asks when there are unsaved edits here too.
    void noticeFileChange();
    // The same before saving over it, which can come before the change is noticed. False when
    // the person took the file's version, or cancelled, so there's nothing to save.
    bool settleWithFile(bool saving);

    static QStringList recentFiles();
    static void addRecentFile(const QString &path);
    void fillRecentMenu();

    Document *m_doc;
    FileWatcher *m_watcher;
    QTimer m_fileRetry; // a change noticed while the person was busy
    QString m_templateName; // see suggestedTemplateName
    CanvasView *m_canvas;
    ChartTabBar *m_tabBar;
    GitLabSync *m_gitlab;
    Importer *m_importer;
    FindStrip *m_find;
    FilterStrip *m_filter;
    Palette *m_palette;
    QWidget *m_paletteColumn;
    QSplitter *m_split = nullptr, *m_leftColumn = nullptr;
    Inspector *m_inspector;
    QLabel *m_zoomLabel = nullptr;
    QMenu *m_recentMenu = nullptr;

    QAction *m_undo, *m_redo;
    QAction *m_updateFromFile = nullptr; // names the file the chart came from
    QAction *m_connectGitLab = nullptr, *m_refreshGitLab, *m_reviewGitLab = nullptr;
    QAction *m_cut, *m_copy, *m_copyChart, *m_paste, *m_delete, *m_selectAll;
    QAction *m_findNext, *m_findPrevious, *m_showFilter;
    QAction *m_copyStyle, *m_pasteStyle;
    QAction *m_distributeH, *m_distributeV, *m_sortRows, *m_removeEmptyRows;
    // Arrange ▸ Outline Level, one for each level a chart can be shown at from here (Ctrl+1 to
    // Ctrl+8; 9 and 0 are the zoom's), those it hasn't got hidden.
    QMenu *m_outlineMenu = nullptr;
    QList<QAction *> m_outlineLevels;
    QAction *m_group, *m_ungroup, *m_indent, *m_outdent, *m_collapse, *m_collapseAll, *m_expandAll, *m_removeFromSummary, *m_front, *m_back;
    QAction *m_lock = nullptr; // Arrange ▸ Lock, reading Unlock while the selection is all locked
    // Fires just after local midnight, so a chart coloured by status shows the new day's.
    QTimer *m_midnight = nullptr;
    void armMidnight();
    QAction *m_zoomIn, *m_zoomOut, *m_zoomReset, *m_zoomToFit, *m_goToToday, *m_rowTaller, *m_rowShorter;
    QAction *m_swimlanesFromPhases;
    QAction *m_toggleInspector, *m_togglePalette;
    QAction *m_resourceGraph, *m_criticalPath, *m_timeline, *m_navigator, *m_showBaseline, *m_showMarkers;
    QAction *m_titleBlock;
    QAction *m_labelColumn;
    QAction *m_hideWeekends;
    QActionGroup *m_slideFrames; // View ▸ Slide Frame, one action per SlideFrame
    QAction *m_setBaseline, *m_setBaselineSelection, *m_addBaseline, *m_clearBaseline;
    QMenu *m_compareBaseline; // Edit ▸ Compare With, filled as it opens
    void fillCompareBaselineMenu();
    QAction *m_levelChart, *m_levelSelection, *m_levelAdaptive;
};
