#include "ChartProject.h"

#include <QSet>
#include <algorithm>

ChartProject ChartProject::make(ChartModel chart)
{
    ChartProject p;
    ChartSheet sheet{QUuid::createUuid(), kDefaultSheetBaseName + QStringLiteral(" 1"), std::move(chart)};
    p.activeSheetID = sheet.id;
    p.sheets.push_back(std::move(sheet));
    p.syncTabNames();
    return p;
}

void ChartProject::syncTabNames()
{
    for (ChartSheet &s : sheets)
        s.chart.tabName = s.name;
}

int ChartProject::indexOf(const QUuid &id) const
{
    for (int i = 0; i < sheets.size(); ++i)
        if (sheets[i].id == id)
            return i;
    return -1;
}

int ChartProject::activeIndex() const { return std::max(0, indexOf(activeSheetID)); }

QString ChartProject::nextSheetName() const
{
    QSet<QString> taken;
    for (const ChartSheet &s : sheets)
        taken.insert(s.name);
    int n = 1;
    while (taken.contains(QStringLiteral("%1 %2").arg(kDefaultSheetBaseName).arg(n)))
        ++n;
    return QStringLiteral("%1 %2").arg(kDefaultSheetBaseName).arg(n);
}

QString ChartProject::copyName(const QString &name) const
{
    QSet<QString> taken;
    for (const ChartSheet &s : sheets)
        taken.insert(s.name);
    const QString base = name + QStringLiteral(" copy");
    if (!taken.contains(base))
        return base;
    int n = 2;
    while (taken.contains(QStringLiteral("%1 %2").arg(base).arg(n)))
        ++n;
    return QStringLiteral("%1 %2").arg(base).arg(n);
}

QUuid ChartProject::addSheet()
{
    // A new tab starts on the same dates as the one it's added beside, since tabs in one
    // project are usually views of the same stretch of time.
    const ChartModel &neighbour = activeChart();
    ChartModel chart = ChartModel::makeNew();
    chart.projectStart = neighbour.projectStart;
    chart.projectEnd = neighbour.projectEnd;
    chart.theme = neighbour.theme;
    ChartSheet sheet{QUuid::createUuid(), nextSheetName(), std::move(chart)};
    const QUuid id = sheet.id;
    sheets.insert(activeIndex() + 1, std::move(sheet));
    activeSheetID = id;
    syncTabNames();
    return id;
}

std::optional<QUuid> ChartProject::duplicateSheet(const QUuid &id)
{
    const int index = indexOf(id);
    if (index < 0)
        return std::nullopt;
    // Items keep their ids: ids only need to be unique within the one chart every
    // reference to them lives in.
    ChartSheet copy = sheets[index];
    copy.id = QUuid::createUuid();
    copy.name = copyName(copy.name);
    // Its objects are new ones, standing for nothing elsewhere: two for one issue would push
    // different dates to it. Resources keep theirs, being one to a chart.
    for (GanttItem &it : copy.chart.items) {
        it.external.reset();
        it.source.remove(QStringLiteral("external"));
    }
    const QUuid newID = copy.id;
    sheets.insert(index + 1, std::move(copy));
    activeSheetID = newID;
    syncTabNames();
    return newID;
}

bool ChartProject::removeSheet(const QUuid &id)
{
    const int index = indexOf(id);
    if (sheets.size() <= 1 || index < 0)
        return false;
    sheets.removeAt(index);
    // The tab that slides into its place takes over, as closing a browser tab does.
    if (activeSheetID == id)
        activeSheetID = sheets[std::min<int>(index, sheets.size() - 1)].id;
    return true;
}

bool ChartProject::renameSheet(const QUuid &id, const QString &name)
{
    const QString trimmed = name.trimmed();
    const int index = indexOf(id);
    if (trimmed.isEmpty() || index < 0 || sheets[index].name == trimmed)
        return false;
    sheets[index].name = trimmed;
    sheets[index].chart.tabName = trimmed;
    return true;
}

bool ChartProject::moveSheet(const QUuid &id, int destination)
{
    const int index = indexOf(id);
    if (index < 0)
        return false;
    const int target = std::clamp<int>(destination, 0, sheets.size() - 1);
    if (target == index)
        return false;
    sheets.move(index, target);
    return true;
}

void ChartProject::applyTheme(const ChartTheme &theme, bool restyleCustom, const QUuid &id)
{
    for (ChartSheet &sheet : sheets)
        if (themesLinked || sheet.id == id)
            sheet.chart.applyTheme(theme, restyleCustom);
}

void ChartProject::setThemesLinked(bool linked)
{
    themesLinked = linked;
    if (linked) {
        applyTheme(activeChart().theme, false, activeSheetID);
        setColorRule(activeChart().colorRule, false, activeSheetID);
    }
}
