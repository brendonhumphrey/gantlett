#pragma once

#include <optional>

#include "doc/Document.h"
#include "render/DesignReview.h"

#include <QHash>
#include <QWidget>
#include <functional>

class FormPage;
class QLabel;
class QStackedWidget;
class QTabBar;

// The right-hand format panel. Tabbed after draw.io's Text/Style/Arrange split: scheduling
// primitives get Schedule/Text/Style, decorations get Text/Style/Arrange, a multi-selection
// gets Style/Arrange. Only the toolbar toggles its visibility; selection never does.
class Inspector : public QWidget
{
    Q_OBJECT
public:
    explicit Inspector(Document *doc, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {284, 400}; }
    // Puts the keyboard in the selected resource's Name field, its name selected, so a
    // resource just added is named by typing (v0.68).
    void focusResourceName();

signals:
    void deleteRequested();
    void groupRequested();
    void ungroupRequested();

private:
    void rebuild();
    void refresh();
    void placeScroll();
    QString structureKey() const;

    FormPage *buildSchedule();
    FormPage *buildText();
    FormPage *buildStyle(bool multi);
    FormPage *buildArrange(bool multi);
    FormPage *buildDependency();
    FormPage *buildBackground();
    // The background's Style tab: the chart's theme, chosen from a gallery and adjustable.
    FormPage *buildChartStyle();
    // Gives the tab in front `theme` (and every tab, while they're locked) as one undo step.
    void applyTheme(const QString &name, const ChartTheme &theme, bool restyle, const QString &mergeKey = {});
    // One attribute of the chart's theme changed, which makes it the chart's own variant.
    void editTheme(const QString &name, const std::function<void(ChartTheme &)> &fn, const QString &mergeKey = {});
    // A gallery theme chosen: asks keep-or-restyle when the chart has custom colours.
    void chooseTheme(const ChartTheme &theme);

public:
    // The chart's theme saved to the machine's saved themes as `name` (replacing one of that
    // name), and the chart's theme becoming it as one undo step, "Save Theme". Asks nothing:
    // the Save Theme… button asks first. Returns the problem, or empty on success.
    QString saveThemeAs(const QString &name);

private:
    void saveTheme();
    void importTheme();
    void exportTheme(const ChartTheme &theme);
    FormPage *buildResource();
    void addResourceGroups(FormPage *page);
    // The selected item's markers: a switch or level picker each, its note, and who set it.
    void addMarkerGroups(FormPage *page);
    // How often the item happens, and until when.
    void addRepeatGroup(FormPage *page);
    void addDeadlineGroup(FormPage *page);
    // A swimlane's name, colour, height, and place among the others.
    FormPage *buildSwimlane();
    // A marker's definition, picked in the markers palette.
    FormPage *buildMarker();
    // Apply `fn` to the selected marker's definition as one undo step.
    void editMarker(const QString &name, const std::function<void(MarkerDefinition &)> &fn);
    // Apply `fn` to the selected resource as one undo step.
    void editResource(const QString &name, const std::function<void(Resource &)> &fn, const QString &mergeKey = {});
    // What the selected object stands for in GitLab, if anything, and what's changed since.
    void addGitLabGroup(FormPage *page);
    // The chart's GitLab connections: what each brings in, and disconnecting.
    void addImportedFileGroup(FormPage *page, const QUuid &id);
    void addConnectionGroups(FormPage *page);
    void addDelete(FormPage *page, const QString &label = QStringLiteral("Delete"));
    // A Locked switch (Keynote's Lock), which also disables the position and size fields
    // already on the page while the object is locked.
    void addLock(FormPage *page, std::optional<QList<QWidget *>> fields = std::nullopt);
    static QList<QWidget *> lockableFields(FormPage *page);

    const GanttItem *primary() const;
    QList<QUuid> ids() const { return m_doc->selection().items; }
    // Apply `fn` to every selected item as one undo step. A mergeKey collapses a run of
    // edits to the same field (e.g. dragging a slider) into a single step.
    void edit(const QString &name, const std::function<void(GanttItem &)> &fn, const QString &mergeKey = {});

    Document *m_doc;
    // The last Check Design (v0.64): the chart as it was checked, and what was found.
    std::optional<ChartModel> m_designChecked;
    DesignReview::Review m_designReview;
    QLabel *m_title;
    QTabBar *m_tabs;
    QStackedWidget *m_stack;
    QList<FormPage *> m_pages;
    QStringList m_tabNames;
    QString m_key;
    QString m_rememberedTab;
    // How far down each tab was scrolled, by title and tab ("Task/Schedule"), so moving from
    // one task to the next keeps the group being worked on in view.
    QHash<QString, int> m_scrolls;
};
