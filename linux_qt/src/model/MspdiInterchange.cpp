// MSPDI import and export: Microsoft Project's documented XML interchange format, and the
// full-fidelity side of the pair. The macOS app's MSPDIInterchange, element for element,
// read here with QDom (namespace-aware, matched on local names, since files vary in
// whether they declare MS Project's namespace) and written with QXmlStreamWriter, both of
// which every platform has.
//
// Three decisions follow the Mac's, being where the two apps' scheduling differs:
// - Exported leaf tasks are <Manual>1</Manual>, so MS Project keeps the dates written
//   rather than recomputing them from the links. Summaries stay automatic.
// - <Work> becomes hours of work only for a task the file marks effort-driven
//   (<Type>2</Type> or <EffortDriven>1</EffortDriven>): MS Project writes <Work> for every
//   assigned task, and adopting it everywhere would re-derive every imported span.
// - Link lag is read and discarded. Gantlett's lag is the gap between two tasks' dates, and
//   the file's own <Start> already contains it. Adding the lag on top would apply it twice.
//   Export writes each link's lag in working days.
#include "Interchange.h"

#include <QBuffer>
#include <QDateTime>
#include <QDomDocument>
#include <QHash>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>

namespace Interchange::Mspdi {

namespace {

constexpr int kBaseCalendarUID = 1;       // resource calendars are 2 and up
constexpr double kDefaultHoursPerDay = 8; // what <MinutesPerDay> and durations are stated against

QString dateTime(const QDate &d, int hour)
{
    return QDateTime(d, QTime(hour, 0)).toString(QStringLiteral("yyyy-MM-dd'T'HH:mm:ss"));
}

QString isoDuration(double hours)
{
    const int minutes = std::max(0, int(std::lround(hours * 60)));
    return QStringLiteral("PT%1H%2M0S").arg(minutes / 60).arg(minutes % 60);
}

QString decimal(double v) { return v == std::round(v) ? QString::number(v, 'f', 1) : QString::number(v, 'f', 4); }

// MSPDI numbers the relationships in its own order.
int linkType(DependencyType t)
{
    switch (t) {
    case DependencyType::FinishToFinish: return 0;
    case DependencyType::FinishToStart: return 1;
    case DependencyType::StartToFinish: return 2;
    case DependencyType::StartToStart: return 3;
    }
    return 1;
}

DependencyType dependencyType(int v)
{
    switch (v) {
    case 0: return DependencyType::FinishToFinish;
    case 2: return DependencyType::StartToFinish;
    case 3: return DependencyType::StartToStart;
    default: return DependencyType::FinishToStart;
    }
}

// Working hours <Duration> states: the Mon–Fri days in the span at eight hours each.
// Informative rather than load-bearing; <Start>/<Finish> place the task.
double workingHours(ItemKind kind, const QDate &start, const QDate &finish)
{
    if (kind == ItemKind::Milestone)
        return 0;
    int days = 0;
    for (QDate d = start; d <= finish && days < 10000; d = d.addDays(1))
        days += WorkCalendar::standard().isWorkingDay(d);
    return std::max(1, days) * kDefaultHoursPerDay;
}

// A working day as clock times from 08:00, split round a lunch hour once it runs past
// four hours, so eight hours comes out as MS Project's own 08:00–12:00 / 13:00–17:00.
QVector<QPair<QString, QString>> workingSpans(double hoursPerDay)
{
    const double hours = std::clamp(hoursPerDay, 0.0, 24.0);
    auto clock = [](double h) {
        const int minutes = int(std::lround(std::clamp(h, 0.0, 23.98) * 60));
        return QStringLiteral("%1:%2:00").arg(minutes / 60, 2, 10, QLatin1Char('0')).arg(minutes % 60, 2, 10, QLatin1Char('0'));
    };
    if (hours <= 0)
        return {};
    if (hours <= 4)
        return {{QStringLiteral("08:00:00"), clock(8 + hours)}};
    return {{QStringLiteral("08:00:00"), QStringLiteral("12:00:00")},
            {QStringLiteral("13:00:00"), clock(13 + std::min(hours - 4, 10.0))}};
}

void element(QXmlStreamWriter &w, const QString &name, const QString &value) { w.writeTextElement(name, value); }

void writeCalendar(QXmlStreamWriter &w, int uid, const QString &name, const QSet<int> &weekdays, double hoursPerDay, bool base)
{
    w.writeStartElement(QStringLiteral("Calendar"));
    element(w, QStringLiteral("UID"), QString::number(uid));
    element(w, QStringLiteral("Name"), name);
    element(w, QStringLiteral("IsBaseCalendar"), base ? QStringLiteral("1") : QStringLiteral("0"));
    element(w, QStringLiteral("BaseCalendarUID"), base ? QStringLiteral("-1") : QString::number(kBaseCalendarUID));
    w.writeStartElement(QStringLiteral("WeekDays"));
    // All seven named, so a reader needn't fall back to the base calendar. DayType is
    // numbered Sunday = 1, as the work calendar is.
    for (int day = 1; day <= 7; ++day) {
        w.writeStartElement(QStringLiteral("WeekDay"));
        element(w, QStringLiteral("DayType"), QString::number(day));
        const bool working = weekdays.contains(day);
        element(w, QStringLiteral("DayWorking"), working ? QStringLiteral("1") : QStringLiteral("0"));
        if (working) {
            w.writeStartElement(QStringLiteral("WorkingTimes"));
            for (const auto &[from, to] : workingSpans(hoursPerDay)) {
                w.writeStartElement(QStringLiteral("WorkingTime"));
                element(w, QStringLiteral("FromTime"), from);
                element(w, QStringLiteral("ToTime"), to);
                w.writeEndElement();
            }
            w.writeEndElement();
        }
        w.writeEndElement();
    }
    w.writeEndElement();
    w.writeEndElement();
}

// A marker carried in MS Project's custom fields: a flag in a Flag field; a level marker in
// a Text field with a value list of its levels, lowest first; and its notes, where any value
// has one, in a further Text field whose alias is the marker's name and " note".
struct MarkerField {
    Marker marker;
    int fieldID = 0;
    QString fieldName;
    int noteFieldID = 0; // 0 when it has no notes
    QString noteFieldName;
};

struct CustomField {
    int id;
    QString name;
};

// MS Project's field ids for Task Text1–30 and Flag1–20.
const QVector<CustomField> &textFields()
{
    static const QVector<CustomField> fields = [] {
        const int first[] = {188743731, 188743734, 188743737, 188743740, 188743743,
                             188743746, 188743747, 188743748, 188743749, 188743750};
        QVector<CustomField> out;
        for (int i = 0; i < 30; ++i)
            out.push_back({i < 10 ? first[i] : 188743997 + (i - 10), QStringLiteral("Text%1").arg(i + 1)});
        return out;
    }();
    return fields;
}

const QVector<CustomField> &flagFields()
{
    static const QVector<CustomField> fields = [] {
        QVector<CustomField> out;
        for (int i = 0; i < 20; ++i)
            out.push_back({i < 10 ? 188743752 + i : 188743972 + (i - 10), QStringLiteral("Flag%1").arg(i + 1)});
        return out;
    }();
    return fields;
}

// The fields a project's markers take, in order. A marker beyond the twenty flags or thirty
// text fields MS Project has is left out.
QVector<MarkerField> allocateMarkerFields(const Project &p)
{
    int flags = 0, texts = 0;
    QVector<MarkerField> out;
    for (const Marker &m : p.markers) {
        const bool isFlag = m.levels.isEmpty();
        if (isFlag ? flags >= flagFields().size() : texts >= textFields().size())
            continue;
        const CustomField field = isFlag ? flagFields()[flags++] : textFields()[texts++];
        MarkerField allocated{m, field.id, field.name, 0, {}};
        const bool hasNotes = std::any_of(p.tasks.cbegin(), p.tasks.cend(), [&](const Task &t) {
            return std::any_of(t.markers.cbegin(), t.markers.cend(),
                               [&](const MarkerReading &r) { return r.marker == m.name && !r.note.isEmpty(); });
        });
        if (hasNotes && texts < textFields().size()) {
            allocated.noteFieldID = textFields()[texts].id;
            allocated.noteFieldName = textFields()[texts++].name;
        }
        out.push_back(allocated);
    }
    return out;
}

void writeExtendedAttributes(QXmlStreamWriter &w, const QVector<MarkerField> &fields)
{
    auto define = [&](int id, const QString &name, const QString &alias, const QStringList &values) {
        w.writeStartElement(QStringLiteral("ExtendedAttribute"));
        element(w, QStringLiteral("FieldID"), QString::number(id));
        element(w, QStringLiteral("FieldName"), name);
        element(w, QStringLiteral("Alias"), alias);
        if (!values.isEmpty()) {
            w.writeStartElement(QStringLiteral("ValueList"));
            for (int i = 0; i < values.size(); ++i) {
                w.writeStartElement(QStringLiteral("Value"));
                element(w, QStringLiteral("ID"), QString::number(i + 1));
                element(w, QStringLiteral("Value"), values[i]);
                w.writeEndElement();
            }
            w.writeEndElement();
        }
        w.writeEndElement();
    };
    w.writeStartElement(QStringLiteral("ExtendedAttributes"));
    for (const MarkerField &f : fields) {
        define(f.fieldID, f.fieldName, f.marker.name, f.marker.levels);
        if (f.noteFieldID)
            define(f.noteFieldID, f.noteFieldName, f.marker.name + QStringLiteral(" note"), {});
    }
    w.writeEndElement();
}

void writeExtendedAttribute(QXmlStreamWriter &w, int fieldID, const QString &value)
{
    w.writeStartElement(QStringLiteral("ExtendedAttribute"));
    element(w, QStringLiteral("FieldID"), QString::number(fieldID));
    element(w, QStringLiteral("Value"), value);
    w.writeEndElement();
}

// Child order follows the schema's sequence for Task, which MS Project reads strictly.
void writeTask(QXmlStreamWriter &w, const Task &t, const QVector<MarkerField> &markerFields)
{
    const bool effort = t.kind == ItemKind::Task && t.workHours.value_or(0) > 0;
    w.writeStartElement(QStringLiteral("Task"));
    element(w, QStringLiteral("UID"), t.externalID);
    element(w, QStringLiteral("ID"), t.externalID);
    element(w, QStringLiteral("Name"), t.name);
    element(w, QStringLiteral("Active"), QStringLiteral("1"));
    element(w, QStringLiteral("Manual"), t.kind == ItemKind::Summary ? QStringLiteral("0") : QStringLiteral("1"));
    element(w, QStringLiteral("Type"), effort ? QStringLiteral("2") : QStringLiteral("1")); // fixed work / duration
    element(w, QStringLiteral("OutlineLevel"), QString::number(t.outlineLevel));
    element(w, QStringLiteral("Priority"), QStringLiteral("500"));
    element(w, QStringLiteral("Start"), dateTime(t.start, 8));
    element(w, QStringLiteral("Finish"), dateTime(t.finish, t.kind == ItemKind::Milestone ? 8 : 17));
    element(w, QStringLiteral("Duration"), isoDuration(workingHours(t.kind, t.start, t.finish)));
    element(w, QStringLiteral("DurationFormat"), QStringLiteral("7"));
    if (effort)
        element(w, QStringLiteral("Work"), isoDuration(*t.workHours));
    element(w, QStringLiteral("EffortDriven"), effort ? QStringLiteral("1") : QStringLiteral("0"));
    element(w, QStringLiteral("Milestone"), t.kind == ItemKind::Milestone ? QStringLiteral("1") : QStringLiteral("0"));
    element(w, QStringLiteral("Summary"), t.kind == ItemKind::Summary ? QStringLiteral("1") : QStringLiteral("0"));
    const QString pct = QString::number(std::lround(t.percentComplete));
    element(w, QStringLiteral("PercentComplete"), pct);
    element(w, QStringLiteral("PercentWorkComplete"), pct);
    element(w, QStringLiteral("ConstraintType"), QStringLiteral("0")); // as soon as possible
    if (t.deadline.isValid())
        element(w, QStringLiteral("Deadline"), dateTime(t.deadline, 17));
    if (!t.notes.isEmpty())
        element(w, QStringLiteral("Notes"), t.notes);
    for (const Predecessor &p : t.predecessors) {
        w.writeStartElement(QStringLiteral("PredecessorLink"));
        element(w, QStringLiteral("PredecessorUID"), p.externalID);
        element(w, QStringLiteral("Type"), QString::number(linkType(p.type)));
        element(w, QStringLiteral("CrossProject"), QStringLiteral("0"));
        // Tenths of a minute, in eight-hour working days (format 7).
        element(w, QStringLiteral("LinkLag"), QString::number(p.lagDays * 4800));
        element(w, QStringLiteral("LagFormat"), QStringLiteral("7"));
        w.writeEndElement();
    }
    // Marker values, after the links and before the baseline.
    for (const MarkerField &f : markerFields) {
        const auto r = std::find_if(t.markers.cbegin(), t.markers.cend(),
                                    [&](const MarkerReading &r) { return r.marker == f.marker.name; });
        if (r == t.markers.cend())
            continue;
        writeExtendedAttribute(w, f.fieldID, f.marker.levels.isEmpty() ? QStringLiteral("1") : r->level.value_or(QString()));
        if (f.noteFieldID && !r->note.isEmpty())
            writeExtendedAttribute(w, f.noteFieldID, r->note);
    }
    // Baseline 0, MS Project's primary one, is the one compared, and the others follow as 1 to
    // 10, after the links as the schema requires.
    QMap<int, ChartBaseline::Span> baselines = t.otherBaselines;
    if (t.baselineStart.isValid() && t.baselineFinish.isValid())
        baselines.insert(0, {t.baselineStart, t.baselineFinish});
    for (auto b = baselines.cbegin(); b != baselines.cend(); ++b) {
        w.writeStartElement(QStringLiteral("Baseline"));
        element(w, QStringLiteral("Number"), QString::number(b.key()));
        element(w, QStringLiteral("Start"), dateTime(b->start, 8));
        element(w, QStringLiteral("Finish"), dateTime(b->finish, t.kind == ItemKind::Milestone ? 8 : 17));
        element(w, QStringLiteral("Duration"), isoDuration(workingHours(t.kind, b->start, b->finish)));
        element(w, QStringLiteral("DurationFormat"), QStringLiteral("7"));
        w.writeEndElement();
    }
    w.writeEndElement();
}

// ---------------------------------------------------------------------------------------
// Reading helpers: children by local name

QVector<QDomElement> children(const QDomElement &e, const QString &name)
{
    QVector<QDomElement> out;
    for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        const QString local = c.localName().isEmpty() ? c.tagName() : c.localName();
        if (local == name)
            out.push_back(c);
    }
    return out;
}

QDomElement child(const QDomElement &e, const QString &name)
{
    const auto all = children(e, name);
    return all.isEmpty() ? QDomElement() : all.first();
}

QString text(const QDomElement &e, const QString &name) { return child(e, name).text(); }

std::optional<int> integer(const QDomElement &e, const QString &name)
{
    const QString s = text(e, name).trimmed();
    if (s.isEmpty())
        return std::nullopt;
    bool ok = false;
    const int i = s.toInt(&ok);
    if (ok)
        return i;
    const double d = s.toDouble(&ok);
    return ok ? std::optional(int(std::lround(d))) : std::nullopt;
}

std::optional<double> number(const QDomElement &e, const QString &name)
{
    bool ok = false;
    const double d = text(e, name).trimmed().toDouble(&ok);
    return ok ? std::optional(d) : std::nullopt;
}

QDateTime parseDateTime(const QString &raw)
{
    const QString s = raw.trimmed();
    QDateTime dt = QDateTime::fromString(s, QStringLiteral("yyyy-MM-dd'T'HH:mm:ss"));
    if (!dt.isValid())
        dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid()) {
        const QDate d = QDate::fromString(s, Qt::ISODate);
        if (d.isValid())
            dt = QDateTime(d, QTime(0, 0));
    }
    return dt;
}

