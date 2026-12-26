#include "ChartSnapshot.h"

#include "model/Baseline.h"
#include "model/CriticalPath.h"
#include "model/Deadlines.h"
#include "model/PlanSummary.h"
#include "render/DesignReview.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <cmath>

namespace AI::ChartSnapshot {

namespace {

// What the snapshot calls a swimlane: its name, or its id when that's shared.
QString swimlaneReference(const ChartModel &chart, const Swimlane &lane)
{
    const auto named = std::count_if(chart.swimlanes.cbegin(), chart.swimlanes.cend(),
                                     [&](const Swimlane &l) { return l.name.toLower() == lane.name.toLower(); });
    return named > 1 ? lane.id.toString(QUuid::WithoutBraces).toUpper() : lane.name;
}

const char *const kWeekdays[] = {"", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};

QString weekday(const QDate &d) { return QLatin1String(kWeekdays[d.dayOfWeek()]); }

QString horizontalName(HAlign a) { return a == HAlign::Left ? QStringLiteral("leading") : QStringLiteral("trailing"); }
QString verticalName(VAlign a) { return a == VAlign::Top ? QStringLiteral("top") : QStringLiteral("bottom"); }

std::optional<QString> encodeSnapshot(const ChartModel &chart, bool includeNotesAndDates, bool scheduleOnly, int itemLimit,
                                      bool includeDesignReview = false)
{
    QVector<QPair<QString, const GanttItem *>> included;
    for (int i = 0; i < chart.items.size(); ++i) {
        if (itemLimit >= 0 && included.size() >= itemLimit)
            break;
        const GanttItem &it = chart.items[i];
        if (scheduleOnly && !(Kinds::isSchedule(it.kind) || it.kind == ItemKind::TimeBar))
            continue;
        included.push_back({QStringLiteral("#%1").arg(i + 1), &it});
    }
    auto handleOf = [&](const QUuid &id) -> QString {
        const int i = chart.indexOf(id);
        return i < 0 ? QString() : QStringLiteral("#%1").arg(i + 1);
    };
    auto resourceHandleOf = [&](const QUuid &id) -> QString {
        for (int i = 0; i < chart.resources.size(); ++i)
            if (chart.resources[i].id == id)
                return QStringLiteral("@%1").arg(i + 1);
        return {};
    };
    auto day = [&](const QDate &d) { return double(chart.projectStart.daysTo(d)); };

    const CriticalPathAnalysis critical = CriticalPathAnalysis::compute(chart);
    QJsonArray items;
    QSet<QUuid> includedIDs;
    for (const auto &[handle, it] : included) {
        includedIDs.insert(it->id);
        QJsonObject o{{QStringLiteral("h"), handle},
                      {QStringLiteral("kind"), Kinds::key(it->kind)},
                      {QStringLiteral("name"), it->name},
                      {QStringLiteral("row"), it->row},
                      {QStringLiteral("startDay"), day(it->start)}};
        const int duration = Kinds::hasPointWidth(it->kind) ? int(std::lround(it->widthPoints / 36)) : it->duration;
        // A task with resources counts its duration in working days, with the calendar days
        // they take beside it.
        if (chart.isWorkingDayTask(*it) && it->workDays) {
            o.insert(QStringLiteral("durationDays"), *it->workDays);
            o.insert(QStringLiteral("spanDays"), it->duration);
        } else if (duration != 0) {
            o.insert(QStringLiteral("durationDays"), duration);
        }
        if (includeNotesAndDates) {
            o.insert(QStringLiteral("date"), it->start.toString(Qt::ISODate));
            if (!it->notes.isEmpty())
                o.insert(QStringLiteral("notes"), it->notes);
        }
        // A palette slot, its own hex colour, or nothing when it takes its kind's theme colour.
        switch (it->themeColor.source) {
        case ThemeColor::Source::KindDefault: break;
        case ThemeColor::Source::Palette: o.insert(QStringLiteral("color"), it->themeColor.key()); break;
        case ThemeColor::Source::Custom: o.insert(QStringLiteral("color"), it->color.name(QColor::HexRgb).toUpper()); break;
        }
        if (it->sizeScale != 1)
            o.insert(QStringLiteral("sizeScale"), it->sizeScale);
        if (it->rotation != 0)
            o.insert(QStringLiteral("rotation"), it->rotation);
        if (it->text.hAlign && *it->text.hAlign != HAlign::Center)
            o.insert(QStringLiteral("horizontalTextAlign"), horizontalName(*it->text.hAlign));
        if (it->text.vAlign && *it->text.vAlign != VAlign::Middle)
            o.insert(QStringLiteral("verticalTextAlign"), verticalName(*it->text.vAlign));
        if (it->heightRows != 1)
            o.insert(QStringLiteral("heightRows"), it->heightRows);
        if (it->kind == ItemKind::Box || it->kind == ItemKind::Arrow)
            o.insert(QStringLiteral("lineWeight"), it->lineWeight);
        if (it->kind == ItemKind::Box && !it->isFilled)
            o.insert(QStringLiteral("filled"), false);
        if (it->kind == ItemKind::Box && it->gradient)
            o.insert(QStringLiteral("gradient"), QJsonObject{{QStringLiteral("color"), it->gradient->color.name(QColor::HexRgb).toUpper()},
                                                             {QStringLiteral("angle"), it->gradient->angle}});
        // The swimlane its row is in, when it's in one.
        if (const Swimlane *lane = it->kind == ItemKind::TimeBar ? nullptr : Swimlanes::at(chart.swimlanes, it->row))
            o.insert(QStringLiteral("lane"), swimlaneReference(chart, *lane));
        if (!it->parent.isNull())
            if (const QString p = handleOf(it->parent); !p.isEmpty())
                o.insert(QStringLiteral("parent"), p);
        QJsonArray resources;
        for (const QUuid &r : it->resourceIDs)
            if (const QString h = resourceHandleOf(r); !h.isEmpty())
                resources.append(h);
        if (!resources.isEmpty())
            o.insert(QStringLiteral("resources"), resources);
        if (it->allocatedHours)
            o.insert(QStringLiteral("allocatedHours"), *it->allocatedHours);
        // As a percentage, where above 0 (a summary's rolled up), whole when it's whole.
        if (const double pct = std::round(it->percentComplete * 10000) / 100; pct > 0) {
            if (pct == std::round(pct))
                o.insert(QStringLiteral("percentComplete"), qint64(pct));
            else
                o.insert(QStringLiteral("percentComplete"), pct);
        }
        if (const auto slack = critical.slack(it->id))
            o.insert(QStringLiteral("slackDays"), *slack);
        if (it->showsOnTimeline)
            o.insert(QStringLiteral("onTimeline"), true);
        if (it->isLocked)
            o.insert(QStringLiteral("locked"), true);
        // Present only when the item places its label itself.
        if (it->labelPosition)
            o.insert(QStringLiteral("labelPosition"), LabelPositions::key(*it->labelPosition));
        if (const auto v = Baseline::variance(*it)) {
            o.insert(QStringLiteral("baselineStartDay"), day(*it->baselineStart));
            o.insert(QStringLiteral("baselineDurationDays"), double(it->baselineStart->daysTo(*it->baselineFinish)));
            o.insert(QStringLiteral("finishVarianceDays"), v->finish);
        }
        if (const auto s = Deadlines::status(chart, *it)) {
            o.insert(QStringLiteral("deadline"), it->deadline->toString(Qt::ISODate));
            if (s->isMissed())
                o.insert(QStringLiteral("daysPastDeadline"), s->daysPast);
        }
        if (it->isRepeating()) {
            const QVector<GanttItem> series = chart.occurrences(*it);
            o.insert(QStringLiteral("repeats"), it->recurrence->text());
            o.insert(QStringLiteral("occurrences"), int(series.size()));
            o.insert(QStringLiteral("lastOccurrence"), series.last().start.toString(Qt::ISODate));
        }
        // Its markers by "%n" handle: the level by name, the note, and who set it, since the
        // assistant never replaces the person's without being asked.
        QJsonArray markers;
        for (const AppliedMarker &a : chart.appliedMarkers(*it)) {
            int index = 0;
            while (index < chart.markers.size() && chart.markers[index].id != a.definition.id)
                ++index;
            QJsonObject v{{QStringLiteral("m"), QStringLiteral("%%1").arg(index + 1)},
                          {QStringLiteral("by"), Markers::setterKey(a.value.setBy)}};
            if (a.value.level && *a.value.level >= 0 && *a.value.level < a.definition.levels.size())
                v.insert(QStringLiteral("level"), a.definition.levels[*a.value.level]);
            if (includeNotesAndDates && !a.value.note.isEmpty())
                v.insert(QStringLiteral("note"), a.value.note);
            markers.append(v);
        }
        if (!markers.isEmpty())
            o.insert(QStringLiteral("markers"), markers);
        items.append(o);
    }

    QJsonArray resources;
    for (int i = 0; i < chart.resources.size(); ++i) {
        const Resource &r = chart.resources[i];
        QList<int> days(r.workCalendar.workingWeekdays.begin(), r.workCalendar.workingWeekdays.end());
        std::sort(days.begin(), days.end());
        static const char *const shortNames[] = {"", "sun", "mon", "tue", "wed", "thu", "fri", "sat"};
        QJsonArray working;
        for (int d : days)
            if (d >= 1 && d <= 7)
                working.append(QLatin1String(shortNames[d]));
        QJsonObject entry{{QStringLiteral("h"), QStringLiteral("@%1").arg(i + 1)},
                          {QStringLiteral("name"), r.name},
                          {QStringLiteral("availability"), r.availability},
                          {QStringLiteral("hoursPerDay"), r.workCalendar.hoursPerDay},
                          {QStringLiteral("workingDays"), working},
                          {QStringLiteral("hoursPerWorkingDay"), r.hoursPerWorkingDay()}};
        // Its leave, when it has any: periods it doesn't work (v0.67).
        if (!r.leave.isEmpty()) {
            QJsonArray leave;
            for (const LeavePeriod &p : r.leave) {
                QJsonObject period{{QStringLiteral("from"), p.from.toString(Qt::ISODate)},
                                   {QStringLiteral("to"), p.to.toString(Qt::ISODate)}};
                if (!p.note.isEmpty())
                    period[QStringLiteral("note")] = p.note;
                leave.append(period);
            }
            entry[QStringLiteral("leave")] = leave;
        }
        resources.append(entry);
    }

    QJsonArray dependencies;
    for (const Dependency &d : chart.dependencies)
        if (includedIDs.contains(d.from) && includedIDs.contains(d.to)) {
            QJsonObject entry{{QStringLiteral("from"), handleOf(d.from)},
                              {QStringLiteral("to"), handleOf(d.to)},
                              {QStringLiteral("type"), DependencyTypes::key(d.type)}};
            // The working days between the linked ends, only when there are any.
            if (const int lag = chart.lagDays(d).value_or(0); lag != 0)
                entry.insert(QStringLiteral("lagDays"), lag);
            dependencies.append(entry);
        }

    const QDate today = QDate::currentDate();
    QJsonObject snapshot{{QStringLiteral("projectStart"), chart.projectStart.toString(Qt::ISODate)},
                         {QStringLiteral("projectStartWeekday"), weekday(chart.projectStart)},
                         {QStringLiteral("today"), today.toString(Qt::ISODate)},
                         {QStringLiteral("todayWeekday"), weekday(today)},
                         {QStringLiteral("projectEndDay"), day(chart.projectEnd)},
                         {QStringLiteral("rowCount"), chart.rowCount},
                         {QStringLiteral("itemCount"), int(chart.items.size())},
                         {QStringLiteral("units"),
                          QStringLiteral("startDay/durationDays are whole days offset from projectStart; 1 week = 7 days")},
                         {QStringLiteral("items"), items},
                         {QStringLiteral("dependencies"), dependencies},
                         {QStringLiteral("resources"), resources}};
    // Absent when the chart defines none, so a chart without markers reads as it always did.
    if (!chart.markers.isEmpty()) {
        QJsonArray markers;
        for (int i = 0; i < chart.markers.size(); ++i) {
            const MarkerDefinition &d = chart.markers[i];
            QJsonObject o{{QStringLiteral("h"), QStringLiteral("%%1").arg(i + 1)},
                          {QStringLiteral("name"), d.name},
                          {QStringLiteral("kind"), Markers::kindKey(d.kind)}};
            if (d.kind == MarkerKind::Level)
                o.insert(QStringLiteral("levels"), QJsonArray::fromStringList(d.levels));
            if (!d.description.isEmpty())
                o.insert(QStringLiteral("description"), d.description);
            markers.append(o);
        }
        snapshot.insert(QStringLiteral("markers"), markers);
    }
    // The chart's theme, by name, and its palette, so the assistant colours from it
    // ("palette3") rather than inventing colours.
    {
        QJsonArray palette;
        for (const QColor &c : chart.theme.palette)
            palette.append(c.name(QColor::HexRgb).toUpper());
        snapshot.insert(QStringLiteral("theme"), QJsonObject{{QStringLiteral("name"), chart.theme.displayName()},
                                                             {QStringLiteral("palette"), palette}});
    }
    // The chart's holidays, days nobody works, when it has any.
    if (!chart.holidays.isEmpty()) {
        QJsonArray holidays;
        for (const Holiday &hol : chart.holidays)
            holidays.append(QJsonObject{{QStringLiteral("date"), hol.date.toString(Qt::ISODate)},
                                        {QStringLiteral("name"), hol.name}});
        snapshot.insert(QStringLiteral("holidays"), holidays);
    }
    // The swimlanes, top first, when there are any.
    if (!chart.swimlanes.isEmpty()) {
        QJsonArray lanes;
        for (const Swimlane &lane : chart.swimlanes) {
            QJsonObject o{{QStringLiteral("name"), lane.name}, {QStringLiteral("row"), lane.row}, {QStringLiteral("rows"), lane.rows}};
            // Its id only when another has the same name.
            if (const QString ref = swimlaneReference(chart, lane); ref != lane.name)
                o.insert(QStringLiteral("id"), ref);
            if (lane.themeColor.isCustom())
                o.insert(QStringLiteral("color"), lane.color.name(QColor::HexRgb).toUpper());
            else if (lane.themeColor.source == ThemeColor::Source::Palette)
                o.insert(QStringLiteral("color"), lane.themeColor.key());
            lanes.append(o);
        }
        snapshot.insert(QStringLiteral("swimlanes"), lanes);
    }
    // The chart's baselines, once it has more than one or its one has a name, with the day each
    // was set when that's known. The items' baseline fields are from the one compared.
    if (!chart.baselines.isEmpty()) {
        QJsonArray baselines;
        for (const ChartBaseline &b : Baseline::all(chart)) {
            QJsonObject o{{QStringLiteral("name"), b.name}};
            if (b.setAt)
                o.insert(QStringLiteral("set"), b.setAt->toLocalTime().date().toString(Qt::ISODate));
            if (b.isCompared())
                o.insert(QStringLiteral("compared"), true);
            baselines.append(o);
        }
        snapshot.insert(QStringLiteral("baselines"), baselines);
    }
    // What schedule items are coloured by, when anything: "phase", "status", "marker %2"…
    if (chart.colorRule) {
        QString rule = chart.colorRule->key();
        if (chart.colorRule->kind == ColorRule::Kind::Marker)
            for (int i = 0; i < chart.markers.size(); ++i)
                if (chart.markers[i].id == chart.colorRule->marker)
                    rule = QStringLiteral("marker %%1").arg(i + 1);
        snapshot.insert(QStringLiteral("colorRule"), rule);
    }
    // The title block, slide frame, and label defaults, absent while they're all as a new
    // chart has them.
    if (const PageSettings &page = chart.page; !page.isDefault()) {
        QJsonObject o;
        if (page.showsTitleBlock) {
            o.insert(QStringLiteral("titleBlock"), true);
            o.insert(QStringLiteral("title"), chart.resolvedPageTitle());
        }
        if (!page.subtitle.isEmpty())
            o.insert(QStringLiteral("subtitle"), page.subtitle);
        if (page.date == TitleDate::Today)
            o.insert(QStringLiteral("titleDate"), QStringLiteral("today"));
        else if (page.date == TitleDate::Fixed)
            o.insert(QStringLiteral("titleDate"), page.fixedDate ? QStringLiteral("fixed ") + page.fixedDate->toString(Qt::ISODate)
                                                                 : QStringLiteral("fixed"));
        if (page.slideFrame != SlideFrame::None)
            o.insert(QStringLiteral("slideFrame"), SlideFrames::key(page.slideFrame));
        if (page.showsLabelColumn)
            o.insert(QStringLiteral("labelColumn"), true);
        if (page.labelColumnWidth)
            o.insert(QStringLiteral("labelColumnWidth"), *page.labelColumnWidth);
        if (page.hidesWeekends)
            o.insert(QStringLiteral("hideWeekends"), true);
        if (page.weekLabels != WeekLabels::Date)
            o.insert(QStringLiteral("weekLabels"), WeekLabelsKeys::key(page.weekLabels));
        if (page.fiscalYearStartMonth != 1)
            o.insert(QStringLiteral("fiscalYearStart"), page.fiscalYearStartMonth);
        if (page.labelPosition != LabelPosition::Automatic)
            o.insert(QStringLiteral("labelPosition"), LabelPositions::key(page.labelPosition));
        QJsonArray details;
        if (page.labelShowsDates) details.append(QStringLiteral("dates"));
        if (page.labelShowsDuration) details.append(QStringLiteral("duration"));
        if (page.labelShowsProgress) details.append(QStringLiteral("progress"));
        if (!details.isEmpty())
            o.insert(QStringLiteral("labelDetails"), details);
        snapshot.insert(QStringLiteral("page"), o);
    }
    // What looks wrong with the chart's design, as the app judges it (DesignReview); absent
    // when nothing does.
    if (includeDesignReview) {
        const DesignReview::Review review = DesignReview::review(chart);
        if (!review.findings.isEmpty()) {
            QJsonArray findings;
            for (const DesignReview::Finding &f : review.findings) {
                QJsonObject o{{QStringLiteral("kind"), DesignReview::key(f.kind)},
                              {QStringLiteral("detail"), f.detail},
                              {QStringLiteral("fix"), f.fix}};
                QJsonArray handles;
                for (const QUuid &id : f.itemIDs)
                    if (const QString h = handleOf(id); !h.isEmpty())
                        handles.append(h);
                if (!handles.isEmpty())
                    o.insert(QStringLiteral("items"), handles);
                findings.append(o);
            }
            QJsonObject o{{QStringLiteral("findings"), findings}};
            if (review.omitted > 0)
                o.insert(QStringLiteral("omitted"), review.omitted);
            snapshot.insert(QStringLiteral("designReview"), o);
        }
    }
    // The plan at a glance (PlanSummary), as the inspector shows it.
    {
        const PlanSummary sum = PlanSummary::compute(chart);
        auto oneDecimal = [](double v) { return std::round(v * 10) / 10; };
        QJsonObject o{{QStringLiteral("tasks"), sum.tasks},
                      {QStringLiteral("milestones"), sum.milestones},
                      {QStringLiteral("summaries"), sum.summaries},
                      {QStringLiteral("resources"), sum.resources},
                      {QStringLiteral("people"), oneDecimal(sum.people)},
                      {QStringLiteral("hours"), oneDecimal(sum.hours)},
                      {QStringLiteral("fte"), std::round(sum.fullTimeEquivalents * 100) / 100},
                      {QStringLiteral("calendarDays"), sum.calendarDays},
                      {QStringLiteral("workingDays"), sum.workingDays}};
        if (sum.unstaffedHours > 0)
            o.insert(QStringLiteral("unstaffedHours"), oneDecimal(sum.unstaffedHours));
        if (sum.firstDay)
            o.insert(QStringLiteral("firstDay"), *sum.firstDay);
        if (sum.lastDay)
            o.insert(QStringLiteral("lastDay"), *sum.lastDay);
        if (sum.deadlines > 0) {
            o.insert(QStringLiteral("deadlines"), sum.deadlines);
            o.insert(QStringLiteral("missedDeadlines"), sum.missedDeadlines);
        }
        snapshot.insert(QStringLiteral("summary"), o);
    }
    if (scheduleOnly)
        snapshot.insert(QStringLiteral("truncated"), true);
    return QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact));
}

} // namespace

