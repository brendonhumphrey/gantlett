#include "ChartCommand.h"

#include "Baseline.h"
#include "Interchange.h"
#include "Operations.h"
#include "Scheduler.h"

#include <algorithm>

QString ChartCommand::actionName() const
{
    const bool scoped = scope.has_value();
    switch (kind) {
    case Kind::LevelResources: return scoped ? QStringLiteral("Level Selected Tasks") : QStringLiteral("Level Resources");
    case Kind::SetBaseline: return scoped ? QStringLiteral("Set Baseline for Selection") : QStringLiteral("Set Baseline");
    case Kind::ClearBaseline: return scoped ? QStringLiteral("Clear Baseline for Selection") : QStringLiteral("Clear Baseline");
    case Kind::ImportChart: return QStringLiteral("Import");
    case Kind::DistributeHorizontally: return QStringLiteral("Distribute Horizontally");
    case Kind::DistributeVertically: return QStringLiteral("Distribute Vertically");
    case Kind::SortRowsByStart: return QStringLiteral("Sort Rows by Start Date");
    case Kind::RemoveEmptyRows: return QStringLiteral("Remove Empty Rows");
    case Kind::AddSwimlane: return QStringLiteral("Add Swimlane");
    case Kind::SwimlanesFromPhases: return QStringLiteral("Add Swimlanes from Phases");
    case Kind::MoveSwimlane: return QStringLiteral("Move Swimlane");
    case Kind::ResizeSwimlane: return QStringLiteral("Resize Swimlane");
    case Kind::DeleteSwimlane: return QStringLiteral("Delete Swimlane");
    case Kind::SetFilter: return !filter || filter->isEmpty() ? QStringLiteral("Turn Off Filter") : QStringLiteral("Filter");
    case Kind::Reveal: return QStringLiteral("Show Item");
    case Kind::SeparateOccurrences: return QStringLiteral("Separate Occurrences");
    case Kind::AddBaseline: return QStringLiteral("Add Baseline");
    case Kind::CompareBaseline: return QStringLiteral("Compare Baseline");
    case Kind::RenameBaseline: return QStringLiteral("Rename Baseline");
    case Kind::DeleteBaseline: return QStringLiteral("Delete Baseline");
    }
    return {};
}

std::optional<ChartCommand::Result> ChartCommand::run(const ChartModel &chart) const
{
    Result result{chart, actionName(), std::nullopt};
    ChartModel &updated = result.chart;
    const QSet<QUuid> *ids = scope ? &*scope : nullptr;
    switch (kind) {
    case Kind::LevelResources: {
        const auto outcome = ResourceLeveling::level(updated, ids);
        if (!outcome.didMoveAnything())
            return std::nullopt;
        result.leveling = outcome;
        break;
    }
    case Kind::SetBaseline:
        Baseline::set(updated, ids);
        updated.showsBaseline = true; // so the user sees what they just did
        break;
    case Kind::ClearBaseline: Baseline::clear(updated, ids); break;
    case Kind::AddBaseline:
        Baseline::add(updated, name, ids);
        if (updated == chart)
            return std::nullopt;
        updated.showsBaseline = true;
        break;
    case Kind::CompareBaseline: {
        const QVector<ChartBaseline> all = Baseline::all(updated);
        if (std::none_of(all.cbegin(), all.cend(), [&](const ChartBaseline &b) { return b.id == baseline; }))
            return std::nullopt;
        Baseline::compare(updated, baseline);
        updated.showsBaseline = true;
        break;
    }
    case Kind::RenameBaseline: Baseline::rename(updated, baseline, name); break;
    case Kind::DeleteBaseline: Baseline::remove(updated, baseline); break;
    case Kind::ImportChart: updated = Interchange::adopting(imported, chart); break;
    case Kind::DistributeHorizontally: Ops::distributeHorizontally(updated, scope.value_or(QSet<QUuid>())); break;
    case Kind::DistributeVertically: Ops::distributeVertically(updated, scope.value_or(QSet<QUuid>())); break;
    case Kind::SortRowsByStart: Ops::sortRowsByStart(updated); break;
    case Kind::RemoveEmptyRows: Ops::removeEmptyRows(updated); break;
    case Kind::AddSwimlane: updated.addSwimlane(scope.value_or(QSet<QUuid>()), swimlane); break;
    case Kind::SwimlanesFromPhases: updated.makeSwimlanesFromPhases(); break;
    case Kind::MoveSwimlane: updated.moveSwimlane(swimlane, amount); break;
    case Kind::ResizeSwimlane: updated.resizeSwimlane(swimlane, amount); break;
    case Kind::DeleteSwimlane: updated.removeSwimlane(swimlane); break;
    case Kind::SetFilter:
        if (!filter || filter->isEmpty()) {
            updated.filter.reset();
            break;
        }
        // New choices start afresh.
        if (chart.filter && filter->asksTheSame(*chart.filter))
            return std::nullopt;
        updated.filter = filter;
        updated.filter->also.clear();
        break;
    case Kind::Reveal: updated.reveal(scope.value_or(QSet<QUuid>())); break;
    case Kind::SeparateOccurrences: Recurrences::separate(updated, scope.value_or(QSet<QUuid>())); break;
    }
    Ops::extendBounds(updated);
    Scheduler::normalize(updated);
    if (updated == chart)
        return std::nullopt;
    return result;
}