// MS Project writes a finish as the end of its last working day (17:00). Some writers use
// the next midnight instead, which would read a day long, so that's stepped back.
QDate inclusiveFinish(const QDateTime &finish, const QDate &start)
{
    if (finish.time() == QTime(0, 0) && finish.date() > start)
        return finish.date().addDays(-1);
    return finish.date();
}

// PT40H0M0S, and the day/month/year forms a writer may use; a D is MS Project's eight-hour
// working day, since these measure work rather than elapsed time.
std::optional<double> parseIsoDuration(const QString &raw)
{
    QString s = raw.trimmed().toUpper();
    if (s.isEmpty())
        return std::nullopt;
    if (!s.startsWith(QLatin1Char('P'))) {
        bool ok = false;
        const double d = s.toDouble(&ok);
        return ok ? std::optional(d) : std::nullopt;
    }
    s.remove(0, 1);
    double hours = 0;
    QString digits;
    bool inTime = false;
    for (const QChar c : s) {
        if (c == QLatin1Char('T')) {
            inTime = true;
            digits.clear();
            continue;
        }
        if (c.isDigit() || c == QLatin1Char('.')) {
            digits += c;
            continue;
        }
        const double amount = digits.toDouble();
        digits.clear();
        switch (c.unicode()) {
        case 'Y': hours += amount * 260 * kDefaultHoursPerDay; break;
        case 'M': hours += inTime ? amount / 60 : amount * 20 * kDefaultHoursPerDay; break;
        case 'W': hours += amount * 5 * kDefaultHoursPerDay; break;
        case 'D': hours += amount * kDefaultHoursPerDay; break;
        case 'H': hours += amount; break;
        case 'S': hours += amount / 3600; break;
        default: break;
        }
    }
    return hours;
}