Result encode(const ChartModel &chart, int maxLength, bool includeDesignReview, const QVector<ChartTheme> &savedThemes)
{
    if (!savedThemes.isEmpty()) {
        // The machine's saved themes by name, alongside whatever of the chart fits beside them.
        QJsonArray names;
        for (const ChartTheme &t : savedThemes)
            names.append(t.name);
        const QByteArray extra = QJsonDocument(QJsonArray{names}).toJson(QJsonDocument::Compact);
        Result r = encode(chart, maxLength - extra.size() - 16, includeDesignReview);
        QJsonObject o = QJsonDocument::fromJson(r.json.toUtf8()).object();
        o.insert(QStringLiteral("savedThemes"), names);
        r.json = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        return r;
    }
    const HandleTable handles(chart);
    auto fits = [&](const std::optional<QString> &s) { return s && s->toUtf8().size() <= maxLength; };
    // The design review is the first thing to go when the chart doesn't fit.
    if (includeDesignReview)
        if (auto s = encodeSnapshot(chart, true, false, -1, true); fits(s))
            return {*s, handles, true};
    if (auto s = encodeSnapshot(chart, true, false, -1); fits(s))
        return {*s, handles, true};
    if (auto s = encodeSnapshot(chart, false, false, -1); fits(s))
        return {*s, handles, true};
    if (auto s = encodeSnapshot(chart, false, true, -1); fits(s))
        return {*s, handles, true};
    // The longest prefix of schedule items that fits.
    int ok = 0, tooMany = chart.items.size();
    while (tooMany - ok > 1) {
        const int mid = (ok + tooMany) / 2;
        if (fits(encodeSnapshot(chart, false, true, mid)))
            ok = mid;
        else
            tooMany = mid;
    }
    return {encodeSnapshot(chart, false, true, ok).value_or(QStringLiteral("{\"error\":\"chart too large to encode\"}")), handles,
            false};
}

