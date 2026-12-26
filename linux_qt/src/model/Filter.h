#pragma once

#include "ColorRules.h"

#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QUuid>
#include <optional>

// Which of a chart's items it shows (see docs/spec/find-and-filter.md), as the Mac's
// ChartFilter. Says only what matches: Folding works out from it what's hidden and which
// rows close up.
struct ChartFilter {
    QString text;           // looked for in an item's name
    QSet<QUuid> resources;  // tasks allocated to any of these
    QSet<QUuid> markers;    // items carrying any of these
    QSet<ItemStatus> statuses;
    // Kept in view though they don't match: what was added, edited, or gone to since the
    // choices were made.
    QSet<QUuid> also;
    // The saved keys this build doesn't know, written back as they were.
    QJsonObject unknown;

    // Whether it asks for nothing, so that everything shows.
    bool isEmpty() const { return text.isEmpty() && resources.isEmpty() && markers.isEmpty() && statuses.isEmpty(); }
    // Whether it makes the same choices, whatever else is kept in view.
    bool asksTheSame(const ChartFilter &o) const
    {
        return text == o.text && resources == o.resources && markers == o.markers && statuses == o.statuses;
    }

    // None for one that can't be read, which shows everything rather than refusing the chart.
    static std::optional<ChartFilter> fromJson(const QJsonValue &v);
    // In a settled order, so saving an unchanged chart writes the same file.
    QJsonObject toJson() const;

    bool operator==(const ChartFilter &) const = default;
};

inline constexpr ItemStatus kItemStatuses[] = {ItemStatus::Complete, ItemStatus::OnTrack, ItemStatus::Behind, ItemStatus::NotStarted};

namespace ChartFind {

// Whether an item shows its name. A box and a separator have one nobody sees.
bool showsName(const GanttItem &it);
// Whether `it`'s name has `text`, already trimmed, anywhere in it, whatever its case and
// accents.
bool matches(const GanttItem &it, const QString &text);
// The items `text` finds, in the order they're read: down the rows, and along each by date.
QList<QUuid> matches(const QString &text, const ChartModel &m);
// The match after `current`, or before it going `backwards`, round the end if need be.
// `current` needn't be a match. With `orStay`, it's the answer itself when it is one.
QUuid next(const QString &text, const ChartModel &m, const QUuid &current, bool backwards = false, bool orStay = false);

} // namespace ChartFind