double clockHours(const QString &v)
{
    const QStringList parts = v.split(QLatin1Char(':'));
    double h = parts.value(0).toDouble();
    if (parts.size() > 1)
        h += parts[1].toDouble() / 60;
    if (parts.size() > 2)
        h += parts[2].toDouble() / 3600;
    return h;
}

// The markers a file's custom-field definitions describe: a Flag field with an alias is a
// flag, a Text field with a value list a level marker, and a Text field aliased
// "<marker> note" its notes. Other custom fields aren't markers, and are left alone.
struct MarkerFieldReading {
    QVector<Marker> markers;
    QHash<int, Marker> byFieldID;
    QHash<QString, int> noteFieldIDs; // by lowercased marker name
};

MarkerFieldReading readMarkerFields(const QVector<QDomElement> &definitions)
{
    MarkerFieldReading reading;
    auto isOneOf = [](const QVector<CustomField> &fields, int id) {
        return std::any_of(fields.cbegin(), fields.cend(), [&](const CustomField &f) { return f.id == id; });
    };
    QVector<QPair<int, QString>> plainText;
    for (const QDomElement &d : definitions) {
        const auto fieldID = integer(d, QStringLiteral("FieldID"));
        const QString alias = text(d, QStringLiteral("Alias")).trimmed();
        if (!fieldID || alias.isEmpty())
            continue;
        QStringList values;
        for (const QDomElement &v : children(child(d, QStringLiteral("ValueList")), QStringLiteral("Value")))
            if (const QDomElement value = child(v, QStringLiteral("Value")); !value.isNull())
                values << value.text();
        if (isOneOf(flagFields(), *fieldID)) {
            const Marker m{alias, {}};
            reading.markers.push_back(m);
            reading.byFieldID.insert(*fieldID, m);
        } else if (isOneOf(textFields(), *fieldID)) {
            if (values.size() >= 2) {
                const Marker m{alias, values};
                reading.markers.push_back(m);
                reading.byFieldID.insert(*fieldID, m);
            } else {
                plainText.push_back({*fieldID, alias});
            }
        }
    }
    static const QString suffix = QStringLiteral(" note");
    for (const auto &[fieldID, alias] : plainText) {
        if (!alias.toLower().endsWith(suffix))
            continue;
        const QString name = alias.left(alias.size() - suffix.size()).toLower();
        if (std::any_of(reading.markers.cbegin(), reading.markers.cend(), [&](const Marker &m) { return m.name.toLower() == name; }))
            reading.noteFieldIDs.insert(name, fieldID);
    }
    return reading;
}

} // namespace