namespace {

// Another tab's schedule, reduced to what summarising or copying from it needs: each item's
// handle (its own tab's "#n"), kind, name, row, days from that tab's own start, and parent,
// and the links between the items listed.
QJsonObject compactTab(const ChartModel &chart, bool scheduleOnly, int itemLimit)
{
    QJsonArray items;
    QSet<QUuid> listed;
    for (int i = 0; i < chart.items.size() && items.size() < itemLimit; ++i) {
        const GanttItem &it = chart.items[i];
        if (scheduleOnly && !(Kinds::isSchedule(it.kind) || it.kind == ItemKind::TimeBar))
            continue;
        QJsonObject o{{QStringLiteral("h"), QStringLiteral("#%1").arg(i + 1)},
                      {QStringLiteral("kind"), Kinds::key(it.kind)},
                      {QStringLiteral("name"), it.name},
                      {QStringLiteral("row"), it.row},
                      {QStringLiteral("startDay"), double(chart.projectStart.daysTo(it.start))}};
        const int duration = Kinds::hasPointWidth(it.kind) ? int(std::lround(it.widthPoints / 36)) : it.duration;
        if (chart.isWorkingDayTask(it) && it.workDays) {
            o.insert(QStringLiteral("durationDays"), *it.workDays);
            o.insert(QStringLiteral("spanDays"), it.duration);
        } else if (duration != 0) {
            o.insert(QStringLiteral("durationDays"), duration);
        }
        if (const int p = chart.indexOf(it.parent); p >= 0)
            o.insert(QStringLiteral("parent"), QStringLiteral("#%1").arg(p + 1));
        items.append(o);
        listed.insert(it.id);
    }
    QJsonArray dependencies;
    for (const Dependency &d : chart.dependencies)
        if (listed.contains(d.from) && listed.contains(d.to)) {
            QJsonObject entry{{QStringLiteral("from"), QStringLiteral("#%1").arg(chart.indexOf(d.from) + 1)},
                              {QStringLiteral("to"), QStringLiteral("#%1").arg(chart.indexOf(d.to) + 1)},
                              {QStringLiteral("type"), DependencyTypes::key(d.type)}};
            if (const int lag = chart.lagDays(d).value_or(0); lag != 0)
                entry.insert(QStringLiteral("lagDays"), lag);
            dependencies.append(entry);
        }
    QJsonObject tab{{QStringLiteral("projectStart"), chart.projectStart.toString(Qt::ISODate)},
                    {QStringLiteral("items"), items},
                    {QStringLiteral("dependencies"), dependencies}};
    if (items.size() < chart.items.size())
        tab.insert(QStringLiteral("truncated"), true);
    return tab;
}

} // namespace

