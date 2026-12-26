#pragma once

#include "Types.h"

#include <QDate>
#include <QJsonObject>
#include <QJsonValue>
#include <QSet>
#include <QString>
#include <QUuid>
#include <optional>

struct ChartModel;

// How a task or milestone repeats (the Mac's Recurrence.swift; see docs/spec/recurring.md): how
// often, and until when. The item is the first occurrence; the rest are worked out from it by
// ChartModel::occurrences, and never stored.
struct Recurrence {
    enum class Unit { Days, Weeks, Months };

    // The last day one can be due, or so many in all, the first included.
    struct End {
        QDate until; // invalid when it ends after a number of times
        int times = 0;
        static End onDate(const QDate &d) { return {d, 0}; }
        static End after(int count) { return {{}, count}; }
        bool isByCount() const { return !until.isValid(); }
        bool operator==(const End &) const = default;
    };

    static constexpr int kMinEvery = 1, kMaxEvery = 99;
    // The most occurrences there can be, the first included.
    static constexpr int kLimit = 500;

    int every = 1;
    Unit unit = Unit::Weeks;
    // By the month, on the same weekday of it ("the second Tuesday") rather than the same date.
    bool byWeekday = false;
    End end = End::after(1);

    // One within the limits.
    static Recurrence make(Unit unit, const End &end, int every = 1, bool byWeekday = false);

    // "every 2 weeks until 2027-03-26", which CSV and the assistant carry.
    QString text() const;
    // Reads text(), and the shorter "weekly until …" and "fortnightly for 6 times". Nothing for
    // anything else, an ending left out included.
    static std::optional<Recurrence> fromText(const QString &text);

    // Saved as {"every": 2, "unit": "weeks", "until": "2027-03-26"}, or with "times": 6, and
    // "byWeekday": true only when it is. Nothing for one this build can't read.
    QJsonObject toJson() const;
    static std::optional<Recurrence> fromJson(const QJsonValue &value);

    static QString unitName(Unit unit); // "weeks"

    bool operator==(const Recurrence &) const = default;
};

namespace Recurrences {

// The kinds that can repeat.
inline bool canRepeat(ItemKind k) { return k == ItemKind::Task || k == ItemKind::Milestone; }

// Makes each occurrence of `ids` an ordinary object of its own, where it stands (the Mac's
// ChartModel.separateOccurrences). The first keeps the item's identity, and so its links,
// baseline, and notes; only it shows its name, unless `numbered`, when each is named with its
// number. A name that didn't fit inside stays before the first: Automatic
// would now put it after, under the second.
void separate(ChartModel &m, const QSet<QUuid> &ids, bool numbered = false);

} // namespace Recurrences
