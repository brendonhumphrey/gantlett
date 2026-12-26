#include "Baseline.h"

#include <QLocale>
#include <algorithm>

namespace Baseline {

namespace {

QString trimmedName(const QString &name) { return name.trimmed().left(ChartBaseline::kMaxNameLength); }

QString uniqueName(const ChartModel &m, const QString &name, const QUuid &besides = {})
{
    QSet<QString> taken;
    for (const ChartBaseline &b : m.baselines)
        if (b.id != besides)
            taken.insert(b.name.toLower());
    if (!taken.contains(name.toLower()))
        return name;
    // "Baseline 2" is followed by "Baseline 3", and "Kickoff" by "Kickoff 2".
    QStringList words = name.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool isNumbered = false;
    if (words.size() > 1)
        words.last().toInt(&isNumbered);
    if (isNumbered)
        words.removeLast();
    const QString stem = isNumbered ? words.join(QLatin1Char(' ')) : name;
    for (int n = 2;; ++n)
        if (const QString next = stem + QLatin1Char(' ') + QString::number(n); !taken.contains(next.toLower()))
            return next;
}

auto comparedIn(QVector<ChartBaseline> &list)
{
    return std::find_if(list.begin(), list.end(), [](const ChartBaseline &b) { return b.isCompared(); });
}

// Moves the compared baseline off the items into its place in the list.
void park(ChartModel &m)
{
    if (m.baselines.isEmpty() && m.hasBaseline())
        m.baselines.push_back({.name = ChartBaseline::defaultName() + QStringLiteral(" 1")});
    const auto at = comparedIn(m.baselines);
    if (at == m.baselines.end())
        return;
    QHash<QUuid, ChartBaseline::Span> spans;
    for (GanttItem &it : m.items) {
        if (it.hasBaseline())
            spans.insert(it.id, {*it.baselineStart, *it.baselineFinish});
        it.baselineStart.reset();
        it.baselineFinish.reset();
    }
    at->setAt = m.baselineSetAt;
    m.baselineSetAt.reset();
    if (spans.isEmpty())
        m.baselines.erase(at);
    else
        at->spans = std::move(spans);
}

void compareLatest(ChartModel &m)
{
    // One with no known moment is older than any that has one.
    const auto latest = std::max_element(m.baselines.cbegin(), m.baselines.cend(), [](const ChartBaseline &a, const ChartBaseline &b) {
        return b.setAt && (!a.setAt || *a.setAt < *b.setAt);
    });
    if (latest != m.baselines.cend())
        compare(m, QUuid(latest->id));
}

} // namespace

QString Variance::describe(int days)
{
    if (days == 0)
        return QStringLiteral("On plan");
    const int whole = std::abs(days);
    return QStringLiteral("%1 %2 %3").arg(whole).arg(whole == 1 ? "day" : "days").arg(days > 0 ? "late" : "early");
}

std::optional<Variance> variance(const GanttItem &it)
{
    if (!canBaseline(it.kind) || !it.hasBaseline())
        return std::nullopt;
    return Variance{int(it.baselineStart->daysTo(it.start)), int(it.baselineFinish->daysTo(it.finish()))};
}

void set(ChartModel &m, const QSet<QUuid> *ids, const QDateTime &at)
{
    // Summaries too, from their rolled-up span, so a phase reads against its plan whole.
    for (GanttItem &it : m.items)
        if (canBaseline(it.kind) && (!ids || ids->contains(it.id))) {
            it.baselineStart = it.start;
            it.baselineFinish = it.finish();
        }
    m.baselineSetAt = at;
}

void clear(ChartModel &m, const QSet<QUuid> *ids)
{
    for (GanttItem &it : m.items)
        if (!ids || ids->contains(it.id)) {
            it.baselineStart.reset();
            it.baselineFinish.reset();
        }
    if (!m.hasBaseline()) {
        m.baselineSetAt.reset();
        m.baselines.removeIf([](const ChartBaseline &b) { return b.isCompared(); });
        compareLatest(m);
    }
}

QUuid onlyID() { return QUuid(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1); }

QVector<ChartBaseline> all(const ChartModel &m)
{
    QVector<ChartBaseline> shown = m.baselines;
    if (shown.isEmpty()) {
        if (m.hasBaseline())
            shown.append(ChartBaseline{.id = onlyID(), .name = ChartBaseline::defaultName(), .setAt = m.baselineSetAt});
        return shown;
    }
    for (ChartBaseline &b : shown)
        if (b.isCompared())
            b.setAt = m.baselineSetAt;
    return shown;
}

std::optional<ChartBaseline> compared(const ChartModel &m)
{
    for (const ChartBaseline &b : all(m))
        if (b.isCompared())
            return b;
    return std::nullopt;
}

std::optional<ChartBaseline> named(const ChartModel &m, const QString &name)
{
    const QString wanted = trimmedName(name);
    if (!wanted.isEmpty())
        for (const ChartBaseline &b : all(m))
            if (b.name.compare(wanted, Qt::CaseInsensitive) == 0)
                return b;
    return std::nullopt;
}

void add(ChartModel &m, const QString &name, const QSet<QUuid> *ids, const QDateTime &at)
{
    if (std::none_of(m.items.cbegin(), m.items.cend(),
                     [&](const GanttItem &it) { return canBaseline(it.kind) && (!ids || ids->contains(it.id)); }))
        return;
    const QString given = trimmedName(name);
    // A chart's first is just "the baseline" until it's named or joined.
    if (m.hasBaseline() || !m.baselines.isEmpty() || !given.isEmpty()) {
        park(m);
        m.baselines.push_back({.name = uniqueName(
            m, given.isEmpty() ? QStringLiteral("%1 %2").arg(ChartBaseline::defaultName()).arg(m.baselines.size() + 1) : given)});
    }
    set(m, ids, at);
}

void compare(ChartModel &m, const QUuid &id)
{
    const auto find = [&] {
        return std::find_if(m.baselines.begin(), m.baselines.end(), [&](const ChartBaseline &b) { return b.id == id && !b.isCompared(); });
    };
    if (find() == m.baselines.end())
        return;
    park(m);
    const auto chosen = find(); // parking may have taken one from the list
    for (GanttItem &it : m.items)
        if (const auto span = chosen->spans->constFind(it.id); span != chosen->spans->constEnd()) {
            it.baselineStart = span->start;
            it.baselineFinish = span->finish;
        } else {
            it.baselineStart.reset();
            it.baselineFinish.reset();
        }
    m.baselineSetAt = chosen->setAt;
    chosen->spans.reset();
    chosen->setAt.reset();
}

void rename(ChartModel &m, const QUuid &id, const QString &name)
{
    const QString wanted = trimmedName(name);
    const QVector<ChartBaseline> shown = all(m);
    if (wanted.isEmpty()
        || std::none_of(shown.cbegin(), shown.cend(), [&](const ChartBaseline &b) { return b.id == id && b.name != wanted; }))
        return;
    if (m.baselines.isEmpty()) {
        m.baselines.push_back({.name = wanted}); // the only one, which has an entry once it has a name
        return;
    }
    for (ChartBaseline &b : m.baselines)
        if (b.id == id) {
            b.name = uniqueName(m, wanted, id);
            return;
        }
}

void remove(ChartModel &m, const QUuid &id)
{
    for (const ChartBaseline &b : all(m))
        if (b.id == id) {
            if (b.isCompared())
                clear(m);
            else
                m.baselines.removeIf([&](const ChartBaseline &other) { return other.id == id; });
            return;
        }
}

void repair(ChartModel &m)
{
    if (m.baselines.isEmpty())
        return;
    QSet<QUuid> ids;
    bool hasCompared = false;
    for (ChartBaseline &b : m.baselines) {
        if (ids.contains(b.id))
            b.id = QUuid::createUuid();
        ids.insert(b.id);
        if (!b.isCompared())
            continue;
        if (hasCompared)
            b.spans.emplace(); // a second one compared recorded nothing, so it goes
        hasCompared = true;
        b.setAt.reset();
    }
    m.baselines.removeIf([](const ChartBaseline &b) { return b.spans && b.spans->isEmpty(); });
    // baselineSetAt goes only when the baseline is cleared, not when the last item in it is
    // deleted.
    if (!m.hasBaseline() && !m.baselineSetAt) {
        m.baselines.removeIf([](const ChartBaseline &b) { return b.isCompared(); });
        compareLatest(m);
    } else if (!hasCompared) {
        m.baselines.push_front({.name = uniqueName(m, ChartBaseline::defaultName())});
    }
}

Summary summary(const ChartModel &m)
{
    Summary s;
    std::optional<QDate> planned, current;
    for (const GanttItem &it : m.items) {
        if (it.kind == ItemKind::Summary)
            continue;
        const auto v = variance(it);
        if (!v)
            continue;
        ++s.baselined;
        s.late += v->isLate();
        s.early += v->isEarly();
        planned = planned ? std::max(*planned, *it.baselineFinish) : *it.baselineFinish;
        current = current ? std::max(*current, it.finish()) : it.finish();
    }
    if (planned && current)
        s.projectFinishVariance = int(planned->daysTo(*current));
    return s;
}

QString summaryText(const ChartModel &m)
{
    if (!m.hasBaseline())
        return QStringLiteral("Set a baseline to record today's plan, then see how the schedule moves from it.");
    const Summary s = summary(m);
    QStringList parts;
    if (m.baselineSetAt)
        parts << QStringLiteral("Set %1.").arg(QLocale().toString(*m.baselineSetAt, QLocale::ShortFormat));
    if (s.projectFinishVariance)
        parts << QStringLiteral("Project finish: %1.").arg(Variance::describe(*s.projectFinishVariance).toLower());
    parts << QStringLiteral("%1 of %2 late, %3 early.").arg(s.late).arg(s.baselined).arg(s.early);
    return parts.join(QLatin1Char(' '));
}

} // namespace Baseline