QByteArray write(const Project &p)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QXmlStreamWriter w(&buffer);
    w.setAutoFormatting(true);
    w.setAutoFormattingIndent(2);
    w.writeStartDocument(QStringLiteral("1.0"), true);
    w.writeDefaultNamespace(QStringLiteral("http://schemas.microsoft.com/project"));
    w.writeStartElement(QStringLiteral("Project"));

    QDate start = p.start, finish = p.finish;
    for (const Task &t : p.tasks) {
        if (!start.isValid() || t.start < start)
            start = t.start;
        if (!finish.isValid() || t.finish > finish)
            finish = t.finish;
    }
    element(w, QStringLiteral("SaveVersion"), QStringLiteral("14"));
    element(w, QStringLiteral("Name"), p.name.isEmpty() ? QStringLiteral("Gantlett Chart") : p.name);
    element(w, QStringLiteral("ScheduleFromStart"), QStringLiteral("1"));
    element(w, QStringLiteral("StartDate"), dateTime(start, 8));
    element(w, QStringLiteral("FinishDate"), dateTime(finish, 17));
    element(w, QStringLiteral("CalendarUID"), QString::number(kBaseCalendarUID));
    element(w, QStringLiteral("DefaultStartTime"), QStringLiteral("08:00:00"));
    element(w, QStringLiteral("DefaultFinishTime"), QStringLiteral("17:00:00"));
    element(w, QStringLiteral("MinutesPerDay"), QString::number(int(kDefaultHoursPerDay * 60)));
    element(w, QStringLiteral("MinutesPerWeek"), QString::number(int(kDefaultHoursPerDay * 60 * 5)));
    element(w, QStringLiteral("DaysPerMonth"), QStringLiteral("20"));
    element(w, QStringLiteral("DefaultTaskType"), QStringLiteral("1")); // fixed duration, like a task with no hours
    element(w, QStringLiteral("DurationFormat"), QStringLiteral("7"));

    // Markers as MS Project's own custom fields, declared before the calendars as the
    // schema's element order requires.
    const QVector<MarkerField> markerFields = allocateMarkerFields(p);
    if (!markerFields.isEmpty())
        writeExtendedAttributes(w, markerFields);

    // The Standard base calendar, then one per resource with its own weekdays and day.
    w.writeStartElement(QStringLiteral("Calendars"));
    writeCalendar(w, kBaseCalendarUID, QStringLiteral("Standard"), WorkCalendar::standard().workingWeekdays,
                  kDefaultHoursPerDay, true);
    for (int i = 0; i < p.resources.size(); ++i)
        writeCalendar(w, kBaseCalendarUID + 1 + i, p.resources[i].name, p.resources[i].workingWeekdays,
                      p.resources[i].hoursPerDay, false);
    w.writeEndElement();

    w.writeStartElement(QStringLiteral("Tasks"));
    for (const Task &t : p.tasks)
        writeTask(w, t, markerFields);
    w.writeEndElement();

    w.writeStartElement(QStringLiteral("Resources"));
    QHash<QString, int> uidByName;
    for (int i = 0; i < p.resources.size(); ++i) {
        const ResourceEntry &r = p.resources[i];
        if (!uidByName.contains(r.name.toLower()))
            uidByName.insert(r.name.toLower(), i + 1);
        Resource named;
        named.name = r.name;
        w.writeStartElement(QStringLiteral("Resource"));
        element(w, QStringLiteral("UID"), QString::number(i + 1));
        element(w, QStringLiteral("ID"), QString::number(i + 1));
        element(w, QStringLiteral("Name"), r.name);
        element(w, QStringLiteral("Type"), QStringLiteral("1")); // a work resource: a person or team
        element(w, QStringLiteral("Initials"), named.initials());
        element(w, QStringLiteral("MaxUnits"), decimal(r.availability)); // a multiplier, as availability is
        element(w, QStringLiteral("CalendarUID"), QString::number(kBaseCalendarUID + 1 + i));
        if (!r.notes.isEmpty())
            element(w, QStringLiteral("Notes"), r.notes);
        w.writeEndElement();
    }
    w.writeEndElement();

    // Who is on what lives in assignments rather than on the task.
    w.writeStartElement(QStringLiteral("Assignments"));
    int assignment = 1;
    for (const Task &t : p.tasks)
        for (const QString &name : t.resourceNames) {
            if (!uidByName.contains(name.toLower()))
                continue;
            w.writeStartElement(QStringLiteral("Assignment"));
            element(w, QStringLiteral("UID"), QString::number(assignment++));
            element(w, QStringLiteral("TaskUID"), t.externalID);
            element(w, QStringLiteral("ResourceUID"), QString::number(uidByName.value(name.toLower())));
            element(w, QStringLiteral("Units"), QStringLiteral("1"));
            w.writeEndElement();
        }
    w.writeEndElement();

    w.writeEndElement();
    w.writeEndDocument();
    return bytes;
}

