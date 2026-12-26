// CSV import and export: a flat task table with a header row, as a spreadsheet, a ticket
// export, or a hand-typed plan arrives. The macOS app's CSVInterchange, column for column.
//
//   ID,Name,Type,Outline Level,Start,Finish,Duration (days),Work (hours),% Complete,...
//   1,Build phase,Summary,1,2026-01-05,2026-01-23,15,,33,,,
//   2,Design,Task,2,2026-01-05,2026-01-09,5,40,100,Alice,,First cut
//   3,Implement,Task,2,2026-01-12,2026-01-23,10,,0,Build Team[300%],2FS,
//
// MS Project's conventions: Outline Level expresses nesting, and a predecessor is a row's
// ID plus a two-letter type (2FS, 2SS…; bare 2 is finish-to-start). A trailing lag (2FS+3d)
// is parsed and then ignored: Gantlett's lag is the gap between the dates, so the file's own
// Start/Finish columns *are* the lag, and applying it twice would push the task out. Export
// writes each link's lag, in working days, as MS Project's "d" counts them. A
// resource's availability rides as a [300%] suffix; its work calendar has nowhere to go.
#include "Interchange.h"

#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QStringConverter>
#include <cmath>

namespace Interchange::Csv {

namespace {

constexpr Field kFields[] = {Field::Id,      Field::UniqueId, Field::Name,     Field::Type,           Field::OutlineLevel, Field::Start,
                             Field::Finish,  Field::Duration, Field::Work,           Field::PercentComplete,
                             Field::Resources, Field::Predecessors, Field::Notes, Field::BaselineStart,
                             Field::BaselineFinish, Field::Deadline, Field::Repeats};

QString header(Field f)
{
    switch (f) {
    case Field::Id: return QStringLiteral("ID");
    case Field::UniqueId: return QStringLiteral("Unique ID");
    case Field::Name: return QStringLiteral("Name");
    case Field::Type: return QStringLiteral("Type");
    case Field::OutlineLevel: return QStringLiteral("Outline Level");
    case Field::Start: return QStringLiteral("Start");
    case Field::Finish: return QStringLiteral("Finish");
    case Field::Duration: return QStringLiteral("Duration (days)");
    case Field::Work: return QStringLiteral("Work (hours)");
    case Field::PercentComplete: return QStringLiteral("% Complete");
    case Field::Resources: return QStringLiteral("Resources");
    case Field::Predecessors: return QStringLiteral("Predecessors");
    case Field::Notes: return QStringLiteral("Notes");
    case Field::BaselineStart: return QStringLiteral("Baseline Start");
    case Field::BaselineFinish: return QStringLiteral("Baseline Finish");
    case Field::Deadline: return QStringLiteral("Deadline");
    case Field::Repeats: return QStringLiteral("Repeats");
    }
    return {};
}

// Every squashed header spelling mapping onto the field: MS Project's, Jira's, and
// Smartsheet's names for the same columns as well as this app's.
QStringList aliases(Field f)
{
    switch (f) {
    case Field::Id: return {"id", "uid", "no", "num", "number", "row", "taskid"};
    // Read only: one that stays a row's own as rows come and go, where MS Project's "ID" is the
    // row's place in the list.
    case Field::UniqueId: return {"uniqueid", "issuekey"};
    case Field::Name: return {"name", "task", "taskname", "title", "summary", "description", "activity"};
    case Field::Type: return {"type", "kind", "tasktype"};
    case Field::OutlineLevel: return {"outlinelevel", "level", "indent", "outline", "wbslevel"};
    case Field::Start: return {"start", "startdate", "begin", "begindate", "from"};
    case Field::Finish: return {"finish", "finishdate", "end", "enddate", "due", "duedate", "to"};
    case Field::Duration: return {"duration", "durationdays", "days", "length"};
    case Field::Work: return {"work", "workhours", "hours", "effort", "efforthours", "allocatedhours"};
    case Field::PercentComplete: return {"complete", "percentcomplete", "pctcomplete", "progress", "done"};
    case Field::Resources: return {"resources", "resource", "resourcenames", "assignedto", "assignee", "owner", "who"};
    case Field::Predecessors: return {"predecessors", "predecessor", "dependson", "dependencies", "after"};
    case Field::Notes: return {"notes", "note", "comment", "comments", "detail", "details"};
    case Field::BaselineStart: return {"baselinestart", "baselinestartdate", "plannedstart", "originalstart"};
    case Field::BaselineFinish:
        return {"baselinefinish", "baselinefinishdate", "baselineend", "plannedfinish", "plannedend", "originalfinish",
                "originalend"};
    case Field::Deadline: return {"deadline", "finishby", "mustfinishby", "completeby"};
    case Field::Repeats: return {"repeats", "repeat", "recurrence", "recurs"};
    }
    return {};
}

// Letters and digits only, lowercased, so punctuation, spacing, and units can't cause a miss.
QString squash(const QString &s)
{
    QString out;
    for (const QChar c : s.toLower())
        if (c.isLetterOrNumber())
            out += c;
    return out;
}

// How a marker is written as a column: "Marker: Extra test required" for a flag,
// "Marker: Risk (Low / Medium / High)" for a level marker, whose levels a spreadsheet would
// otherwise have no way to order, and "Marker note: Risk" for its notes. The prefix is what
// keeps an arbitrary extra column (Cost, Owner…) from being read as a marker.
namespace MarkerColumn {

QString header(const Marker &m)
{
    return m.levels.isEmpty() ? QStringLiteral("Marker: %1").arg(m.name)
                              : QStringLiteral("Marker: %1 (%2)").arg(m.name, m.levels.join(QStringLiteral(" / ")));
}

QString noteHeader(const QString &name) { return QStringLiteral("Marker note: %1").arg(name); }

std::optional<QString> noteName(const QString &cell)
{
    const QString trimmed = cell.trimmed();
    static const QString prefix = QStringLiteral("marker note:");
    if (!trimmed.toLower().startsWith(prefix))
        return std::nullopt;
    const QString name = trimmed.mid(prefix.size()).trimmed();
    return name.isEmpty() ? std::nullopt : std::optional<QString>(name);
}

std::optional<Marker> marker(const QString &cell)
{
    const QString trimmed = cell.trimmed();
    static const QString prefix = QStringLiteral("marker:");
    if (!trimmed.toLower().startsWith(prefix))
        return std::nullopt;
    Marker m;
    m.name = trimmed.mid(prefix.size()).trimmed();
    const int open = m.name.lastIndexOf(QStringLiteral(" ("));
    if (m.name.endsWith(QLatin1Char(')')) && open >= 0) {
        for (const QString &level : m.name.mid(open + 2, m.name.size() - open - 3).split(QLatin1Char('/')))
            if (!level.trimmed().isEmpty())
                m.levels << level.trimmed();
        m.name = m.name.left(open).trimmed();
    }
    return m.name.isEmpty() ? std::nullopt : std::optional<Marker>(m);
}

} // namespace MarkerColumn

std::optional<Field> exactly(const QString &squashed)
{
    for (Field f : kFields)
        if (aliases(f).contains(squashed))
            return f;
    return std::nullopt;
}

// The field a header cell that names none exactly begins like. Not by the shortest names, or
// "Total" would be "to", nor the IDs', or "Number of people" would be one.
std::optional<Field> nearly(const QString &squashed)
{
    for (Field f : kFields)
        if (f != Field::Id && f != Field::UniqueId)
            for (const QString &a : aliases(f))
                if (a.size() > 2 && squashed.startsWith(a))
                    return f;
    return std::nullopt;
}

QString number(double v)
{
    return v == std::round(v) ? QString::number(qint64(std::llround(v))) : QString::number(v, 'f', 2);
}

// Quoted only where it must be, embedded quotes doubled (RFC 4180).
QString escape(const QString &v)
{
    if (!v.contains(QLatin1Char(',')) && !v.contains(QLatin1Char('"')) && !v.contains(QLatin1Char('\n'))
        && !v.contains(QLatin1Char('\r')))
        return v;
    QString q = v;
    q.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + q + QLatin1Char('"');
}

QString typeName(ItemKind k)
{
    return k == ItemKind::Milestone ? QStringLiteral("Milestone")
         : k == ItemKind::Summary   ? QStringLiteral("Summary")
                                    : QStringLiteral("Task");
}

ItemKind parseKind(const QString &v)
{
    const QString s = squash(v);
    if (s.startsWith(QLatin1String("milestone")) || s == QLatin1String("event"))
        return ItemKind::Milestone;
    if (s.startsWith(QLatin1String("summary")) || s.startsWith(QLatin1String("group")) || s.startsWith(QLatin1String("phase"))
        || s.startsWith(QLatin1String("parent")))
        return ItemKind::Summary;
    return ItemKind::Task;
}

// Tolerates a unit suffix ("40h", "5 days") and thousands separators.
std::optional<double> parseNumber(const QString &v)
{
    QString digits;
    for (const QChar c : v)
        if (c.isDigit() || c == QLatin1Char('.') || c == QLatin1Char('-'))
            digits += c;
    bool ok = false;
    const double d = digits.toDouble(&ok);
    return ok ? std::optional(d) : std::nullopt;
}

// Days, from "5", "5 days", "2w", "2 weeks", "1 month" (30 days), or hours at eight to the day.
std::optional<double> parseDuration(const QString &v)
{
    const auto n = parseNumber(v);
    if (!n)
        return n;
    const QString lower = v.toLower();
    const auto letter = std::find_if(lower.cbegin(), lower.cend(), [](QChar c) { return c.isLetter(); });
    const QStringView unit = QStringView(lower).mid(letter - lower.cbegin());
    if (unit.startsWith(QLatin1Char('w')))
        return *n * 7;
    if (unit.startsWith(QLatin1String("mo")))
        return *n * 30;
    if (unit.startsWith(QLatin1Char('h')))
        return std::ceil(*n / 8);
    return n;
}

// 0–100 ("75", "75%") or a spreadsheet's 0–1 fraction ("0.75"); a bare 1 is one percent.
std::optional<double> parsePercent(const QString &v)
{
    const auto n = parseNumber(v);
    if (!n || v.contains(QLatin1Char('%')) || *n <= 0 || *n >= 1)
        return n;
    return *n * 100;
}

// The spellings accepted, in priority order. Slashed dates are month-first, as MS Project
// and Excel write them in a US locale; yyyy-MM-dd, which this writes, is unambiguous.
QDate parseDate(const QString &v)
{
    static const char *const formats[] = {"yyyy-MM-dd", "yyyy-MM-dd HH:mm", "yyyy-MM-dd'T'HH:mm:ss", "yyyy-MM-dd HH:mm:ss",
                                          "yyyy/MM/dd", "MM/dd/yyyy", "MM/dd/yyyy HH:mm", "MM/dd/yy", "MM/dd/yy HH:mm",
                                          "dd-MMM-yyyy", "d MMM yyyy", "MMM d, yyyy"};
    const QString t = v.trimmed();
    const QLocale c = QLocale::c();
    for (const char *f : formats) {
        const QDateTime dt = c.toDateTime(t, QLatin1String(f));
        if (dt.isValid()) {
            QDate d = dt.date();
            if (QLatin1String(f).contains(QLatin1String("yy")) && !QLatin1String(f).contains(QLatin1String("yyyy"))
                && d.year() < 1970)
                d = d.addYears(100); // two-digit years mean this century
            return d;
        }
    }
    const QDateTime iso = QDateTime::fromString(t, Qt::ISODate);
    return iso.isValid() ? iso.toLocalTime().date() : QDate();
}

struct Allocation {
    QString name;
    std::optional<double> availability;
};

// "Alice; Build Team[300%]": split on both separators, since MS Project's own CSV uses
// commas inside a quoted cell and a semicolon is what survives an unquoted one.
QVector<Allocation> parseResourceList(const QString &v)
{
    QVector<Allocation> out;
    static const QRegularExpression sep(QStringLiteral("[;,]"));
    for (QString entry : v.split(sep, Qt::SkipEmptyParts)) {
        entry = entry.trimmed();
        Allocation a;
        const int open = entry.lastIndexOf(QLatin1Char('[')), close = entry.lastIndexOf(QLatin1Char(']'));
        if (open >= 0 && close > open) {
            const QString units = entry.mid(open + 1, close - open - 1);
            // "[300%]" is a percentage; a bare "[3]" is already a multiplier (MSPDI's form).
            if (const auto n = parseNumber(units))
                a.availability = units.contains(QLatin1Char('%')) ? *n / 100 : *n;
            entry = entry.left(open).trimmed();
        }
        if (entry.isEmpty())
            continue;
        a.name = entry;
        out.push_back(a);
    }
    return out;
}

// "2FS; A-12SS+3d", against the IDs the file has, the longest of them `longest` characters. Any
// lag is dropped (see the top of this file).
QVector<Predecessor> parsePredecessors(const QString &v, const QSet<QString> &ids, qsizetype longest)
{
    QVector<Predecessor> out;
    static const QRegularExpression sep(QStringLiteral("[;,]"));
    for (const QString &raw : v.split(sep, Qt::SkipEmptyParts)) {
        const QString text = raw.trimmed();
        // An ID of the file's own first ("A-12FS", "1.2"), the longest that leaves only a
        // relationship after it.
        static const QRegularExpression relationship(QStringLiteral("^\\s*(FS|SS|FF|SF)?\\s*([+-].*)?$"),
                                                     QRegularExpression::CaseInsensitiveOption);
        QString id;
        for (qsizetype n = std::min(text.size(), longest); n > 0 && id.isEmpty(); --n)
            if (ids.contains(text.left(n)) && relationship.match(text.mid(n)).hasMatch())
                id = text.left(n);
        for (qsizetype i = 0, known = id.size(); known == 0 && i < text.size() && text[i].isDigit(); ++i)
            id += text[i];
        if (id.isEmpty())
            continue;
        const QString suffix = squash(text.mid(id.size())).left(2);
        const DependencyType type = suffix == QLatin1String("ss")   ? DependencyType::StartToStart
                                  : suffix == QLatin1String("ff")   ? DependencyType::FinishToFinish
                                  : suffix == QLatin1String("sf")   ? DependencyType::StartToFinish
                                                                    : DependencyType::FinishToStart;
        out.push_back({id, type});
    }
    return out;
}

// RFC 4180: quoted fields may hold commas, doubled quotes, and line breaks (notes do).
QVector<QStringList> parse(const QString &text)
{
    QVector<QStringList> rows;
    QStringList row;
    QString field;
    bool inQuotes = false;
    auto endField = [&] {
        row << field;
        field.clear();
    };
    auto endRow = [&] {
        endField();
        rows << row;
        row.clear();
    };
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (inQuotes) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < text.size() && text[i + 1] == QLatin1Char('"')) {
                    field += QLatin1Char('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field += c;
            }
        } else if (c == QLatin1Char('"')) {
            inQuotes = true;
        } else if (c == QLatin1Char(',')) {
            endField();
        } else if (c == QLatin1Char('\r') || c == QLatin1Char('\n')) {
            if (c == QLatin1Char('\r') && i + 1 < text.size() && text[i + 1] == QLatin1Char('\n'))
                ++i;
            endRow();
        } else {
            field += c;
        }
    }
    if (!field.isEmpty() || !row.isEmpty())
        endRow();
    return rows;
}

