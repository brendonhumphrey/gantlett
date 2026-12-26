#include "Describer.h"

#include "model/PageSettings.h"
#include "model/Themes.h"

#include <QHash>
#include <algorithm>
#include <QLocale>
#include <cmath>

namespace AI::Describer {

namespace {

QString quoted(const QString &s)
{
    return QStringLiteral("“%1”").arg(s);
}

// The fields an updateItem sets, in the person's words.
QStringList changedFields(const ChartOperation &op)
{
    QStringList fields;
    if (op.name) fields << QStringLiteral("rename to %1").arg(quoted(*op.name));
    if (op.startDate || op.startDay) fields << QStringLiteral("start");
    if (op.durationDays || op.durationWeeks) fields << QStringLiteral("duration");
    if (op.row) fields << QStringLiteral("row");
    if (op.parent) fields << QStringLiteral("parent");
    if (op.color) fields << QStringLiteral("colour");
    if (op.notes) fields << QStringLiteral("notes");
    if (op.allocatedHours) fields << QStringLiteral("hours");
    if (op.percentComplete) fields << QStringLiteral("%1% complete").arg(qRound(std::clamp(*op.percentComplete, 0.0, 100.0)));
    if (op.deadline)
        fields << (op.deadline->isEmpty() || op.deadline->toLower() == QLatin1String("none") ? QStringLiteral("no deadline") : QStringLiteral("deadline %1").arg(*op.deadline));
    if (op.repeats)
        fields << (op.repeats->isEmpty() || op.repeats->toLower() == QLatin1String("none") ? QStringLiteral("no repeat") : QStringLiteral("repeat %1").arg(*op.repeats));
    if (op.resources) fields << QStringLiteral("resources");
    if (op.showOnTimeline) fields << QStringLiteral("timeline");
    if (op.locked) fields << (*op.locked ? QStringLiteral("lock") : QStringLiteral("unlock"));
    if (op.labelPosition) fields << QStringLiteral("label %1").arg(*op.labelPosition);
    if (op.sizeScale || op.rotation || op.heightRows) fields << QStringLiteral("size");
    if (op.lineWeight) fields << QStringLiteral("outline");
    if (op.gradientColor || op.gradientAngle) fields << QStringLiteral("gradient");
    if (op.filled) fields << QStringLiteral("fill");
    if (op.horizontalTextAlign || op.verticalTextAlign) fields << QStringLiteral("alignment");
    return fields;
}

// What a setPage does, in the person's words.
QString pageLine(const ChartOperation &op)
{
    QStringList parts;
    if (op.showTitleBlock) parts << (*op.showTitleBlock ? QStringLiteral("show the title block") : QStringLiteral("hide the title block"));
    if (op.title) parts << (op.title->isEmpty() ? QStringLiteral("title it after the tab") : QStringLiteral("title it %1").arg(quoted(*op.title)));
    if (op.subtitle) parts << (op.subtitle->isEmpty() ? QStringLiteral("no subtitle") : QStringLiteral("subtitle %1").arg(quoted(*op.subtitle)));
    if (op.titleDate) parts << QStringLiteral("date: %1").arg(*op.titleDate);
    if (op.slideFrame) {
        for (SlideFrame f : SlideFrames::kAll)
            if (SlideFrames::key(f) == *op.slideFrame)
                parts << (f == SlideFrame::None ? QStringLiteral("no slide frame")
                                                : QStringLiteral("frame it %1").arg(SlideFrames::displayName(f)));
    }
    if (op.showLabelColumn) parts << (*op.showLabelColumn ? QStringLiteral("show the label column") : QStringLiteral("hide the label column"));
    if (op.labelColumnWidth)
        parts << (*op.labelColumnWidth <= 0 ? QStringLiteral("fit the label column to its names")
                                            : QStringLiteral("make the label column %1 points wide").arg(qRound(PageSettings::clampLabelColumnWidth(*op.labelColumnWidth))));
    if (op.hideWeekends) parts << (*op.hideWeekends ? QStringLiteral("hide weekends") : QStringLiteral("show weekends"));
    if (op.weekLabels) parts << (*op.weekLabels == QLatin1String("number") ? QStringLiteral("label weeks by number")
                                                                           : QStringLiteral("label weeks by date"));
    if (op.fiscalYearStart) {
        bool ok = false;
        const int month = op.fiscalYearStart->toInt(&ok);
        parts << QStringLiteral("start the fiscal year in %1")
                     .arg(ok && month >= 1 && month <= 12 ? QLocale(QLocale::English).standaloneMonthName(month) : *op.fiscalYearStart);
    }
    if (op.labelPosition) parts << QStringLiteral("labels %1").arg(*op.labelPosition);
    const std::pair<std::optional<bool>, QString> details[] = {{op.labelShowsDates, QStringLiteral("dates")},
                                                               {op.labelShowsDuration, QStringLiteral("duration")},
                                                               {op.labelShowsProgress, QStringLiteral("% complete")}};
    for (const auto &[value, name] : details)
        if (value)
            parts << (*value ? QStringLiteral("show %1 on labels") : QStringLiteral("hide %1 on labels")).arg(name);
    if (parts.isEmpty())
        return QStringLiteral("Change the page");
    QString line = parts.join(QStringLiteral(", "));
    line[0] = line[0].toUpper();
    return line;
}

std::optional<QString> either(const std::optional<QString> &a, const std::optional<QString> &b)
{
    return a ? a : b;
}

} // namespace

QStringList describe(const QVector<ChartOperation> &operations, const ChartModel &chart, const HandleTable &handles)
{
    // Items and resources created earlier in the batch are named by their key, which the
    // handle table can't resolve until the applier has run, so their names are gathered here.
    QHash<QString, QString> keyNames, resourceKeyNames;
    for (const ChartOperation &op : operations) {
        if (op.op == OperationKind::AddItem && op.key && op.name)
            keyNames.insert(*op.key, *op.name);
        if (op.op == OperationKind::AddResource && op.resourceKey && op.name)
            resourceKeyNames.insert(*op.resourceKey, *op.name);
    }

    const auto item = [&](const std::optional<QString> &ref) -> QString {
        if (!ref)
            return QStringLiteral("an item");
        if (keyNames.contains(*ref))
            return quoted(keyNames.value(*ref));
        if (const auto r = handles.resolve(*ref); r.ok())
            if (const GanttItem *found = chart.find(r.id))
                return found->name.isEmpty() ? QStringLiteral("an unnamed %1").arg(Kinds::key(found->kind)) : quoted(found->name);
        return quoted(*ref);
    };
    const auto resource = [&](const std::optional<QString> &ref) -> QString {
        if (!ref)
            return QStringLiteral("a resource");
        if (resourceKeyNames.contains(*ref))
            return quoted(resourceKeyNames.value(*ref));
        if (const auto r = handles.resolveResource(*ref); r.ok())
            for (const Resource &res : chart.resources)
                if (res.id == r.id)
                    return quoted(res.name);
        return quoted(*ref);
    };
    const auto marker = [&](const std::optional<QString> &ref) -> QString {
        if (!ref)
            return QStringLiteral("a marker");
        if (const auto r = handles.resolveMarker(*ref); r.ok())
            if (const MarkerDefinition *found = chart.findMarker(r.id))
                return found->name;
        return *ref;
    };
    const auto lane = [&](const std::optional<QString> &ref) -> QString {
        if (!ref)
            return QStringLiteral("a swimlane");
        const Swimlane *found = chart.findSwimlane(QUuid(*ref));
        return quoted(found ? found->name : *ref);
    };
    const auto targets = [&](const ChartOperation &op) {
        const QStringList refs = op.items ? *op.items : op.ref ? QStringList{*op.ref} : QStringList{};
        QStringList names;
        for (const QString &r : refs)
            names << item(r);
        return names.join(QStringLiteral(", "));
    };
    const auto scope = [&](const std::optional<QStringList> &items) -> QString {
        if (!items || items->isEmpty())
            return QStringLiteral("the whole chart");
        return items->size() == 1 ? item(items->first()) : QStringLiteral("%1 items").arg(items->size());
    };

    QStringList lines;
    for (const ChartOperation &op : operations) {
        switch (op.op) {
        case OperationKind::AddItem: {
            QString line = QStringLiteral("Add %1 %2").arg(op.kind.value_or(QStringLiteral("item")), quoted(op.name.value_or(QString())));
            if (op.startDate)
                line += QStringLiteral(" from %1").arg(*op.startDate);
            if (op.durationDays && *op.durationDays > 0)
                line += QStringLiteral(" for %1 day%2").arg(QString::number(*op.durationDays),
                                                          *op.durationDays == 1 ? QString() : QStringLiteral("s"));
            if (op.lane)
                line += QStringLiteral(" in %1").arg(lane(op.lane));
            lines << line;
            break;
        }
        case OperationKind::UpdateItem: {
            QStringList changed = changedFields(op);
            if (op.lane)
                changed << QStringLiteral("swimlane %1").arg(lane(op.lane));
            lines << QStringLiteral("Change %1").arg(item(op.ref))
                         + (changed.isEmpty() ? QString() : QStringLiteral(": ") + changed.join(QStringLiteral(", ")));
            break;
        }
        case OperationKind::DeleteItem:
            lines << QStringLiteral("Delete %1").arg(item(op.ref));
            break;
        case OperationKind::AddDependency: {
            const DependencyType type = DependencyTypes::fromKey(op.type.value_or(QString()));
            const QString lag = !op.lagDays       ? QString()
                              : *op.lagDays == 0 ? QStringLiteral(", no lag")
                                                 : QStringLiteral(", %1 lag").arg(Dependency::lagSuffix(int(std::lround(std::clamp(*op.lagDays, -1e6, 1e6)))));
            lines << QStringLiteral("Link %1 → %2 (%3%4)").arg(item(op.from), item(op.to), DependencyTypes::displayName(type).toLower(), lag);
            break;
        }
        case OperationKind::RemoveDependency:
            lines << QStringLiteral("Unlink %1 → %2").arg(item(op.from), item(op.to));
            break;
        case OperationKind::SetProjectSpan:
            lines << QStringLiteral("Change the project span");
            break;
        case OperationKind::AddResource:
            lines << QStringLiteral("Add resource %1").arg(quoted(op.name.value_or(QString())));
            break;
        case OperationKind::UpdateResource:
            lines << QStringLiteral("Change resource %1").arg(resource(either(op.ref, op.resource)))
                         + (op.leave ? QStringLiteral(": leave") : QString());
            break;
        case OperationKind::DeleteResource:
            lines << QStringLiteral("Delete resource %1").arg(resource(either(op.ref, op.resource)));
            break;
        case OperationKind::AllocateResource:
            lines << QStringLiteral("Put %1 on %2").arg(resource(op.resource), item(either(op.ref, op.to)));
            break;
        case OperationKind::DeallocateResource:
            lines << QStringLiteral("Take %1 off %2").arg(resource(op.resource), item(either(op.ref, op.to)));
            break;
        case OperationKind::LevelResources:
            lines << QStringLiteral("Level resources across %1").arg(scope(op.items));
            break;
        case OperationKind::SetBaseline:
            lines << QStringLiteral("Set the baseline%1 for %2").arg(op.name ? QStringLiteral(" ") + quoted(*op.name) : QString(), scope(op.items));
            break;
        case OperationKind::ClearBaseline:
            lines << QStringLiteral("Clear the baseline%1 for %2").arg(op.name ? QStringLiteral(" ") + quoted(*op.name) : QString(), scope(op.items));
            break;
        case OperationKind::CompareBaseline:
            lines << QStringLiteral("Compare with the baseline %1").arg(quoted(op.name.value_or(QString())));
            break;
        case OperationKind::DistributeHorizontally:
            lines << QStringLiteral("Space %1 evenly in time").arg(scope(op.items));
            break;
        case OperationKind::DistributeVertically:
            lines << QStringLiteral("Space %1 evenly down the rows").arg(scope(op.items));
            break;
        case OperationKind::SortRowsByStart:
            lines << QStringLiteral("Sort the rows by start date");
            break;
        case OperationKind::RemoveEmptyRows:
            lines << QStringLiteral("Remove the empty rows");
            break;
        case OperationKind::ImportChart:
            lines << QStringLiteral("Replace the chart with an imported plan");
            break;
        case OperationKind::AddSheet:
            lines << QStringLiteral("Add a tab") + (op.name ? QStringLiteral(" ") + quoted(*op.name) : QString());
            break;
        case OperationKind::RenameSheet:
            lines << QStringLiteral("Rename tab %1 to %2").arg(quoted(op.sheet.value_or(QString())), quoted(op.name.value_or(QString())));
            break;
        case OperationKind::DuplicateSheet:
            lines << QStringLiteral("Duplicate tab %1").arg(quoted(op.sheet.value_or(QString())));
            break;
        case OperationKind::AddMarker: {
            QString line = QStringLiteral("Add marker %1").arg(quoted(op.name.value_or(QStringLiteral("Marker"))));
            if (op.levels && !op.levels->isEmpty())
                line += QStringLiteral(" (") + op.levels->join(QStringLiteral(" / ")) + QStringLiteral(")");
            lines << line;
            break;
        }
        case OperationKind::UpdateMarker:
            lines << QStringLiteral("Change marker %1").arg(marker(either(op.marker, op.ref)));
            break;
        case OperationKind::DeleteMarker:
            lines << QStringLiteral("Delete marker %1").arg(marker(either(op.marker, op.ref)));
            break;
        case OperationKind::SetMarker:
            lines << QStringLiteral("Mark %1 %2").arg(targets(op), marker(op.marker))
                         + (op.level ? QStringLiteral(": ") + *op.level : QString());
            break;
        case OperationKind::ClearMarker:
            lines << QStringLiteral("Clear %1 from %2").arg(marker(op.marker), targets(op));
            break;
        case OperationKind::SetColorRule: {
            const QString rule = op.rule.value_or(QStringLiteral("none"));
            if (rule.toLower() == QLatin1String("none"))
                lines << QStringLiteral("Stop colouring by rule");
            else if (rule.toLower() == QLatin1String("marker"))
                lines << QStringLiteral("Colour by marker %1").arg(marker(op.marker));
            else
                lines << QStringLiteral("Colour by %1").arg(rule)
                             + (op.restyle == true ? QStringLiteral(", restyling every object") : QString());
            break;
        }
        case OperationKind::SetPage: lines << pageLine(op); break;
        case OperationKind::SetHolidays: {
            const int n = op.holidays ? int(op.holidays->size()) : 0;
            lines << (n == 0 ? QStringLiteral("Clear the holidays")
                             : QStringLiteral("Set the holidays: %1 %2").arg(n).arg(n == 1 ? QStringLiteral("day") : QStringLiteral("days")));
            break;
        }
        case OperationKind::AddSwimlane:
            lines << QStringLiteral("Add swimlane %1").arg(quoted(op.name.value_or(Swimlane::defaultName())));
            break;
        case OperationKind::UpdateSwimlane: {
            QStringList changed;
            if (op.name)
                changed << QStringLiteral("rename to %1").arg(quoted(*op.name));
            if (op.color)
                changed << QStringLiteral("colour");
            if (op.rows)
                changed << QStringLiteral("%1 row%2").arg(*op.rows).arg(*op.rows == 1 ? QString() : QStringLiteral("s"));
            if (op.position)
                changed << QStringLiteral("order");
            lines << QStringLiteral("Change swimlane %1").arg(lane(op.lane))
                         + (changed.isEmpty() ? QString() : QStringLiteral(": ") + changed.join(QStringLiteral(", ")));
            break;
        }
        case OperationKind::DeleteSwimlane:
            lines << QStringLiteral("Delete swimlane %1, leaving what’s in it").arg(lane(op.lane));
            break;
        case OperationKind::SetTheme: {
            QString line;
            if (op.theme) {
                const auto builtIn = ChartTheme::builtIn(*op.theme);
                line = QStringLiteral("Use the %1 theme").arg(quoted(builtIn ? builtIn->name : *op.theme));
                if (op.themeSettings)
                    line += QStringLiteral(", adjusted");
            } else {
                line = QStringLiteral("Adjust the theme");
            }
            if (op.restyle == true)
                line += QStringLiteral(", restyling every object");
            lines << line;
            break;
        }
        }
    }
    return lines;
}

} // namespace AI::Describer
