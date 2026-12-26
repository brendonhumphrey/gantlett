#include "TemplateLibrary.h"

#include "FileFormat.h"
#include "Scheduler.h"
#include "render/Anchors.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTimeZone>
#include <algorithm>

namespace {

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QDate mondayOf(const QDate &d) { return d.addDays(1 - d.dayOfWeek()); }

// The chart's page, and everything on it, `startDays` later, its last day `endDays` later.
// Items hold dates here where the Mac's hold offsets from the page's start, so they move too.
void shiftPage(ChartModel &m, qint64 startDays, qint64 endDays)
{
    if (startDays == 0 && endDays == 0)
        return;
    m.projectStart = m.projectStart.addDays(startDays);
    m.projectEnd = m.projectEnd.addDays(endDays);
    for (GanttItem &it : m.items)
        it.start = it.start.addDays(startDays);
    // The JSON it was read from moves with it: its items are still where that says they are on
    // the page, so saving keeps whatever fractions of a day the file had (see FileFormat).
    const auto move = [&](const char *key, const QDate &date) {
        if (m.source.contains(QLatin1String(key)))
            m.source[QLatin1String(key)] = QDateTime(date, QTime(0, 0), QTimeZone::LocalTime).toUTC().toString(Qt::ISODate);
    };
    move("projectStart", m.projectStart);
    move("projectEnd", m.projectEnd);
}

// As any edit is finished: spans and links settled, and annotations following their items.
void settle(ChartModel &m)
{
    const ChartModel before = m;
    Scheduler::normalize(m);
    Anchors::settle(m, before);
}

} // namespace

namespace Templates {

ChartProject newChart(const ChartProject &project, const QDate &date)
{
    ChartProject p = project;
    if (p.sheets.isEmpty() || !date.isValid())
        return withoutRecord(p);
    QDate earliest = p.sheets.first().chart.projectStart;
    for (const ChartSheet &s : std::as_const(p.sheets))
        earliest = std::min(earliest, s.chart.projectStart);
    const qint64 days = mondayOf(earliest).daysTo(mondayOf(date));
    for (ChartSheet &s : p.sheets) {
        ChartModel &m = s.chart;
        shiftPage(m, days, days);
        if (m.page.fixedDate)
            m.page.fixedDate = m.page.fixedDate->addDays(days);
        for (GanttItem &it : m.items) {
            if (it.deadline)
                it.deadline = it.deadline->addDays(days);
            if (it.recurrence && !it.recurrence->end.isByCount())
                it.recurrence->end.until = it.recurrence->end.until.addDays(days);
        }
    }
    // After the move, so what it settles is settled round the holidays and weekends where the
    // plan now is.
    return withoutRecord(p);
}

ChartProject withoutRecord(const ChartProject &project)
{
    ChartProject p = project;
    p.connections.clear();
    for (ChartSheet &s : p.sheets) {
        ChartModel &m = s.chart;
        m.baselineSetAt.reset();
        m.source.remove(QStringLiteral("baselineSetAt"));
        m.baselines.clear();
        m.showsBaseline = false;
        m.filter.reset();
        // A value this build couldn't read is kept in its owner's source, so it goes from
        // there too.
        for (GanttItem &it : m.items) {
            it.percentComplete = 0;
            it.baselineStart.reset();
            it.baselineFinish.reset();
            it.external.reset();
            for (const char *key : {"baselineStart", "baselineFinish", "external"})
                it.source.remove(QLatin1String(key));
        }
        for (Resource &r : m.resources) {
            r.leave.clear();
            r.external.reset();
            r.source.remove(QStringLiteral("leave"));
            r.source.remove(QStringLiteral("external"));
        }
        settle(m);
    }
    return p;
}

} // namespace Templates

TemplateLibrary::TemplateLibrary()
{
    const QByteArray env = qgetenv("GANTLETT_TEMPLATES_DIR");
    m_dir = !env.isEmpty() ? QString::fromLocal8Bit(env)
                           : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                                 + QStringLiteral("/Gantlett/Templates");
}

TemplateLibrary::TemplateLibrary(const QString &directory) : m_dir(directory) {}

QStringList TemplateLibrary::builtInNames()
{
    return {QStringLiteral("Simple Project"), QStringLiteral("Product Launch"), QStringLiteral("Software Release"),
            QStringLiteral("Event"), QStringLiteral("Roadmap")};
}

QVector<ChartTemplate> TemplateLibrary::builtIn()
{
    QVector<ChartTemplate> out;
    for (const QString &name : builtInNames()) {
        const QString path = QStringLiteral(":/templates/%1.%2").arg(name, QLatin1String(FileFormat::kExtension));
        if (const auto loaded = FileFormat::load(path); loaded.project)
            out.append({name, path, true, *loaded.project});
    }
    return out;
}

