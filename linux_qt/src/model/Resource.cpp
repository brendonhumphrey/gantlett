#include "Resource.h"

#include <QRegularExpression>
#include <QStringList>
#include <algorithm>

namespace {
const char *const kWeekdaySymbols[] = {"", "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
}

QString WorkCalendar::shortDescription() const
{
    QList<int> days(workingWeekdays.begin(), workingWeekdays.end());
    std::sort(days.begin(), days.end());
    days.removeIf([](int d) { return d < 1 || d > 7; });
    if (days.isEmpty())
        return QStringLiteral("No working days");
    if (days.size() > 2 && days.last() - days.first() == days.size() - 1)
        return QStringLiteral("%1–%2").arg(QLatin1String(kWeekdaySymbols[days.first()]),
                                           QLatin1String(kWeekdaySymbols[days.last()]));
    QStringList names;
    for (int d : days)
        names << QLatin1String(kWeekdaySymbols[d]);
    return names.join(QStringLiteral(", "));
}

QString Resource::initials() const
{
    static const QRegularExpression separators(QStringLiteral("[\\s\\-_]+"));
    const QStringList words = name.split(separators, Qt::SkipEmptyParts);
    if (words.isEmpty())
        return QStringLiteral("?");
    if (words.size() == 1)
        return words.first().left(2).toUpper();
    return (words[0].left(1) + words[1].left(1)).toUpper();
}

QColor Resource::paletteColor(int index)
{
    // SwiftUI's teal, indigo, pink, green, orange, purple, brown, and cyan, in the order
    // the Mac assigns them.
    static const QColor palette[] = {
        QColor::fromRgbF(0.1882, 0.6902, 0.7804), QColor::fromRgbF(0.3451, 0.3373, 0.8392),
        QColor::fromRgbF(1.0, 0.1765, 0.3333),    QColor::fromRgbF(0.2039, 0.7804, 0.3490),
        QColor::fromRgbF(1.0, 0.5843, 0.0),       QColor::fromRgbF(0.6863, 0.3216, 0.8706),
        QColor::fromRgbF(0.6353, 0.5176, 0.3686), QColor::fromRgbF(0.1961, 0.6784, 0.9020),
    };
    return palette[((index % 8) + 8) % 8];
}

void Resource::setLeave(QVector<LeavePeriod> periods)
{
    QVector<LeavePeriod> out;
    for (LeavePeriod p : periods) {
        if (!p.from.isValid() || !p.to.isValid())
            continue;
        if (p.to < p.from)
            std::swap(p.from, p.to);
        out.push_back(p);
    }
    std::stable_sort(out.begin(), out.end(), [](const LeavePeriod &a, const LeavePeriod &b) { return a.from < b.from; });
    leave = out;
}
