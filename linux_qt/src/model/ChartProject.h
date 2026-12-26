#pragma once

#include "ChartModel.h"
#include "External.h"

#include <QJsonObject>
#include <optional>

// One tab of a project: an independent chart, plus the name shown on its tab.
struct ChartSheet {
    QUuid id;
    QString name;
    ChartModel chart;
    // The tab's JSON as read, less its chart; see GanttItem::source.
    QJsonObject source = {};

    bool operator==(const ChartSheet &) const = default;
};

// The complete contents of a document: its tabs, in display order, and which one is
// showing. The counterpart of the macOS app's ChartProject, with the same rules: never
// empty, new and duplicated tabs land right after the one they came from, and the names
// follow Keynote and Numbers ("Chart 2", "Plan copy", "Plan copy 2").
struct ChartProject {
    static inline const QString kDefaultSheetBaseName = QStringLiteral("Chart");

    QVector<ChartSheet> sheets;
    QUuid activeSheetID;
    // Whether the tabs share one theme, so choosing or adjusting it on any tab does the same
    // to all. The document's rather than a chart's, being about how the tabs relate.
    bool themesLinked = false;
    // Where objects on any tab come from (docs/spec/external-ids.md).
    QVector<Connection> connections;
    // The file's top-level JSON as read, for the keys this build doesn't model, so saving
    // keeps them (see FileFormat).
    QJsonObject source;

    static ChartProject make(ChartModel chart = ChartModel::makeNew());

    int activeIndex() const;
    int indexOf(const QUuid &id) const;
    const ChartSheet &activeSheet() const { return sheets[activeIndex()]; }
    const ChartModel &activeChart() const { return sheets[activeIndex()].chart; }
    ChartModel &activeChart() { return sheets[activeIndex()].chart; }

    // Tells each tab's chart the name on its tab, which its title block shows unless a
    // title is typed (the Mac's ChartSheet keeps ChartModel.tabName the same way).
    void syncTabNames();

    // "Chart N" for the lowest N no tab already has.
    QString nextSheetName() const;
    // "Plan copy", then "Plan copy 2", and so on.
    QString copyName(const QString &name) const;

    // Each returns whether anything changed, and makes the new or surviving tab active
    // where the macOS app does.
    QUuid addSheet();
    std::optional<QUuid> duplicateSheet(const QUuid &id);
    bool removeSheet(const QUuid &id);
    bool renameSheet(const QUuid &id, const QString &name);
    bool moveSheet(const QUuid &id, int destination);

    // Gives `theme` to the tab `id`, and to every tab while they're locked together.
    void applyTheme(const ChartTheme &theme, bool restyleCustom, const QUuid &id);
    // Locks the tabs' themes together or apart; locking brings every tab into line with the
    // one in front.
    void setThemesLinked(bool linked);
    // Gives `rule` to the tab `id`, and to every tab while their themes are locked.
    void setColorRule(const std::optional<ColorRule> &rule, bool restyleCustom, const QUuid &id);

    bool operator==(const ChartProject &) const = default;
};