// What a column says about a task, where that's something to compare when the file is imported
// again.
QString imported(Field f)
{
    switch (f) {
    case Field::Id:
    case Field::UniqueId: return {};
    case Field::Name: return Fields::kName;
    case Field::Type: return Fields::kKind;
    case Field::OutlineLevel: return Fields::kParent;
    case Field::Start: return Fields::kStart;
    case Field::Finish:
    case Field::Duration: return Fields::kFinish;
    case Field::Work: return Fields::kWork;
    case Field::PercentComplete: return Fields::kComplete;
    case Field::Resources: return Fields::kResources;
    case Field::Predecessors: return Fields::kPredecessors;
    case Field::Notes: return Fields::kNotes;
    case Field::BaselineStart: return Fields::kBaselineStart;
    case Field::BaselineFinish: return Fields::kBaselineFinish;
    case Field::Deadline: return Fields::kDeadline;
    case Field::Repeats: return Fields::kRepeats;
    }
    return {};
}

// Why the rows can't be told apart next time, if they can't: every one needs an ID, and one of
// its own. Empty when they can.
QString keyProblem(const QVector<Task> &tasks, bool hasColumn)
{
    if (!hasColumn)
        return QStringLiteral("It has no ID column.");
    QHash<QString, QString> seen;
    for (const Task &t : tasks) {
        if (t.key.isEmpty())
            return QStringLiteral("“") + t.name + QStringLiteral("” has no ID.");
        if (const auto other = seen.constFind(t.key); other != seen.cend())
            return QStringLiteral("“%1” and “%2” have the same ID, %3.").arg(*other, t.name, t.key);
        seen.insert(t.key, t.name);
    }
    return {};
}

} // namespace