QVector<ChartTemplate> TemplateLibrary::templates() const
{
    QVector<ChartTemplate> out;
    for (const QString &file : files()) {
        const QString path = QDir(m_dir).filePath(file);
        if (const auto loaded = FileFormat::load(path); loaded.project)
            out.append({QFileInfo(file).completeBaseName(), path, false, *loaded.project});
    }
    return out;
}

QString TemplateLibrary::existingName(const QString &name) const
{
    return QFileInfo(file(fileName(name))).completeBaseName();
}

std::optional<QString> TemplateLibrary::save(const ChartProject &project, const QString &name, QString *error) const
{
    const auto valid = validated(name, error);
    if (!valid)
        return std::nullopt;
    if (!QDir().mkpath(m_dir)) {
        setError(error, QStringLiteral("Couldn't create %1.").arg(m_dir));
        return std::nullopt;
    }
    const QDir dir(m_dir);
    const QString old = file(*valid);
    const QString path = pathFor(*valid);
    if (const QString problem = FileFormat::save(path, Templates::withoutRecord(project)); !problem.isEmpty()) {
        setError(error, problem);
        return std::nullopt;
    }
    // One replaced under another case is a second file where the disk tells the two apart, and
    // may keep its old name where it doesn't.
    const QString now = QFileInfo(path).fileName();
    if (!old.isEmpty() && old != now) {
        const QStringList names = dir.entryList(QDir::Files);
        if (names.contains(old) && !(names.contains(now) ? QFile::remove(dir.filePath(old)) : QFile::rename(dir.filePath(old), path))) {
            setError(error, QStringLiteral("Couldn't replace “%1”.").arg(QFileInfo(old).completeBaseName()));
            return std::nullopt;
        }
    }
    return valid;
}

bool TemplateLibrary::rename(const QString &name, const QString &newName, QString *error) const
{
    const auto valid = validated(newName, error);
    if (!valid)
        return false;
    const QString old = file(name);
    if (old.isEmpty()) {
        setError(error, notFoundMessage());
        return false;
    }
    if (const QString clash = file(*valid); !clash.isEmpty() && clash != old) {
        setError(error, nameInUseMessage(QFileInfo(clash).completeBaseName()));
        return false;
    }
    const QString path = pathFor(*valid);
    if (old == QFileInfo(path).fileName())
        return true;
    QFile f(QDir(m_dir).filePath(old));
    if (!f.rename(path)) {
        setError(error, f.errorString());
        return false;
    }
    return true;
}

bool TemplateLibrary::remove(const QString &name, QString *error) const
{
    const QString found = file(name);
    if (found.isEmpty()) {
        setError(error, notFoundMessage());
        return false;
    }
    QFile f(QDir(m_dir).filePath(found));
    if (!f.remove()) {
        setError(error, f.errorString());
        return false;
    }
    return true;
}

QString TemplateLibrary::fileName(const QString &name)
{
    QString out = name.trimmed();
    out.replace(QLatin1Char('/'), QLatin1Char('-')).replace(QLatin1Char(':'), QLatin1Char('-'));
    if (out.startsWith(QLatin1Char('.')))
        out[0] = QLatin1Char('-');
    return out;
}

QString TemplateLibrary::builtInNameMessage(const QString &name)
{
    return QStringLiteral("“%1” is one of the built-in templates. Choose another name.").arg(name);
}

QString TemplateLibrary::nameInUseMessage(const QString &name)
{
    return QStringLiteral("There's already a template called “%1”.").arg(name);
}

QString TemplateLibrary::pathFor(const QString &name) const
{
    return QDir(m_dir).filePath(name + QLatin1Char('.') + QLatin1String(FileFormat::kExtension));
}

QStringList TemplateLibrary::files() const
{
    QStringList out = QDir(m_dir).entryList({QStringLiteral("*.") + QLatin1String(FileFormat::kExtension)}, QDir::Files);
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        const int c = QFileInfo(a).completeBaseName().compare(QFileInfo(b).completeBaseName(), Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a < b;
    });
    return out;
}

QString TemplateLibrary::file(const QString &name) const
{
    for (const QString &f : files())
        if (QFileInfo(f).completeBaseName().compare(name, Qt::CaseInsensitive) == 0)
            return f;
    return {};
}

std::optional<QString> TemplateLibrary::validated(const QString &name, QString *error)
{
    const QString out = fileName(name);
    if (out.isEmpty()) {
        setError(error, emptyNameMessage());
        return std::nullopt;
    }
    for (const QString &builtIn : builtInNames())
        if (builtIn.compare(out, Qt::CaseInsensitive) == 0) {
            setError(error, builtInNameMessage(builtIn));
            return std::nullopt;
        }
    return out;
}