Project read(const QByteArray &data, QString &error)
{
    Project p;
    QDomDocument doc;
    const auto parsed = doc.setContent(data, QDomDocument::ParseOption::UseNamespaceProcessing);
    if (!parsed) {
        error = QStringLiteral("That XML file couldn't be parsed: %1 (line %2).").arg(parsed.errorMessage).arg(parsed.errorLine);
        return p;
    }
    const QDomElement root = doc.documentElement();
    const QString rootName = root.localName().isEmpty() ? root.tagName() : root.localName();
    if (rootName != QLatin1String("Project")) {
        error = QStringLiteral("That XML file isn't a Microsoft Project (MSPDI) file — its root element should be <Project>.");
        return p;
    }

    // Calendars first, since a resource names one by UID.
    struct Cal {
        QSet<int> weekdays;
        double hoursPerDay = kDefaultHoursPerDay;
    };
    QHash<int, Cal> calendars;
    for (const QDomElement &c : children(child(root, QStringLiteral("Calendars")), QStringLiteral("Calendar"))) {
        const auto uid = integer(c, QStringLiteral("UID"));
        if (!uid)
            continue;
        Cal cal;
        double longest = 0;
        for (const QDomElement &day : children(child(c, QStringLiteral("WeekDays")), QStringLiteral("WeekDay"))) {
            const auto type = integer(day, QStringLiteral("DayType"));
            if (!type || *type < 1 || *type > 7 || integer(day, QStringLiteral("DayWorking")) != 1)
                continue;
            cal.weekdays.insert(*type);
            double hours = 0;
            for (const QDomElement &span : children(child(day, QStringLiteral("WorkingTimes")), QStringLiteral("WorkingTime")))
                hours += std::max(0.0, clockHours(text(span, QStringLiteral("ToTime"))) - clockHours(text(span, QStringLiteral("FromTime"))));
            longest = std::max(longest, hours);
        }
        if (cal.weekdays.isEmpty())
            continue;
        // One figure for the calendar: its longest day, so one short Friday isn't read as
        // short days all week.
        cal.hoursPerDay = longest > 0 ? longest : kDefaultHoursPerDay;
        calendars.insert(*uid, cal);
    }

    QHash<int, ResourceEntry> resourcesByUID;
    QVector<int> resourceOrder;
    for (const QDomElement &r : children(child(root, QStringLiteral("Resources")), QStringLiteral("Resource"))) {
        const auto uid = integer(r, QStringLiteral("UID"));
        const QString name = text(r, QStringLiteral("Name")).trimmed();
        // UID 0 is MS Project's "unassigned" placeholder; material and cost resources
        // aren't anybody's days.
        if (integer(r, QStringLiteral("IsNull")) == 1 || !uid || *uid == 0 || integer(r, QStringLiteral("Type")).value_or(1) != 1
            || name.isEmpty())
            continue;
        ResourceEntry e;
        e.name = name;
        const double units = number(r, QStringLiteral("MaxUnits")).value_or(1);
        e.availability = units > 0 ? units : 1;
        if (const auto cal = integer(r, QStringLiteral("CalendarUID")); cal && calendars.contains(*cal)) {
            e.workingWeekdays = calendars.value(*cal).weekdays;
            e.hoursPerDay = calendars.value(*cal).hoursPerDay;
        }
        e.notes = text(r, QStringLiteral("Notes"));
        resourcesByUID.insert(*uid, e);
        resourceOrder.push_back(*uid);
    }

    QHash<int, QStringList> namesByTask;
    for (const QDomElement &a : children(child(root, QStringLiteral("Assignments")), QStringLiteral("Assignment"))) {
        const auto task = integer(a, QStringLiteral("TaskUID"));
        const auto resource = integer(a, QStringLiteral("ResourceUID"));
        if (!task || !resource || !resourcesByUID.contains(*resource))
            continue;
        const QString name = resourcesByUID.value(*resource).name;
        if (!namesByTask[*task].contains(name))
            namesByTask[*task] << name;
    }

    const MarkerFieldReading markerReading =
        readMarkerFields(children(child(root, QStringLiteral("ExtendedAttributes")), QStringLiteral("ExtendedAttribute")));

    for (const QDomElement &e : children(child(root, QStringLiteral("Tasks")), QStringLiteral("Task"))) {
        const auto uid = integer(e, QStringLiteral("UID"));
        const QDateTime start = parseDateTime(text(e, QStringLiteral("Start")));
        // UID 0 is the project's own summary row, not a task in it.
        if (integer(e, QStringLiteral("IsNull")) == 1 || !uid || *uid == 0 || !start.isValid())
            continue;
        Task t;
        t.externalID = QString::number(*uid);
        t.key = t.externalID;
        t.name = text(e, QStringLiteral("Name")).trimmed();
        t.kind = integer(e, QStringLiteral("Milestone")) == 1 ? ItemKind::Milestone
               : integer(e, QStringLiteral("Summary")) == 1   ? ItemKind::Summary
                                                               : ItemKind::Task;
        t.outlineLevel = integer(e, QStringLiteral("OutlineLevel")).value_or(1);
        t.start = start.date();
        const QDateTime finish = parseDateTime(text(e, QStringLiteral("Finish")));
        t.finish = finish.isValid() ? inclusiveFinish(finish, t.start) : t.start;
        t.percentComplete = number(e, QStringLiteral("PercentComplete")).value_or(0);
        const bool declaresEffort = integer(e, QStringLiteral("EffortDriven")) == 1 || integer(e, QStringLiteral("Type")) == 2;
        if (declaresEffort)
            if (const auto work = parseIsoDuration(text(e, QStringLiteral("Work"))); work && *work > 0)
                t.workHours = work;
        // MS Project's eleven, 0 being the primary one. Interim plans are something else, and
        // have no counterpart here.
        for (const QDomElement &b : children(e, QStringLiteral("Baseline"))) {
            const int number = integer(b, QStringLiteral("Number")).value_or(0);
            const QDateTime bs = parseDateTime(text(b, QStringLiteral("Start")));
            if (integer(b, QStringLiteral("Interim")) == 1 || number < 0 || number > 10 || t.otherBaselines.contains(number)
                || !bs.isValid())
                continue;
            const QDateTime bf = parseDateTime(text(b, QStringLiteral("Finish")));
            t.otherBaselines.insert(number, {bs.date(), bf.isValid() ? inclusiveFinish(bf, bs.date()) : bs.date()});
        }
        if (const ChartBaseline::Span primary = t.otherBaselines.take(0); primary.start.isValid()) {
            t.baselineStart = primary.start;
            t.baselineFinish = primary.finish;
        }
        // "Finish No Later Than" (constraint 7) says what a deadline does; the other
        // constraints have no counterpart here.
        QDateTime deadline = parseDateTime(text(e, QStringLiteral("Deadline")));
        if (!deadline.isValid() && integer(e, QStringLiteral("ConstraintType")) == 7)
            deadline = parseDateTime(text(e, QStringLiteral("ConstraintDate")));
        t.deadline = deadline.date();
        t.notes = text(e, QStringLiteral("Notes"));
        t.resourceNames = namesByTask.value(*uid);
        for (const QDomElement &link : children(e, QStringLiteral("PredecessorLink")))
            if (const auto pred = integer(link, QStringLiteral("PredecessorUID")))
                t.predecessors.push_back({QString::number(*pred), dependencyType(integer(link, QStringLiteral("Type")).value_or(1))});
        QVector<QPair<int, QString>> attributes;
        for (const QDomElement &a : children(e, QStringLiteral("ExtendedAttribute")))
            if (const auto fieldID = integer(a, QStringLiteral("FieldID")))
                attributes.push_back({*fieldID, text(a, QStringLiteral("Value"))});
        for (const auto &[fieldID, value] : attributes) {
            if (!markerReading.byFieldID.contains(fieldID))
                continue;
            const Marker m = markerReading.byFieldID.value(fieldID);
            const int noteID = markerReading.noteFieldIDs.value(m.name.toLower(), 0);
            QString note;
            for (const auto &[otherID, otherValue] : attributes)
                if (noteID && otherID == noteID) {
                    note = otherValue;
                    break;
                }
            if (m.levels.isEmpty()) {
                static const QStringList on{"1", "true", "yes"};
                if (on.contains(value.toLower()))
                    t.markers.push_back({m.name, std::nullopt, note});
            } else if (!value.isEmpty()) {
                t.markers.push_back({m.name, value, note});
            }
        }
        p.tasks.push_back(t);
    }

    // Already in outline order, which the outline levels depend on, so not re-sorted.
    p.name = text(root, QStringLiteral("Title"));
    if (p.name.isEmpty())
        p.name = text(root, QStringLiteral("Name"));
    p.start = parseDateTime(text(root, QStringLiteral("StartDate"))).date();
    p.finish = parseDateTime(text(root, QStringLiteral("FinishDate"))).date();
    for (int uid : resourceOrder)
        p.resources.push_back(resourcesByUID.value(uid));
    p.markers = markerReading.markers;
    return p;
}

} // namespace Interchange::Mspdi