// Marker columns are told apart by their "Marker:" prefix first, so a standard field's loose
// matching can never claim one. Then the exact names, wherever they are, before the near ones,
// so that MS Project's "Task Mode" isn't the name when "Name" comes after it.
Header::Header(const QStringList &cells)
{
    QVector<QPair<int, QString>> rest;
    for (int i = 0; i < cells.size(); ++i) {
        if (const auto name = MarkerColumn::noteName(cells[i]))
            notes.insert(name->toLower(), i);
        else if (const auto m = MarkerColumn::marker(cells[i]))
            markers.push_back({i, *m});
        else if (const QString s = squash(cells[i]); !s.isEmpty())
            rest.push_back({i, s});
    }
    for (const auto &[i, s] : std::as_const(rest))
        if (const auto f = exactly(s); f && !columns.contains(*f))
            columns.insert(*f, i);
    for (const auto &[i, s] : std::as_const(rest))
        if (!exactly(s))
            if (const auto f = nearly(s); f && !columns.contains(*f))
                columns.insert(*f, i);
}

std::optional<Field> Header::fieldAt(int index) const
{
    for (auto it = columns.cbegin(); it != columns.cend(); ++it)
        if (it.value() == index)
            return it.key();
    return std::nullopt;
}

QByteArray write(const Project &p)
{
    QHash<QString, double> availability;
    for (const ResourceEntry &r : p.resources)
        if (!availability.contains(r.name.toLower()))
            availability.insert(r.name.toLower(), r.availability);

    // Markers follow the standard columns: one per marker, and a note column beside it when
    // any value has a note.
    QVector<QPair<Marker, bool>> markerColumns;
    for (const Marker &m : p.markers) {
        const bool hasNotes = std::any_of(p.tasks.cbegin(), p.tasks.cend(), [&](const Task &t) {
            return std::any_of(t.markers.cbegin(), t.markers.cend(),
                               [&](const MarkerReading &r) { return r.marker == m.name && !r.note.isEmpty(); });
        });
        markerColumns.push_back({m, hasNotes});
    }

    QStringList lines;
    QStringList head;
    // Deadlines and repeats have a column only when something has one.
    const bool hasDeadlines = std::any_of(p.tasks.cbegin(), p.tasks.cend(), [](const Task &t) { return t.deadline.isValid(); });
    const bool hasRepeats = std::any_of(p.tasks.cbegin(), p.tasks.cend(), [](const Task &t) { return t.recurrence.has_value(); });
    QVector<Field> fields;
    for (Field f : kFields)
        if (f != Field::UniqueId && (f != Field::Deadline || hasDeadlines) && (f != Field::Repeats || hasRepeats))
            fields << f;
    for (Field f : std::as_const(fields))
        head << escape(header(f));
    for (const auto &[m, hasNotes] : markerColumns) {
        head << escape(MarkerColumn::header(m));
        if (hasNotes)
            head << escape(MarkerColumn::noteHeader(m.name));
    }
    lines << head.join(QLatin1Char(','));
    for (const Task &t : p.tasks) {
        const int duration = t.kind == ItemKind::Milestone ? 0 : std::max<qint64>(1, t.start.daysTo(t.finish) + 1);
        QStringList cells;
        for (Field f : std::as_const(fields)) {
            QString v;
            switch (f) {
            case Field::Id: v = t.externalID; break;
            case Field::UniqueId: break;
            case Field::Name: v = t.name; break;
            case Field::Type: v = typeName(t.kind); break;
            case Field::OutlineLevel: v = QString::number(t.outlineLevel); break;
            case Field::Start: v = t.start.toString(Qt::ISODate); break;
            case Field::Finish: v = t.finish.toString(Qt::ISODate); break;
            case Field::Duration: v = QString::number(duration); break;
            case Field::Work: v = t.workHours ? number(*t.workHours) : QString(); break;
            case Field::PercentComplete: v = t.percentComplete == 0 ? QStringLiteral("0") : number(t.percentComplete); break;
            case Field::Resources: {
                QStringList names;
                for (const QString &n : t.resourceNames) {
                    const double a = availability.value(n.toLower(), 1);
                    names << (std::abs(a - 1) > 0.0001 ? QStringLiteral("%1[%2%]").arg(n, number(a * 100)) : n);
                }
                v = names.join(QStringLiteral("; "));
                break;
            }
            case Field::Predecessors: {
                QStringList refs;
                for (const Predecessor &pred : t.predecessors)
                    refs << pred.externalID + DependencyTypes::shortName(pred.type) + Dependency::lagSuffix(pred.lagDays);
                v = refs.join(QStringLiteral("; "));
                break;
            }
            case Field::Notes: v = t.notes; break;
            case Field::BaselineStart: v = t.baselineStart.isValid() ? t.baselineStart.toString(Qt::ISODate) : QString(); break;
            case Field::BaselineFinish: v = t.baselineFinish.isValid() ? t.baselineFinish.toString(Qt::ISODate) : QString(); break;
            case Field::Deadline: v = t.deadline.isValid() ? t.deadline.toString(Qt::ISODate) : QString(); break;
            case Field::Repeats: v = t.recurrence ? t.recurrence->text() : QString(); break;
            }
            cells << escape(v);
        }
        for (const auto &[m, hasNotes] : markerColumns) {
            const auto r = std::find_if(t.markers.cbegin(), t.markers.cend(),
                                        [&](const MarkerReading &r) { return r.marker == m.name; });
            cells << escape(r == t.markers.cend() ? QString() : r->level.value_or(QStringLiteral("Yes")));
            if (hasNotes)
                cells << escape(r == t.markers.cend() ? QString() : r->note);
        }
        lines << cells.join(QLatin1Char(','));
    }
    // CRLF, as RFC 4180 specifies and Excel prefers; the reader accepts either.
    return (lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n")).toUtf8();
}

Project read(const QByteArray &data, QString &error)
{
    Project p;
    auto decoder = QStringDecoder(QStringDecoder::Utf8);
    QString text = decoder(data);
    if (decoder.hasError())
        text = QString::fromLatin1(data);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    const QVector<QStringList> rows = parse(text);
    if (rows.isEmpty())
        return p;

    const Header header(rows.first());
    if (!header.columns.contains(Field::Name)) {
        error = QStringLiteral("That CSV file has no recognizable task-name column. Expected a header row starting with "
                               "columns like “ID, Name, Type, Outline Level, Start, Finish”.");
        return p;
    }
    return read(rows.mid(1), header);
}

Project read(const QVector<QStringList> &rows, const Header &head, const QVector<int> &groupLevels)
{
    Project p;
    const QHash<Field, int> &columns = head.columns;
    auto cell = [&](const QStringList &row, Field f) -> QString {
        const int i = columns.value(f, -1);
        return i >= 0 && i < row.size() ? row[i].trimmed() : QString();
    };

    QHash<QString, ResourceEntry> resources;
    // The IDs its rows go by, which predecessors are read against.
    QSet<QString> ids;
    qsizetype longestID = 0;
    for (const QStringList &row : rows)
        if (const QString id = cell(row, Field::Id); !id.isEmpty()) {
            ids.insert(id);
            longestID = std::max(longestID, id.size());
        }
    // Every row's task, those with no dates of their own left invalid for now.
    QVector<Task> tasks;
    for (int r = 0; r < rows.size(); ++r) {
        const QStringList &row = rows[r];
        const QString name = cell(row, Field::Name);
        if (name.isEmpty())
            continue; // blank lines, and rows with nothing to call the task
        Task t;
        t.kind = parseKind(cell(row, Field::Type));
        const QDate start = parseDate(cell(row, Field::Start));
        const QDate finish = parseDate(cell(row, Field::Finish));
        const auto duration = parseDuration(cell(row, Field::Duration));
        // MS Project's milestones are the rows with no duration.
        if (duration == 0.0 && cell(row, Field::Type).isEmpty() && (!finish.isValid() || finish == start))
            t.kind = ItemKind::Milestone;
        // Start anchors; the others fill in around whichever of them the file gave.
        QDate resolvedStart = start.isValid() ? start : finish;
        if (!start.isValid() && finish.isValid() && duration && *duration > 1 && t.kind != ItemKind::Milestone)
            resolvedStart = finish.addDays(1 - qint64(std::llround(*duration)));
        QDate resolvedFinish = resolvedStart;
        if (finish.isValid() && finish >= resolvedStart)
            resolvedFinish = finish;
        else if (resolvedStart.isValid() && t.kind != ItemKind::Milestone && duration && *duration >= 1)
            resolvedFinish = resolvedStart.addDays(qint64(std::llround(*duration)) - 1);

        for (const Allocation &a : parseResourceList(cell(row, Field::Resources))) {
            if (!resources.contains(a.name.toLower())) {
                ResourceEntry e;
                e.name = a.name;
                e.availability = a.availability.value_or(1);
                resources.insert(a.name.toLower(), e);
            }
            t.resourceNames << a.name;
        }
        const QDate bs = parseDate(cell(row, Field::BaselineStart));
        if (bs.isValid()) {
            const QDate bf = parseDate(cell(row, Field::BaselineFinish));
            t.baselineStart = bs;
            t.baselineFinish = bf.isValid() ? std::max(bf, bs) : bs;
        }
        t.deadline = parseDate(cell(row, Field::Deadline));
        t.recurrence = Recurrence::fromText(cell(row, Field::Repeats));
        const QString id = cell(row, Field::Id);
        // The row's own position when a file has no ID column, so its predecessor references
        // (which would then be row numbers) still resolve.
        t.externalID = id.isEmpty() ? QString::number(r + 1) : id;
        t.key = columns.contains(Field::UniqueId) ? cell(row, Field::UniqueId) : id;
        t.name = name;
        bool ok = false;
        const int level = cell(row, Field::OutlineLevel).toInt(&ok);
        t.outlineLevel = ok ? level : groupLevels.value(r, 0) + 1;
        t.start = resolvedStart;
        t.finish = resolvedFinish;
        t.percentComplete = parsePercent(cell(row, Field::PercentComplete)).value_or(0);
        t.workHours = parseNumber(cell(row, Field::Work));
        t.notes = cell(row, Field::Notes);
        t.predecessors = parsePredecessors(cell(row, Field::Predecessors), ids, longestID);
        for (const auto &[index, m] : head.markers) {
            const QString value = index < row.size() ? row[index].trimmed() : QString();
            if (value.isEmpty())
                continue;
            const int noteIndex = head.notes.value(m.name.toLower(), -1);
            const QString note = noteIndex >= 0 && noteIndex < row.size() ? row[noteIndex].trimmed() : QString();
            if (m.levels.isEmpty()) {
                // A flag: anything but an explicit no is on.
                static const QStringList off{"no", "false", "0", "n", "off"};
                if (!off.contains(value.toLower()))
                    t.markers.push_back({m.name, std::nullopt, note});
            } else {
                t.markers.push_back({m.name, value, note});
            }
        }
        tasks.push_back(t);
    }

    // A phase's heading often has no dates: it spans what it holds. Any other row without them
    // has no schedule to import.
    for (qsizetype i = tasks.size() - 1; i >= 0; --i) {
        Task &t = tasks[i];
        if (t.start.isValid())
            continue;
        QDate first, last;
        for (qsizetype k = i + 1; k < tasks.size() && tasks[k].outlineLevel > t.outlineLevel; ++k) {
            if (!tasks[k].start.isValid())
                continue;
            first = first.isValid() ? std::min(first, tasks[k].start) : tasks[k].start;
            last = last.isValid() ? std::max(last, tasks[k].finish) : tasks[k].finish;
        }
        t.start = first;
        t.finish = last;
    }
    QSet<QString> declared;
    for (const Task &t : std::as_const(tasks)) {
        if (!t.start.isValid()) {
            p.leftOut << t.name;
            if (!t.key.isEmpty())
                p.leftOutKeys.insert(t.key);
            continue;
        }
        for (const QString &name : t.resourceNames)
            if (const QString key = name.toLower(); !declared.contains(key)) {
                declared.insert(key);
                p.resources.push_back(resources.value(key));
            }
        p.tasks.push_back(t);
    }
    for (const auto &[index, m] : head.markers)
        p.markers.push_back(m);

    QSet<QString> says;
    for (auto it = columns.cbegin(); it != columns.cend(); ++it)
        if (const QString field = imported(it.key()); !field.isEmpty())
            says.insert(field);
    if (columns.contains(Field::Finish) && !columns.contains(Field::Start))
        says.insert(Fields::kStart);
    if (std::any_of(groupLevels.cbegin(), groupLevels.cend(), [](int level) { return level > 0; }))
        says.insert(Fields::kParent);
    p.columns = says;
    p.noteColumns = QSet<QString>(head.notes.keyBegin(), head.notes.keyEnd());
    p.keyProblem = keyProblem(p.tasks, columns.contains(Field::UniqueId) || columns.contains(Field::Id));
    return p;
}

} // namespace Interchange::Csv
