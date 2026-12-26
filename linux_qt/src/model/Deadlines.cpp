#include "Deadlines.h"

#include <QSet>
#include <algorithm>

namespace Deadlines {

QString Status::description() const
{
    if (daysPast == 0)
        return QStringLiteral("On the day");
    const int whole = std::abs(daysPast);
    const QString days = QStringLiteral("%1 %2").arg(whole).arg(whole == 1 ? "day" : "days");
    return isMissed() ? QStringLiteral("Missed by %1").arg(days) : QStringLiteral("%1 to spare").arg(days);
}

QDate lastDay(const GanttItem &it)
{
    return it.kind == ItemKind::Milestone ? it.start : it.finish().addDays(-1);
}

std::optional<Status> status(const ChartModel &m, const GanttItem &it)
{
    if (!canHave(it.kind) || !it.deadline)
        return std::nullopt;
    return Status{int(it.deadline->daysTo(m.seriesFinish(it))) - (it.kind == ItemKind::Milestone ? 0 : 1)};
}

QList<QUuid> missed(const ChartModel &m)
{
    QList<QUuid> out;
    for (const GanttItem &it : m.items)
        if (const auto s = status(m, it); s && s->isMissed())
            out << it.id;
    return out;
}

QHash<QUuid, QDate> latestStarts(const ChartModel &m)
{
    QHash<QUuid, QDate> latest;
    if (std::none_of(m.items.cbegin(), m.items.cend(), [](const GanttItem &it) { return it.deadline.has_value(); }))
        return latest;
    QHash<QUuid, const GanttItem *> byID;
    for (const GanttItem &it : m.items)
        byID.insert(it.id, &it);
    for (const GanttItem &it : m.items) {
        if (!Kinds::isConnectable(it.kind))
            continue;
        std::optional<QDate> limit;
        auto hold = [&](const QDate &d) { limit = limit ? std::min(*limit, d) : d; };
        // A series has to be over by then, not just its first occurrence.
        const qint64 length = it.start.daysTo(m.seriesFinish(it));
        if (it.deadline)
            hold(it.deadline->addDays((it.kind == ItemKind::Milestone ? 0 : 1) - length));
        QSet<QUuid> seen{it.id};
        for (const GanttItem *p = byID.value(it.parent); p && !seen.contains(p->id); p = byID.value(p->parent)) {
            seen.insert(p->id);
            if (p->kind == ItemKind::Summary && p->deadline)
                hold(p->deadline->addDays(1 - length));
        }
        if (limit)
            latest.insert(it.id, *limit);
    }
    return latest;
}

void set(ChartModel &m, const QUuid &id, std::optional<QDate> day)
{
    if (GanttItem *it = m.find(id); it && canHave(it->kind))
        it->deadline = day;
}

} // namespace Deadlines