ProjectResult encode(const ChartProject &project, const QUuid &sheetID, bool includeOtherTabs, int maxLength,
                     bool includeDesignReview, const QVector<ChartTheme> &savedThemes)
{
    const int front = std::max(0, project.indexOf(sheetID));
    const Result result = encode(project.sheets[front].chart, maxLength, includeDesignReview, savedThemes);
    ProjectResult out{result.json, result.handles, {}, result.isComplete};
    for (const ChartSheet &s : project.sheets)
        out.sheetHandles.insert(s.id, s.id == project.sheets[front].id ? result.handles : HandleTable(s.chart));
    if (!includeOtherTabs)
        return out;

    QJsonObject object = QJsonDocument::fromJson(result.json.toUtf8()).object();
    QJsonArray tabs;
    for (int i = 0; i < project.sheets.size(); ++i) {
        QJsonObject tab{{QStringLiteral("h"), QStringLiteral("$%1").arg(i + 1)}, {QStringLiteral("name"), project.sheets[i].name}};
        if (i == front)
            tab.insert(QStringLiteral("active"), true);
        else
            tab.insert(QStringLiteral("itemCount"), int(project.sheets[i].chart.items.size()));
        tabs.append(tab);
    }
    auto size = [&](const QJsonArray &candidate) {
        QJsonObject copy = object;
        copy.insert(QStringLiteral("tabs"), candidate);
        return QJsonDocument(copy).toJson(QJsonDocument::Compact).size();
    };
    // Each other tab in turn, as fully as the remaining budget allows.
    for (int i = 0; i < project.sheets.size(); ++i) {
        if (i == front)
            continue;
        const ChartModel &chart = project.sheets[i].chart;
        bool placed = false;
        for (bool scheduleOnly : {false, true}) {
            for (int limit = chart.items.size(); limit >= 0 && !placed;) {
                QJsonArray candidate = tabs;
                QJsonObject tab = candidate[i].toObject();
                const QJsonObject content = compactTab(chart, scheduleOnly, limit);
                for (auto it = content.begin(); it != content.end(); ++it)
                    tab.insert(it.key(), it.value());
                candidate[i] = tab;
                if (size(candidate) <= maxLength) {
                    tabs = candidate;
                    placed = true;
                } else if (limit == 0) {
                    break;
                } else {
                    limit = limit > 8 ? limit / 2 : limit - 1;
                }
            }
            if (placed)
                break;
        }
        if (!placed) {
            QJsonObject tab = tabs[i].toObject();
            tab.insert(QStringLiteral("contentOmitted"), true);
            tabs[i] = tab;
        }
    }
    object.insert(QStringLiteral("tabs"), tabs);
    out.json = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    return out;
}

} // namespace AI::ChartSnapshot
